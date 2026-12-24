/* Intel High Definition Audio. Finds the codec's outputs, plays one 48 kHz stereo stream and mixes all writers of
 * /dev/audio into it. The stream runs only while somebody plays something. */
#include <dev.h>
#include <vfs.h>
#include <klog.h>

#define RATE_FMT 0x0011             /* 48 kHz, 16 bit, 2 channels */
#define PERIOD 4096                 /* bytes, 21 ms */
#define PERIODS 8
#define AHEAD 3                     /* periods prepared in advance */
#define RING 16384                  /* frames per writer, a power of two */

enum { GCAP = 0x00, GCTL = 0x08, STATESTS = 0x0E, INTCTL = 0x20, INTSTS = 0x24, CORBL = 0x40, CORBU = 0x44, CORBWP = 0x48, CORBRP = 0x4A, CORBCTL = 0x4C, CORBSIZE = 0x4E,
       RIRBL = 0x50, RIRBU = 0x54, RIRBWP = 0x58, RINTCNT = 0x5A, RIRBCTL = 0x5C, RIRBSTS = 0x5D, RIRBSIZE = 0x5E };
enum { SD_CTL = 0, SD_STS = 3, SD_LPIB = 4, SD_CBL = 8, SD_LVI = 12, SD_FMT = 18, SD_BDPL = 24, SD_BDPU = 28 };
static u8 *regs;
#define R8(o) (*(volatile u8 *)(regs + (o)))
#define R16(o) (*(volatile u16 *)(regs + (o)))
#define R32(o) (*(volatile u32 *)(regs + (o)))

struct voice { struct voice *next; i16 (*ring)[2]; volatile u32 rd, wr; bool closing; struct waitq room; };
static struct voice *voices;
static struct { u64 addr; u32 len, ioc; } *bdl;
static u8 *dma;
static phys_t bdl_phys;
static u32 *corb;
static volatile u64 *rirb;
static u16 rirb_rp;
static int sd, sd_index, fill, quiet;
static bool running, present;
static u32 volume = 60, muted;
static i32 gain;                    /* 16.16, follows the volume without clicks */
static char output[48];

/* ---- codec commands ---- */
static u32 command(int cad, int nid, u32 verb) {
    u16 wp = (R16(CORBWP) + 1) & 255;
    corb[wp] = (u32)cad << 28 | (u32)nid << 20 | verb;
    mfence();
    R16(CORBWP) = wp;
    for (int i = 0; i < 5000; i++, udelay(4)) {
        if ((R16(RIRBWP) & 255) == rirb_rp) continue;
        rirb_rp = (rirb_rp + 1) & 255;
        u64 r = rirb[rirb_rp];
        R8(RIRBSTS) = 5;
        return (u32)r;
    }
    return 0;
}
static u32 param(int cad, int nid, int p) { return command(cad, nid, 0xF0000u | (u32)p); }
static int links(int cad, int nid, u16 *out, int max) { /* connection list */
    u32 len = param(cad, nid, 0x0E), v = 0;
    int n = 0, per = len & 0x80 ? 2 : 4, bits = len & 0x80 ? 16 : 8;
    for (int i = 0; i < (int)(len & 0x7F) && n < max; i++) {
        if (i % per == 0) v = command(cad, nid, 0xF0200u | (u32)i);
        u32 e = v >> i % per * bits & ((1u << bits) - 1), top = 1u << (bits - 1), id = e & (top - 1);
        if (e & top && n) for (u16 k = out[n - 1] + 1; k <= id && n < max; k++) out[n++] = k; /* a range */
        else out[n++] = (u16)id;
    }
    return n;
}
static void unmute(int cad, int nid, u32 caps, int afg, bool out, int index) { /* 0 dB, both channels */
    u32 a = param(cad, caps & 1 << 3 ? nid : afg, out ? 0x12 : 0x0D);
    command(cad, nid, 0x30000u | (out ? 0x8000u : 0x4000u) | 0x3000u | (u32)index << 8 | (a & 0x7F));
}
static bool route(int cad, int afg, int nid, int depth) { /* from here to a converter, opening everything on the way */
    u32 caps = param(cad, nid, 0x09), type = caps >> 20 & 15;
    u16 l[32];
    if (type == 0) {
        command(cad, nid, 0x70500);
        command(cad, nid, 0x70600 | 1 << 4); /* stream 1, channels 0 and 1 */
        command(cad, nid, 0x20000 | RATE_FMT);
        if (caps & 1 << 2) unmute(cad, nid, caps, afg, true, 0);
        return true;
    }
    if (depth > 6 || (type != 2 && type != 3 && type != 4)) return false;
    int n = links(cad, nid, l, 32);
    for (int i = 0; i < n; i++) {
        if (!route(cad, afg, l[i], depth + 1)) continue;
        command(cad, nid, 0x70500);
        if (type != 2 && n > 1) command(cad, nid, 0x70100u | (u32)i);
        if (caps & 1 << 1) unmute(cad, nid, caps, afg, false, type == 2 ? i : 0);
        if (caps & 1 << 2) unmute(cad, nid, caps, afg, true, 0);
        return true;
    }
    return false;
}
static bool codec_init(int cad) {
    static const char *const kind[] = {"Line Out", "Speakers", "Headphones"};
    u32 vendor = param(cad, 0, 0x00), sub = param(cad, 0, 0x04);
    int best = 9;
    for (int fg = (int)(sub >> 16 & 255), e = fg + (int)(sub & 255); fg < e; fg++) {
        if ((param(cad, fg, 0x05) & 0x7F) != 1) continue;
        command(cad, fg, 0x70500);
        u32 w = param(cad, fg, 0x04);
        for (int n = (int)(w >> 16 & 255), m = n + (int)(w & 255); n < m; n++) {
            if ((param(cad, n, 0x09) >> 20 & 15) != 4) continue;
            u32 cfg = command(cad, n, 0xF1C00), pc = param(cad, n, 0x0C), dev = cfg >> 20 & 15;
            if (dev > 2 || cfg >> 30 == 1 || !(pc & 1 << 4) || !route(cad, fg, n, 0)) continue;
            command(cad, n, 0x70700 | 0x40 | (pc & 1 << 3 ? 0x80 : 0));
            if (pc & 1 << 16) command(cad, n, 0x70C02); /* external amplifier */
            int rank = dev == 1 ? 0 : dev == 0 ? 1 : 2;
            if (rank < best) { best = rank; snprintf(output, sizeof output, "%s", kind[dev]); }
        }
    }
    if (best < 9) klog("hda: codec %08x, output: %s\n", vendor, output);
    return best < 9;
}

/* ---- the stream ---- */
static void mix_period(int p) {
    i16 *o = (i16 *)(dma + p * PERIOD);
    i32 want = muted ? 0 : (i32)(volume * volume * 65536 / 10000);
    bool any = false;
    for (struct voice *v = voices; v; v = v->next) any |= v->rd != v->wr;
    if (!any) { memset(o, 0, PERIOD); quiet++; return; }
    quiet = 0;
    for (int i = 0; i < PERIOD / 4; i++) {
        i32 l = 0, r = 0;
        for (struct voice *v = voices; v; v = v->next) if (v->rd != v->wr) { i16 *s = v->ring[v->rd % RING]; l += s[0]; r += s[1]; v->rd++; }
        gain += CLAMP(want - gain, -96, 96);
        l = (i32)((i64)l * gain >> 16); r = (i32)((i64)r * gain >> 16);
        *o++ = (i16)CLAMP(l, -32768, 32767); *o++ = (i16)CLAMP(r, -32768, 32767);
    }
    for (struct voice *v = voices; v; v = v->next) wq_wake_all(&v->room);
}
static bool stream_reset(void) {
    R8(sd + SD_CTL) = 0;
    R8(sd + SD_CTL) = 1;
    for (int i = 0; i < 300 && !(R8(sd + SD_CTL) & 1); i++) udelay(10);
    R8(sd + SD_CTL) = 0;
    for (int i = 0; i < 300 && (R8(sd + SD_CTL) & 1); i++) udelay(10);
    return !(R8(sd + SD_CTL) & 1);
}
static void start(void) { /* interrupts are off */
    stream_reset();
    R8(sd + SD_STS) = 0x1C;
    R32(sd + SD_CBL) = PERIOD * PERIODS;
    R16(sd + SD_LVI) = PERIODS - 1;
    R16(sd + SD_FMT) = RATE_FMT;
    R32(sd + SD_BDPL) = (u32)bdl_phys;
    R32(sd + SD_BDPU) = (u32)(bdl_phys >> 32);
    quiet = 0;
    for (fill = 0; fill < AHEAD; fill++) mix_period(fill);
    R8(sd + SD_CTL + 2) = 1 << 4;   /* stream tag 1 */
    R32(INTCTL) = 1u << 31 | 1u << sd_index;
    mfence();
    R8(sd + SD_CTL) = 1 << 2 | 1 << 1;
    running = true;
}
static void hda_irq(void *arg) {
    (void)arg;
    u8 st = R8(sd + SD_STS);
    if (!(R32(INTSTS) >> sd_index & 1) && !(st & 0x1C)) return;
    R8(sd + SD_STS) = st & 0x1C;
    if (!running) return;
    int at = (int)(R32(sd + SD_LPIB) / PERIOD) % PERIODS;
    for (int n = (fill - at + PERIODS) % PERIODS; n < AHEAD; n++) { mix_period(fill); fill = (fill + 1) % PERIODS; }
    if (quiet > PERIODS) { R8(sd + SD_CTL) = 0; running = false; gain = 0; }
    poll_notify();
}

/* ---- /dev/audio ---- */
static void reap(void) { /* writers that are gone and whose sound has ended; memory is only released outside of interrupts */
    u64 fl = irq_save();
    for (struct voice **p = &voices; *p;) {
        struct voice *v = *p;
        if (!v->closing || v->rd != v->wr) { p = &v->next; continue; }
        *p = v->next;
        vfree(v->ring);
        kfree(v);
    }
    irq_restore(fl);
}
static ssize_t audio_write(struct file *f, const void *buf, size_t n) {
    struct voice *v = f->priv;
    if (!present) return -ENODEV;
    if (!v) {
        reap();
        v = kzalloc(sizeof *v);
        if (!v || !(v->ring = vmalloc(RING * sizeof *v->ring))) { kfree(v); return -ENOMEM; }
        u64 fl = irq_save();
        v->next = voices;
        voices = v;
        irq_restore(fl);
        f->priv = v;
    }
    size_t frames = n / 4, done = 0;
    while (done < frames) {
        u64 fl = irq_save();
        int e = 0;
        while (!e && v->wr - v->rd >= RING) {
            if (f->flags & O_NONBLOCK) e = -EAGAIN;
            else { if (!running) start(); e = wq_wait(&v->room, now_ns() + 2000000000ull); }
        }
        irq_restore(fl);
        if (e) return done ? (ssize_t)done * 4 : e;
        u32 c = (u32)MIN(frames - done, (size_t)(RING - (v->wr - v->rd))), at = v->wr % RING;
        c = MIN(c, RING - at);
        memcpy(v->ring[at], (const u8 *)buf + done * 4, c * 4ul);
        fl = irq_save();
        v->wr += c;
        done += c;
        if (!running && (done == frames || v->wr - v->rd == RING)) start();
        irq_restore(fl);
    }
    return (ssize_t)(frames * 4);
}
static int audio_poll(struct file *f) { struct voice *v = f->priv; return !v || v->wr - v->rd < RING / 2 ? POLLOUT : 0; }
static i64 audio_queued(struct file *f) { struct voice *v = f->priv; return v ? (i64)(v->wr - v->rd) * 4 : 0; }
static void audio_release(struct file *f) {
    struct voice *v = f->priv;
    if (v) { u64 fl = irq_save(); v->closing = true; irq_restore(fl); }
    reap();
}
static const struct file_ops audio_ops = {.write = audio_write, .poll = audio_poll, .queued = audio_queued, .release = audio_release};

int audio_info(struct audioinfo *o) {
    *o = (struct audioinfo){.present = present, .volume = volume, .muted = muted, .playing = running};
    strlcpy(o->device, output, sizeof o->device);
    return 0;
}
void audio_set(int volume_, int muted_) { if (volume_ >= 0) volume = (u32)MIN(volume_, 100); if (muted_ >= 0) muted = muted_ != 0; }

static void reset(bool on) { /* off: it lets go of our memory */
    R32(GCTL) = on;
    for (int i = 0; i < 1000 && (R32(GCTL) & 1) != on; i++) udelay(10);
}
static bool controller_init(struct pci_dev *p, phys_t ring) {
    u64 size, bar = pci_bar(p, 0, &size);
    if (!bar || size < 0x100 || !(regs = vmm_map_mmio(bar, size, PTE_UC))) return false;
    pci_enable(p);
    /* Everything it reads has to come through the caches: traffic class 0 and never "no snoop". */
    if (p->vendor == 0x8086) pci_write(p, 0x44, pci_read(p, 0x44) & ~7u);
    u8 express = pci_find_cap(p, 0x10, 0);
    if (express) pci_write(p, express + 8, pci_read(p, express + 8) & 0xFFFF & ~(1u << 11));
    reset(false);
    udelay(200);
    reset(true);
    for (int i = 0; i < 10 && !R16(STATESTS); i++) udelay(1000); /* codecs announce themselves */
    udelay(1000);
    u16 cap = R16(GCAP), found = R16(STATESTS);
    sd_index = cap >> 8 & 15;
    sd = 0x80 + sd_index * 0x20;
    if (R32(GCTL) == ~0u || !(R32(GCTL) & 1) || !found || !(cap >> 12)) { reset(false); return false; }
    memset(corb, 0, PAGE_SIZE);
    R8(CORBCTL) = 0; R8(RIRBCTL) = 0;
    R8(CORBSIZE) = 2; R8(RIRBSIZE) = 2; /* 256 entries */
    R32(CORBL) = (u32)ring; R32(CORBU) = (u32)(ring >> 32);
    R32(RIRBL) = (u32)(ring + 2048); R32(RIRBU) = (u32)((ring + 2048) >> 32);
    R16(CORBWP) = 0;
    R16(CORBRP) = 0x8000;
    for (int i = 0; i < 100 && !(R16(CORBRP) & 0x8000); i++) udelay(10);
    R16(CORBRP) = 0;
    for (int i = 0; i < 100 && (R16(CORBRP) & 0x8000); i++) udelay(10);
    R16(RIRBWP) = 0x8000;
    rirb_rp = 0;
    R16(RINTCNT) = 1;
    R8(RIRBCTL) = 3;
    R8(CORBCTL) = 2;
    bool ok = false;
    for (int c = 0; c < 15; c++) if (found >> c & 1) ok |= codec_init(c);
    if (!ok || !stream_reset() || pci_msi(p, hda_irq, NULL, "hda") < 0) { reset(false); return false; }
    p->driver = "hda";
    return true;
}
void hda_init(void) { /* the first controller with something to listen to: graphics cards have one for the monitor */
    phys_t ring = 0, run = 0;
    bool any = false;
    devfs_add("audio", &audio_ops, NULL, 0666);
    for (struct pci_dev *p = pci_devs; p && !present; p = p->next) {
        if (p->cls != 4 || p->sub != 3) continue;
        if (!any) {
            any = true;
            ring = pmm_alloc_zero(); run = pmm_alloc_run(PERIODS * PERIOD / PAGE_SIZE, 1); bdl_phys = pmm_alloc_zero();
            if (!ring || !run || !bdl_phys) return;
            corb = phys_to_virt(ring);
            rirb = (void *)((u8 *)corb + 2048);
            dma = phys_to_virt(run); bdl = phys_to_virt(bdl_phys);
            memset(dma, 0, PERIODS * PERIOD);
            for (int i = 0; i < PERIODS; i++) { bdl[i].addr = run + (u64)i * PERIOD; bdl[i].len = PERIOD; bdl[i].ioc = 1; }
        }
        present = controller_init(p, ring);
        if (!present) klog("hda: nothing to listen to at %02x:%02x.%x\n", p->bus, p->dev, p->fn);
    }
}
