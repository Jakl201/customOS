/* AHCI SATA driver: DMA with NCQ off, one command at a time per port, MSI completion. */
#include <dev.h>
#include <vfs.h>
#include <klog.h>

struct hba_port { u32 clb, clbu, fb, fbu, is, ie, cmd, res, tfd, sig, ssts, sctl, serr, sact, ci, sntf, fbs, res1[11], vendor[4]; };
struct hba { u32 cap, ghc, is, pi, vs, ccc, ccc_ports, em_loc, em_ctl, cap2, bohc; u8 res[0xD4]; struct hba_port port[32]; };
struct cmd_hdr { u16 flags, prdtl; u32 prdbc, ctba, ctbau, res[4]; };
struct prd { u32 dba, dbau, res, dbc; };
#define MAX_PRD 120
struct cmd_tbl { u8 cfis[64], acmd[16], res[48]; struct prd prd[MAX_PRD]; };

struct disk {
    struct blockdev bd;
    volatile struct hba_port *p;
    struct cmd_hdr *hdr;
    struct cmd_tbl *tbl;
    phys_t tbl_phys;
    struct mutex lock;
    struct waitq done;
    volatile bool fired;
    u32 err;
};
static volatile struct hba *hba;
static struct disk *disks[32];

static void ahci_irq(void *arg) {
    (void)arg;
    u32 is = hba->is;
    for (int i = 0; i < 32; i++) {
        if (!(is >> i & 1)) continue;
        u32 pis = hba->port[i].is;
        hba->port[i].is = pis;
        if (!disks[i]) continue;
        if (pis & 0x7D800000) disks[i]->err = pis;
        disks[i]->fired = true;
        wq_wake_all(&disks[i]->done);
    }
    hba->is = is;
}

static void port_stop(volatile struct hba_port *p) {
    p->cmd &= ~1u;
    for (int i = 0; i < 1000 && (p->cmd & 1 << 15); i++) udelay(500);
    p->cmd &= ~(1u << 4);
    for (int i = 0; i < 1000 && (p->cmd & 1 << 14); i++) udelay(500);
}
static void port_start(volatile struct hba_port *p) {
    p->serr = ~0u;
    p->is = ~0u;
    p->cmd |= 1 << 4;
    p->cmd |= 1;
}

static int command(struct disk *d, u8 op, u64 lba, u32 count, void *buf, size_t bytes, bool write) {
    int n = 0;
    for (size_t off = 0; off < bytes;) { /* scatter list, merging physically contiguous pages */
        u64 va = (u64)buf + off;
        size_t c = MIN(bytes - off, PAGE_SIZE - (va & PAGE_MASK));
        phys_t pa = virt_to_phys((void *)va);
        struct prd *l = n ? &d->tbl->prd[n - 1] : NULL;
        if (l && (((u64)l->dbau << 32 | l->dba) + l->dbc + 1) == pa && l->dbc + 1 + c <= 1 << 22) l->dbc += (u32)c;
        else {
            if (n == MAX_PRD) return -EINVAL;
            d->tbl->prd[n++] = (struct prd){(u32)pa, (u32)(pa >> 32), 0, (u32)c - 1};
        }
        off += c;
    }
    memset(d->tbl->cfis, 0, 64);
    u8 *f = d->tbl->cfis;
    f[0] = 0x27; f[1] = 0x80; f[2] = op;
    f[4] = (u8)lba; f[5] = (u8)(lba >> 8); f[6] = (u8)(lba >> 16); f[7] = 0x40;
    f[8] = (u8)(lba >> 24); f[9] = (u8)(lba >> 32); f[10] = (u8)(lba >> 40);
    f[12] = (u8)count; f[13] = (u8)(count >> 8);
    d->hdr[0] = (struct cmd_hdr){.flags = (u16)(5 | (write ? 1 << 6 : 0)), .prdtl = (u16)n,
                                 .ctba = (u32)d->tbl_phys, .ctbau = (u32)(d->tbl_phys >> 32)};
    d->err = 0;
    d->fired = false;
    mfence();
    d->p->ci = 1;
    u64 deadline = now_ns() + 10000000000ull, fl = irq_save();
    int r = 0;
    while ((d->p->ci & 1) && !d->err && !r) {
        if (d->fired) { d->fired = false; continue; }
        r = wq_wait_io(&d->done, deadline);
    }
    irq_restore(fl);
    if (r || d->err || (d->p->tfd & 1)) {
        klog("ahci: %s: command %02x lba %lu failed (is %x tfd %x)\n", d->bd.name, op, lba, d->err, d->p->tfd);
        port_stop(d->p);
        port_start(d->p);
        return -EIO;
    }
    return 0;
}

static int disk_rw(struct blockdev *b, u64 lba, u32 count, void *buf, bool write) {
    struct disk *d = b->priv;
    int r = 0;
    mutex_lock(&d->lock);
    while (count && !r) {
        u32 n = MIN(count, 512); /* 256 KiB always fits in the scatter list */
        r = command(d, write ? 0x35 : 0x25, lba, n, buf, n * 512ul, write);
        lba += n; count -= n; buf = (u8 *)buf + n * 512ul;
    }
    mutex_unlock(&d->lock);
    return r;
}
static int disk_flush(struct blockdev *b) {
    struct disk *d = b->priv;
    mutex_lock(&d->lock);
    int r = command(d, 0xEA, 0, 0, NULL, 0, false);
    mutex_unlock(&d->lock);
    return r;
}

static void probe(int i) {
    volatile struct hba_port *p = &hba->port[i];
    if ((p->ssts & 15) != 3 || p->sig != 0x101) return; /* only plain SATA disks */
    struct disk *d = kzalloc(sizeof *d);
    phys_t mem = pmm_alloc_run(2, 1);
    if (!d || !mem) return;
    memset(phys_to_virt(mem), 0, 2 * PAGE_SIZE);
    port_stop(p);
    d->p = p;
    d->hdr = phys_to_virt(mem);           /* 1 KiB command list, then the received FIS area */
    d->tbl = phys_to_virt(mem + PAGE_SIZE);
    d->tbl_phys = mem + PAGE_SIZE;
    p->clb = (u32)mem; p->clbu = (u32)(mem >> 32);
    p->fb = (u32)(mem + 1024); p->fbu = (u32)((mem + 1024) >> 32);
    port_start(p);
    p->ie = 0x7DC0007F;
    disks[i] = d;
    snprintf(d->bd.name, sizeof d->bd.name, "sata%d", i);
    u16 *id = kzalloc(512);
    if (!id || command(d, 0xEC, 0, 0, id, 512, false)) { kfree(id); return; }
    d->bd.sectors = *(u64 *)(id + 100);
    if (!(id[83] >> 10 & 1)) d->bd.sectors = *(u32 *)(id + 60);
    char model[41];
    for (int k = 0; k < 20; k++) { model[k * 2] = (char)(id[27 + k] >> 8); model[k * 2 + 1] = (char)id[27 + k]; }
    int l = 40;
    while (l && model[l - 1] == ' ') l--;
    model[l] = 0;
    kfree(id);
    klog("ahci: port %d: %s\n", i, model);
    d->bd.rw = disk_rw;
    d->bd.flush = disk_flush;
    d->bd.priv = d;
    blockdev_register(&d->bd);
}

void ahci_init(void) {
    for (struct pci_dev *d = pci_devs; d; d = d->next) {
        if (d->cls != 1 || d->sub != 6 || d->prog != 1) continue;
        u64 size, bar = pci_bar(d, 5, &size);
        pci_enable(d);
        hba = vmm_map_mmio(bar, size, PTE_UC);
        d->driver = "ahci";
        hba->ghc |= 1u << 31;
        pci_msi(d, ahci_irq, NULL, "ahci");
        hba->is = ~0u;
        hba->ghc |= 2;
        for (int i = 0; i < 32; i++) if (hba->pi >> i & 1) probe(i);
        return; /* one controller is enough for now */
    }
    klog("ahci: no controller found\n");
}
