/* NVMe drives: one queue for commands to the controller and one for reading and writing, one command at a time. As with SATA, what lies in
 * the queue decides, and an interrupt only wakes up whoever waits for it. */
#include <dev.h>
#include <vfs.h>
#include <klog.h>

enum { CAP = 0x00, VS = 0x08, CC = 0x14, CSTS = 0x1C, AQA = 0x24, ASQ = 0x28, ACQ = 0x30, CRTO = 0x68, DOORBELLS = 0x1000 };
enum { ADM_CREATE_SQ = 0x01, ADM_CREATE_CQ = 0x05, ADM_IDENTIFY = 0x06, ADM_SET_FEATURES = 0x09, IO_FLUSH = 0x00, IO_WRITE = 0x01, IO_READ = 0x02 };
#define ENTRIES 64
#define LONGEST (256u << 10)    /* bytes in one command */
#define MS 1000000ull

struct sqe { u32 cdw0, nsid, res[2]; u64 meta, prp1, prp2; u32 c10, c11, c12, c13, c14, c15; };
struct cqe { u32 result, res; u16 sq_head, sq_id, cid, status; };
struct queue { struct sqe *sq; volatile struct cqe *cq; u32 tail, head, phase; };
struct ctrl {
    volatile u8 *r;
    struct pci_dev *pci;
    u32 stride, longest;            /* distance of the doorbells, bytes in one command */
    u32 ready_ms, off_ms;           /* patience for a change of state, and at the end */
    bool irq, dead, cached;
    phys_t mem;                     /* four pages with the queues, one with a list of pages */
    struct queue q[2];
    u16 cid;
    struct mutex lock;
    struct waitq done;
    struct ctrl *next;
};
struct drive { struct blockdev bd; struct ctrl *c; u32 nsid; };
static struct ctrl *ctrls;

static u32  rd(struct ctrl *c, u32 o) { return mmio_read(c->r + o); }
static void wr(struct ctrl *c, u32 o, u32 v) { mmio_write(c->r + o, v); }
static void wr64(struct ctrl *c, u32 o, u64 v) { wr(c, o, (u32)v); wr(c, o + 4, (u32)(v >> 32)); }
static void nvme_irq(void *arg) { wq_wake_all(&((struct ctrl *)arg)->done); }

static bool settles(struct ctrl *c, u32 mask, u32 want, u32 ms) {
    for (u64 end = now_ns() + ms * MS;; wq_wait_io(NULL, now_ns() + MS)) {
        u32 s = rd(c, CSTS);
        if (s == ~0u) return false; /* it is gone */
        if ((s & mask) == want) return true;
        if ((want & 1 && s & 2) || now_ns() > end) return false; /* it has given up, or takes too long */
    }
}

/* The next answer in a queue -> its status, or -1 when there is none */
static int answer(struct ctrl *c, int qi, u16 *cid) {
    struct queue *q = &c->q[qi];
    volatile struct cqe *e = &q->cq[q->head];
    u16 st = e->status;
    if ((st & 1) != q->phase) return -1;
    barrier(); /* the rest of it was there before this bit */
    *cid = e->cid;
    q->head = (q->head + 1) % ENTRIES;
    if (!q->head) q->phase ^= 1;
    wr(c, DOORBELLS + ((u32)qi * 2 + 1) * c->stride, q->head);
    return st >> 1;
}
/* -> 0, the status the drive has answered with, or a negative error */
static int run(struct ctrl *c, int qi, struct sqe *s, u32 ms) {
    struct queue *q = &c->q[qi];
    if (c->dead) return -EIO;
    u16 cid = ++c->cid;
    s->cdw0 = (s->cdw0 & 0xFFFF) | (u32)cid << 16;
    q->sq[q->tail] = *s;
    q->tail = (q->tail + 1) % ENTRIES;
    mfence();
    wr(c, DOORBELLS + (u32)qi * 2 * c->stride, q->tail);
    u64 begin = now_ns(), fl = irq_save();
    int r;
    u16 id = 0;
    while (((r = answer(c, qi, &id)) < 0 || id != cid) && now_ns() - begin <= ms * MS) {
        if (r >= 0) continue; /* it belongs to something that nobody waits for any more */
        if (c->irq) { wq_wait_io(&c->done, now_ns() + 100 * MS); continue; }
        irq_restore(fl);
        io_pause(begin);
        fl = irq_save();
    }
    irq_restore(fl);
    return r < 0 || id != cid ? -ETIMEDOUT : r;
}

/* Nothing is written to memory any more. */
static void give_up(struct ctrl *c) { c->dead = true; pci_write(c->pci, 4, pci_read(c->pci, 4) & 0xFFFB); }

/* From whatever state it is in to one where it takes commands. */
static bool start(struct ctrl *c) {
    u32 cc = rd(c, CC);
    STEP("test: nvme: the controller is stopped (cc %x, csts %x)\n", cc, rd(c, CSTS));
    if (cc & 1) {
        if (!(rd(c, CSTS) & 3)) settles(c, 1, 1, c->ready_ms); /* it has to finish starting before it can be stopped */
        wr(c, CC, cc & ~1u);
    }
    if (!settles(c, 1, 0, c->ready_ms)) { klog("nvme: the controller does not stop\n"); return false; }
    memset(phys_to_virt(c->mem), 0, 4 * PAGE_SIZE); /* the list of pages stays: a command may be tried again */
    for (int i = 0; i < 2; i++) c->q[i] = (struct queue){phys_to_virt(c->mem + (u64)i * 2 * PAGE_SIZE), phys_to_virt(c->mem + ((u64)i * 2 + 1) * PAGE_SIZE), 0, 0, 1};
    STEP("test: nvme: it may use memory now\n");
    pci_enable(c->pci); /* only now: until here it could have written to memory that was the firmware's */
    wr(c, AQA, (ENTRIES - 1) << 16 | (ENTRIES - 1));
    wr64(c, ASQ, c->mem);
    wr64(c, ACQ, c->mem + PAGE_SIZE);
    cc = 6 << 16 | 4 << 20; /* entries of 64 and 16 bytes, pages of 4 KiB */
    wr(c, CC, cc);
    STEP("test: nvme: it is started\n");
    wr(c, CC, cc | 1);
    if (!settles(c, 1, 1, c->ready_ms)) { klog("nvme: the controller does not start (csts %x)\n", rd(c, CSTS)); return false; }
    struct sqe n = {.cdw0 = ADM_SET_FEATURES, .c10 = 7}; /* one queue for reading and writing */
    struct sqe cq = {.cdw0 = ADM_CREATE_CQ, .prp1 = c->mem + 3 * PAGE_SIZE, .c10 = (ENTRIES - 1) << 16 | 1, .c11 = c->irq ? 3 : 1};
    struct sqe sq = {.cdw0 = ADM_CREATE_SQ, .prp1 = c->mem + 2 * PAGE_SIZE, .c10 = (ENTRIES - 1) << 16 | 1, .c11 = 1 << 16 | 1};
    STEP("test: nvme: first commands\n");
    int e = run(c, 0, &n, 10000);
    if (!e) e = run(c, 0, &cq, 10000);
    if (!e) e = run(c, 0, &sq, 10000);
    if (e) klog("nvme: no queue for reading and writing: error %x\n", e);
    return !e;
}

static int identify(struct ctrl *c, u32 what, u32 nsid, void *page) {
    struct sqe s = {.cdw0 = ADM_IDENTIFY, .nsid = nsid, .prp1 = virt_to_phys(page), .c10 = what};
    return run(c, 0, &s, 10000);
}

/* A command that reads, writes or saves; the lock is held. After no answer the controller is started again. */
static int io(struct drive *d, struct sqe *s) {
    struct ctrl *c = d->c;
    int e = -EIO;
    s->nsid = d->nsid;
    for (int k = 0; k < 3 && !c->dead; k++) {
        if (!(e = run(c, 1, s, (s->cdw0 & 0xFF) == IO_FLUSH ? 60000 : 30000))) return 0;
        klog("nvme: %s: command %02x, block %lu: %s %x\n", d->bd.name, s->cdw0 & 0xFF, (u64)s->c11 << 32 | s->c10, e < 0 ? "no answer" : "error", e < 0 ? rd(c, CSTS) : (u32)e);
        if (e > 0 && e >> 14 & 1) break; /* it says that trying again is no use */
        if ((e < 0 || rd(c, CSTS) & 2) && !start(c)) { give_up(c); klog("nvme: %s: does not answer any more\n", d->bd.name); }
    }
    return -EIO;
}

static int nvme_rw(struct blockdev *b, u64 lba, u32 count, void *buf, bool write) {
    struct drive *d = b->priv;
    struct ctrl *c = d->c;
    u32 per = b->block / 512;
    u64 *list = phys_to_virt(c->mem + 4 * PAGE_SIZE);
    int r = 0;
    if ((u64)buf & 3) return -EINVAL;
    mutex_lock(&c->lock);
    while (count && !r) {
        u32 n = MIN(count, c->longest / 512), bytes = n * 512, first = MIN(bytes, (u32)(PAGE_SIZE - ((u64)buf & PAGE_MASK))), k = 0;
        struct sqe s = {.cdw0 = write ? IO_WRITE : IO_READ, .prp1 = virt_to_phys(buf), .c10 = (u32)(lba / per), .c11 = (u32)(lba / per >> 32), .c12 = n / per - 1};
        for (u32 off = first; off < bytes; off += PAGE_SIZE) list[k++] = virt_to_phys((u8 *)buf + off);
        s.prp2 = !k ? 0 : k == 1 ? list[0] : c->mem + 4 * PAGE_SIZE; /* up to two pages are named in the command itself */
        r = io(d, &s);
        lba += n; count -= n; buf = (u8 *)buf + bytes;
    }
    mutex_unlock(&c->lock);
    return r;
}
static int nvme_flush(struct blockdev *b) {
    struct drive *d = b->priv;
    struct sqe s = {.cdw0 = IO_FLUSH};
    if (!d->c->cached) return 0;
    mutex_lock(&d->c->lock);
    int r = io(d, &s);
    mutex_unlock(&d->c->lock);
    return r;
}

static void text(char *out, size_t cap, const u8 *s, size_t n) {
    size_t l = 0;
    while (n && (s[n - 1] == ' ' || !s[n - 1])) n--;
    for (; l < n && l < cap - 1; l++) out[l] = s[l] >= ' ' && s[l] < 127 ? (char)s[l] : ' ';
    out[l] = 0;
}
static void controller(struct pci_dev *pci) {
    static int count;
    struct ctrl *c = kzalloc(sizeof *c);
    u8 *id = kmalloc(2 * PAGE_SIZE), *page = (u8 *)ALIGN_UP((u64)id, PAGE_SIZE);
    STEP("test: nvme: controller %02x:%02x.%x\n", pci->bus, pci->dev, pci->fn);
    pci_wake(pci);
    u64 size, bar = pci_bar(pci, 0, &size);
    if (!c || !id || !bar || !(c->r = vmm_map_mmio(bar, MIN(size, 1ull << 20), PTE_UC)) || !(c->mem = pmm_alloc_run(5, 1))) { klog("nvme: no address for the registers of %02x:%02x.%x\n", pci->bus, pci->dev, pci->fn); goto out; }
    pci->driver = "nvme";
    c->pci = pci;
    STEP("test: nvme: its registers are read\n");
    u32 lo = rd(c, CAP), hi = rd(c, CAP + 4);
    c->stride = 4u << (hi & 15);
    c->ready_ms = MAX(MAX(lo >> 24, 10u), hi >> 27 & 1 ? rd(c, CRTO) & 0xFFFF : 0) * 500; /* newer ones have a field for longer times */
    c->longest = LONGEST;
    if (!(hi >> 5 & 1) || hi >> 16 & 15 || (lo & 0xFFFF) < ENTRIES - 1 || DOORBELLS + 4 * c->stride > size) { klog("nvme: this kind of controller is not supported (%08x%08x)\n", hi, lo); goto out; }
    c->irq = !pci->space && pci_msi(pci, nvme_irq, c, "nvme") >= 0;
    if (!start(c) || identify(c, 1, 0, page)) { klog("nvme: the controller does not say what it is\n"); give_up(c); goto out; }
    char model[sizeof ((struct blockdev *)0)->model], serial[sizeof ((struct blockdev *)0)->serial];
    text(serial, sizeof serial, page + 4, 20);
    text(model, sizeof model, page + 24, 40);
    if (page[77] && page[77] < 6) c->longest = 4096u << page[77];
    c->cached = page[525] & 1;
    c->off_ms = MIN(MAX(*(u32 *)(page + 88) / 1000, 5000u), 60000u);
    u32 names = *(u32 *)(page + 516), unit = (u32)count++;
    klog("nvme: %s, version %u.%u\n", model, rd(c, VS) >> 16, rd(c, VS) >> 8 & 0xFF);
    c->next = ctrls;
    ctrls = c;
    for (u32 n = 1; n <= MIN(names, 16u); n++) {
        STEP("test: nvme: part %u\n", n);
        if (identify(c, 0, n, page) || !*(u64 *)page) continue;
        u32 k = (page[26] & 15) | (page[25] > 15 ? page[26] >> 1 & 48 : 0), fmt = *(u32 *)(page + 128 + k * 4), shift = fmt >> 16 & 0xFF;
        if ((shift != 9 && shift != 12) || fmt & 0xFFFF || page[29] & 7) { klog("nvme: part %u is formatted in a way that is not supported (%08x)\n", n, fmt); continue; }
        struct drive *d = kzalloc(sizeof *d);
        if (!d) break;
        d->c = c;
        d->nsid = n;
        d->bd = (struct blockdev){.bus = DISK_NVME, .block = 1u << shift, .sectors = *(u64 *)page << (shift - 9), .rw = nvme_rw, .flush = nvme_flush, .priv = d};
        if (n == 1) snprintf(d->bd.name, sizeof d->bd.name, "nvme%u", unit); else snprintf(d->bd.name, sizeof d->bd.name, "nvme%un%u", unit, n);
        strlcpy(d->bd.model, model, sizeof d->bd.model);
        strlcpy(d->bd.serial, serial, sizeof d->bd.serial);
        blockdev_register(&d->bd);
    }
out:
    kfree(id);
}

void nvme_init(void) { for (struct pci_dev *d = pci_devs; d; d = d->next) if (d->cls == 1 && d->sub == 8 && d->prog == 2 && !d->driver) controller(d); }

/* The drive is told that the power will go away, so that it can put its own records in order. */
void nvme_stop(void) {
    for (struct ctrl *c = ctrls; c; c = c->next) {
        mutex_lock(&c->lock);
        if (!c->dead) { wr(c, CC, (rd(c, CC) & ~(3u << 14)) | 1u << 14); settles(c, 3 << 2, 2 << 2, c->off_ms); }
        c->dead = true;
        mutex_unlock(&c->lock);
    }
}
