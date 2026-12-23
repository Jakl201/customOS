/* About This Xevyron OS: version and hardware, everything read from the running system. */
#include <gui.h>

static struct sysinfo si;
static struct hwinfo hw;
static struct statfs fs;
static char gpu[64];

static void load(void) {
    static struct pciinfo pci[64];
    sysinfo(&si);
    SC(hwinfo, &hw);
    SC(statfs, "/", &fs);
    int n = (int)SC(pcilist, pci, 64);
    strlcpy(gpu, "Set up by the firmware", sizeof gpu);
    for (int i = 0; i < n; i++) if (pci[i].cls == 3) {
        const char *v = pci[i].vendor == 0x1234 ? "QEMU Standard VGA" : pci[i].vendor == 0x8086 ? "Intel Graphics" : pci[i].vendor == 0x10DE ? "NVIDIA Graphics" : pci[i].vendor == 0x1002 ? "AMD Graphics" : pci[i].vendor == 0x15AD ? "VMware SVGA" : "Graphics";
        snprintf(gpu, sizeof gpu, "%s (%04x:%04x)", v, pci[i].vendor, pci[i].device);
        break;
    }
}
static void tick(void) { load(); app_redraw(); }
static void line(struct ui *u, int *y, const char *k, const char *v) {
    if (!*v) return;
    g_text_fit(&u->c, F_MED, R(20, *y, 104, 20), k, T.text, 1);
    g_text_fit(&u->c, F_UI, R(134, *y, u->w - 146, 20), v, T.muted, -1);
    *y += 23;
}
static void frame(struct ui *u) {
    char t[96], a[24], b[24];
    int y = 232;
    ui_menu(u, "File");
    if (ui_command(u, "Close Window", "Ctrl+W", 0)) app_quit();
    ui_glass(u, R(0, 0, u->w, u->h), WIN_RADIUS, GLASS_WINDOW);
    u->grip = u->h;
    icon_draw(&u->c, "xevyron", (float)(u->w - 112) / 2, 44, 112);
    g_text_fit(&u->c, FT(BOLD, 260), R(0, 160, u->w, 34), "Xevyron OS", T.text, 0);
    snprintf(t, sizeof t, "Version %s", strncmp(si.version, "Xevyron OS ", 11) ? si.version : si.version + 11);
    g_text_fit(&u->c, F_UI, R(0, 194, u->w, 20), t, T.muted, 0);
    line(u, &y, "Computer", hw.product);
    line(u, &y, "Processor", si.cpu);
    format_size(a, sizeof a, si.mem_total);
    line(u, &y, "Memory", a);
    line(u, &y, "Graphics", gpu);
    format_size(a, sizeof a, fs.blocks * fs.block_size); format_size(b, sizeof b, fs.free_blocks * fs.block_size);
    if (hw.live) snprintf(t, sizeof t, "In memory, %s available", b); else snprintf(t, sizeof t, "%s, %s available", a, b);
    line(u, &y, "Startup Disk", t);
    u64 m = si.uptime_ns / 60000000000ull;
    if (m >= 60) snprintf(t, sizeof t, "%lu h %lu min", (unsigned long)(m / 60), (unsigned long)(m % 60)); else snprintf(t, sizeof t, "%lu min", (unsigned long)m);
    line(u, &y, "Uptime", t);
    if (ui_button(u, R((u->w - 130) / 2, u->h - 50, 130, 30), "More Info…")) { spawn_simple("/apps/settings", "about"); }
}
int main(void) {
    static struct app a = {.title = "About Xevyron OS", .icon = "about", .w = 380, .h = 450, .flags = WIN_FIXED, .frame = frame, .tick = tick, .tick_ms = 5000};
    load();
    return app_run(&a);
}
