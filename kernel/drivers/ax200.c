/* Intel Wi-Fi 6 AX200. The chip is a computer of its own with a program from Intel (/sys/firmware), which does the work on the
 * air: it searches, answers in time, encrypts and chooses the speed. We load the program, give it commands through one ring,
 * frames to send through a second one, and get everything it has to say through a third.
 *
 * Only the thread of this file gives commands; it sleeps until the answer is there. What arrives is taken in by that thread or
 * by the one of the network. When the program stops answering or reports a fault, the chip is started again from the beginning.
 * Only the speeds of 802.11a/g are used, up to 54 Mbit/s: the faster ones need frames to be bundled. */
#include <wifi.h>
#include <dev.h>
#include <irq.h>
#include <mm.h>
#include <klog.h>

#define MS 1000000ull
#define SEC 1000000000ull
#define PROGRAM "/sys/firmware/iwlwifi-cc-a0-77.ucode"
#define PROGRAM_VERSION 77      /* the layout of the commands belongs to this one */
#define NRX 512
#define NTX 256
#define BUF 4096                /* for what arrives */
#define SLOT 2048               /* for a frame or a command to the chip */
#define FIRST 20                /* the first piece of each has this size */

enum { /* registers */
    HW_IF = 0x000, INT_WAIT = 0x004, INT_AGAIN = 0x005, INT = 0x008, INT_MASK = 0x00C, FH_INT = 0x010, RESET = 0x020, POWER = 0x024, HW_REV = 0x028, GIO = 0x03C,
    START_INFO = 0x040, GP1_CLR = 0x05C, MBOX_SET = 0x088, SHADOW = 0x0A8, LTR_LONG = 0x0D4, CHICKEN = 0x100, HPET = 0x240, LINK_PWR = 0x250,
    ADDR_OTP = 0x380, ADDR_STRAP = 0x388, MEM_AT = 0x40C, MEM_DATA = 0x41C, IN_AT = 0x444, IN_FROM = 0x448, IN_WRITE = 0x44C, IN_READ = 0x450, TX_NEXT = 0x460, RX_NEXT = 0x1C80,
    IF_READY = 1 << 22, IF_PREPARE = 1 << 27, IF_PME = 1 << 28, IF_WAKE = 1 << 19,
    POWER_CLOCK = 1, POWER_INIT = 4, POWER_ACCESS = 8, POWER_SLEEPS = 0x10, POWER_RADIO = 1 << 27,
    RESET_SW = 0x80, RESET_QUIET = 0x100, RESET_STOP = 0x200, LINK_PWR_OFF = 1 << 31,
};
enum { /* registers behind the others */ RX_DMA = 0xA09820, RX_IDLE = 0xA09808, PERSIST = 0xA03440, PROTECT = 0xA04D00, INT_KIND = 0xA05C00, RUN = 0xA05C44 };
enum { I_RX = 1 << 31, I_HARDWARE = 1 << 29, I_AGAIN = 1 << 28, I_TX = 1 << 27, I_FAULT = 1 << 25, I_SWITCH = 1 << 7, I_RX2 = 1 << 3, I_WAKE = 1 << 1, I_ALIVE = 1 };
#define I_ALL ((u32)(I_RX | I_HARDWARE | I_AGAIN | I_TX | I_FAULT | I_SWITCH | I_RX2 | I_WAKE | I_ALIVE))
enum { ADD = 1, MODIFY = 2, REMOVE = 3 };
enum { /* commands and messages: group * 256 + number. What has no group is sent as group 1 */
    M_ALIVE = 0x01, M_ERROR = 0x02, M_STARTED = 0x04, C_PHY = 0x08, C_SCAN_CONFIG = 0x0C, C_SCAN = 0x0D, M_SCANNED = 0x0F, C_STATION = 0x18, C_NO_STATION = 0x19, C_FRAME = 0x1C,
    C_FLUSH = 0x1E, C_MAC = 0x28, C_BINDING = 0x2B, C_POWER = 0x77, C_ANTENNAS = 0x98, C_BLUETOOTH = 0x9B, C_MAC_POWER = 0xA9, M_FRAME = 0xC1, C_COUNTRY = 0xC8, C_GROUPS = 0xD0, C_FIFO = 0xD1,
    C_BEACONS = 0xD2, C_LTR = 0xEE, C_CHIP = 0x201, C_INIT = 0x203, C_PROTECT = 0x305, M_PROTECT = 0x3FB, C_HEAT = 0x404, M_HOT = 0x4FE, C_QUEUES = 0x500, C_CHAINS = 0x508, C_RATES = 0x50F,
    C_QUEUE = 0x517, C_KEY = 0x518, C_NVM_DONE = 0xC00, C_NVM = 0xC02,
};
struct tfd { u16 n; struct { u16 len; u64 at; } PACKED tb[25]; u32 pad; } PACKED;
struct ring { struct tfd *d; phys_t d_at, buf_at, sizes_at; u8 *buf; u16 *sizes; u32 head, tail, slots; };
struct section { phys_t at; u8 *p; u32 len; };
struct start_info {
    u16 rev, version, dwords, pad0; u32 control, pad1; u64 pad2;
    u64 rx_free, rx_used, rx_state; u64 commands; u8 commands_size, pad3[7]; u32 pad4[4]; u8 debug[48]; u32 pad5[16];
    u64 upper[64], lower[64], paged[64]; u32 pad6[16];
} PACKED;
struct ax {
    struct wifi w;
    struct pci_dev *pci;
    volatile u8 *r;
    struct section part[3][64];
    u32 nparts[3], radio, rev;
    struct start_info *info;
    volatile u64 *rx_free; volatile u32 *rx_used; volatile u16 *rx_state;
    u8 *rxbuf;
    phys_t rx_at, rxbuf_at;
    u32 rxi;
    struct ring commands, frames;
    volatile bool ready, stopped;       /* ready: the rings may be used */
    bool alive, started, scanned, protecting, protect_seen, ltr, bluntly;
    bool waiting, answered;             /* for the answer to a command */
    u32 wait_id, wait_at, answer_len, answer_flags;
    u8 answer[1024];
    u32 lower_faults, upper_faults;     /* where the chip describes what has gone wrong */
    u8 channels[64];
    u32 nchannels, slow_rate, failures;
    bool has_phy, has_mac, has_binding, has_station, has_queue;
    u64 tx_moved, protected_at;
};
static struct ax *card;

static u32  rd(struct ax *a, u32 reg) { return mmio_read(a->r + reg); }
static void wr(struct ax *a, u32 reg, u32 v) { mmio_write(a->r + reg, v); }
static void change(struct ax *a, u32 reg, u32 off, u32 on) { wr(a, reg, (rd(a, reg) & ~off) | on); }
static bool until(struct ax *a, u32 reg, u32 mask, u32 want, u64 us) {
    for (u64 t = now_ns();;) {
        if ((rd(a, reg) & mask) == want) return true;
        u64 gone = now_ns() - t;
        if (gone > us * 1000) return false;
        if (gone < 200000) udelay(10); else sleep_ns(MS);
    }
}
static u32 get16(const u8 *p) { return p[0] | (u32)p[1] << 8; }
static u32 get32(const u8 *p) { return get16(p) | get16(p + 2) << 16; }
static void trouble(struct ax *a, const char *what) {
    if (!a->w.failed && !a->stopped) klog("wlan0: %s\n", what);
    a->w.failed = true;
}
/* The inner registers can only be reached while the chip is awake. */
static bool grab(struct ax *a) {
    change(a, POWER, 0, POWER_ACCESS);
    udelay(2);
    return until(a, POWER, POWER_CLOCK | POWER_SLEEPS, POWER_CLOCK, 150000);
}
static void release(struct ax *a) { change(a, POWER, POWER_ACCESS, 0); }
static u32  inner(struct ax *a, u32 reg) { wr(a, IN_FROM, (reg & 0xFFFFF) | 3 << 24); return rd(a, IN_READ); }
static void set_inner(struct ax *a, u32 reg, u32 v) { wr(a, IN_AT, (reg & 0xFFFFF) | 3 << 24); wr(a, IN_WRITE, v); }

/* ---- what the chip has to say ---- */
static void received(struct ax *a, u8 *p, u32 n) {
    if (n < 48) return;
    u8 *f = p + 48;
    u32 len = get16(p), state = get32(p + 12);
    if ((state & 3) != 3 || len < 24 || len > n - 48 || p[3] & 0x40) return; /* damaged on the way, or a bundle */
    bool ccm = (state >> 8 & 7) == 2;
    if (p[3] & 0x20) { /* two bytes behind the header, so that what follows begins at a multiple of four */
        u32 head = 24 + ((f[1] & 3) == 3 ? 6 : 0) + ((f[0] & 0x8C) == 0x88 ? 2 : 0) + (ccm ? 8 : 0);
        if (len < head + 2) return;
        memmove(f + 2, f, head);
        f += 2;
        len -= 2;
    }
    i32 x = p[32] ? -p[32] : -200, y = p[33] ? -p[33] : -200;
    struct wifi_rxinfo i = {.signal = MAX(x, y), .channel = p[34], .decrypted = ccm && (state & 0x840) == 0x840, .stamp = get32(p + 36)};
    if (i.signal == -200) i.signal = 0;
    wifi_rx(&a->w, f, len, &i);
}
static void sent(struct ax *a, const u8 *p, u32 n) {
    struct ring *q = &a->frames;
    if (n < 48 || p[0] > 1) return;
    u32 next = get32(p + 44), how = p[40];
    if (how != 1 && how != 2) a->failures++;
    if (next >= NTX || ((next - q->tail) & (NTX - 1)) > ((q->head - q->tail) & (NTX - 1))) return;
    if (next != q->tail) a->tx_moved = now_ns();
    q->tail = next;
}
static void message(struct ax *a, u8 *h, u32 n) { /* h: number, group, place and ring of the command that it answers */
    u8 *p = h + 4;
    u32 group = h[1] & ~0x40u, id = h[0] | (group > 1 ? group << 8 : 0);
    if (id == C_FRAME && !group) { if ((h[3] & 0x7F) == 1) sent(a, p, n); return; }
    if (!(h[3] & 0x80)) {
        if (!a->waiting || h[3] || h[2] != a->wait_at || id != a->wait_id) return;
        a->answer_len = MIN(n, (u32)sizeof a->answer);
        a->answer_flags = h[1];
        memcpy(a->answer, p, a->answer_len);
        a->waiting = false;
        a->answered = true;
        wifi_wake(&a->w);
        return;
    }
    switch (id) {
    case M_FRAME: received(a, p, n); break;
    case M_ALIVE:
        if (n < 112) break;
        a->lower_faults = get32(p + 20);
        a->upper_faults = get32(p + 108);
        if (get16(p) == 0xCAFE) a->alive = true; else trouble(a, "its program does not start");
        wifi_wake(&a->w);
        break;
    case M_STARTED: a->started = true; wifi_wake(&a->w); break;
    case M_SCANNED: a->scanned = true; wifi_wake(&a->w); break;
    case M_PROTECT: if (n >= 12) { a->protect_seen = true; if (!get32(p + 8)) a->protecting = false; wifi_wake(&a->w); } break;
    case M_HOT: a->bluntly = true; trouble(a, "too hot, the adapter pauses"); wifi_wake(&a->w); break;
    case M_ERROR: if (n >= 5) klog("wlan0: the adapter does not like command %02x: %u\n", p[4], get32(p)); break;
    }
}
static void take_in(struct ax *a) {
    if (!a->ready) return;
    u32 hw = *a->rx_state & (NRX - 1), n = 0;
    for (; a->rxi != hw && n < NRX && a->ready; n++) {
        barrier();
        u32 which = a->rx_used[a->rxi] & 0xFFF;
        if (!which || which > NRX) { trouble(a, "it speaks of memory that does not exist"); wifi_wake(&a->w); return; }
        u8 *b = a->rxbuf + (which - 1) * BUF;
        for (u32 at = 0, len; at + 8 <= BUF; at += ALIGN_UP(4 + len, 64)) {
            len = get32(b + at);
            u8 *h = b + at + 4;
            if (len == 0x55550000 || !(h[0] | h[1] | h[2] | (h[3] & 0x7F))) break;
            len &= 0x3FFF;
            if (len < 4 || at + 4 + len > BUF) break;
            message(a, h, len - 4);
        }
        a->rx_free[a->rxi] = (a->rxbuf_at + (which - 1) * BUF) | which;
        a->rxi = (a->rxi + 1) & (NRX - 1);
    }
    if (n) { mfence(); wr(a, RX_NEXT, ((a->rxi - 1) & (NRX - 1)) & ~7u); }
}
static void ax_irq(void *arg) {
    struct ax *a = arg;
    if (!a->ready) return;
    wr(a, INT_MASK, 0);
    u32 why = rd(a, INT), fh = rd(a, FH_INT);
    if (why == ~0u || (why & ~15u) == 0xA5A5A5A0) return; /* it is gone, or sleeps so deeply that it was not the one */
    if (why) wr(a, INT, why | ~I_ALL);
    if (why & I_ALIVE) wr(a, RX_NEXT, 8);
    if (why & (I_FAULT | I_HARDWARE)) trouble(a, why & I_FAULT ? "its program has failed" : "a hardware error");
    if (why & I_SWITCH && !(rd(a, POWER) & POWER_RADIO)) trouble(a, "switched off");
    if (why & I_TX) wr(a, FH_INT, 3);
    if (why & (I_RX | I_RX2)) wr(a, FH_INT, fh & (1u << 30 | 3 << 16));
    if (why & (u32)(I_RX | I_RX2 | I_AGAIN)) { /* it asks again when something arrives while we are looking */
        mmio_write8(a->r + INT_AGAIN, 0);
        if (why & (I_RX | I_RX2)) mmio_write8(a->r + INT_AGAIN, 0xFF);
    }
    if (!a->w.failed) wr(a, INT_MASK, I_ALL);
    wifi_wake(&a->w);
    net_wake();
}
/* Sleeps until *what is set. */
static bool wait_for(struct ax *a, const bool *what, u64 ns) {
    for (u64 end = now_ns() + ns;;) {
        take_in(a);
        if (*what) return true;
        if (a->w.failed || a->stopped || now_ns() >= end) return false;
        u64 f = irq_save();
        if (!a->w.event) wq_wait_io(&a->w.q, end);
        a->w.event = false;
        irq_restore(f);
    }
}

/* ---- commands ---- */
static void hand_over(struct ax *a, struct ring *q, u32 which, u32 len) { /* what lies in the slot at q->head */
    struct tfd *d = &q->d[q->head];
    phys_t at = q->buf_at + (q->head % q->slots) * SLOT;
    memset(d, 0, sizeof *d);
    d->tb[0].len = (u16)MIN(len, (u32)FIRST);
    d->tb[0].at = at;
    d->n = 1;
    if (which && len > FIRST + 28) { d->tb[1].len = 28; d->tb[1].at = at + FIRST; d->tb[2].len = (u16)(len - FIRST - 28); d->tb[2].at = at + FIRST + 28; d->n = 3; } /* header and contents apart */
    else if (len > FIRST) { d->tb[1].len = (u16)(len - FIRST); d->tb[1].at = at + FIRST; d->n = 2; }
    q->head = (q->head + 1) & (NTX - 1);
    mfence();
    wr(a, TX_NEXT, which << 16 | q->head);
}
static int cmd(struct ax *a, u32 id, const void *d, u32 n) {
    struct ring *q = &a->commands;
    if (a->w.failed || !a->ready) return -EIO;
    u8 *b = q->buf + (q->head % q->slots) * SLOT;
    memcpy(b, (const u8[]){(u8)id, (u8)(id >> 8 ? id >> 8 : 1), (u8)q->head, 0, (u8)n, (u8)(n >> 8), 0, 0}, 8);
    memcpy(b + 8, d, n);
    a->wait_id = id;
    a->wait_at = q->head;
    a->answered = false;
    a->waiting = true;
    hand_over(a, q, 0, 8 + n);
    if (!wait_for(a, &a->answered, SEC)) {
        a->waiting = false;
        if (!a->w.failed) klog("wlan0: no answer to command %03x\n", id);
        trouble(a, "the adapter does not answer");
        return -EIO;
    }
    if (a->answer_flags & 0x40) { klog("wlan0: command %03x has failed\n", id); return -EIO; }
    return 0;
}
static int cmd_status(struct ax *a, u32 id, const void *d, u32 n, u32 mask, u32 want) { /* the answer has to say this */
    int e = cmd(a, id, d, n);
    if (e) return e;
    if (a->answer_len >= 4 && (get32(a->answer) & mask) == want) return 0;
    klog("wlan0: command %03x says %x\n", id, a->answer_len >= 4 ? get32(a->answer) : ~0u);
    return -EIO;
}

/* ---- start and stop ---- */
static bool is_ready(struct ax *a) {
    change(a, HW_IF, 0, IF_READY);
    if (!until(a, HW_IF, IF_READY, IF_READY, 50)) return false;
    change(a, MBOX_SET, 0, 0x20);
    return true;
}
static bool prepare_card(struct ax *a) { /* the computer's own firmware may be using it */
    if (is_ready(a)) return true;
    change(a, LINK_PWR, 0, (u32)LINK_PWR_OFF);
    sleep_ns(MS);
    for (int i = 0; i < 10; i++) {
        change(a, HW_IF, 0, IF_PREPARE);
        for (u64 t = now_ns(); now_ns() - t < 150 * MS; sleep_ns(MS)) if (is_ready(a)) return true;
    }
    return false;
}
static bool power_up(struct ax *a) {
    change(a, CHICKEN, 0, 1 << 23);
    change(a, HPET, 0, 0xFFFF0000);
    change(a, HW_IF, 0, IF_WAKE);
    change(a, GIO, 0, 2);
    change(a, POWER, 0, POWER_INIT);
    return until(a, POWER, POWER_CLOCK, POWER_CLOCK, 25000);
}
static bool good_address(const u8 *m) {
    bool zero = true, full = true;
    for (int i = 0; i < 6; i++) { zero &= !m[i]; full &= m[i] == 0xFF; }
    return !zero && !full && !(m[0] & 1);
}
static void read_address(struct ax *a) {
    for (int i = 0; i < 2 && !good_address(a->w.nd.mac); i++) {
        u32 x = rd(a, i ? ADDR_OTP : ADDR_STRAP), y = rd(a, i ? ADDR_OTP + 4 : ADDR_STRAP + 4);
        u8 m[6] = {(u8)(x >> 24), (u8)(x >> 16), (u8)(x >> 8), (u8)x, (u8)(y >> 8), (u8)y};
        memcpy(a->w.nd.mac, m, 6);
    }
}
static bool get(struct file *f, void *to, size_t n) { return file_read(f, to, n) == (ssize_t)n; }
/* The program consists of three groups of pieces: for the lower part of the chip, for the upper one, and what the chip fetches when
 * it needs it. It writes into the last ones, so all of them are read again for each start. */
static bool load_program(struct ax *a) {
    struct file *f;
    u8 h[88];
    if (vfs_open(PROGRAM, O_RDONLY, &f)) { trouble(a, "its program " PROGRAM " is missing"); return false; }
    bool good = get(f, h, sizeof h) && !get32(h) && get32(h + 4) == 0x0A4C5749 && get32(h + 72) == PROGRAM_VERSION;
    u32 group = 0, n = 0, where;
    while (good && get(f, h, 8)) {
        u32 kind = get32(h), len = get32(h + 4), rest = ALIGN_UP(len, 4);
        if (kind == 23 && len == 4) { good = get(f, &a->radio, 4); continue; }
        if (kind == 19 && len >= 4) {
            if (!(good = get(f, &where, 4))) break;
            rest -= 4;
            len -= 4;
            if (where == 0xFFFFCCCC || where == 0xAAAABBBB) { a->nparts[group++] = n; n = 0; if (group > 2) good = false; }
            else {
                if (!(good = n < 64 && len && len <= 1 << 20)) break;
                struct section *s = &a->part[group][n++];
                if (!s->at) {
                    if (!(s->at = pmm_alloc_run(ALIGN_UP(len, PAGE_SIZE) / PAGE_SIZE, 1))) { trouble(a, "not enough memory"); file_put(f); return false; }
                    s->p = phys_to_virt(s->at);
                    s->len = len;
                }
                good = s->len == len && get(f, s->p, len);
                rest -= len;
            }
        }
        if (good && rest) good = file_seek(f, rest, SEEK_CUR) >= 0;
    }
    file_put(f);
    a->nparts[2] = n;
    if (!good || group != 2 || !a->nparts[0] || !a->nparts[1]) { trouble(a, "its program " PROGRAM " is damaged or not the one that belongs to this system"); return false; }
    return true;
}
static void usable_channels(struct ax *a, const u8 *flags, u32 n) {
    a->nchannels = 0;
    for (u32 i = 0; i < n && i < 51; i++) {
        u32 c = i < 14 ? i + 1 : i < 42 ? 36 + (i - 14) * 4 : 149 + (i - 42) * 4;
        if (get32(flags + i * 4) & 1) a->channels[a->nchannels++] = (u8)c;
    }
}
static bool configure(struct ax *a) { /* the program runs: what it has to know before anything else */
    u32 zero[16] = {0};
    if (cmd(a, C_INIT, (const u32[]){2}, 4) || cmd(a, C_NVM_DONE, zero, 4)) return false;
    if (!wait_for(a, &a->started, 2 * SEC)) { trouble(a, "its program does not get ready"); return false; }
    if (cmd(a, C_NVM, zero, 4)) return false;
    u32 n = a->answer_len >= 28 ? get32(a->answer + 24) : 0;
    if (!n || a->answer_len < 28 + n * 4) { trouble(a, "it does not tell its channels"); return false; }
    bool country = get32(a->answer + 20);
    usable_channels(a, a->answer + 28, n);
    if (cmd(a, C_ANTENNAS, (const u32[]){3}, 4) || cmd(a, C_BLUETOOTH, (const u32[]){3, 0}, 8) || cmd(a, C_CHIP, (const u32[]){1, 0}, 8) || cmd(a, C_QUEUES, zero, 4)) return false;
    if (a->ltr && cmd(a, C_LTR, (const u32[8]){1}, 32)) return false;
    if (cmd(a, C_HEAT, zero, 20) || cmd(a, C_POWER, zero, 4)) return false;
    if (country) { /* ZZ: it finds out by itself in which country it is, and allows only what is allowed there */
        if (cmd(a, C_COUNTRY, (const u32[7]){'Z' << 8 | 'Z' | 0x10 << 16}, 28)) return false;
        n = a->answer_len >= 20 ? get32(a->answer + 16) : 0;
        if (n && a->answer_len >= 20 + n * 4) usable_channels(a, a->answer + 20, n);
    }
    if (!a->nchannels) { trouble(a, "no channel may be used"); return false; }
    return !cmd(a, C_SCAN_CONFIG, (const u32[]){0, 3, 3}, 12) && !cmd(a, C_BEACONS, zero, 60);
}
/* 0 or why it does not work: WIFI_SWITCH, WIFI_BROKEN */
static u32 start(struct ax *a) {
    a->w.failed = false;
    a->alive = a->started = a->waiting = a->protecting = a->bluntly = false;
    a->has_phy = a->has_mac = a->has_binding = a->has_station = a->has_queue = false;
    a->rev = rd(a, HW_REV);
    if (a->rev == ~0u) { trouble(a, "the adapter does not answer"); return WIFI_BROKEN; }
    if (!prepare_card(a)) { trouble(a, "the adapter does not get ready"); return WIFI_BROKEN; }
    u32 v = inner(a, PERSIST);
    if (v != 0xA5A5A5A0 && v & 1 << 12) {
        if (inner(a, PROTECT) & 1 << 12) { trouble(a, "the adapter is locked"); return WIFI_BROKEN; }
        set_inner(a, PERSIST, v & ~(1u << 12));
    }
    change(a, RESET, 0, RESET_SW);
    sleep_ns(5 * MS);
    if (!power_up(a) || !grab(a)) { trouble(a, "the adapter does not wake up"); return WIFI_BROKEN; }
    set_inner(a, INT_KIND, 1 << 24);
    read_address(a);
    release(a);
    if (!good_address(a->w.nd.mac)) { trouble(a, "the adapter has no address"); return WIFI_BROKEN; }
    wifi_register(&a->w);
    if (!(rd(a, POWER) & POWER_RADIO)) return WIFI_SWITCH;
    if (!load_program(a)) return WIFI_BROKEN;

    memset((void *)a->rx_used, 0, NRX * 4);
    *a->rx_state = 0;
    for (u32 i = 0; i < NRX; i++) a->rx_free[i] = (a->rxbuf_at + i * BUF) | (i + 1);
    a->rxi = a->commands.head = a->commands.tail = a->frames.head = a->frames.tail = 0;
    wr(a, INT, ~0u);
    wr(a, INT_MASK, 0);
    wr(a, GP1_CLR, 2);
    wr(a, GP1_CLR, 4);
    wr(a, INT, ~0u);
    if (!power_up(a)) { trouble(a, "the adapter does not wake up"); return WIFI_BROKEN; }
    change(a, HW_IF, 0xFF0F, (a->rev & 15) | (a->radio & 3) << 10 | (a->radio >> 2 & 3) << 14 | (a->radio >> 4 & 3) << 12); /* which chip and which radio it is */
    mmio_write8(a->r + INT_WAIT, 0x40);
    change(a, SHADOW, 0, 0x800FFFFF);

    struct start_info *s = a->info;
    memset(s, 0, sizeof *s);
    s->rev = (u16)a->rev;
    s->dwords = sizeof *s / 4;
    s->control = 1 << 8 | 9 << 4 | 4 << 9; /* long descriptors, 2^9 places for what arrives, 4 KB each */
    s->rx_free = a->rx_at;
    s->rx_used = a->rx_at + PAGE_SIZE;
    s->rx_state = a->rx_at + 2 * PAGE_SIZE;
    s->commands = a->commands.d_at;
    s->commands_size = 5;
    for (u32 i = 0; i < 64; i++) {
        if (i < a->nparts[0]) s->lower[i] = a->part[0][i].at;
        if (i < a->nparts[1]) s->upper[i] = a->part[1][i].at;
        if (i < a->nparts[2]) s->paged[i] = a->part[2][i].at;
    }
    mfence();
    a->ready = true;
    wr(a, INT_MASK, (u32)(I_ALIVE | I_RX));
    phys_t at = virt_to_phys(s);
    wr(a, START_INFO, (u32)at);
    wr(a, START_INFO + 4, (u32)(at >> 32));
    if (!grab(a)) { trouble(a, "the adapter does not wake up"); return WIFI_BROKEN; }
    wr(a, LTR_LONG, 0x88FA88FA);        /* 250 microseconds are soon enough for it */
    set_inner(a, RUN, 1);
    bool good = wait_for(a, &a->alive, SEC);
    if (!good) trouble(a, "its program does not start");
    if (good) { wr(a, INT_MASK, I_ALL); good = configure(a); }
    release(a);
    return good ? 0 : rd(a, POWER) & POWER_RADIO ? WIFI_BROKEN : WIFI_SWITCH;
}
static void tell_fault(struct ax *a) { /* numbers that mean something to those who know the program */
    if (!a->lower_faults || !a->ready || !grab(a)) return;
    for (int i = 0; i < 2; i++) {
        u32 at = i ? a->upper_faults : a->lower_faults, v[6];
        if (!at) continue;
        wr(a, MEM_AT, at);
        for (u32 k = 0; k < ARRAY_LEN(v); k++) v[k] = rd(a, MEM_DATA);
        if (v[0]) klog("wlan0: %s fault %08x at %08x %08x %08x %08x\n", i ? "upper" : "lower", v[1], v[2], v[3], v[4], v[5]);
    }
    release(a);
}
static void stop(struct ax *a) {
    a->ready = a->has_queue = false;
    wr(a, INT_MASK, 0);
    if (rd(a, HW_REV) == ~0u) return;
    if (grab(a)) {
        set_inner(a, RX_DMA, 0);
        for (u64 t = now_ns(); !(inner(a, RX_IDLE) & 1u << 31) && now_ns() - t < 10 * MS;) udelay(10);
        release(a);
    }
    change(a, LINK_PWR, 0, (u32)LINK_PWR_OFF);
    change(a, HW_IF, 0, IF_PREPARE | IF_PME);
    sleep_ns(MS);
    change(a, LINK_PWR, (u32)LINK_PWR_OFF, 0);
    sleep_ns(5 * MS);
    change(a, RESET, 0, RESET_STOP);
    if (!until(a, RESET, RESET_QUIET, RESET_QUIET, 100)) klog("wlan0: it does not stop using the memory\n");
    change(a, POWER, POWER_INIT, 0);
    change(a, RESET, 0, RESET_SW);
    sleep_ns(5 * MS);
    wr(a, INT_MASK, 0);
    prepare_card(a);
}

/* ---- what wifi.c wants ---- */
static int ax_scan(struct wifi *w, const char *ssid) {
    struct {
        u32 uid, urgency;
        u16 flags; u8 pad0, mac, active[2], n2, n5, social, pad1; u16 budget; u32 away[2], back[2], priority; u8 passive[2], fragments[2];
        u8 cflags, count, few[2]; struct { u32 names; u8 channel, band, times, pause; } c[67];
        struct { u16 pause; u8 times, pad; } plan[2]; u16 delay, pad2;
        struct { u16 at, len; } head, band[3], common; u8 ask[512]; u8 nshort, nbssid; u16 pad3; struct { u8 id, len, name[32]; } name[20]; u32 shorts[8]; u8 bssid[16][6];
    } PACKED *s = kzalloc(sizeof *s);
    struct ax *a = w->priv;
    if (!s) return -ENOMEM;
    u32 n = ssid ? (u32)strlen(ssid) : 0, away = w->open ? 120 : 0; /* connected: never away for longer than this many milliseconds */
    s->urgency = s->priority = 6;
    s->flags = (u16)(2 | 4 | 0x80 | (n ? 0 : 0x800)); /* report everything; stay longer where something is heard; without a name only listen */
    s->active[0] = s->active[1] = 10;
    s->passive[0] = s->passive[1] = 110;
    s->n2 = 2; s->n5 = 8; s->social = 10;
    s->budget = away ? 100 : 300;
    for (int i = 0; i < 2; i++) s->away[i] = s->back[i] = away;
    s->cflags = 1 << 5;
    s->few[0] = 10; s->few[1] = 2;
    for (s->count = 0; s->count < a->nchannels; s->count++) {
        u8 c = a->channels[s->count];
        s->c[s->count].names = n ? 1 : 0;
        s->c[s->count].channel = c;
        s->c[s->count].band = c <= 14;
        s->c[s->count].times = 1;
    }
    s->plan[0].times = 1;
    static const u8 rest[] = {1, 8, 2, 4, 11, 22, 12, 18, 24, 36, 50, 4, 48, 72, 96, 108, 3, 1, 0, 1, 8, 12, 18, 24, 36, 48, 72, 96, 108}; /* speeds and channel for 2.4 GHz, and speeds for 5 GHz */
    u8 *q = s->ask;
    q[0] = 0x40;
    memset(q + 4, 255, 6);
    memcpy(q + 10, w->nd.mac, 6);
    memset(q + 16, 255, 6);
    memcpy(q + 26, rest, sizeof rest);
    s->head.len = 26;
    s->band[0].at = 26; s->band[0].len = 19;
    s->band[1].at = 45; s->band[1].len = 10;
    s->common.at = 55;
    if (n) { s->name[0].len = (u8)n; memcpy(s->name[0].name, ssid, n); }
    a->scanned = false;
    int e = cmd(a, C_SCAN, s, sizeof *s);
    kfree(s);
    if (e) return e;
    if (!wait_for(a, &a->scanned, 20 * SEC)) { trouble(a, "the search does not end"); return -EIO; }
    return 0;
}
/* The chip thinks of a connection as a radio on a channel, an address of ours, a binding between the two, and a station that we talk to. */
static int set_phy(struct ax *a, u32 what) {
    const struct wifi_bss *b = &a->w.cur;
    struct { u32 id, action, channel; u8 band, width, side, pad; u32 lmac, chains, dsp, pad2; } PACKED c = {.action = what, .channel = b->channel, .band = !b->five};
    return cmd(a, C_PHY, &c, sizeof c);
}
static int set_mac(struct ax *a, u32 what, bool joined, u32 aid) {
    const struct wifi_bss *b = &a->w.cur;
    struct {
        u32 id, action, kind, clock; u8 mac[6]; u16 pad0; u8 bssid[6]; u16 pad1;
        u32 cck, ofdm, protect, preamble, slot, filter, qos;
        struct { u16 min, max; u8 wait, fifo; u16 txop; } PACKED ac[5];
        u32 joined, dtim_time; u64 dtim_tsf; u32 interval, pad2, dtim, policy, listen, aid, heard, pad3;
    } PACKED c = {.action = what};
    if (what != REMOVE) {
        u32 cck = 1, ofdm = 1, lowest_cck = 4, lowest_ofdm = 8;
        static const u8 cck_rates[4] = {2, 4, 11, 22}, ofdm_rates[8] = {12, 18, 24, 36, 48, 72, 96, 108};
        for (u32 i = 0; i < b->nrates; i++) if (b->rates[i] & 0x80) {
            for (u32 k = 0; k < 4 && !b->five; k++) if ((b->rates[i] & 0x7F) == cck_rates[k]) { cck |= 1u << k; lowest_cck = MIN(lowest_cck, k); }
            for (u32 k = 0; k < 8; k++) if ((b->rates[i] & 0x7F) == ofdm_rates[k]) { ofdm |= 1u << k; lowest_ofdm = MIN(lowest_ofdm, k); }
        }
        /* The answers have to have a speed that everybody knows: the lower ones are always right. */
        if (lowest_ofdm > 4) ofdm |= 1 << 4;
        if (lowest_ofdm > 2) ofdm |= 1 << 2;
        for (u32 k = 1; k < 4; k++) if (lowest_cck > k) cck |= 1u << k;
        a->slow_rate = 1 << 14 | (!b->five && lowest_cck < 4 ? lowest_cck : 1 << 8 | (lowest_ofdm < 8 ? lowest_ofdm : 0)); /* antenna A */
        c.kind = 5;
        memcpy(c.mac, a->w.nd.mac, 6);
        memcpy(c.bssid, b->bssid, 6);
        c.cck = cck;
        c.ofdm = ofdm;
        c.preamble = b->caps & 0x20 ? 1 << 5 : 0;
        c.slot = b->five || b->caps & 0x400 ? 1 << 4 : 0;
        c.filter = 1 << 2 | (joined ? 0 : 1 << 6);
        static const struct { u8 min, max, wait, fifo; } ac[4] = {{4, 10, 7, 1}, {4, 10, 3, 2}, {3, 4, 2, 3}, {2, 3, 2, 4}}; /* background, normal, video, voice */
        for (int i = 0; i < 4; i++) { c.ac[ac[i].fifo].min = (u16)((1 << ac[i].min) - 1); c.ac[ac[i].fifo].max = (u16)((1 << ac[i].max) - 1); c.ac[ac[i].fifo].wait = ac[i].wait; c.ac[ac[i].fifo].fifo = (u8)(1 << ac[i].fifo); }
        c.interval = b->interval;
        c.dtim = (u32)b->interval * b->dtim_period;
        c.listen = 10;
        c.aid = aid;
        if (joined) {
            u32 later = (u32)b->dtim_count * b->interval * 1024;
            c.joined = 1;
            c.dtim_time = b->stamp + later;
            c.dtim_tsf = b->tsf + later;
            c.heard = b->stamp;
        }
    }
    return cmd(a, C_MAC, &c, sizeof c);
}
static int set_binding(struct ax *a, u32 what) { return cmd_status(a, C_BINDING, (const u32[7]){0, what, 0, ~0u, ~0u, 0, 0}, 28, ~0u, 0); }
struct station {
    u8 modify, pad0; u16 pad1; u32 mac; u8 addr[6]; u16 pad2; u8 id, mask; u16 pad3; u32 flags, flags_mask; u8 pad4[6], sleeps, kind; u16 aid, beam; u32 queues; u16 window; u8 sp, uapsd;
} PACKED;
static int set_station(struct ax *a, struct station c) { return cmd_status(a, C_STATION, &c, sizeof c, 0xFF, 1); }
static int set_queue(struct ax *a, bool on) {
    struct { u32 what, stations; u8 tid, pad[3]; u32 flags, size; u64 sizes, d; } PACKED c = {.what = !on, .stations = 1, .tid = 15};
    if (on) { c.size = 5; c.sizes = a->frames.sizes_at; c.d = a->frames.d_at; a->frames.head = a->frames.tail = 0; }
    int e = cmd(a, C_QUEUE, &c, sizeof c);
    if (e || !on) return e;
    if (a->answer_len < 6 || get16(a->answer) != 1 || get16(a->answer + 4)) { klog("wlan0: another queue than the first one\n"); return -EIO; }
    return 0;
}
static int protect(struct ax *a, bool on) { /* stay on this channel until everything is settled */
    if (!on && !a->protecting) return 0;
    u32 tu = a->w.cur.interval ? a->w.cur.interval * 9u : 900;
    a->protecting = on;
    a->protect_seen = false;
    a->protected_at = now_ns();
    int e = cmd(a, C_PROTECT, (const u32[6]){0, on ? ADD : REMOVE, 0, on ? tu : 0}, 24);
    if (!e && on) wait_for(a, &a->protect_seen, 300 * MS); /* that it is on the channel now */
    return e ? e : a->w.failed ? -EIO : 0;
}
static void ax_stay(struct wifi *w) {
    struct ax *a = w->priv;
    if (a->protecting && now_ns() - a->protected_at < 400 * MS) return;
    if (!protect(a, false)) protect(a, true);
}
static int ax_prepare(struct wifi *w, const struct wifi_bss *b) {
    struct ax *a = w->priv;
    struct station s = {.flags_mask = 0xFu << 26};
    int e;
    memcpy(s.addr, b->bssid, 6);
    if ((e = set_phy(a, ADD))) return e;
    a->has_phy = true;
    if ((e = cmd(a, C_CHAINS, (const u32[9]){0, 3 << 1 | 1 << 10 | 1 << 12}, 32))) return e;
    if ((e = set_mac(a, ADD, false, 0))) return e;
    a->has_mac = true;
    if ((e = set_binding(a, ADD))) return e;
    a->has_binding = true;
    if ((e = set_station(a, s))) return e;
    a->has_station = true;
    if ((e = set_queue(a, true))) return e;
    a->has_queue = true;
    a->tx_moved = now_ns();
    return protect(a, true);
}
/* How long received frames may wait in the chip for others, in microseconds, so that it interrupts less often: for frames to us,
 * bundled ones, those to everybody, and two kinds of answers; at the longest, and after the last one. */
static int set_fifo(struct ax *a, bool on) {
    u32 c[23] = {on ? 1 : 3, 4096, on ? 4096 : 8192};
    for (u32 i = 0; i < 10; i++) {
        c[3 + i] = 1000000;
        c[13 + i] = !on ? (i & 1 ? 160 : 400) : i == 4 ? 10016 : i == 5 || !(i & 1) ? 2016 : 320;
    }
    return cmd(a, C_FIFO, c, sizeof c);
}
static int ax_joined(struct wifi *w, const struct wifi_bss *b, u32 aid) {
    struct ax *a = w->priv;
    u8 groups[12] = {1, 0, 0, 1};
    u32 rates = 0, zero[1] = {0};
    static const u8 order[12] = {2, 4, 11, 22, 12, 18, 24, 36, 48, 72, 96, 108};
    for (u32 i = 0; i < b->nrates; i++) for (u32 k = 0; k < 12; k++) if ((b->rates[i] & 0x7F) == order[k] && !(b->five && k < 4)) rates |= 1u << k;
    if (!rates) rates = b->five ? 0xFF0 : 0xFFF;
    memcpy(groups + 4, b->bssid, 6);
    int e;
    if ((e = set_station(a, (struct station){.modify = 1, .flags_mask = 0xFu << 26})) || (e = set_mac(a, MODIFY, true, aid)) || (e = set_fifo(a, true)) || (e = cmd(a, C_GROUPS, groups, sizeof groups))) return e;
    if ((e = cmd(a, C_POWER, zero, 4)) || (e = cmd(a, C_MAC_POWER, (const u32[10]){0, 25 << 16}, 40))) return e;
    struct { u8 station, pad[3], width, mode, chains, sgi; u16 flags, rates, ht[6], max, txop; } PACKED c = {.chains = 1, .rates = (u16)rates, .max = 2346};
    return cmd(a, C_RATES, &c, sizeof c);
}
static void ax_leave(struct wifi *w) { /* from any state between the steps of ax_prepare() */
    struct ax *a = w->priv;
    if (a->has_station) {
        struct station s = {.modify = 1, .flags = 1 << 12, .flags_mask = 1 << 12};
        set_station(a, s);
        cmd(a, C_FLUSH, (const u32[]){0, 0xFFFF}, 8);
        s.flags = 0;
        set_station(a, s);
        set_fifo(a, false);
        set_mac(a, MODIFY, false, 0);
        protect(a, false);
    }
    if (a->has_queue) { a->has_queue = false; set_queue(a, false); }
    if (a->has_station) cmd(a, C_NO_STATION, (const u32[]){0}, 4);
    if (a->has_binding) set_binding(a, REMOVE);
    if (a->has_mac) set_mac(a, REMOVE, false, 0);
    if (a->has_phy) set_phy(a, REMOVE);
    a->has_phy = a->has_mac = a->has_binding = a->has_station = false;
}
static int ax_key(struct wifi *w, const struct wifi_key *k) {
    struct { u32 action, stations, id, flags; u8 key[32], pad[16]; u64 rx, tx; } PACKED c = {.action = ADD, .stations = 1, .id = k->id, .flags = 2 | (k->group ? 0x40 : 0)};
    memcpy(c.key, k->key, 16);
    int e = cmd(w->priv, C_KEY, &c, sizeof c);
    memset(&c, 0, sizeof c);
    return e;
}
static bool ax_tx(struct wifi *w, const u8 *head, u32 hlen, const void *body, size_t len, u32 flags) {
    struct ax *a = w->priv;
    struct ring *q = &a->frames;
    u32 n = hlen + (u32)len, waiting = (q->head - q->tail) & (NTX - 1);
    if (!a->has_queue || !a->ready || w->failed || waiting >= NTX - 16 || 24 + n > SLOT) return false;
    if (!waiting) a->tx_moved = now_ns();
    u8 *b = q->buf + q->head * SLOT;
    memset(b, 0, 24);
    b[0] = C_FRAME; b[2] = (u8)q->head; b[3] = 1;
    b[4] = (u8)n; b[5] = (u8)(n >> 8);
    b[7] = 24 / 2;                                          /* the length of the header */
    b[8] = (u8)((flags & WTX_SURE ? 1 | 4 : 0) | (flags & WTX_PLAIN ? 2 : 0)); /* with this speed and before others; not encrypted */
    if (flags & WTX_SURE) { b[20] = (u8)a->slow_rate; b[21] = (u8)(a->slow_rate >> 8); }
    memcpy(b + 24, head, hlen);
    memcpy(b + 24 + hlen, body, len);
    q->sizes[q->head] = (u16)((n + 3) / 4);
    hand_over(a, q, 1, 24 + n);
    return true;
}
static void ax_poll(struct wifi *w) {
    struct ax *a = w->priv;
    take_in(a);
    if (a->has_queue && !w->failed && a->frames.head != a->frames.tail && now_ns() - a->tx_moved > 10 * SEC) { trouble(a, "a frame is not sent"); wifi_wake(w); }
}
static const struct wifi_ops ops = {.scan = ax_scan, .prepare = ax_prepare, .stay = ax_stay, .joined = ax_joined, .leave = ax_leave, .key = ax_key, .tx = ax_tx, .poll = ax_poll};

/* ---- the thread ---- */
static void ax_thread(void *arg) {
    struct ax *a = arg;
    struct wifi *w = &a->w;
    for (u64 pause = 0;;) {
        u32 why = start(a);
        u64 since = now_ns();
        if (!why) {
            wifi_run(w);
            if (w->failed && w->on) { tell_fault(a); why = rd(a, POWER) & POWER_RADIO ? WIFI_BROKEN : WIFI_SWITCH; }
        }
        if (a->stopped) return;
        wifi_down(w, why);
        stop(a);
        if (rd(a, HW_REV) == ~0u) break;
        if (now_ns() - since > 60 * SEC) pause = 0;
        if (why == WIFI_BROKEN) { pause = a->bluntly ? 60 * SEC : pause ? MIN(pause * 2, 60 * SEC) : SEC; sleep_ns(pause); } /* may help, but must not happen more and more often */
        else pause = 0;
        while (!a->stopped && (!w->on || !(rd(a, POWER) & POWER_RADIO))) {
            wifi_down(w, w->on ? WIFI_SWITCH : WIFI_FINE);
            u64 f = irq_save();
            if (!w->event) wq_wait_io(&w->q, now_ns() + 2 * SEC);
            w->event = false;
            irq_restore(f);
        }
        if (a->stopped) return;
    }
    klog("wlan0: the adapter is gone\n");
}
/* Before the computer is switched off or started again: nothing may arrive in memory any more. */
void ax200_stop(void) {
    struct ax *a = card;
    if (!a) return;
    a->stopped = true;
    a->ready = a->has_queue = false;
    a->w.failed = true;
    wr(a, INT_MASK, 0);
    change(a, RESET, 0, RESET_STOP);
    for (int i = 0; i < 20 && !(rd(a, RESET) & RESET_QUIET); i++) udelay(10);
    change(a, RESET, 0, RESET_SW);
    udelay(5000);
    pci_write(a->pci, 4, pci_read(a->pci, 4) & 0xFFFF & ~4u);
}
static bool ring_memory(struct ring *q, u32 slots) {
    q->slots = slots;
    q->d_at = pmm_alloc_run(NTX * sizeof *q->d / PAGE_SIZE, 1);
    q->buf_at = pmm_alloc_run(slots * SLOT / PAGE_SIZE, 1);
    q->sizes_at = pmm_alloc_zero();
    if (!q->d_at || !q->buf_at || !q->sizes_at) return false;
    q->d = phys_to_virt(q->d_at);
    q->buf = phys_to_virt(q->buf_at);
    q->sizes = phys_to_virt(q->sizes_at);
    memset(q->d, 0, NTX * sizeof *q->d);
    return true;
}
void ax200_init(void) {
    struct pci_dev *d = pci_devs;
    while (d && !(d->vendor == 0x8086 && d->device == 0x2723)) d = d->next;
    if (!d) return;
    struct ax *a = kzalloc(sizeof *a);
    pci_wake(d);
    u64 size, bar = pci_bar(d, 0, &size);
    if (a) {
        a->r = bar && size >= 0x4000 ? vmm_map_mmio(bar, 0x4000, PTE_UC) : NULL;
        a->rx_at = pmm_alloc_run(4, 1);
        a->rxbuf_at = pmm_alloc_run(NRX * BUF / PAGE_SIZE, 1);
    }
    if (!a || !a->r || !a->rx_at || !a->rxbuf_at || !ring_memory(&a->commands, 8) || !ring_memory(&a->frames, NTX)) { klog("ax200: %02x:%02x.%x cannot be used\n", d->bus, d->dev, d->fn); return; }
    a->rx_free = phys_to_virt(a->rx_at);
    a->rx_used = phys_to_virt(a->rx_at + PAGE_SIZE);
    a->rx_state = phys_to_virt(a->rx_at + 2 * PAGE_SIZE);
    a->info = phys_to_virt(a->rx_at + 3 * PAGE_SIZE);
    a->rxbuf = phys_to_virt(a->rxbuf_at);
    a->pci = d;
    a->w.ops = &ops;
    a->w.priv = a;
    a->w.on = true;
    strlcpy(a->w.nd.name, "wlan0", sizeof a->w.nd.name);
    strlcpy(a->w.nd.driver, "ax200", sizeof a->w.nd.driver);
    a->w.nd.speed = 54;
    pci_write(d, 0x40, pci_read(d, 0x40) & ~0xFF00u); /* otherwise it gives up when the computer is slow to answer */
    u8 c = pci_find_cap(d, 0x10, 0);
    a->ltr = c && pci_read(d, (u8)(c + 0x28)) & 1 << 10;
    if (pci_msi(d, ax_irq, a, "ax200") < 0) return;
    pci_enable(d);
    d->driver = "ax200";
    card = a;
    kthread_create("wlan0", ax_thread, a);
}
