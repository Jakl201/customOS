/* Framebuffer: boot splash, emergency text console and Bochs/QEMU VGA mode setting. */
#include <dev.h>
#include <mm.h>
#include <klog.h>
#include <font8x16.h>

static u64 phys, vram = 0;
static u32 width, height, pitch, format;
static u32 *fb;
static bool text_on;
static u32 cx, cy;
static volatile u16 *dispi;

#define DISPI(i) dispi[0x500 / 2 + (i)]

void fb_init(struct boot_info *bi) {
    if (!bi->fb_phys) { klog("fb: no framebuffer\n"); return; }
    phys = bi->fb_phys; width = bi->fb_width; height = bi->fb_height; pitch = bi->fb_pitch; format = bi->fb_format;
    vram = ALIGN_UP((u64)pitch * height, PAGE_SIZE);
    fb = vmm_map_mmio(phys, vram, PTE_WC);
    klog("fb: %ux%u pitch %u at %lx (%s)\n", width, height, pitch, phys, format ? "RGBX" : "BGRX");
}

static u32 px(u32 rgb) { return format ? (rgb & 0xFF00) | (rgb >> 16 & 0xFF) | (rgb & 0xFF) << 16 : rgb; }
static void fill(u32 x, u32 y, u32 w, u32 h, u32 c) {
    for (u32 j = y; j < y + h && j < height; j++)
        for (u32 i = x; i < x + w && i < width; i++) fb[j * (pitch / 4) + i] = px(c);
}
static u32 blend(u32 bg, u32 fg, u32 a) {
    u32 c = 0;
    for (int s = 0; s < 24; s += 8) c |= (((fg >> s & 255) * a + (bg >> s & 255) * (255 - a)) / 255) << s;
    return c;
}
static void glyph(u32 x, u32 y, char ch, u32 fg, u32 bg) {
    const u8 *g = font8x16[ch >= 32 && ch < 127 ? ch - 32 : '?' - 32];
    for (u32 j = 0; j < 16; j++) for (u32 i = 0; i < 8; i++) fb[(y + j) * (pitch / 4) + x + i] = px(blend(bg, fg, g[j * 8 + i]));
}

void fb_console_enable(bool on) {
    if (on && !text_on && fb) { fill(0, 0, width, height, 0x0C0D11); cx = cy = 0; }
    text_on = on;
}
void fb_console_write(const char *s, size_t n) {
    if (!fb || !text_on) return;
    u32 cols = width / 8, rows = height / 16;
    for (; n--; s++) {
        if (*s == '\n' || cx >= cols) {
            cx = 0;
            if (++cy >= rows) cy = 0;   /* wrap instead of scrolling: reading video memory is slow */
            fill(0, cy * 16, width, 16, 0x0C0D11);
        }
        if (*s != '\n') glyph(cx++ * 8, cy * 16, *s, 0xE4E7EC, 0x0C0D11);
    }
}

/* Boot screen: the logo and a slim progress bar on black; the desktop fades in from the same black. */
void fb_splash(int percent) {
    static bool drawn;
    if (!fb || text_on) return;
    u32 lx = (width - LOGO_W) / 2, ly = height * 2 / 5 - LOGO_H / 2;
    if (!drawn) {
        fill(0, 0, width, height, 0);
        for (u32 y = 0; y < LOGO_H; y++)
            for (u32 x = 0; x < LOGO_W; x++) if (logo[y * LOGO_W + x]) fb[(ly + y) * (pitch / 4) + lx + x] = px(blend(0, 0xF5F7FA, logo[y * LOGO_W + x]));
        drawn = true;
    }
    u32 bw = 220, bx = (width - bw) / 2, by = height * 2 / 3, on = bw * (u32)percent / 100;
    for (u32 y = 0; y < 5; y++) { /* the outer rows are shorter and paler: round ends */
        u32 in = y == 0 || y == 4 ? 2 : y == 1 || y == 3 ? 1 : 0;
        for (u32 x = in; x < bw - in; x++) fb[(by + y) * (pitch / 4) + bx + x] = px(x < on ? 0xF5F7FA : 0x3A3C42);
    }
}

int fb_info(struct display_info *i) {
    if (!fb || format) return -ENODEV; /* user space expects BGRX */
    *i = (struct display_info){width, height, pitch, dispi != NULL, NULL};
    return 0;
}
u64 fb_phys(void) { return phys; }

/* The Bochs display interface: QEMU's standard VGA (and Bochs, VirtualBox with VBoxVGA). */
void fb_probe_modeset(void) {
    for (struct pci_dev *d = pci_devs; d; d = d->next) {
        if (d->vendor != 0x1234 || d->device != 0x1111) continue;
        u64 msize, vsize, mmio = pci_bar(d, 2, &msize), v = pci_bar(d, 0, &vsize);
        if (!mmio || v != phys) return;
        dispi = vmm_map_mmio(mmio, PAGE_SIZE, PTE_UC);
        if ((DISPI(0) & 0xFFF0) != 0xB0C0) { dispi = NULL; return; }
        d->driver = "bochs-vga";
        vram = vsize;
        klog("fb: mode setting available, %lu MiB video memory\n", vsize >> 20);
        return;
    }
}
int fb_set_mode(u32 w, u32 h) {
    if (!dispi) return -ENODEV;
    if (w < 640 || h < 480 || w > 3840 || h > 2160 || (w & 7) || (u64)w * h * 4 > vram) return -EINVAL;
    DISPI(4) = 0;
    DISPI(1) = (u16)w;
    DISPI(2) = (u16)h;
    DISPI(3) = 32;
    DISPI(6) = (u16)w;
    DISPI(8) = 0;
    DISPI(9) = 0;
    DISPI(4) = 0x41;
    width = w; height = h; pitch = w * 4;
    fb = vmm_map_mmio(phys, (u64)pitch * height, PTE_WC); /* for the panic console */
    klog("fb: switched to %ux%u\n", w, h);
    return 0;
}
