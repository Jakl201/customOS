/* SATA drives behind AHCI controllers: DMA, one command at a time per port. A controller reports finished commands with interrupts, or, when it lies
 * behind a VMD controller, by being asked. The state of the hardware decides in both cases, so an interrupt that gets lost only costs time. */
#include <dev.h>
#include <vfs.h>
#include <klog.h>

enum { CAP = 0x00, GHC = 0x04, HIS = 0x08, PI = 0x0C, CAP2 = 0x24, BOHC = 0x28 };              /* of the controller */
enum { CLB = 0x00, CLBU = 0x04, FB = 0x08, FBU = 0x0C, IS = 0x10, IE = 0x14, CMD = 0x18, TFD = 0x20, SIG = 0x24, SSTS = 0x28, SCTL = 0x2C, SERR = 0x30, CI = 0x38 }; /* of a port */
#define ST   (1u << 0)
#define SUD  (1u << 1)
#define POD  (1u << 2)
#define FRE  (1u << 4)
#define FR   (1u << 14)
#define CR   (1u << 15)
#define BUSY 0x88u          /* in TFD: it works, or it waits for data */
#define BAD  0x79000000u    /* in IS: whatever ends a command early */
#define LINK 0x00400040u    /* in IS: the link has gone or come */
#define CHANGED 0x04010000u /* the same in SERR, where it has to be acknowledged */
#define MS   1000000ull

struct cmd_hdr { u16 flags, prdtl; u32 prdbc, ctba, ctbau, res[4]; };
struct prd { u32 dba, dbau, res, dbc; };
#define MAX_PRD 120
struct cmd_tbl { u8 cfis[64], acmd[16], res[48]; struct prd prd[MAX_PRD]; };
struct port {
    struct blockdev bd;
    struct ctrl *c;
    volatile u8 *r;
    struct cmd_hdr *hdr;    /* 1 KiB command list, then the area for what the drive sends */
    struct cmd_tbl *tbl;
    phys_t mem;
    struct mutex lock;
    struct waitq done;
    u32 is;                 /* what has happened since the command began */
    bool asked;             /* a new link has been requested */
    bool relinked, gone;    /* there may be another drive now; and it is not the one from the beginning */
};
struct ctrl { volatile u8 *r; u32 cap; bool irq; struct port *port[32]; struct ctrl *next; };
static struct ctrl *ctrls;

static u32  rd(struct port *p, u32 o) { return mmio_read(p->r + o); }
static void wr(struct port *p, u32 o, u32 v) { mmio_write(p->r + o, v); }
static void rest(u64 ns) { wq_wait_io(NULL, now_ns() + ns); }
static bool becomes(struct port *p, u32 o, u32 mask, u32 want, u64 ns) {
    for (u64 end = now_ns() + ns;; rest(MS)) {
        if ((rd(p, o) & mask) == want) return true;
        if (now_ns() > end) return false;
    }
}

static void look(struct port *p) {
    u32 s = rd(p, IS);
    if (!s) return;
    if (s & LINK) { wr(p, SERR, CHANGED); p->relinked = true; }
    wr(p, IS, s);
    p->is |= s;
}
static void ahci_irq(void *arg) {
    struct ctrl *c = arg;
    u32 is = mmio_read(c->r + HIS);
    for (int i = 0; i < 32; i++) if (is >> i & 1 && c->port[i]) { look(c->port[i]); wq_wake_all(&c->port[i]->done); }
    mmio_write(c->r + HIS, is);
}

static bool stop(struct port *p) {
    wr(p, CMD, rd(p, CMD) & ~ST);
    if (!becomes(p, CMD, CR, 0, 500 * MS)) return false;
    wr(p, CMD, rd(p, CMD) & ~FRE);
    return becomes(p, CMD, FR, 0, 500 * MS);
}
static void start(struct port *p) {
    wr(p, SERR, ~0u);
    wr(p, IS, ~0u);
    wr(p, CMD, rd(p, CMD) | FRE);
    wr(p, CMD, rd(p, CMD) | ST);
}
/* Ask the drive to begin a new link. Commands must not run. */
static void relink(struct port *p) {
    wr(p, SCTL, (rd(p, SCTL) & ~15u) | 1);
    rest(2 * MS);
    wr(p, SCTL, rd(p, SCTL) & ~15u);
    p->asked = p->relinked = true;
}
/* There is a link, and the drive waits for commands: after it was switched on that can take many seconds. */
static bool ready(struct port *p, u64 ns) {
    if (!becomes(p, SSTS, 15, 3, 1000 * MS)) return false;
    wr(p, SERR, ~0u); /* otherwise its first message is not accepted */
    return becomes(p, TFD, BUSY, 0, ns);
}
static void recover(struct port *p, bool again) {
    bool ok = stop(p);
    if (!ok || again || rd(p, TFD) & BUSY) {
        wr(p, CMD, rd(p, CMD) | FRE);
        relink(p);
        if (!ready(p, 15000 * MS)) { klog("ahci: %s: does not answer any more\n", p->bd.name); return; }
    }
    start(p);
}

/* -> has the command that was started at `begin` come to an end, one way or the other? */
static bool over(struct port *p, u64 waited, u64 patience) {
    look(p);
    if (p->is & BAD || !(rd(p, CI) & 1) || waited > patience) return true;
    return waited > 100 * MS && (rd(p, SSTS) & 15) != 3; /* somebody has pulled the plug */
}
static int command(struct port *p, u8 op, u64 lba, u32 count, void *buf, size_t bytes, bool write, u64 patience) {
    int n = 0;
    if ((rd(p, SSTS) & 15) != 3 || !(rd(p, CMD) & ST)) return -EIO;
    for (size_t off = 0; off < bytes;) { /* scatter list, merging physically contiguous pages */
        u64 va = (u64)buf + off;
        size_t c = MIN(bytes - off, PAGE_SIZE - (va & PAGE_MASK));
        phys_t pa = virt_to_phys((void *)va);
        struct prd *l = n ? &p->tbl->prd[n - 1] : NULL;
        if ((pa | c) & 1) return -EINVAL;
        if (l && (((u64)l->dbau << 32 | l->dba) + l->dbc + 1) == pa && l->dbc + 1 + c <= 1 << 22) l->dbc += (u32)c;
        else {
            if (n == MAX_PRD) return -EINVAL;
            p->tbl->prd[n++] = (struct prd){(u32)pa, (u32)(pa >> 32), 0, (u32)c - 1};
        }
        off += c;
    }
    memset(p->tbl->cfis, 0, 64);
    u8 *f = p->tbl->cfis;
    f[0] = 0x27; f[1] = 0x80; f[2] = op;
    f[4] = (u8)lba; f[5] = (u8)(lba >> 8); f[6] = (u8)(lba >> 16); f[7] = 0x40;
    f[8] = (u8)(lba >> 24); f[9] = (u8)(lba >> 32); f[10] = (u8)(lba >> 40);
    f[12] = (u8)count; f[13] = (u8)(count >> 8);
    phys_t tbl = p->mem + PAGE_SIZE;
    p->hdr[0] = (struct cmd_hdr){.flags = (u16)(5 | (write ? 1 << 6 : 0)), .prdtl = (u16)n, .ctba = (u32)tbl, .ctbau = (u32)(tbl >> 32)};
    look(p);
    p->is = 0;
    mfence();
    wr(p, CI, 1);
    u64 begin = now_ns(), fl = irq_save();
    while (!over(p, now_ns() - begin, patience)) {
        if (p->c->irq) { wq_wait_io(&p->done, now_ns() + 100 * MS); continue; }
        irq_restore(fl);
        io_pause(begin);
        fl = irq_save();
    }
    irq_restore(fl);
    bool late = !(p->is & BAD) && rd(p, CI) & 1;
    u32 tfd = rd(p, TFD);
    if (!late && !(p->is & BAD) && !(tfd & 0x21)) return 0;
    klog("ahci: %s: command %02x, sector %lu: %s (is %x, tfd %x, serr %x)\n", p->bd.name, op, lba, late ? "no answer" : "failed", p->is, tfd, rd(p, SERR));
    recover(p, late);
    return -EIO;
}

static void text(char *out, size_t cap, const u16 *w, int words) { /* two characters in each word, the wrong way round */
    size_t n = 0;
    for (int i = 0; i < words * 2 && n < cap - 1; i++) { char c = (char)(w[i / 2] >> (i & 1 ? 0 : 8)); if (n || c != ' ') out[n++] = c >= ' ' && c < 127 ? c : ' '; }
    while (n && out[n - 1] == ' ') n--;
    out[n] = 0;
}
/* What the drive says about itself. sectors is 0 if it is of a kind that cannot be used. */
static bool identify(struct port *p, struct blockdev *b) {
    u16 *id = kzalloc(512);
    bool ok = id && (!command(p, 0xEC, 0, 0, id, 512, false, 10000 * MS) || !command(p, 0xEC, 0, 0, id, 512, false, 10000 * MS)) && !(id[0] >> 15);
    if (ok) {
        text(b->model, sizeof b->model, id + 27, 20);
        text(b->serial, sizeof b->serial, id + 10, 10);
        b->block = (id[106] & 0xD000) == 0x5000 ? (id[117] | (u32)id[118] << 16) * 2 : 512;
        bool good = id[83] >> 10 & 1 && (b->block == 512 || b->block == 4096);
        b->sectors = good ? (id[100] | (u64)id[101] << 16 | (u64)id[102] << 32 | (u64)id[103] << 48) * (b->block / 512) : 0;
    }
    kfree(id);
    return ok;
}
/* A command for the drive that was found at the start. Somebody can pull it out and plug in another one, which must not get anything that
 * was meant for the first, so after every new link it has to say again who it is. */
static int ask(struct port *p, u8 op, u64 lba, u32 count, void *buf, size_t bytes, bool write, u64 patience) {
    look(p);
    for (int k = 0; p->relinked && !p->gone; k++) {
        struct blockdev now = {0};
        p->relinked = false;
        if (k < 3 && identify(p, &now) && now.sectors == p->bd.sectors && now.block == p->bd.block && !strcmp(now.model, p->bd.model) && !strcmp(now.serial, p->bd.serial)) continue;
        p->gone = true;
        stop(p);
        klog("ahci: %s: the drive has gone\n", p->bd.name);
    }
    return p->gone ? -EIO : command(p, op, lba, count, buf, bytes, write, patience);
}

static int sata_rw(struct blockdev *b, u64 lba, u32 count, void *buf, bool write) {
    struct port *p = b->priv;
    u32 per = b->block / 512;
    int r = 0;
    mutex_lock(&p->lock);
    while (count && !r) {
        u32 n = MIN(count, 512); /* 256 KiB always fits in the scatter list */
        for (int k = 0; k < 3; k++) if (!(r = ask(p, write ? 0x35 : 0x25, lba / per, n / per, buf, n * 512ul, write, 30000 * MS))) break;
        lba += n; count -= n; buf = (u8 *)buf + n * 512ul;
    }
    mutex_unlock(&p->lock);
    return r;
}
static int sata_flush(struct blockdev *b) {
    struct port *p = b->priv;
    mutex_lock(&p->lock);
    int r = ask(p, 0xEA, 0, 0, NULL, 0, false, 60000 * MS);
    mutex_unlock(&p->lock);
    return r;
}

static void introduce(struct port *p, int i) {
    static int count;
    u32 sig = rd(p, SIG);
    if (sig == 0xEB140101) return; /* a CD drive */
    if (sig != 0x101) { klog("ahci: port %d: not a drive (%x)\n", i, sig); return; }
    struct blockdev *b = &p->bd;
    STEP("test: ahci: port %d is started, the drive is asked what it is\n", i);
    start(p);
    look(p);
    p->relinked = false;
    if (!identify(p, b)) { klog("ahci: port %d: the drive does not say what it is\n", i); return; }
    klog("ahci: port %d: %s\n", i, b->model);
    if (!b->sectors) { klog("ahci: port %d: this kind of drive is not supported\n", i); return; }
    snprintf(b->name, sizeof b->name, "sata%d", count++);
    b->bus = DISK_SATA;
    b->rw = sata_rw;
    b->flush = sata_flush;
    b->priv = p;
    blockdev_register(b);
}

static bool controller_reset(struct ctrl *c) {
    mmio_write(c->r + GHC, mmio_read(c->r + GHC) | 1);
    for (u64 end = now_ns() + 1000 * MS; mmio_read(c->r + GHC) & 1; rest(MS)) if (now_ns() > end) return false;
    mmio_write(c->r + GHC, 1u << 31);
    return true;
}
static void controller(struct pci_dev *d) {
    struct ctrl *c = kzalloc(sizeof *c);
    STEP("test: ahci: controller %02x:%02x.%x\n", d->bus, d->dev, d->fn);
    pci_wake(d);
    u64 size, bar = pci_bar(d, 5, &size);
    if (!c || !bar || !(c->r = vmm_map_mmio(bar, MIN(size, 0x1100ull), PTE_UC))) { klog("ahci: no address for the registers of %02x:%02x.%x\n", d->bus, d->dev, d->fn); return; }
    d->driver = "ahci";
    STEP("test: ahci: its registers are read\n");
    mmio_write(c->r + GHC, mmio_read(c->r + GHC) | 1u << 31); /* AHCI: nothing else may be used before */
    if (mmio_read(c->r + CAP2) & 1) { /* the firmware may still be using it */
        mmio_write(c->r + BOHC, mmio_read(c->r + BOHC) | 2);
        for (u64 t = now_ns(); mmio_read(c->r + BOHC) & 1 && now_ns() - t < (mmio_read(c->r + BOHC) & 16 ? 2000 : 50) * MS;) rest(MS);
    }
    mmio_write(c->r + GHC, 1u << 31); /* no interrupts */
    c->cap = mmio_read(c->r + CAP);
    u32 ports = mmio_read(c->r + PI);
    if (!ports) ports = (2u << (c->cap & 31)) - 1; /* old firmware has not said which ones are there, only how many */
    if (!(c->cap >> 31) && pmm_end() > 1ull << 32) { klog("ahci: the controller cannot reach all memory, not used\n"); return; }

    bool ok = true;
    for (int i = 0; i < 32; i++) {
        struct port *p = ports >> i & 1 && 0x180u + (u32)i * 0x80 <= size ? kzalloc(sizeof *p) : NULL;
        if (!p) continue;
        p->c = c;
        p->r = c->r + 0x100 + i * 0x80;
        snprintf(p->bd.name, sizeof p->bd.name, "port %d", i);
        c->port[i] = p;
        STEP("test: ahci: port %d is stopped\n", i);
        ok &= stop(p);
    }
    if (!ok && !controller_reset(c)) { klog("ahci: the controller does not stop\n"); pci_write(d, 4, pci_read(d, 4) & 0xFFFB); return; }
    STEP("test: ahci: it may use memory now\n");
    pci_enable(d); /* only now: until here it could have written to memory that was the firmware's */
    for (int i = 0; i < 32; i++) {
        struct port *p = c->port[i];
        if (!p) continue;
        if (!(p->mem = pmm_alloc_run(2, 1))) { c->port[i] = NULL; continue; }
        p->hdr = phys_to_virt(p->mem);
        p->tbl = phys_to_virt(p->mem + PAGE_SIZE);
        memset(p->hdr, 0, 2 * PAGE_SIZE);
        STEP("test: ahci: port %d is set up\n", i);
        wr(p, CLB, (u32)p->mem); wr(p, CLBU, (u32)(p->mem >> 32));
        wr(p, FB, (u32)p->mem + 1024); wr(p, FBU, (u32)(p->mem >> 32));
        wr(p, SERR, ~0u);
        wr(p, IS, ~0u);
        u32 cmd = rd(p, CMD), ctl = rd(p, SCTL);
        wr(p, SCTL, ctl | 0x300);                                          /* the link does not go to sleep */
        wr(p, CMD, (cmd & 0x03FFFFFF & ~(1u << 24)) | 1u << 28 | POD | SUD | FRE);
        if (!ok || !(cmd & SUD) || ctl & 15 || (rd(p, SSTS) & 15) == 4) relink(p); /* the firmware has left it alone, or everything has just been reset */
    }
    if (!d->space && pci_msi(d, ahci_irq, c, "ahci") >= 0) {
        c->irq = true;
        for (int i = 0; i < 32; i++) if (c->port[i]) wr(c->port[i], IE, 0x7DC0007F);
        mmio_write(c->r + HIS, ~0u);
        mmio_write(c->r + GHC, 1u << 31 | 2);
    }
    for (u64 t = now_ns(); now_ns() - t < 100 * MS; rest(10 * MS)) { /* a drive that has been asked reports within a moment */
        bool wait = false;
        for (int i = 0; i < 32; i++) wait |= c->port[i] && c->port[i]->asked && !(rd(c->port[i], SSTS) & 15);
        if (!wait) break;
    }
    c->next = ctrls;
    ctrls = c;
    for (int i = 0; i < 32; i++) {
        struct port *p = c->port[i];
        if (!p || !(rd(p, SSTS) & 15)) continue;
        STEP("test: ahci: port %d, waiting for the drive\n", i);
        if (ready(p, 20000 * MS)) introduce(p, i); else klog("ahci: port %d: something is connected but does not answer (ssts %x, tfd %x)\n", i, rd(p, SSTS), rd(p, TFD));
    }
}

void ahci_init(void) {
    for (struct pci_dev *d = pci_devs; d; d = d->next) {
        if (d->cls != 1 || d->driver) continue;
        if (d->sub == 6 && d->prog == 1) controller(d);
        else if (d->sub == 4) klog("ahci: %02x:%02x.%x works as a RAID controller, which is not supported\n", d->bus, d->dev, d->fn);
    }
}
/* Before the machine goes off drives with spinning disks put their heads in a safe place. */
void ahci_stop(bool off) {
    for (struct ctrl *c = ctrls; c; c = c->next)
        for (int i = 0; i < 32; i++) {
            struct port *p = c->port[i];
            if (!p || !p->bd.rw) continue;
            mutex_lock(&p->lock);
            if (off) ask(p, 0xE0, 0, 0, NULL, 0, false, 10000 * MS);
            stop(p); /* whoever comes now gets an error */
            mutex_unlock(&p->lock);
        }
}
