/* virtio 1.0 input devices (QEMU virtio-tablet-pci / virtio-mouse-pci / virtio-keyboard-pci). */
#include <dev.h>
#include <mm.h>
#include <ipc.h>
#include <klog.h>

struct common_cfg {
    u32 dev_feat_sel, dev_feat, drv_feat_sel, drv_feat;
    u16 msix_config, num_queues;
    u8 status, generation;
    u16 q_sel, q_size, q_msix, q_enable, q_notify_off;
    u32 q_desc[2], q_avail[2], q_used[2];
} PACKED;
struct vdesc { u64 addr; u32 len; u16 flags, next; };
struct vevent { u16 type, code; u32 value; };
#define QN 64

struct vinput {
    volatile struct common_cfg *cfg;
    volatile u16 *notify;
    struct vdesc *desc;
    volatile u16 *avail;                                    /* flags, idx, ring[] */
    volatile struct { u16 flags, idx; struct { u32 id, len; } ring[QN]; } *used;
    struct vevent *ev;
    u16 last;
    struct mouse_event m;
    bool moved;
};

static void vinput_irq(void *arg) {
    struct vinput *v = arg;
    while (v->last != v->used->idx) {
        u32 id = v->used->ring[v->last++ % QN].id % QN;
        struct vevent e = v->ev[id];
        v->avail[2 + v->avail[1] % QN] = (u16)id;
        barrier();
        v->avail[1]++;
        if (e.type == 3 && e.code < 2) {
            v->m.abs = 1;
            if (e.code) v->m.ay = (i32)e.value; else v->m.ax = (i32)e.value;
            v->moved = true;
        } else if (e.type == 2) {
            if (e.code == 0) v->m.dx += (i32)e.value;
            else if (e.code == 1) v->m.dy += (i32)e.value;
            else if (e.code == 8) v->m.wheel += (i32)e.value;
            v->moved = true;
        } else if (e.type == 1 && e.code >= 0x110 && e.code <= 0x112) {
            i32 b = 1 << (e.code - 0x110);
            v->m.buttons = e.value ? v->m.buttons | b : v->m.buttons & ~b;
            v->moved = true;
        } else if (e.type == 1 && (e.code == 0x150 || e.code == 0x151)) {
            if (e.value) { v->m.wheel += e.code == 0x151 ? 1 : -1; v->moved = true; }
        } else if (e.type == 1 && e.code < 0x80) input_key(e.code, e.value != 0);
        else if (e.type == 0 && v->moved) {
            input_mouse(&v->m);
            v->m.dx = v->m.dy = v->m.wheel = 0;
            v->moved = false;
        }
    }
    *v->notify = 0;
}

static void probe(struct pci_dev *d) {
    struct vinput *v = kzalloc(sizeof *v);
    volatile u8 *notify = NULL;
    u32 mult = 0;
    if (!v) return;
    pci_enable(d);
    for (u8 c = pci_find_cap(d, 9, 0); c; c = pci_find_cap(d, 9, c)) {
        u8 type = pci_read8(d, c + 3), bar = pci_read8(d, c + 4);
        u32 off = pci_read(d, c + 8), len = pci_read(d, c + 12);
        if ((type != 1 && type != 2) || bar > 5) continue;
        void *p = vmm_map_mmio(pci_bar(d, bar, NULL) + off, len, PTE_UC);
        if (type == 1) v->cfg = p; else { notify = p; mult = pci_read(d, c + 16); }
    }
    phys_t mem = pmm_alloc_run(2, 1);
    if (!v->cfg || !notify || !mem) { kfree(v); return; }
    u8 *q = phys_to_virt(mem);
    memset(q, 0, 2 * PAGE_SIZE);
    v->desc = (void *)q;                    /* 1024 bytes */
    v->avail = (void *)(q + 1024);
    v->used = (void *)(q + 2048);
    v->ev = (void *)(q + PAGE_SIZE);

    v->cfg->status = 0;
    while (v->cfg->status) cpu_relax();
    v->cfg->status = 1 | 2;
    v->cfg->drv_feat_sel = 0; v->cfg->drv_feat = 0;
    v->cfg->drv_feat_sel = 1; v->cfg->drv_feat = 1;     /* VIRTIO_F_VERSION_1 */
    v->cfg->status = 1 | 2 | 8;
    if (!(v->cfg->status & 8)) { klog("virtio-input: features rejected\n"); return; }
    if (pci_msi(d, vinput_irq, v, "virtio-input") < 0) return;
    v->cfg->msix_config = 0xFFFF;
    v->cfg->q_sel = 0;
    v->cfg->q_size = QN;
    v->cfg->q_msix = 0;
    u64 a[3] = {mem, mem + 1024, mem + 2048};
    for (int i = 0; i < 2; i++) {
        v->cfg->q_desc[i] = (u32)(a[0] >> i * 32);
        v->cfg->q_avail[i] = (u32)(a[1] >> i * 32);
        v->cfg->q_used[i] = (u32)(a[2] >> i * 32);
    }
    for (u16 i = 0; i < QN; i++) {
        v->desc[i] = (struct vdesc){mem + PAGE_SIZE + i * sizeof(struct vevent), sizeof(struct vevent), 2, 0};
        v->avail[2 + i] = i;
    }
    v->avail[1] = QN;
    v->notify = (volatile u16 *)(notify + v->cfg->q_notify_off * mult);
    v->cfg->q_enable = 1;
    v->cfg->status = 1 | 2 | 8 | 4;
    *v->notify = 0;
    d->driver = "virtio-input";
    input_present(0, 1);
    klog("virtio-input: %02x:%02x.%x ready\n", d->bus, d->dev, d->fn);
}
void virtio_input_init(void) {
    for (struct pci_dev *d = pci_devs; d; d = d->next) if (d->vendor == 0x1AF4 && d->device == 0x1052) probe(d);
}
