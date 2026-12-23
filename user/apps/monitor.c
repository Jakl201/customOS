/* System Monitor: live graphs, processes and devices. Every value comes from the kernel. */
#include <gui.h>

#define N 121                   /* samples in a graph: two minutes */
#define SIDE 176
#define LEFT (SIDE + 2 * SIDE_INSET)
#define ROW 27
enum { OVERVIEW, CPU, MEMORY, DISK, NETWORK, PROCS, DEVICES, PAGES };
enum { H_CPU, H_MEM, H_READ, H_WRITE, H_IN, H_OUT, H_COUNT };
static const struct { const char *name, *sym; } page_list[PAGES] = {{"Overview", "gauge"}, {"Processor", "cpu"}, {"Memory", "memory"}, {"Disk", "drive"}, {"Network", "network"}, {"Processes", "list"}, {"Devices", "controls"}};
static float hist[H_COUNT][N];
static int have, page, npci;
static struct sysinfo s, last;
static struct hwinfo hw;
static struct netinfo net;
static struct statfs vol, tmp;
static struct pciinfo pci[64];
static struct proc { struct procinfo p; float use; const char *icon; char name[32]; } ps[256];
static struct procinfo prev[256];
static int np, nprev, sel_pid, off, sort_by = 1, asking;
static bool reverse, no_net;
static float per_sec_ctx, per_sec_sys, core_use[64];
static int ncores;
static char query[48], ask_name[32];

/* ---- measuring ---- */
static void push(int h, float v) { memmove(hist[h], hist[h] + 1, sizeof(float) * (N - 1)); hist[h][N - 1] = v; }
static int cmp(const void *a, const void *b) {
    const struct proc *x = a, *y = b;
    int d = 0;
    switch (sort_by) {
    case 0: d = strcasecmp(x->name, y->name); break;
    case 1: d = x->use < y->use ? 1 : x->use > y->use ? -1 : 0; break;
    case 2: d = x->p.cpu_ns < y->p.cpu_ns ? 1 : x->p.cpu_ns > y->p.cpu_ns ? -1 : 0; break;
    case 3: d = x->p.mem_bytes < y->p.mem_bytes ? 1 : x->p.mem_bytes > y->p.mem_bytes ? -1 : 0; break;
    case 4: d = (int)y->p.threads - (int)x->p.threads; break;
    }
    if (!d) d = x->p.pid - y->p.pid;
    return reverse ? -d : d;
}
static void sample(void) {
    static struct procinfo raw[256];
    static struct appinfo apps[MAX_APPS];
    static int napps = -1;
    if (napps < 0) napps = apps_load(apps, 32);
    last = s;
    sysinfo(&s);
    no_net = SC(netinfo, &net) != 0;
    SC(statfs, "/", &vol);
    SC(statfs, "/tmp", &tmp);
    int n = MAX((int)SC(proclist, raw, 256), 0);
    double dt = (double)(s.uptime_ns - last.uptime_ns);
    np = 0;
    for (int i = 0; i < n; i++) {
        struct proc *q = &ps[np++];
        u64 old = raw[i].cpu_ns;
        for (int k = 0; k < nprev; k++) if (prev[k].pid == raw[i].pid) old = prev[k].cpu_ns;
        q->p = raw[i];
        q->use = nprev && dt > 0 ? (float)((double)(raw[i].cpu_ns - old) * 100 / dt) : 0;
        q->icon = !strcmp(raw[i].name, "desktop") ? "xevyron" : !strcmp(raw[i].name, "sh") ? "terminal" : "program";
        strlcpy(q->name, raw[i].name, sizeof q->name);
        for (int k = 0; k < napps; k++) if (!strcmp(path_base(apps[k].exec), raw[i].name)) { q->icon = apps[k].icon; strlcpy(q->name, apps[k].name, sizeof q->name); }
        if (*query) { bool in = false; for (const char *c = q->name; *c && !in; c++) in = !strncasecmp(c, query, strlen(query)); if (!in && atoi(query) != raw[i].pid) np--; }
    }
    memcpy(prev, raw, sizeof *raw * (size_t)n);
    nprev = n;
    sort(ps, (size_t)np, sizeof *ps, cmp);
    static u64 idle[64], idle_before[64], cores_at;
    u64 now = clock_ns();
    memcpy(idle_before, idle, sizeof idle);
    ncores = CLAMP((int)SC(cpuload, idle, 64), 1, 64);
    for (int i = 0; i < ncores && cores_at; i++) core_use[i] = CLAMP(100 - (float)((double)(idle[i] - idle_before[i]) * 100 / (double)MAX(now - cores_at, 1ull)), 0.f, 100.f);
    cores_at = now;
    if (last.uptime_ns) {
        float sec = (float)(dt / 1e9);
        push(H_CPU, CLAMP(100 - (float)((double)(s.idle_ns - last.idle_ns) * 100 / dt), 0.f, 100.f));
        push(H_IN, (float)(s.net_rx - last.net_rx) / 1024 / sec); push(H_OUT, (float)(s.net_tx - last.net_tx) / 1024 / sec);
        push(H_READ, (float)(s.disk_reads - last.disk_reads) / 2 / sec); push(H_WRITE, (float)(s.disk_writes - last.disk_writes) / 2 / sec);
        push(H_MEM, (float)(s.mem_total - s.mem_free) * 100 / (float)s.mem_total);
        per_sec_ctx = (float)(s.ctx_switches - last.ctx_switches) / sec;
        per_sec_sys = (float)(s.syscalls - last.syscalls) / sec;
        have = MIN(have + 1, N);
    }
    app_redraw();
}

/* ---- graphs ---- */
struct series { const char *name; int h; };
static u32 ink(int i) { return i ? (T.dark ? 0xFFE76624 : 0xFFF47230) : T.dark ? 0xFF338CED : 0xFF257DE0; } /* first and second series, told apart by everyone */
static void amount(char *o, size_t cap, float v, bool percent) {
    if (percent) snprintf(o, cap, "%d%%", (int)(v + .5f));
    else {
        const char *unit = "KB/s";
        if (v >= 1000) { v /= 1024; unit = "MB/s"; }
        int tenths = (int)(v * 10 + .5f); /* one decimal, but only where it says something */
        if (tenths < 100 && tenths % 10) snprintf(o, cap, "%d.%d %s", tenths / 10, tenths % 10, unit); else snprintf(o, cap, "%d %s", (tenths + 5) / 10, unit);
    }
}
static float nice(float m, float k) { for (;; k *= 10) { if (m <= k) return k; if (m <= k * 2) return k * 2; if (m <= k * 5) return k * 5; } } /* 1, 2 or 5 and zeros, k at least */
static void graph(struct ui *u, struct rect r, const char *title, const struct series *q, int nq, bool percent, bool big) {
    struct canvas *c = &u->c;
    char t[48];
    ui_card(u, r);
    g_text_fit(c, F_BOLD, R(r.x + 16, r.y + 10, r.w / 2, 22), title, T.text, -1);
    for (int i = nq - 1, x = r.x + r.w - 16; i >= 0; i--) { /* the current values, which also name the lines */
        char v[24];
        amount(v, sizeof v, hist[q[i].h][N - 1], percent);
        snprintf(t, sizeof t, nq > 1 ? "%s %s" : "%s%s", nq > 1 ? q[i].name : "", v);
        int w = text_w(F_UI, t);
        x -= w;
        g_text_fit(c, F_UI, R(x, r.y + 10, w + 2, 22), t, T.text, -1);
        if (nq > 1) { x -= 14; g_disc(c, (float)x + 5, (float)r.y + 21.5f, 4, ink(i)); }
        x -= 14;
    }
    struct rect g = R(r.x + 16, r.y + 44, r.w - 32 - (big ? 58 : 48), r.h - (big ? 80 : 60));
    float max = percent ? 100 : 10, sx = (float)g.w / (N - 1);
    for (int i = 0; i < nq && !percent; i++) for (int k = N - have; k < N; k++) max = MAX(max, hist[q[i].h][k]);
    max = max > 500 ? nice(max / 1024, 1) * 1024 : nice(max, 10);
    int lines = big ? 4 : 2;
    for (int i = 0; i <= lines; i++) {
        int y = g.y + g.h * i / lines;
        g_fill(c, R(g.x, y, g.w, 1), T.line);
        amount(t, sizeof t, max * (float)(lines - i) / (float)lines, percent);
        g_text_fit(c, F_SMALL, R(g.x + g.w + 8, y - 9, r.x + r.w - g.x - g.w - 16, 18), t, T.muted, -1);
    }
    if (big) { g_text_fit(c, F_SMALL, R(g.x, g.y + g.h + 8, 120, 18), "2 minutes ago", T.muted, -1); g_text_fit(c, F_SMALL, R(g.x + g.w - 120, g.y + g.h + 8, 120, 18), "Now", T.muted, 1); }
    if (have < 2) { g_text_fit(c, F_UI, g, "Measuring…", T.muted, 0); return; }
    #define PX(k) ((float)g.x + (float)(k) * sx)
    #define PY(v) ((float)(g.y + g.h) - MIN((v) / max, 1.f) * (float)g.h)
    struct rect old = c->clip;
    c->clip = r_and(old, R(g.x - 5, g.y - 5, g.w + 10, g.h + 6));
    for (int i = nq - 1; i >= 0; i--) {
        const float *v = hist[q[i].h];
        for (int pass = 0; pass < 2; pass++) {
            struct paint p = solid(pass ? ink(i) : ALPHA(ink(i), 26));
            path_new(0, 0, 1, 1);
            path_move(PX(N - have), pass ? PY(v[N - have]) : (float)(g.y + g.h));
            for (int k = N - have + pass; k < N; k++) path_line(PX(k), PY(v[k]));
            if (pass) g_stroke(c, 2, &p); else { path_line(PX(N - 1), (float)(g.y + g.h)); path_close(); g_path(c, &p); }
        }
    }
    int at = N - 1;
    bool hot = ui_hover(u, R((int)PX(N - have) - 5, g.y - 8, (int)((float)(have - 1) * sx) + 10, g.h + 16));
    if (hot) { at = CLAMP((int)((float)(u->mx - g.x) / sx + .5f), N - have, N - 1); g_fill(c, R((int)PX(at), g.y, 1, g.h), T.faint); }
    c->clip = old; /* the dots may stand on the edges */
    for (int i = nq - 1; i >= 0; i--) { float x = PX(at), y = PY(hist[q[i].h][at]); g_disc(c, x, y, 6, T.bg); g_disc(c, x, y, 4, ink(i)); }
    if (!hot) return;
    int w = nq > 1 ? 132 : 96, h = 26 + nq * 18; /* the values at the pointer */
    struct rect b = R((int)PX(at) + 12, CLAMP(u->my - h / 2, r.y + 4, r.y + r.h - h - 4), w, h);
    if (b.x + w > r.x + r.w - 4) b.x = (int)PX(at) - 12 - w;
    g_shadow(c, b, 10, 14, 3, T.dark ? 120 : 60);
    g_glass(c, b, 10, GLASS_MENU, T.dark);
    if (at == N - 1) strlcpy(t, "Now", sizeof t); else snprintf(t, sizeof t, "%d s ago", N - 1 - at);
    g_text_fit(c, F_SMALL, R(b.x + 11, b.y + 4, w - 20, 18), t, T.muted, -1);
    for (int i = 0; i < nq; i++) {
        amount(t, sizeof t, hist[q[i].h][at], percent);
        if (nq > 1) { g_disc(c, (float)b.x + 15, (float)b.y + 31.5f + (float)i * 18, 4, ink(i)); g_text_fit(c, F_SMALL, R(b.x + 25, b.y + 22 + i * 18, 50, 18), q[i].name, T.muted, -1); }
        g_text_fit(c, F_BOLD, R(b.x + 11, b.y + 22 + i * 18, w - 22, 18), t, T.text, nq > 1 ? 1 : -1);
    }
}
static const struct series s_cpu[] = {{"Used", H_CPU}}, s_mem[] = {{"Used", H_MEM}}, s_disk[] = {{"Read", H_READ}, {"Write", H_WRITE}}, s_net[] = {{"In", H_IN}, {"Out", H_OUT}};

/* ---- pages ---- */
static void overview(struct ui *u, struct rect v) {
    static const struct { const char *t; const struct series *q; int n, page; } g[] = {{"Processor", s_cpu, 1, CPU}, {"Memory", s_mem, 1, MEMORY}, {"Disk", s_disk, 2, DISK}, {"Network", s_net, 2, NETWORK}};
    int w = (v.w - 12) / 2, h = (v.h - 12) / 2;
    for (int i = 0; i < 4; i++) {
        struct rect r = R(v.x + i % 2 * (w + 12), v.y + i / 2 * (h + 12), w, h);
        graph(u, r, g[i].t, g[i].q, g[i].n, i < 2, false);
        if (ui_click(u, r)) { page = g[i].page; u->again = true; }
    }
}
struct fact { const char *k; char v[80]; };
static void facts(struct ui *u, struct rect r, const struct fact *f, int n) { /* two columns */
    int rows = (n + 1) / 2, cw = r.w / 2;
    ui_card(u, R(r.x, r.y, r.w, rows * 30 + 10));
    for (int i = 0; i < n; i++) {
        struct rect c = R(r.x + i / rows * cw + 16, r.y + 5 + i % rows * 30, cw - 32, 30);
        if (i % rows) g_fill(&u->c, R(c.x, c.y, c.w, 1), T.line);
        g_text_fit(&u->c, F_UI, R(c.x, c.y, c.w / 2, c.h), f[i].k, T.muted, -1);
        int kw = text_w(F_UI, f[i].k) + 12;
        g_text_fit(&u->c, F_UI, R(c.x + kw, c.y, c.w - kw, c.h), f[i].v, T.text, 1);
    }
}
/* One column per core: the load of the last second. */
static void cores(struct ui *u, struct rect r) {
    char t[24];
    ui_card(u, r);
    g_text_fit(&u->c, F_BOLD, R(r.x + 16, r.y + 8, r.w / 2, 22), "Cores", T.text, -1);
    int gap = ncores > 24 ? 2 : 6, w = (r.w - 32 + gap) / ncores - gap, h = r.h - 64, x = r.x + 16, y = r.y + 36;
    for (int i = 0; i < ncores; i++, x += w + gap) {
        int on = (int)(core_use[i] * (float)h / 100 + .5f);
        g_round(&u->c, R(x, y, w, h), MIN(4, w / 2), ALPHA(ink(0), 34));
        if (on > 0) g_round(&u->c, R(x, y + h - on, w, on), MIN(4, MIN(w, on) / 2), ink(0));
        snprintf(t, sizeof t, w >= 34 ? "%d%%" : "%d", (int)(core_use[i] + .5f));
        if (w >= 20) g_text_fit(&u->c, F_SMALL, R(x - 3, y + h + 3, w + 6, 18), t, T.muted, 0);
    }
}
#define SAY(i, key, ...) do { f[i].k = key; snprintf(f[i].v, sizeof f[i].v, __VA_ARGS__); } while (0)
static void detail(struct ui *u, struct rect v) {
    struct fact f[10];
    char a[24], b[24];
    int n = 0;
    u64 up = s.uptime_ns / 1000000000;
    if (page == CPU) {
        SAY(0, "Model", "%s", s.cpu); SAY(1, "Speed", "%u.%02u GHz", hw.cpu_mhz / 1000, hw.cpu_mhz % 1000 / 10); SAY(2, "Processors", (int)hw.cpus > ncores ? "%u, %d in use" : "%u", hw.cpus, ncores);
        SAY(3, "Processes", "%u", s.procs); SAY(4, "Threads", "%u", s.threads); SAY(5, "Task switches", "%d per second", (int)per_sec_ctx); SAY(6, "System calls", "%d per second", (int)per_sec_sys);
        SAY(7, "Running for", "%lu:%02lu:%02lu", (unsigned long)(up / 3600), (unsigned long)(up / 60 % 60), (unsigned long)(up % 60));
        n = 8;
    } else if (page == MEMORY) {
        format_size(a, sizeof a, s.mem_total); SAY(0, "Installed", "%s", a);
        format_size(a, sizeof a, s.mem_total - s.mem_free); SAY(1, "In use", "%s", a);
        format_size(a, sizeof a, s.mem_free); SAY(2, "Available", "%s", a);
        format_size(a, sizeof a, s.kheap_bytes); SAY(3, "Kernel heap", "%s", a);
        n = 4;
    } else if (page == DISK) {
        format_size(a, sizeof a, vol.blocks * vol.block_size); SAY(0, "Capacity", "%s", a);
        format_size(a, sizeof a, (vol.blocks - vol.free_blocks) * vol.block_size); SAY(1, "In use", "%s", a);
        format_size(a, sizeof a, vol.free_blocks * vol.block_size); SAY(2, "Available", "%s", a);
        SAY(3, "File system", "%s, journaled", vol.type);
        format_size(a, sizeof a, s.disk_reads * 512); SAY(4, "Read since start", "%s", a);
        format_size(a, sizeof a, s.disk_writes * 512); SAY(5, "Written since start", "%s", a);
        SAY(6, "Files", "%lu of %lu", (unsigned long)(vol.inodes - vol.free_inodes), (unsigned long)vol.inodes);
        format_size(a, sizeof a, (tmp.blocks - tmp.free_blocks) * tmp.block_size); format_size(b, sizeof b, tmp.blocks * tmp.block_size); SAY(7, "Temporary files", "%s of %s", a, b);
        n = 8;
    } else if (no_net) { SAY(0, "Adapter", "None found"); n = 1; }
    else {
        SAY(0, "Adapter", "%s, driver %s", net.name, net.driver); SAY(1, "State", "%s", !net.up ? "Cable unplugged" : net.configured ? "Connected" : "Waiting for an address");
        ip_str(a, net.ip); SAY(2, "IP address", "%s", net.configured ? a : "–"); ip_str(a, net.gateway); SAY(3, "Router", "%s", net.configured ? a : "–");
        format_size(a, sizeof a, net.rx_bytes); SAY(4, "Received", "%s", a); format_size(a, sizeof a, net.tx_bytes); SAY(5, "Sent", "%s", a);
        SAY(6, "Packets", "%lu in, %lu out", (unsigned long)net.rx_packets, (unsigned long)net.tx_packets); SAY(7, "Dropped", "%lu", (unsigned long)net.rx_dropped);
        n = 8;
    }
    int fh = (n + 1) / 2 * 30 + 10, ch = page == CPU && ncores > 1 ? 116 : 0, gh = MIN(v.h - fh - 12 - ch, 420);
    struct rect g = R(v.x, v.y, v.w, gh);
    if (ch) { cores(u, R(v.x, v.y + gh + 12, v.w, ch - 12)); v.y += ch; }
    if (page == CPU) graph(u, g, "Load", s_cpu, 1, true, true);
    if (page == MEMORY) graph(u, g, "Memory in use", s_mem, 1, true, true);
    if (page == DISK) graph(u, g, "Transfers", s_disk, 2, false, true);
    if (page == NETWORK) graph(u, g, "Traffic", s_net, 2, false, true);
    facts(u, R(v.x, v.y + gh + 12, v.w, fh), f, n);
}
static void processes(struct ui *u, struct rect v) {
    static const char *const head[] = {"Name", "CPU", "CPU Time", "Memory", "Threads", "PID", "User", "State"}, *const st[] = {"Running", "Ready", "Waiting", "Ended"};
    int w[8] = {0, 68, 88, 90, 68, 58, 84, 78}, x, first = 0;
    for (int i = 7; i > 0; i--) { int sum = 0; for (int k = 1; k < 8; k++) sum += w[k]; if (v.w - 28 - sum >= 150) break; first = i; w[i] = 0; } /* narrow windows drop columns */
    (void)first;
    w[0] = v.w - 28;
    for (int i = 1; i < 8; i++) w[0] -= w[i];
    ui_scroll(u, v, np * ROW + 12, &off);
    struct rect old = u->c.clip;
    u->c.clip = r_and(old, R(v.x, 0, v.w, v.y + v.h));
    bool found = false;
    int at = -1, step = u->focus ? 0 : u->key == KEY_DOWN ? 1 : u->key == KEY_UP ? -1 : 0;
    for (int i = 0; i < np; i++) if (ps[i].p.pid == sel_pid) at = i;
    if (step && np) { at = at < 0 ? 0 : CLAMP(at + step, 0, np - 1); sel_pid = ps[at].p.pid; off = CLAMP(off, (at + 1) * ROW + 12 - v.h, at * ROW); u->again = true; }
    for (int i = 0; i < np; i++) {
        struct rect r = R(v.x + 8, v.y + 4 + i * ROW - off, v.w - 22, ROW);
        const struct procinfo *q = &ps[i].p;
        bool sel = q->pid == sel_pid;
        char a[48];
        if (ui_hover(u, r_and(r, v)) && (u->pressed || u->right)) { sel_pid = q->pid; sel = true; u->focus = 0; if (u->right) ui_popup_open(u, "process"); u->again = true; }
        found |= sel;
        if (r.y + r.h < 0 || r.y > v.y + v.h) continue;
        u32 c0 = sel ? T.on_accent : T.text, c1 = sel ? 0xD0FFFFFF : T.muted;
        if (sel) g_round(&u->c, r, 7, T.accent);
        icon_draw(&u->c, ps[i].icon, (float)r.x + 7, (float)r.y + 4, 19);
        g_text_fit(&u->c, F_UI, R(r.x + 33, r.y, w[0] - 38, ROW), ps[i].name, c0, -1);
        x = r.x + w[0];
        for (int k = 1; k < 8; x += w[k++]) {
            if (!w[k]) continue;
            switch (k) {
            case 1: snprintf(a, sizeof a, "%d.%d%%", (int)ps[i].use, (int)(ps[i].use * 10) % 10); break;
            case 2: { u64 t = q->cpu_ns / 10000000; snprintf(a, sizeof a, "%lu:%02lu.%02lu", (unsigned long)(t / 6000), (unsigned long)(t / 100 % 60), (unsigned long)(t % 100)); break; }
            case 3: format_size(a, sizeof a, q->mem_bytes); break;
            case 4: snprintf(a, sizeof a, "%u", q->threads); break;
            case 5: snprintf(a, sizeof a, "%d", q->pid); break;
            case 6: { static struct account all[64]; static int n = -1; if (n < 0) n = accounts(all, 64); snprintf(a, sizeof a, "%s", q->uid ? "" : "system"); for (int j = 0; j < n; j++) if (all[j].uid == q->uid) strlcpy(a, all[j].name, sizeof a); break; }
            default: strlcpy(a, q->stopped ? "Paused" : st[MIN(q->state, 3u)], sizeof a);
            }
            g_text_fit(&u->c, F_UI, R(x + (k >= 6 ? 8 : 0), r.y, w[k] - (k >= 6 ? 8 : 10), ROW), a, k >= 6 ? c1 : c0, k >= 6 ? -1 : 1);
        }
    }
    if (!found) sel_pid = 0;
    u->c.clip = old;
    g_fill(&u->c, R(v.x, TOOL_H, v.w, 27), T.bg);
    x = v.x + 16;
    for (int k = 0; k < 8; x += w[k++]) {
        if (!w[k]) continue;
        struct rect h = R(x - (k ? 8 : 0), TOOL_H, w[k] - (k >= 6 || !k ? 0 : 10), 26);
        bool on = sort_by == k;
        g_text_fit(&u->c, F_SMALLB, R(h.x + (k >= 6 ? 16 : 0), h.y, h.w, h.h), head[k], on ? T.text : T.muted, k && k < 6 ? 1 : -1);
        if (on) sym_draw(&u->c, reverse ? "chevron.up" : "chevron.down", (float)(k ? h.x + h.w - text_w(F_SMALLB, head[k]) - 9 : h.x + text_w(F_SMALLB, head[k]) + 10), (float)h.y + 13, 11, T.muted);
        if (k < 6 && ui_click(u, h)) { reverse = on && !reverse; sort_by = k; sort(ps, (size_t)np, sizeof *ps, cmp); u->again = true; }
    }
    g_fill(&u->c, R(v.x + 8, TOOL_H + 26, v.w - 20, 1), T.line);
}
static const char *pci_class(const struct pciinfo *p, const char **icon) {
    *icon = "tile:controls:7C818C";
    switch (p->cls << 8 | p->sub) {
    case 0x0106: *icon = "tile:drive:7C818C"; return "SATA controller"; case 0x0101: *icon = "tile:drive:7C818C"; return "IDE controller"; case 0x0108: *icon = "tile:drive:7C818C"; return "NVMe controller";
    case 0x0200: *icon = "tile:network:2A8CFF"; return "Ethernet adapter"; case 0x0300: *icon = "tile:desktop:2A8CFF"; return "Graphics adapter";
    case 0x0600: *icon = "tile:cpu:7C818C"; return "Host bridge"; case 0x0601: *icon = "tile:cpu:7C818C"; return "ISA bridge"; case 0x0604: *icon = "tile:cpu:7C818C"; return "PCI bridge";
    case 0x0403: case 0x0401: *icon = "tile:speaker.2:2A8CFF"; return "Sound"; case 0x0C03: *icon = "tile:plug:7C818C"; return "USB controller"; case 0x0C05: return "System management bus";
    case 0x0980: *icon = "tile:keyboard:7C818C"; return "Pointing device"; case 0x0900: *icon = "tile:keyboard:7C818C"; return "Keyboard";
    }
    return p->cls == 9 ? "Input device" : p->cls == 6 ? "Bridge" : p->cls == 0xFF ? "Virtual device" : "Other device";
}
static void devices(struct ui *u, struct rect v) {
    static int o;
    char a[80];
    ui_scroll(u, R(v.x, v.y, v.w + 16, v.h), npci * 50 + 14, &o);
    struct rect old = u->c.clip;
    u->c.clip = r_and(old, R(v.x, 0, v.w, v.y + v.h));
    ui_card(u, R(v.x, v.y - o, v.w, npci * 50 + 6));
    for (int i = 0; i < npci; i++) {
        const char *icon, *name = pci_class(&pci[i], &icon), *drv = pci[i].driver;
        int y = v.y + 3 + i * 50 - o;
        if (i) g_fill(&u->c, R(v.x + 58, y, v.w - 74, 1), T.line);
        icon_draw(&u->c, icon, (float)v.x + 16, (float)y + 11, 29);
        g_text_fit(&u->c, F_MED, R(v.x + 58, y + 7, v.w - 220, 20), name, T.text, -1);
        snprintf(a, sizeof a, "Bus %02x:%02x.%x, identifier %04x:%04x", pci[i].bus, pci[i].dev, pci[i].fn, pci[i].vendor, pci[i].device);
        g_text_fit(&u->c, F_SMALL, R(v.x + 58, y + 25, v.w - 220, 18), a, T.muted, -1);
        if (*drv) g_disc(&u->c, (float)(v.x + v.w - 22 - text_w(F_UI, drv) - 11), (float)y + 25.5f, 3.5f, T.good);
        g_text_fit(&u->c, F_UI, R(v.x + v.w - 170, y, 154, 50), *drv ? drv : "Not used", *drv ? T.text : T.muted, 1);
    }
    u->c.clip = old;
}

/* ---- window ---- */
static void ask(void) { for (int i = 0; i < np; i++) if (ps[i].p.pid == sel_pid) { asking = sel_pid; strlcpy(ask_name, ps[i].name, sizeof ask_name); } }
static void frame(struct ui *u) {
    static const char *const btn[] = {"End Process", "Cancel"};
    char a[160];
    ui_menu(u, "File");
    if (ui_command(u, "Close Window", "Ctrl+W", 0)) app_quit();
    ui_edit_menu(u);
    ui_menu(u, "View");
    for (int i = 0; i < PAGES; i++) { snprintf(a, sizeof a, "Ctrl+%d", i + 1); if (ui_command(u, page_list[i].name, a, page == i ? CMD_ON : 0)) page = i; }
    ui_menu(u, "Process");
    if (ui_command(u, "End Process…", "Delete", page == PROCS && sel_pid > 1 ? 0 : CMD_OFF)) ask();
    if (ui_popup(u, "process")) { if (ui_command(u, "End Process…", NULL, sel_pid > 1 ? 0 : CMD_OFF)) ask(); ui_popup_end(u); }

    const char *title = page_list[page].name;
    struct rect v = R(LEFT + 8, TOOL_H + 4, u->w - LEFT - 24, u->h - TOOL_H - 20);
    if (page == OVERVIEW) overview(u, v);
    else if (page == PROCS) processes(u, R(LEFT, TOOL_H + 27, u->w - LEFT, u->h - TOOL_H - 27 - 30));
    else if (page == DEVICES) devices(u, v);
    else detail(u, v);
    ui_toolbar(u, R(LEFT - 8, 0, u->w - LEFT + 8, TOOL_H + (page == PROCS ? 0 : 4)));
    int r = u->w - 12;
    if (page == PROCS) {
        r -= 170;
        if (ui_search(u, R(r, 11, 170, 34), query, sizeof query, "Search") == 1) { off = 0; sample(); }
        r -= 44;
        ui_capsule(u, R(r, 11, 34, 34));
        if (ui_tool(u, R(r, 11, 34, 34), "xmark", false, sel_pid > 1)) ask();
        u64 up = s.uptime_ns / 1000000000;
        snprintf(a, sizeof a, "%u processes, %u threads", s.procs, s.threads);
        char b[64];
        snprintf(b, sizeof b, "Running for %lu:%02lu:%02lu", (unsigned long)(up / 3600), (unsigned long)(up / 60 % 60), (unsigned long)(up % 60));
        ui_status(u, R(LEFT, u->h - 30, u->w - LEFT, 30), a, b);
    }
    g_text_fit(&u->c, F_TITLE, R(LEFT + 10, 11, r - LEFT - 20, 34), title, u->focused ? T.text : T.muted, -1);
    struct rect sb = ui_sidebar(u, SIDE);
    ui_heading(u, sb.x + 10, sb.y + 3, "This Computer");
    for (int i = 0; i < PAGES; i++) if (ui_side_item(u, R(sb.x, sb.y + 22 + i * 30, sb.w, 29), page_list[i].sym, page_list[i].name, page == i)) { page = i; u->again = true; }
    if (!asking) return;
    snprintf(a, sizeof a, "“%s” (%d) is stopped at once. Changes it has not saved are lost.", ask_name, asking);
    int k = ui_dialog(u, "monitor", "Do you want to end this process?", a, btn, 2);
    if (k == 0) { int e = kill(asking); char id[12], *arg[] = {"/bin/kill", id, NULL}; snprintf(id, sizeof id, "%d", asking); if (e == -EPERM) admin_start("“System Monitor” wants to end a process that belongs to somebody else.", arg, NULL); else if (e) notify("The process was not ended", error_text(e)); sample(); }
    if (k >= 0) asking = 0;
}
/* ---- widgets ---- */
static void load_widget(struct ui *u) {
    char t[24];
    struct rect g = R(18, 50, u->w - 36, u->h - 72);
    widget_ground(u, 0);
    g_text_fit(&u->c, F_BOLD, R(18, 14, 200, 20), "Processor", T.text, -1);
    amount(t, sizeof t, hist[H_CPU][N - 1], true);
    g_text_fit(&u->c, F_TITLE, R(u->w - 118, 11, 100, 26), t, ink(0), 1);
    for (int i = 0; i < 3; i++) g_fill(&u->c, R(g.x, g.y + g.h * i / 2, g.w, 1), T.line);
    if (have > 1) for (int pass = 0; pass < 2; pass++) {
        struct paint p = solid(pass ? ink(0) : ALPHA(ink(0), 40));
        path_new(0, 0, 1, 1);
        for (int k = N - have; k < N; k++) { float x = (float)g.x + (float)(k * g.w) / (N - 1), y = (float)(g.y + g.h) - hist[H_CPU][k] / 100 * (float)g.h; if (k == N - have) path_move(x, y); else path_line(x, y); }
        if (pass) { g_stroke(&u->c, 2, &p); continue; }
        path_line((float)(g.x + g.w), (float)(g.y + g.h)); path_line((float)g.x + (float)((N - have) * g.w) / (N - 1), (float)(g.y + g.h)); path_close();
        g_path(&u->c, &p);
    }
    if (ui_click(u, R(0, 0, u->w, u->h))) widget_open("Processor");
}
static void busy_widget(struct ui *u) {
    char t[24];
    int y = 40, k = 0;
    widget_ground(u, 0);
    g_text_fit(&u->c, F_BOLD, R(18, 13, 120, 20), "Busy", T.text, -1);
    for (int i = 0; i < np && k < 4; i++) {
        if (!strcmp(ps[i].p.name, "idle") || ps[i].use < .5f) continue;
        icon_draw(&u->c, ps[i].icon, 16, (float)y + 2, 20);
        g_text_fit(&u->c, F_SMALL, R(42, y, 66, 24), ps[i].name, T.text, -1);
        amount(t, sizeof t, ps[i].use, true);
        g_text_fit(&u->c, F_SMALL, R(u->w - 58, y, 42, 24), t, T.muted, 1);
        y += 27; k++;
    }
    if (!k) g_text_fit(&u->c, F_UI, R(12, 50, u->w - 24, 60), nprev ? "Nothing to do" : "Measuring…", T.muted, 0);
    if (ui_click(u, R(0, 0, u->w, u->h))) widget_open("Processes");
}

int main(int argc, char **argv) {
    static const struct widget widgets[] = {{"load", load_widget, sample, 1000}, {"busy", busy_widget, sample, 2000}};
    int shown = widget_run(widgets, 2, argc, argv);
    if (shown >= 0) return shown;
    static struct app a = {.title = "System Monitor", .icon = "monitor", .w = 940, .h = 560, .min_w = 600, .min_h = 400, .frame = frame, .tick = sample, .tick_ms = 1000};
    npci = MAX(0, (int)SC(pcilist, pci, 64));
    SC(hwinfo, &hw);
    if (argc > 1) for (int i = 0; i < PAGES; i++) if (!strcasecmp(argv[1], page_list[i].name)) page = i;
    app_prepare(&a);
    sample();
    return app_run(&a);
}
