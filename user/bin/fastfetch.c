/* fastfetch: The system at a glance, next to the Xevyron OS star. Every value is read from the running system. */
#include <gui.h>

static const char *const logo[] = {
    "                  ::             :",
    "                  KK           .kX:",
    "                 xNNx        :xNNNN0c.",
    "                xNNNNx         :KNo",
    "              .ONNNNNNO.        .c",
    "             cXNNNNNNNNXc",
    "           cKNNNNNNNNNNNNKc",
    "        :xXNNNNNNNNNNNNNNNNXx:",
    "    :lkXNNNNNNNNNNNNNNNNNNNNNNXkl:",
    ".ckNNNNNNNNNNNNNNNNNNNNNNNNNNNNNNNNkc.",
    "    :lkXNNNNNNNNNNNNNNNNNNNNNNXkl:",
    "        :xXNNNNNNNNNNNNNNNNXx:",
    "           cKNNNNNNNNNNNNKc",
    "             cXNNNNNNNNXc",
    "              .ONNNNNNO.",
    "                xNNNNx",
    "                 xNNx",
    "                  KK",
    "                  ::"
};
#define LW 38
#define LH ((int)ARRAY_LEN(logo))
static char info[32][160];
static int ni;

static void put(const char *key, const char *fmt, ...) PRINTF(2, 3);
static void put(const char *key, const char *fmt, ...) {
    char v[128];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(v, sizeof v, fmt, ap);
    va_end(ap);
    if (ni < (int)ARRAY_LEN(info) && *v) snprintf(info[ni++], sizeof *info, *key ? "\033[1;34m%s\033[0m: %s" : "%s%s", key, v);
}
static int count(const char *dir) { struct dirent *l; int n = dir_list(dir, &l, false); free(l); return MAX(n, 0); }
static const char *ancestor(struct procinfo *p, int n, int depth) { /* 1 = the shell, 2 = its terminal */
    int pid = getpid();
    for (int d = 0; d <= depth; d++) {
        int i = 0;
        while (i < n && p[i].pid != pid) i++;
        if (i == n) return "";
        if (d == depth) return p[i].name;
        pid = p[i].ppid;
    }
    return "";
}
static void line(const char *s, int room) { /* cut where the window ends; colour codes take no room */
    int len = 0;
    for (const char *p = s; *p;) { if (*p == '\033') { while (*p && *p++ != 'm') { } continue; } utf8_next(&p); len++; }
    for (int at = 0; *s;) {
        const char *q = s;
        if (*s == '\033') { while (*s && *s++ != 'm') { } puts_n(q, (size_t)(s - q)); continue; }
        utf8_next(&s);
        if (++at < room || len <= room) puts_n(q, (size_t)(s - q)); else if (at == room) printf("…");
    }
    putch('\n');
}
/* The star is shaded like a cut stone: every ray has a bright and a dark side, the colour runs from cyan to violet. */
static bool light; /* dark ink for a window with a light background */
static void logo_line(int y) {
    const char *s = y < LH ? logo[y] : "";
    int n = 0, last = -1;
    for (; s[n]; n++) {
        if (s[n] == ' ') { putch(' '); continue; }
        float dx = (float)n * .5f - 9.25f, dy = (float)y - 9, ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
        bool ray = n > 29 && y < 6, bright = ray || (ay > ax ? (dx < 0) : (dy < 0));
        int t = CLAMP((int)((dx + dy + 13) * 10), 0, 255), rgb[3];
        static const int from[2][3] = {{110, 232, 255}, {20, 158, 226}}, to[2][3] = {{118, 92, 255}, {104, 66, 232}};
        for (int k = 0; k < 3; k++) { int v = from[light][k] + (to[light][k] - from[light][k]) * t / 255; rgb[k] = !bright ? v * 3 / 4 : light ? v : v + (255 - v) / 4; }
        int c = rgb[0] << 16 | rgb[1] << 8 | rgb[2];
        if (c != last) printf("\033[1;38;2;%d;%d;%dm", rgb[0], rgb[1], rgb[2]);
        last = c;
        putch(s[n]);
    }
    printf("\033[0m%*s", LW + 3 - n, "");
}
static void bar(char *o, size_t cap, u64 used, u64 total) { /* ten small blocks */
    int k = total && used ? MAX(1, (int)((used * 10 + total / 2) / total)) : 0;
    strlcpy(o, k > 8 ? "\033[31m" : k > 5 ? "\033[33m" : "\033[32m", cap);
    for (int i = 0; i < 10; i++) { if (i == k) strlcat(o, "\033[90m", cap); strlcat(o, "■", cap); }
    strlcat(o, "\033[0m", cap);
}

int main(int argc, char **argv) {
    struct sysinfo s;
    struct hwinfo hw = {0};
    struct netinfo net = {0};
    struct audioinfo au = {0};
    struct statfs fs;
    static struct procinfo pr[128];
    static struct pciinfo pci[64];
    char a[32], b[32], g[64], v[64], user[32] = "?", host[32] = "";
    sysinfo(&s);
    SC(hwinfo, &hw);
    int np = (int)SC(proclist, pr, 128), size = isatty(1) ? ttyctl(1, TTY_GETSIZE, 0) : 0, cols = size > 0 ? size >> 16 : 0;
    const char *version = strncmp(s.version, "Xevyron OS ", 11) ? s.version : s.version + 11, *shell = ancestor(pr, np, 1), *term = ancestor(pr, np, 2);
    struct cred cr;
    struct account me;
    if (!cred_get(&cr) && account_find(NULL, cr.uid, &me)) strlcpy(user, me.name, sizeof user);
    if (!conf_get(CONFIG_SYSTEM, "hostname", host, sizeof host) || !*host) strlcpy(host, "xevyron", sizeof host);
    int n = snprintf(info[ni++], sizeof *info, "\033[1;36m%s\033[0m@\033[1;36m%s\033[0m", user, host) - 22;
    for (int i = 0; i < n && i < 60; i++) strlcat(info[ni], "-", sizeof *info);
    ni++;
    put("OS", "Xevyron OS %s x86_64", version);
    if (*hw.product) put("Host", "%s%s%s%s", hw.product, *hw.maker ? " (" : "", hw.maker, *hw.maker ? ")" : "");
    put("Kernel", "xevyron %s", version);
    u64 m = s.uptime_ns / 60000000000ull, sec = s.uptime_ns / 1000000000 % 60;
    if (m >= 1440) put("Uptime", "%lu days, %lu hours, %lu mins", m / 1440, m / 60 % 24, m % 60);
    else if (m >= 60) put("Uptime", "%lu hours, %lu mins", m / 60, m % 60);
    else put("Uptime", "%lu mins, %lu secs", m, sec);
    put("Programs", "%d (bin), %d (apps)", count("/bin"), count("/apps"));
    if (*shell) put("Shell", "%s", shell);
    if (hw.width) put("Display", "%ux%u", hw.width, hw.height);
    if (port_find("desktop") > 0) {
        theme_load();
        const char *accent = "Blue", *id, *name, *paper = "Xevyron Flow";
        put("Desktop", "Xevyron OS Desktop (Liquid Glass)");
        for (int i = config_get("accent", v, sizeof v) ? atoi(v) : 0; i >= 0; i = -1) if (!theme_accent(i, &accent)) accent = "Blue";
        put("Theme", "%s, %s accent", T.dark ? "Dark" : "Light", accent);
        if (config_get("wallpaper", v, sizeof v)) for (int i = 0; wallpaper_list(i, &id, &name); i++) if (!strcmp(id, v)) paper = name;
        put("Wallpaper", "%s", paper);
    }
    if (!strcmp(term, "terminal")) {
        int look = config_get("terminal", v, sizeof v) ? atoi(v) : 0;
        light = look == 2 || (!look && !T.dark);
        put("Terminal", "Terminal, %dx%d", cols, size & 0xFFFF);
    }
    else if (size > 0) put("Terminal", "serial console");
    char *freq = strstr(s.cpu, "@");
    if (hw.cpu_mhz && !freq) put("CPU", "%s (%u) @ %u.%02u GHz", s.cpu, hw.cpus, hw.cpu_mhz / 1000, hw.cpu_mhz % 1000 / 10); else put("CPU", "%s (%u)", s.cpu, hw.cpus);
    int k = (int)SC(pcilist, pci, 64);
    for (int i = 0; i < k; i++) if (pci[i].cls == 3) {
        static const struct { u16 id; const char *name; } vendor[] = {{0x1234, "QEMU Standard VGA"}, {0x8086, "Intel Graphics"}, {0x10DE, "NVIDIA Graphics"}, {0x1002, "AMD Graphics"}, {0x15AD, "VMware SVGA"}, {0x1B36, "QXL"}, {0x1AF4, "Virtio GPU"}};
        strlcpy(g, "Graphics adapter", sizeof g);
        for (int j = 0; j < (int)ARRAY_LEN(vendor); j++) if (vendor[j].id == pci[i].vendor) strlcpy(g, vendor[j].name, sizeof g);
        put("GPU", "%s [%04x:%04x]", g, pci[i].vendor, pci[i].device);
        break;
    }
    char blocks[96];
    u64 used = s.mem_total - s.mem_free;
    format_size(a, sizeof a, used); format_size(b, sizeof b, s.mem_total); bar(blocks, sizeof blocks, used, s.mem_total);
    put("Memory", "%s / %s (%lu%%) %s", a, b, used * 100 / MAX(s.mem_total, 1ul), blocks);
    if (!SC(statfs, "/", &fs)) {
        u64 total = fs.blocks * fs.block_size, u = total - fs.free_blocks * fs.block_size;
        format_size(a, sizeof a, u); format_size(b, sizeof b, total); bar(blocks, sizeof blocks, u, total);
        put("Disk", "%s / %s (%lu%%) %s %s", a, b, u * 100 / MAX(total, 1ul), blocks, fs.type);
    }
    if (!SC(audio, AUDIO_INFO, &au) && au.present) put("Sound", "%s, volume %u%%%s", *au.device ? au.device : "HD Audio", au.volume, au.muted ? " (muted)" : "");
    if (!SC(netinfo, &net)) {
        int bits = 0;
        for (u32 x = net.mask; x; x <<= 1) bits++;
        ip_str(a, net.ip);
        if (net.configured) snprintf(v, sizeof v, "Local IP (%s)", net.name); else snprintf(v, sizeof v, "Network (%s)", net.name);
        if (net.configured) put(v, "%s/%d", a, bits); else put(v, "%s", net.up ? "waiting for an address" : "not connected");
    }
    put("Power", "%s", hw.battery ? "battery present" : "mains");
    strlcpy(info[ni++], "", sizeof *info);
    put("", "\033[40m   \033[41m   \033[42m   \033[43m   \033[44m   \033[45m   \033[46m   \033[47m   \033[0m");
    put("", "\033[100m   \033[101m   \033[102m   \033[103m   \033[104m   \033[105m   \033[106m   \033[107m   \033[0m");

    bool art = !cols || cols >= 76;
    if (argc > 1 && !strcmp(argv[1], "--no-logo")) art = false;
    printf("\n");
    for (int i = 0, first = art ? MAX(0, (ni - LH) / 2) : 0; i < MAX(ni, art ? LH + first : 0); i++) {
        printf("  ");
        if (art) logo_line(i >= first ? i - first : LH);
        line(i < ni ? info[i] : "", cols ? cols - 2 - (art ? LW + 3 : 0) : 1000);
    }
    printf("\n");
    return 0;
}
