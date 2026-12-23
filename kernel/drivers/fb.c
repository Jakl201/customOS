/* Framebuffer: boot splash, emergency text console and Bochs/QEMU VGA mode setting. */
#include <dev.h>
#include <mm.h>
#include <klog.h>
#include <xevyron/splash.h>

static u64 phys, vram = 0;
static u32 width, height, pitch, format;
static u32 *fb;
static bool text_on, painted;           /* painted: the logo is on the screen */
static u32 cx, cy, reached;
static volatile u16 *dispi;

#define DISPI(i) dispi[0x500 / 2 + (i)]

void fb_init(struct boot_info *bi) {
    if (!bi->fb_phys) { klog("fb: no framebuffer\n"); return; }
    char opt[4];
    phys = bi->fb_phys; width = bi->fb_width; height = bi->fb_height; pitch = bi->fb_pitch;
    format = bi->fb_format ^ cmdline_get("swap-colours", opt, sizeof opt); /* for firmware that states the wrong order */
    vram = ALIGN_UP((u64)pitch * height, PAGE_SIZE);
    fb = vmm_map_mmio(phys, vram, PTE_WC);
    reached = bi->splash;
    painted = reached != 0;
    klog("fb: %ux%u pitch %u at %lx (%s)\n", width, height, pitch, phys, format ? "RGBX" : "BGRX");
}

static struct splash screen(void) { return (struct splash){fb, width, height, pitch / 4, format}; }
static u32 px(u32 rgb) { struct splash s = {.rgbx = format}; return splash_px(&s, rgb); }
static void fill(u32 x, u32 y, u32 w, u32 h, u32 c) {
    for (u32 j = y; j < y + h && j < height; j++)
        for (u32 i = x; i < x + w && i < width; i++) fb[j * (pitch / 4) + i] = px(c);
}
static void glyph(u32 x, u32 y, char ch, u32 fg, u32 bg) {
    const u8 *g = font8x16[ch >= 32 && ch < 127 ? ch - 32 : '?' - 32];
    for (u32 j = 0; j < 16; j++) for (u32 i = 0; i < 8; i++) fb[(y + j) * (pitch / 4) + x + i] = px(splash_mix(bg, fg, g[j * 8 + i]));
}

static char text[135][240];             /* what is on the screen: reading video memory would be slow */
void fb_console_enable(bool on) {
    if (on && !text_on && fb) { fill(0, 0, width, height, 0x0C0D11); memset(text, 0, sizeof text); cx = cy = 0; }
    text_on = on;
}
void fb_console_write(const char *s, size_t n) {
    if (!fb || !text_on) return;
    u32 cols = MIN(width / 8, 240u), rows = MIN(height / 16, 135u), up = rows / 3;
    for (; n--; s++) {
        if (*s == '\n' || cx >= cols) {
            cx = 0;
            if (++cy >= rows) {         /* scrolls by a third of the screen: rarely enough not to hold anything up */
                memmove(text, text[up], (rows - up) * sizeof text[0]);
                memset(text[rows - up], 0, up * sizeof text[0]);
                fill(0, 0, width, height, 0x0C0D11);
                for (u32 y = 0; y < rows - up; y++) for (u32 x = 0; x < cols && text[y][x]; x++) glyph(x * 8, y * 16, text[y][x], 0xE4E7EC, 0x0C0D11);
                cy = rows - up;
            }
        }
        if (*s != '\n') { text[cy][cx] = *s; glyph(cx++ * 8, cy * 16, *s, 0xE4E7EC, 0x0C0D11); }
    }
}

void fb_splash(u32 percent) {
    if (!fb || text_on) return;
    struct splash s = screen();
    if (!painted) splash_logo(&s);
    painted = true;
    reached = MAX(reached, percent);
    splash_bar(&s, reached);
}

int fb_info(struct display_info *i) {
    if (!fb) return -ENODEV;
    *i = (struct display_info){width, height, pitch, dispi != NULL, NULL, format, 0};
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
