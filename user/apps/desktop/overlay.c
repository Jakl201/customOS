/* Panels above the windows: applications and search, control centre, status popovers, calendar and notifications, switcher, dialogs. */
#include "desktop.h"

struct netinfo net;
struct audioinfo snd;
static struct panel apps_p, pop_p, note_p[4], hud_p, sw_p, ask_p;
static int pop_id, closed_id;           /* which popover is (or was last) open */
static u64 closed_at;
static bool dnd;

/* ---- shared pieces ---- */
static u32 hover_col(void) { return T.dark ? 0x22FFFFFF : 0x14000000; }
static bool row(struct ui *u, int y, const char *sym, const char *label) { /* a line of a popover that can be clicked */
    struct rect r = R(8, y, u->w - 16, 30);
    bool h = ui_hover(u, r), hit = ui_click(u, r);
    if (h) g_round(&u->c, r, 9, hover_col());
    if (sym) sym_draw(&u->c, sym, 25, (float)y + 15, 17, T.text);
    g_text_fit(&u->c, F_UI, R(sym ? 42 : 18, y, u->w - 60, 30), label, T.text, -1);
    return hit;
}
static void rule(struct ui *u, int y) { g_fill(&u->c, R(18, y, u->w - 36, 1), T.line); }
static void badge(struct ui *u, float cx, float cy, float r, const char *sym, bool on) {
    g_disc(&u->c, cx, cy, r, on ? T.accent : T.dark ? 0x2EFFFFFF : 0x1C000000);
    sym_draw(&u->c, sym, cx, cy, r * 1.06f, on ? 0xFFFFFFFF : T.text);
}

/* ---- applications and search ---- */
#define AW 680
#define AH 556 /* the recent ones and three full rows */
static char query[64];
static int cat, sel = -1, scroll, ncats;
static bool as_list, apps_fresh;
static const char *cats[12];
static struct { char path[PATH_MAX]; u32 type; } found[8];
static int nfound;
static u64 apps_closed;

static bool matches(const char *text, const char *q) {
    size_t n = strlen(q);
    for (; *text; text++) if (!strncasecmp(text, q, n)) return true;
    return !n;
}
static void search_files(const char *dir, int depth) {
    static int seen;
    struct dirent *l;
    if (!depth) { nfound = 0; seen = 0; }
    int k = dir_list(dir, &l, false);
    for (int i = 0; i < k && nfound < (int)ARRAY_LEN(found) && seen < 4000; i++, seen++) {
        char p[PATH_MAX];
        path_join(p, sizeof p, dir, l[i].name);
        if (matches(l[i].name, query)) { strlcpy(found[nfound].path, p, PATH_MAX); found[nfound++].type = l[i].type; }
        if (l[i].type == FT_DIR && depth < 6) search_files(p, depth + 1);
    }
    if (k >= 0) free(l);
}
static int by_name(const void *a, const void *b) { return strcasecmp(apps[*(const int *)a].name, apps[*(const int *)b].name); }
static int list_apps(int *out) {
    int k = 0;
    for (int i = 0; i < napps; i++) if (*query ? matches(apps[i].name, query) || matches(apps[i].group, query) || matches(apps[i].desc, query) : !cat || !strcmp(apps[i].group, cats[cat])) out[k++] = i;
    sort(out, (size_t)k, sizeof *out, by_name);
    return k;
}
static int recent(int *out) {
    char s[256] = "";
    int k = 0;
    config_get("recent", s, sizeof s);
    for (char *p = s, *e; p && *p && k < 5; p = e) {
        if ((e = strchr(p, ','))) *e++ = 0;
        for (int i = 0; i < napps; i++) if (!strcmp(apps[i].icon, p)) out[k++] = i;
    }
    for (int i = 0; i < napps && k < 5; i++) { bool dup = false; for (int j = 0; j < k; j++) dup |= out[j] == i; if (!dup) out[k++] = i; }
    return k;
}
static void open_app(int i) { panel_close(&apps_p); launch(apps[i].exec, NULL); }
static void open_file(int i) { panel_close(&apps_p); open_path(found[i].path); }
static void apps_pick(const char *l) {
    if (!strcmp(l, "As Grid") || !strcmp(l, "As List")) { as_list = l[3] == 'L'; setting_store("applist", as_list); scroll = 0; apps_p.dirty = true; }
    else { panel_close(&apps_p); launch("/apps/files", "/apps"); }
}
static void app_cell(struct ui *u, struct rect r, int i, bool on) {
    if (on || ui_hover(u, r)) g_round(&u->c, r_inset(r, 4), 16, on ? (T.dark ? 0x30FFFFFF : 0x1E000000) : hover_col());
    icon_draw(&u->c, apps[i].icon, (float)(r.x + (r.w - 60) / 2), (float)r.y + 11, 60);
    g_text_fit(&u->c, F_UI, R(r.x + 2, r.y + 76, r.w - 4, 18), apps[i].name, T.text, 0);
    if (ui_click(u, r)) open_app(i);
}
static void apps_frame(struct ui *u) {
    int ix[MAX_APPS], rc[8], k = list_apps(ix), nr = *query || cat || as_list ? 0 : recent(rc), total = k + nfound, cols = as_list || *query ? 1 : 5;
    ui_glass(u, R(0, 0, u->w, u->h), 28, GLASS_PANEL);
    if (*query) cols = 5;
    if (!*query) nfound = 0, total = k;
    int e_ = u->key;
    if (e_ == KEY_DOWN || e_ == KEY_UP || e_ == KEY_LEFT || e_ == KEY_RIGHT || e_ == KEY_ENTER || e_ == KEY_KPENTER || e_ == KEY_ESC) {
        int step = as_list ? 1 : cols;
        if (e_ == KEY_ESC) { if (*query) { query[0] = 0; sel = -1; ui_focus(u, query); u->again = true; } else panel_close(&apps_p); }
        else if (e_ == KEY_ENTER || e_ == KEY_KPENTER) { int s = MAX(sel, 0); if (s < k) open_app(ix[s]); else if (s < total) open_file(s - k); }
        else if (sel < 0) sel = 0;
        else if (sel >= k) sel += e_ == KEY_DOWN || e_ == KEY_RIGHT ? 1 : -1; /* the files are a list */
        else if (e_ == KEY_DOWN) sel = sel + step < k ? sel + step : nfound ? k : k - 1;
        else sel += e_ == KEY_UP ? -step : e_ == KEY_LEFT ? -1 : 1;
        sel = CLAMP(sel, 0, MAX(total - 1, 0));
        u->key = u->ch = 0;
        apps_fresh = true; /* bring the selection into view */
    }
    if (!u->focus) ui_focus(u, query);
    sym_draw(&u->c, "search", 35, 35, 22, T.text);
    int ch = ui_line(u, R(60, 16, u->w - 128, 38), FT(REGULAR, 215), query, sizeof query, "Applications");
    if (ch == 1) { sel = *query ? 0 : -1; scroll = 0; if (*query) search_files("/home", 0); else nfound = 0; u->again = true; }
    if (ui_tool(u, R(u->w - 54, 17, 36, 36), "ellipsis", false, true)) {
        char s[128];
        snprintf(s, sizeof s, "1I%dAs Grid\t\n1I%dAs List\t\n1-0\t\n1I0Open Applications Folder\t\n", as_list ? 0 : CMD_ON, as_list ? CMD_ON : 0);
        menu_popup(s, apps_p.l.r.x + u->w - 54, apps_p.l.r.y + 56, NULL, apps_pick);
    }
    int y = 66;
    if (!*query) {
        int x = 20;
        for (int i = 0; i < ncats; i++) {
            struct rect r = R(x, y, text_w(F_MED, cats[i]) + 28, 28);
            bool h = ui_hover(u, r);
            g_round(&u->c, r, 14, cat == i ? (T.dark ? 0x4CFFFFFF : 0x2C000000) : h ? T.hover : T.fill);
            g_text_fit(&u->c, F_MED, r, cats[i], T.text, 0);
            if (ui_click(u, r)) { cat = i; sel = -1; scroll = 0; u->again = true; }
            x += r.w + 8;
        }
        y += 40;
    }
    /* the scrolling part */
    struct rect view = R(0, y, u->w, u->h - y - 6), old = u->c.clip;
    int cw = (u->w - 40) / 5, ch_ = 104, rows = (k + 4) / 5, lh = 40;
    int content = as_list && !*query ? k * lh + 8 : (nr ? ch_ + 17 : 0) + rows * ch_ + 8 + (nfound ? 34 + nfound * 36 : 0);
    if (apps_fresh && sel >= 0) { /* keep the selected entry visible */
        int top = sel < k ? as_list && !*query ? sel * lh : (nr ? ch_ + 17 : 0) + sel / 5 * ch_ : rows * ch_ + 34 + (sel - k) * 36, h = sel < k && !as_list ? ch_ : lh;
        if (top < scroll) scroll = top;
        if (top + h > scroll + view.h) scroll = top + h - view.h;
        apps_fresh = false;
    }
    ui_scroll(u, view, content, &scroll);
    u->c.clip = r_and(old, view);
    u->live = r_and(u->live, view);
    int yy = y - scroll;
    if (nr) {
        for (int i = 0; i < nr; i++) app_cell(u, R(20 + i * cw, yy, cw, ch_), rc[i], false);
        yy += ch_ + 8;
        rule(u, yy);
        yy += 9;
    }
    if (as_list && !*query) for (int i = 0; i < k; i++, yy += lh) {
        struct rect r = R(14, yy, u->w - 28, lh);
        if (sel == i || ui_hover(u, r)) g_round(&u->c, r_inset(r, 1), 10, sel == i ? T.fill : hover_col());
        icon_draw(&u->c, apps[ix[i]].icon, (float)r.x + 10, (float)yy + 5, 30);
        g_text_fit(&u->c, F_MED, R(r.x + 52, yy, 160, lh), apps[ix[i]].name, T.text, -1);
        g_text_fit(&u->c, F_UI, R(r.x + 212, yy, r.w - 228, lh), apps[ix[i]].desc, T.muted, -1);
        if (ui_click(u, r)) open_app(ix[i]);
    } else {
        for (int i = 0; i < k; i++) app_cell(u, R(20 + i % 5 * cw, yy + i / 5 * ch_, cw, ch_), ix[i], sel == i);
        yy += rows * ch_;
    }
    if (nfound) {
        g_text(&u->c, F_SMALLB, 28, yy + 10, "Files", T.muted);
        yy += 32;
        for (int i = 0; i < nfound; i++, yy += 36) {
            struct rect r = R(14, yy, u->w - 28, 36);
            char dir[PATH_MAX];
            if (sel == k + i || ui_hover(u, r)) g_round(&u->c, r_inset(r, 1), 10, sel == k + i ? T.fill : hover_col());
            icon_draw(&u->c, file_icon(found[i].path, found[i].type), (float)r.x + 12, (float)yy + 6, 24);
            g_text_fit(&u->c, F_MED, R(r.x + 48, yy, 260, 36), path_base(found[i].path), T.text, -1);
            strlcpy(dir, found[i].path, sizeof dir);
            *strrchr(dir, '/') = 0;
            g_text_fit(&u->c, F_UI, R(r.x + 316, yy, r.w - 330, 36), dir, T.muted, 1);
            if (ui_click(u, r)) open_file(i);
        }
    }
    if (!total) g_text_fit(&u->c, F_TITLE, R(0, u->h / 2 - 20, u->w, 40), "Nothing found", T.muted, 0);
    u->c.clip = old;
    u->live = R(0, 0, u->w, u->h);
}
void apps_toggle(void) {
    if (panel_shown(&apps_p)) { panel_close(&apps_p); return; }
    if (clock_ms() - apps_closed < 60) return; /* the click that opened it has just closed it */
    overlays_close();
    query[0] = 0;
    cat = nfound = scroll = 0;
    sel = -1;
    apps_p.u.focus = 0;
    panel_open(&apps_p, R((scr.w - AW) / 2, MAX(BAR_H + 10, (scr.h - AH) / 2 - 30), AW, MIN(AH, scr.h - BAR_H - 100)), .5f, .6f);
}

/* ---- popovers of the menu bar ---- */
static void head(struct ui *u, const char *t, const char *right) {
    g_text_fit(&u->c, F_BOLD, R(18, 10, 160, 24), t, T.text, -1);
    if (right) g_text_fit(&u->c, F_UI, R(100, 10, u->w - 118, 24), right, T.muted, 1);
}
static bool volume_slider(struct ui *u, struct rect r) {
    int v = snd.muted ? 0 : (int)snd.volume;
    if (!ui_slider(u, r, &v, 100)) return false;
    SC(audio, AUDIO_VOLUME, v);
    if (snd.muted) SC(audio, AUDIO_MUTE, 0);
    SC(audio, AUDIO_INFO, &snd);
    setting_store("volume", (int)snd.volume);
    bar_changed();
    return true;
}
static void volume_frame(struct ui *u) {
    head(u, "Sound", snd.present ? snd.muted ? "Muted" : NULL : NULL);
    if (snd.present) {
        struct rect l = R(12, 40, 28, 26);
        sym_draw(&u->c, snd.muted ? "speaker.0" : "speaker.1", 27, 53, 17, T.text);
        if (ui_click(u, l)) volume_change(0, true);
        volume_slider(u, R(46, 41, u->w - 92, 24));
        sym_draw(&u->c, "speaker.3", (float)u->w - 27, 53, 17, T.text);
    } else g_text_fit(&u->c, F_UI, R(18, 40, u->w - 36, 26), "No sound device was found.", T.muted, -1);
    rule(u, 78);
    g_text(&u->c, F_SMALLB, 18, 88, "Output", T.muted);
    badge(u, 32, 122, 13, "speaker.2", snd.present);
    g_text_fit(&u->c, F_UI, R(54, 108, u->w - 90, 28), snd.present ? snd.device : "None", T.text, -1);
    if (snd.present) sym_draw(&u->c, "check", (float)u->w - 26, 122, 15, T.text);
    rule(u, 146);
    if (row(u, 153, NULL, "Sound Settings…")) { overlays_close(); launch("/apps/settings", "sound"); }
}
static void network_frame(struct ui *u) {
    char s[5][48] = {"–", "–", "–"};
    static const char *const n[] = {"IP Address", "Router", "DNS Server", "Received", "Sent"};
    head(u, "Network", NULL);
    badge(u, 34, 56, 16, net.configured ? "network" : "network.off", net.configured);
    g_text(&u->c, F_MED, 62, 40, "Wired Connection", T.text);
    g_text(&u->c, F_SMALL, 62, 58, net.configured ? "Connected" : net.up ? "Waiting for an address" : "No connection", T.muted);
    if (net.configured) { ip_str(s[0], net.ip); ip_str(s[1], net.gateway); ip_str(s[2], net.dns); }
    format_size(s[3], sizeof s[3], net.rx_bytes);
    format_size(s[4], sizeof s[4], net.tx_bytes);
    rule(u, 86);
    for (int i = 0; i < 5; i++) { g_text(&u->c, F_UI, 18, 96 + i * 23, n[i], T.muted); g_text_fit(&u->c, F_UI, R(100, 94 + i * 23, u->w - 118, 20), s[i], T.text, 1); }
    rule(u, 216);
    if (row(u, 223, NULL, "Network Settings…")) { overlays_close(); launch("/apps/settings", "network"); }
}
struct wifiview air;
#define WIFI_ROWS 8
void wifi_tick(void) { if (wifi_look(&air, false) && panel_shown(&pop_p) && (pop_id == ST_WIFI || pop_id == ST_CONTROL)) pop_p.dirty = true; }
static void wifi_frame(struct ui *u) {
    bool on = air.s.state != WIFI_OFF;
    char t[64];
    head(u, "Wi-Fi", NULL);
    if (ui_switch(u, R(u->w - 78, 6, 60, 32), &on) && air.s.why != WIFI_SWITCH) { wifi_ask(on ? WIFID_ON : WIFID_OFF, NULL, 0, NULL, NULL); u->again = true; }
    rule(u, 42);
    if (air.s.state == WIFI_OFF || !air.n) {
        const char *say = air.s.state == WIFI_OFF ? air.s.why ? wifi_error((int)air.s.why) : "Wi-Fi is off." : air.s.scanning ? "Searching…" : "No network was found.";
        ui_text(u, F_UI, R(18, 54, u->w - 36, 0), say, T.muted, true);
    }
    for (int i = 0, y = 48; i < MIN(air.n, WIFI_ROWS); i++, y += 30) {
        const struct wifinet *w = &air.net[i];
        struct rect r = R(8, y, u->w - 16, 30);
        bool used = w->used && air.s.state == WIFI_JOINED, trying = air.s.state == WIFI_JOINING && !strcmp(air.s.ssid, w->ssid), possible = w->security <= WIFI_WPA2;
        if (possible && ui_hover(u, r)) g_round(&u->c, r, 9, hover_col());
        wifi_name(t, w->ssid);
        badge(u, 29, (float)y + 15, 11, wifi_symbol(w->signal), used);
        g_text_fit(&u->c, F_UI, R(48, y, u->w - 90 - (trying ? 78 : 0), 30), t, possible ? T.text : T.muted, -1);
        if (trying) g_text_fit(&u->c, F_SMALL, R(u->w - 118, y, 78, 30), "Connecting…", T.muted, 1);
        if (w->security) sym_draw(&u->c, "lock", (float)u->w - 26, (float)y + 15, 13, T.muted);
        if (!possible || used || !ui_click(u, r)) continue;
        if (!w->security || wifi_known(&air, w->ssid)) { wifi_ask(WIFID_JOIN, w->ssid, w->security, NULL, NULL); wifi_look(&air, false); u->again = true; }
        else { char a[48]; snprintf(a, sizeof a, "wifi:%s", w->ssid); overlays_close(); launch("/apps/settings", a); return; }
    }
    rule(u, u->h - 45);
    if (row(u, u->h - 38, NULL, "Wi-Fi Settings…")) { overlays_close(); launch("/apps/settings", "network"); }
}
static void power_frame(struct ui *u) {
    static struct hwinfo hw;
    if (!hw.cpus) SC(hwinfo, &hw);
    head(u, "Power", NULL);
    badge(u, 34, 56, 16, hw.battery ? "battery" : "plug", true);
    g_text(&u->c, F_MED, 62, 40, hw.battery ? "Battery" : "Power Adapter", T.text);
    g_text(&u->c, F_SMALL, 62, 58, hw.battery ? "Charge level not available" : "This computer has no battery", T.muted);
    rule(u, 86);
    if (row(u, 93, NULL, "System Monitor…")) { overlays_close(); launch("/apps/monitor", NULL); }
    if (row(u, 123, NULL, "Restart…")) { overlays_close(); server_command("Xevyron OS", "Restart…"); }
    if (row(u, 153, NULL, "Shut Down…")) { overlays_close(); server_command("Xevyron OS", "Shut Down…"); }
}

/* Control centre: separate sheets of glass, each with one function. */
static bool tile(struct ui *u, struct rect r, const char *sym, const char *title, const char *sub, bool on) {
    ui_glass(u, r, r.h / 2, GLASS_PANEL);
    bool hit = ui_click(u, r);
    if (ui_hover(u, r)) g_round(&u->c, r, r.h / 2, T.dark ? 0x12FFFFFF : 0x0C000000);
    badge(u, (float)r.x + 31, (float)r.y + (float)r.h / 2, 18, sym, on);
    g_text_fit(&u->c, F_BOLD, R(r.x + 58, r.y + 13, r.w - 66, 18), title, T.text, -1);
    g_text_fit(&u->c, F_SMALL, R(r.x + 58, r.y + 31, r.w - 66, 16), sub, T.muted, -1);
    return hit;
}
static void strip(struct ui *u, struct rect r, const char *title) { ui_glass(u, r, 24, GLASS_PANEL); g_text(&u->c, F_BOLD, r.x + 18, r.y + 11, title, T.text); }
static void control_frame(struct ui *u) {
    char ip[24] = "Not connected";
    int w = (u->w - 10) / 2;
    if (net.configured) ip_str(ip, net.ip);
    if (air.there && (net.wireless || !net.up)) {
        char t[64];
        bool on = air.s.state != WIFI_OFF;
        wifi_name(t, air.s.ssid);
        if (tile(u, R(0, 0, w, 62), on ? "wifi" : "wifi.off", "Wi-Fi", air.s.state >= WIFI_JOINING ? t : on ? "Not connected" : "Off", on) && air.s.why != WIFI_SWITCH) { wifi_ask(on ? WIFID_OFF : WIFID_ON, NULL, 0, NULL, NULL); wifi_look(&air, false); u->again = true; }
    } else if (tile(u, R(0, 0, w, 62), net.configured ? "network" : "network.off", "Network", ip, net.configured)) { overlays_close(); launch("/apps/settings", "network"); return; }
    if (tile(u, R(w + 10, 0, w, 62), "moon", "Dark Mode", T.dark ? "On" : "Off", T.dark)) { appearance(!T.dark); return; }
    if (tile(u, R(0, 72, w, 62), "sun", "Night Light", night_on() ? "On" : "Off", night_on())) night_set(!night_on());
    if (tile(u, R(w + 10, 72, w, 62), "bell", "Do Not Disturb", dnd ? "On" : "Off", dnd)) { dnd = !dnd; setting_store("dnd", dnd); }
    int b = brightness() - 20;
    strip(u, R(0, 144, u->w, 72), "Display");
    sym_draw(&u->c, "sun", 28, 193, 14, T.muted);
    if (ui_slider(u, R(46, 181, u->w - 92, 24), &b, 80)) brightness_set(b + 20);
    sym_draw(&u->c, "sun", (float)u->w - 28, 193, 19, T.text);
    strip(u, R(0, 226, u->w, 72), "Sound");
    sym_draw(&u->c, snd.muted ? "speaker.0" : "speaker.1", 28, 275, 17, T.text);
    if (snd.present) {
        if (ui_click(u, R(12, 262, 30, 26))) volume_change(0, true);
        volume_slider(u, R(46, 263, u->w - 92, 24));
        sym_draw(&u->c, "speaker.3", (float)u->w - 28, 275, 17, T.text);
    } else g_text_fit(&u->c, F_UI, R(46, 263, u->w - 60, 24), "No sound device", T.muted, -1);
    static const char *const s[] = {"photo", "terminal", "gear", "power"}, *const tips[] = {"Screenshot", "Terminal", "Settings", "Shut Down"};
    int bw = (u->w - 30) / 4;
    for (int i = 0; i < 4; i++) {
        struct rect r = R(i * (bw + 10), 308, bw, 60);
        ui_glass(u, r, 22, GLASS_PANEL);
        if (ui_hover(u, r)) g_round(&u->c, r, 22, hover_col());
        sym_draw(&u->c, s[i], (float)r.x + (float)bw / 2, (float)r.y + 22, 20, T.text);
        g_text_fit(&u->c, F_SMALL, R(r.x, r.y + 37, bw, 14), tips[i], T.muted, 0);
        if (!ui_click(u, r)) continue;
        overlays_close();
        if (i == 0) screenshot(); else if (i == 3) server_command("Xevyron OS", "Shut Down…"); else launch(i == 1 ? "/apps/terminal" : "/apps/settings", NULL);
    }
}

/* Calendar and notifications. */
static struct note { char icon[48], title[64], body[200], when[8]; u64 born; } hist[5];
static int nhist, cal_off;
static void clock_frame(struct ui *u) {
    static const char *const mon[] = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"}, *const wd[] = {"M", "T", "W", "T", "F", "S", "S"};
    struct date m;
    time_split(time_now() + timezone_offset(), &m);
    int y = m.year, mo = m.mon - 1 + cal_off;
    y += mo >= 0 ? mo / 12 : -((11 - mo) / 12);
    mo = ((mo % 12) + 12) % 12;
    static const u8 len[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int days = len[mo] + (mo == 1 && ((y % 4 == 0 && y % 100) || y % 400 == 0));
    int yy = y - (mo < 2), first = (yy + yy / 4 - yy / 100 + yy / 400 + "bed=pen+mad."[mo] + 1) % 7; /* weekday of the 1st, 0 = Sunday */
    first = (first + 6) % 7; /* weeks start on Monday */
    int rows = (first + days + 6) / 7, h = 76 + rows * 32 + 12, cw = (u->w - 28) / 7;
    char t[48];
    ui_glass(u, R(0, 0, u->w, h), 24, GLASS_PANEL);
    snprintf(t, sizeof t, "%s %d", mon[mo], y);
    g_text_fit(&u->c, F_TITLE, R(22, 12, 200, 30), t, T.text, -1);
    if (ui_tool(u, R(u->w - 104, 11, 32, 32), "chevron.left", false, true)) { cal_off--; u->again = true; }
    if (ui_tool(u, R(u->w - 74, 11, 32, 32), "chevron.right", false, true)) { cal_off++; u->again = true; }
    if (cal_off && ui_tool(u, R(u->w - 44, 11, 32, 32), "undo", false, true)) { cal_off = 0; u->again = true; }
    for (int i = 0; i < 7; i++) g_text_fit(&u->c, F_SMALLB, R(14 + i * cw, 48, cw, 20), wd[i], T.muted, 0);
    for (int d = 1; d <= days; d++) {
        int c = first + d - 1;
        struct rect r = R(14 + c % 7 * cw, 72 + c / 7 * 32, cw, 32);
        bool today = !cal_off && d == m.day;
        if (today) g_disc(&u->c, (float)r.x + (float)cw / 2, (float)r.y + 16, 14, T.accent);
        snprintf(t, sizeof t, "%d", d);
        g_text_fit(&u->c, today ? F_BOLD : F_UI, r, t, today ? T.on_accent : c % 7 > 4 ? T.muted : T.text, 0);
    }
    int p = h + 10;
    if (!nhist) { ui_glass(u, R(0, p, u->w, 46), 23, GLASS_PANEL); g_text_fit(&u->c, F_UI, R(0, p, u->w, 46), "No notifications", T.muted, 0); return; }
    for (int i = nhist - 1; i >= 0; i--, p += 76) {
        struct rect r = R(0, p, u->w, 68), x = R(u->w - 34, p + 8, 24, 24);
        ui_glass(u, r, 20, GLASS_PANEL);
        icon_draw(&u->c, hist[i].icon, 14, (float)p + 15, 38);
        g_text_fit(&u->c, F_BOLD, R(64, p + 12, u->w - 150, 20), hist[i].title, T.text, -1);
        g_text_fit(&u->c, F_UI, R(64, p + 33, u->w - 80, 20), hist[i].body, T.muted, -1);
        if (!ui_hover(u, r)) { g_text_fit(&u->c, F_SMALL, R(u->w - 74, p + 12, 58, 20), hist[i].when, T.muted, 1); continue; }
        sym_draw(&u->c, "xmark", (float)x.x + 12, (float)x.y + 12, 13, T.muted);
        if (ui_click(u, x)) { memmove(hist + i, hist + i + 1, sizeof *hist * (size_t)(--nhist - i)); u->again = true; return; }
    }
}
static void pop_frame(struct ui *u) {
    if (pop_id != ST_CONTROL && pop_id != ST_CLOCK) ui_glass(u, R(0, 0, u->w, u->h), 20, GLASS_PANEL);
    switch (pop_id) {
    case ST_VOLUME: volume_frame(u); break;
    case ST_NETWORK: network_frame(u); break;
    case ST_WIFI: wifi_frame(u); break;
    case ST_POWER: power_frame(u); break;
    case ST_CONTROL: control_frame(u); break;
    case ST_CLOCK: clock_frame(u); break;
    }
}
int status_open(void) { return panel_shown(&pop_p) ? pop_id : panel_shown(&apps_p) ? ST_SEARCH : ST_NONE; }
static void notes_away(void);
void status_toggle(int which, int x) {
    static const struct { int w, h; } size[] = {[ST_VOLUME] = {290, 191}, [ST_POWER] = {270, 191}, [ST_NETWORK] = {290, 261}, [ST_WIFI] = {290, 0}, [ST_CONTROL] = {346, 368}, [ST_CLOCK] = {330, 700}};
    if (which == ST_SEARCH) { apps_toggle(); return; }
    bool again = which == closed_id && clock_ms() - closed_at < 60;
    overlays_close();
    if (again) return; /* this click has just closed it */
    pop_id = which;
    cal_off = 0;
    if (which == ST_WIFI) wifi_look(&air, true);
    int w = size[which].w, h = MIN(which == ST_WIFI ? 48 + CLAMP(air.n + 2, 4, WIFI_ROWS) * 30 + 51 : size[which].h, scr.h - BAR_H - 90), left = CLAMP(x - w / 2, 8, scr.w - w - 8);
    if (which == ST_CONTROL || which == ST_CLOCK) left = scr.w - w - 10;
    notes_away();
    panel_open(&pop_p, R(left, BAR_H + 7, w, h), CLAMP((float)(x - left) / (float)w, 0.f, 1.f), 0);
    bar_changed();
}
bool overlays_open(void) { return panel_shown(&apps_p) || panel_shown(&pop_p); }
bool overlay_owns(struct layer *l) {
    if (l == &apps_p.l || l == &pop_p.l || l == &ask_p.l || l == &hud_p.l) return true;
    for (int i = 0; i < 4; i++) if (l == &note_p[i].l) return true;
    return false;
}
void overlays_close(void) {
    if (panel_shown(&pop_p)) { closed_id = pop_id; closed_at = clock_ms(); panel_close(&pop_p); bar_changed(); }
    if (panel_shown(&apps_p)) { apps_closed = clock_ms(); panel_close(&apps_p); bar_changed(); }
}

/* ---- notifications ---- */
#define NW 344
#define LIFE 6000
static struct note live[4];
static void notes_away(void) { for (int i = 0; i < 4; i++) if (live[i].born) live[i].born = 1; } /* they stay in the list behind the clock */
static void note_frame(struct ui *u) {
    struct panel *p = (struct panel *)((char *)u - __builtin_offsetof(struct panel, u));
    struct note *n = &live[p - note_p];
    struct rect x = R(u->w - 32, 8, 24, 24);
    bool h = u->mx >= 0;
    ui_glass(u, R(0, 0, u->w, u->h), 22, GLASS_PANEL);
    icon_draw(&u->c, n->icon, 14, (float)(u->h - 40) / 2, 40);
    g_text_fit(&u->c, F_BOLD, R(66, 12, u->w - 104, 20), n->title, T.text, -1);
    ui_text(u, F_UI, R(66, 33, u->w - 82, 0), n->body, T.muted, true);
    if (h) sym_draw(&u->c, "xmark", (float)x.x + 12, (float)x.y + 12, 13, T.muted);
    bool away = ui_click(u, x);
    if (away || ui_click(u, R(0, 0, u->w, u->h))) { n->born = 1; if (!away && !strcmp(n->icon, "installer")) launch(INSTALLER, NULL); } /* dismissed */
}
static bool beside(void) { return panel_shown(&pop_p) && pop_p.l.r.x + pop_p.l.r.w > scr.w - NW - 12; } /* a panel has the corner: notifications stand next to it */
static struct rect note_at(int slot, int h) { return R((beside() ? pop_p.l.r.x - 10 : scr.w - 12) - NW, BAR_H + 8 + slot * 92, NW, h); }
void toast_from(const char *icon, const char *title, const char *body) {
    struct note n = {.born = clock_ms()};
    struct date m;
    time_split(time_now() + timezone_offset(), &m);
    strlcpy(n.icon, icon && *icon ? icon : "xevyron", sizeof n.icon);
    strlcpy(n.title, title, sizeof n.title);
    strlcpy(n.body, body, sizeof n.body);
    snprintf(n.when, sizeof n.when, "%02d:%02d", m.hour, m.min);
    if (nhist == (int)ARRAY_LEN(hist)) memmove(hist, hist + 1, sizeof *hist * (size_t)--nhist);
    hist[nhist++] = n;
    if (pop_p.l.on) pop_p.dirty = true;
    if (dnd) return;
    sound_play(SND_NOTE);
    if (panel_shown(&pop_p) && pop_id == ST_CLOCK) return; /* it is in the open list already */
    int s = 0;
    for (int i = 0; i < 4; i++) { if (!live[i].born) { s = i; break; } if (live[i].born < live[s].born) s = i; }
    for (size_t l = strlen(n.body); l && 46 + ui_text(&note_p[s].u, F_UI, R(0, 0, NW - 82, 0), n.body, 0, false) > 84;) { /* two lines; the list behind the clock shows all of it */
        do l--; while (l && ((n.body[l] & 0xC0) == 0x80 || n.body[l - 1] == ' '));
        strlcpy(n.body + l, "…", sizeof n.body - l);
    }
    live[s] = n;
    int h = 46 + ui_text(&note_p[s].u, F_UI, R(0, 0, NW - 82, 0), n.body, 0, false);
    struct rect r = note_at(s, h);
    panel_open(&note_p[s], r, .5f, .5f);
    struct frect from = FR(r);
    from.x += beside() ? 40 : NW + 30;
    note_p[s].l.fx.kind = FX_NONE;
    layer_fx(&note_p[s].l, FX_SCALE, 320, from, FR(r), beside() ? 0 : 1, 1, NULL);
}
void toast(const char *title, const char *body) { toast_from(NULL, title, body); }
static void toast_gone(struct layer *l) { layer_show(l, false); }

/* ---- volume display for the keys ---- */
static char hud_sym[24];
static int hud_val;
static u64 hud_until;
static void hud_frame(struct ui *u) {
    ui_glass(u, R(0, 0, u->w, u->h), u->h / 2, GLASS_PANEL);
    sym_draw(&u->c, hud_sym, 30, (float)u->h / 2, 21, T.text);
    struct rect r = R(54, u->h / 2 - 3, u->w - 78, 6);
    g_round(&u->c, r, 3, T.dark ? 0x38FFFFFF : 0x24000000);
    g_round(&u->c, R(r.x, r.y, r.w * hud_val / 100, 6), 3, T.dark ? 0xF0FFFFFF : 0xD0000000);
}
void hud(const char *symbol, int percent) {
    strlcpy(hud_sym, symbol, sizeof hud_sym);
    hud_val = CLAMP(percent, 0, 100);
    hud_until = clock_ms() + 1500;
    if (panel_shown(&hud_p)) hud_p.dirty = true; else panel_open(&hud_p, R(scr.w - 262, BAR_H + 8, 250, 50), .5f, 0);
}
void volume_change(int delta, bool toggle) {
    if (toggle) SC(audio, AUDIO_MUTE, !snd.muted);
    else { SC(audio, AUDIO_VOLUME, CLAMP((int)snd.volume + delta, 0, 100)); if (snd.muted) SC(audio, AUDIO_MUTE, 0); }
    SC(audio, AUDIO_INFO, &snd);
    setting_store("volume", (int)snd.volume);
    bar_changed();
    sound_play(SND_POP);
    int v = snd.present && !snd.muted ? (int)snd.volume : 0;
    if (panel_shown(&pop_p) && (pop_id == ST_VOLUME || pop_id == ST_CONTROL)) pop_p.dirty = true; else hud(!v ? "speaker.0" : v < 34 ? "speaker.1" : v < 67 ? "speaker.2" : "speaker.3", v);
}

/* ---- Alt+Tab ---- */
static int sw_id[12], sw_n, sw_i;
static struct win *sw_win(int i) { for (int k = 0; k < nz; k++) if (z[k]->id == sw_id[i]) return z[k]; return NULL; }
static void sw_frame(struct ui *u) {
    ui_glass(u, R(0, 0, u->w, u->h), 30, GLASS_PANEL);
    for (int i = 0; i < sw_n; i++) {
        struct win *w = sw_win(i);
        struct rect r = R(16 + i * 104, 16, 104, 104);
        if (i == sw_i) g_round(&u->c, r, 22, T.dark ? 0x38FFFFFF : 0x26000000);
        if (w) icon_draw(&u->c, w->icon, (float)r.x + 12, (float)r.y + 12, 80);
        if (w && i == sw_i) { int tw = MIN(text_w(F_MED, w->title), u->w - 40); g_text_fit(&u->c, F_MED, R(CLAMP(r.x + 52 - tw / 2, 20, u->w - tw - 20), 126, tw + 2, 22), w->title, T.text, 0); }
    }
}
bool switcher_active(void) { return sw_n > 0; }
void switcher_step(int dir) {
    if (!sw_n) {
        for (int i = nz - 1; i >= 0 && sw_n < (int)ARRAY_LEN(sw_id); i--) if (z[i]->shown) sw_id[sw_n++] = z[i]->id;
        if (!sw_n) return;
        sw_i = 0;
        overlays_close();
        int w = MAX(sw_n * 104 + 32, 240);
        panel_place(&sw_p, R((scr.w - w) / 2, (scr.h - 158) / 2, w, 158));
        layer_show(&sw_p.l, true);
    }
    sw_i = (sw_i + dir + sw_n) % sw_n;
    sw_p.dirty = true;
}
void switcher_commit(void) {
    struct win *w = sw_win(sw_i);
    sw_n = 0;
    panel_close(&sw_p);
    if (w) win_focus(w);
}

/* ---- questions, and the small "about" window of an application ---- */
static struct { char icon[48], title[80], text[256], button[32]; const char *no; void (*yes)(void); } ask;
static char a_by[80];
static void ask_frame(struct ui *u) {
    int w = u->w, half = (w - 42) / 2, y = 104;
    void (*yes)(void) = ask.yes;
    ui_glass(u, R(0, 0, w, u->h), 28, GLASS_PANEL);
    int is = yes ? 64 : 92;
    icon_draw(&u->c, ask.icon, yes ? 18 : (float)(w - is) / 2, 20, (float)is);
    if (yes) {
        y = 94;
        y += ui_text(u, F_BOLD, R(20, y, w - 40, 0), ask.title, T.text, true) + 5;
        ui_text(u, F_UI, R(20, y, w - 40, 0), ask.text, T.muted, true);
    } else {
        g_text_fit(&u->c, F_TITLE, R(10, 120, w - 20, 26), ask.title, T.text, 0);
        g_text_fit(&u->c, F_SMALL, R(10, 144, w - 20, 18), a_by, T.muted, 0);
        ui_text(u, F_UI, R(24, 170, w - 48, 0), ask.text, T.text, true);
    }
    bool ok = u->key == KEY_ENTER || u->key == KEY_KPENTER, no = u->key == KEY_ESC;
    struct rect b = R(16, u->h - 50, half, 34);
    if (yes) {
        if (ui_button(u, b, ask.no)) no = true;
        if (ui_button2(u, R(b.x + half + 10, b.y, half, 34), ask.button, BTN_PRIMARY, true)) ok = true;
    } else if (ui_button2(u, R(16, b.y, w - 32, 34), "OK", BTN_PRIMARY, true)) ok = true;
    if (ok || no) { panel_close(&ask_p); if (ok && yes) yes(); }
}
static void ask_open(int w, int h) { overlays_close(); panel_open(&ask_p, R((scr.w - w) / 2, (scr.h - h) * 2 / 5, w, h), .5f, .5f); }
void confirm(const char *icon, const char *title, const char *text, const char *button, void (*yes)(void)) {
    strlcpy(ask.icon, icon, sizeof ask.icon); strlcpy(ask.title, title, sizeof ask.title); strlcpy(ask.text, text, sizeof ask.text); strlcpy(ask.button, button, sizeof ask.button);
    ask.yes = yes;
    ask.no = "Cancel";
    ask_open(300, 94 + ui_text(&ask_p.u, F_BOLD, R(0, 0, 260, 0), title, 0, false) + 5 + ui_text(&ask_p.u, F_UI, R(0, 0, 260, 0), text, 0, false) + 70);
}
static char again[128];
static void open_again(void) { launch(again, NULL); }
void crashed(int pid, const char *icon) {
    static u64 seen;
    struct crashinfo c[8];
    i64 k;
    while ((k = SC(crashes, seen, c, 8)) > 0) for (i64 i = 0; i < k; i++) {
        seen = c[i].seq;
        if (c[i].pid != pid) continue;
        const struct appinfo *a = app_by_icon(icon);
        char t[96];
        snprintf(t, sizeof t, "“%s” has crashed", a ? a->name : c[i].name);
        if (!a || panel_shown(&ask_p) || guard_active()) { toast_from(icon, t, "Your other programs are not affected. There is a report in /var/crash."); continue; }
        strlcpy(again, a->exec, sizeof again);
        confirm(icon, t, "A fault in the program has ended it. What was not saved is lost; your other programs are not affected. There is a report in /var/crash.", "Open Again", open_again);
        ask.no = "Close";
    }
}
bool confirming(void (*yes)(void)) { return panel_shown(&ask_p) && ask.yes == yes; }
void about_app(const char *icon) {
    const struct appinfo *a = app_by_icon(icon);
    strlcpy(ask.icon, icon, sizeof ask.icon);
    strlcpy(ask.title, a ? a->name : icon, sizeof ask.title);
    strlcpy(ask.text, a ? a->desc : "", sizeof ask.text);
    if (a && *a->id) snprintf(a_by, sizeof a_by, "Version %s%s%s", a->version, *a->author ? " by " : "", a->author); else strlcpy(a_by, a ? "Part of Xevyron OS" : "", sizeof a_by);
    ask.yes = NULL;
    ask_open(280, 170 + ui_text(&ask_p.u, F_UI, R(0, 0, 232, 0), ask.text, 0, false) + 70);
}

/* ---- everything ---- */
bool overlay_key(const struct key_event *k) {
    if (panel_shown(&ask_p)) { panel_key(&ask_p, k); return true; }
    if (panel_shown(&apps_p)) { panel_key(&apps_p, k); return true; }
    if (panel_shown(&pop_p) && k->down && k->code == KEY_ESC) { overlays_close(); return true; }
    return false;
}
int overlay_tick(void) {
    int wait = 1000;
    for (int i = 0; i < 4; i++) {
        if (!live[i].born) continue;
        if (note_p[i].u.mx >= 0 && live[i].born > 1) { live[i].born = MAX(live[i].born, now - LIFE + 1500); wait = MIN(wait, 500); continue; } /* stays while the pointer rests on it */
        if (live[i].born > 1 && now < live[i].born + LIFE) { wait = MIN(wait, (int)(live[i].born + LIFE - now)); continue; }
        struct rect r = note_p[i].l.r;
        struct frect to = FR(r);
        to.x += NW + 30;
        live[i].born = 0;
        note_p[i].u.mx = -1;
        layer_fx(&note_p[i].l, FX_SCALE, 260, FR(r), to, 1, 0, toast_gone);
    }
    if (panel_shown(&hud_p)) { if (now >= hud_until) panel_close(&hud_p); else wait = MIN(wait, (int)(hud_until - now)); }
    return wait;
}
void overlay_refit(void) { overlays_close(); if (panel_shown(&ask_p)) panel_close(&ask_p); for (int i = 0; i < 4; i++) if (live[i].born) panel_place(&note_p[i], note_at(i, note_p[i].l.r.h)); }
static void categories(void) {
    ncats = 0;
    cats[ncats++] = "All";
    for (int i = 0; i < napps; i++) { bool dup = false; for (int j = 0; j < ncats; j++) dup |= !strcmp(cats[j], apps[i].group); if (!dup && ncats < (int)ARRAY_LEN(cats)) cats[ncats++] = apps[i].group; }
    if (cat >= ncats) cat = 0;
}
void overlay_reload(void) { dnd = setting("dnd", 0); categories(); if (panel_shown(&apps_p)) apps_p.dirty = true; }
void overlay_init(void) {
    categories();
    as_list = setting("applist", 0);
    dnd = setting("dnd", 0);
    panel_init(&apps_p, Z_PANEL, SH_PANEL, apps_frame);
    panel_init(&pop_p, Z_PANEL + 1, SH_PANEL, pop_frame);
    for (int i = 0; i < 4; i++) panel_init(&note_p[i], Z_TOAST + i, SH_PANEL, note_frame);
    panel_init(&hud_p, Z_HUD, SH_PANEL, hud_frame);
    panel_init(&sw_p, Z_HUD + 1, SH_PANEL, sw_frame);
    panel_init(&ask_p, Z_HUD + 2, SH_PANEL, ask_frame);
    apps_p.keys = ask_p.keys = true;
}
