/* The menu bar, its menus and all context menus. A menu is a text with one line per entry, see gui.c. */
#include "desktop.h"

static struct panel bar;
static bool light;                      /* dark text on a light wallpaper */
static char clock_text[32];

/* ---- reading menu texts ---- */
struct entry { int depth, flags, nl, nk; char kind; const char *label, *keys; };
static const char *parse(const char *p, struct entry *e) { /* returns the next line, NULL at the end */
    if (!p[0] || !p[1] || !p[2]) return NULL;
    *e = (struct entry){.depth = p[0] - '0', .kind = p[1], .flags = p[2] - '0', .label = p + 3};
    const char *t = e->label;
    while (*t && *t != '\t' && *t != '\n') t++;
    e->nl = (int)(t - e->label);
    if (*t == '\t') { e->keys = ++t; while (*t && *t != '\n') t++; e->nk = (int)(t - e->keys); }
    return *t ? t + 1 : t;
}

/* ---- titles ---- */
static struct title { char label[48]; const char *body; struct win *w; void (*pick)(const char *); int x, len; } ti[20];
static int nt;
static char app_menu[512], win_menu[2048];
static const char logo_menu[] =
    "1I0About This Xevyron OS\t\n1-0\t\n1I0System Settings…\tSuper+I\n1I0Applications…\tCtrl+Space\n1-0\t\n1I0Force Quit…\tCtrl+Alt+Del\n1-0\t\n1I0Restart…\t\n1I0Shut Down…\t\n1-0\t\n1I0Lock Screen\tSuper+L\n1I0Log Out…\t\n";
static const char help_menu[] = "1I0Xevyron OS Help\t\n1I0Keyboard Shortcuts\t\n1I0Terminal Commands\t\n";
static const char *app_name(void) { const struct appinfo *a = focus ? app_by_icon(focus->icon) : app_by_icon("files"); return a ? a->name : focus ? focus->title : "Finder"; }

static struct hwinfo hw;
static void restart_now(void) { session_end(POWER_REBOOT); }
static void shutdown_now(void) { session_end(POWER_OFF); }
static void ask_power(bool again) {
    struct stat st;
    const char *text = "Open applications are asked to close first, so you can save your work.";
    if (hw.live) text = !stat("/tmp/.installed", &st) ? "Xevyron OS is on a drive now. What you have changed since it was installed there is lost." : "Xevyron OS is running from memory. Every file and program you have added is lost, unless you install Xevyron OS on a drive first.";
    if (installing()) return;
    if (again) confirm("computer", "Restart Xevyron OS?", text, "Restart", restart_now);
    else confirm("computer", "Shut down Xevyron OS?", text, "Shut Down", shutdown_now);
}
void power_button(void) { /* a second press means yes, and nobody can answer without a keyboard and a mouse */
    if (guard_active()) { guard_power(); return; }
    SC(hwinfo, &hw);
    if (confirming(shutdown_now) || !hw.input) shutdown_now(); else { menu_close(); ask_power(false); }
}
static void pick_logo(const char *l) {
    if (!strncmp(l, "About", 5)) launch("/apps/about", NULL);
    else if (!strncmp(l, "System", 6)) launch("/apps/settings", NULL);
    else if (!strncmp(l, "Appl", 4)) apps_toggle();
    else if (!strncmp(l, "Force", 5)) launch("/apps/monitor", NULL);
    else if (!strncmp(l, "Lock", 4)) guard_lock();
    else if (!strncmp(l, "Log Out", 7)) { if (!installing()) confirm("computer", "Log out now?", "Open applications are asked to close first, so you can save your work. Another user can log in then.", "Log Out", log_out); }
    else ask_power(!strncmp(l, "Restart", 7));
}
static void empty_trash_now(void) { if (!trash_empty()) sound_play(SND_TRASH); dock_badge(); }
static void pick_app(const char *l) {
    char icon[48];
    strlcpy(icon, focus ? focus->icon : "files", sizeof icon);
    if (!strncmp(l, "About", 5)) about_app(icon);
    else if (!strcmp(l, "Hide Others")) app_hide(icon, true);
    else if (!strcmp(l, "Show All")) app_show(NULL);
    else if (!strncmp(l, "Hide", 4)) app_hide(icon, false);
    else if (!strncmp(l, "Quit", 4)) app_quit_all(icon);
    else if (!strncmp(l, "Empty", 5)) confirm("trash.full", "Empty the Trash?", "Everything in it is deleted for good. This cannot be undone.", "Empty Trash", empty_trash_now);
}
bool server_command(const char *menu, const char *l) { if (strcmp(menu, "Xevyron OS")) return false; pick_logo(l); return true; }
static void pick_window(const char *l) {
    if (focus) {
        if (!strcmp(l, "Minimise")) { win_minimize(focus); return; }
        if (!strcmp(l, "Zoom")) { win_maximize(focus, !focus->maximized); return; }
        if (!strcmp(l, "Tile Left") || !strcmp(l, "Tile Right")) { win_snap(focus, l[5] == 'L' ? -1 : 1); return; }
        if (!strcmp(l, "Centre")) { win_center(focus); return; }
        if (!strcmp(l, "Close Window")) { win_close(focus); return; }
    }
    if (!strcmp(l, "Bring All to Front")) { app_show(focus ? focus->icon : NULL); return; }
    for (int i = nz - 1; i >= 0; i--) if (!strcmp(z[i]->title, l)) { win_focus(z[i]); return; }
}
static void pick_help(const char *l) { launch("/apps/browser", !strncmp(l, "Key", 3) ? "file:///sys/help/keys.html" : !strncmp(l, "Term", 4) ? "file:///sys/help/terminal.html" : "file:///sys/help/index.html"); }

static void add_title(const char *label, int n, const char *body, struct win *w, void (*pick)(const char *)) {
    if (nt == (int)ARRAY_LEN(ti)) return;
    struct title *t = &ti[nt++];
    *t = (struct title){.body = body, .w = w, .pick = pick};
    memcpy(t->label, label, (size_t)MIN(n, 47));
}
static void desk_pick(const char *l);
static int put(char *b, size_t cap, int n, const char *fmt, ...) PRINTF(4, 5);
static int put(char *b, size_t cap, int n, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    if (n < (int)cap) n += vsnprintf(b + n, cap - (size_t)n, fmt, ap);
    va_end(ap);
    return MIN(n, (int)cap - 1);
}
static void build(void) {
    const char *name = app_name();
    nt = 0;
    add_title("Xevyron OS", 10, logo_menu, NULL, pick_logo);
    int n = put(app_menu, sizeof app_menu, 0, "1I0About %s\t\n1-0\t\n", name);
    if (!focus || !strcmp(focus->icon, "files")) n = put(app_menu, sizeof app_menu, n, "1I%dEmpty Trash…\t\n1-0\t\n", trash_count() ? 0 : CMD_OFF);
    if (focus) n = put(app_menu, sizeof app_menu, n, "1I0Hide %s\tSuper+H\n", name);
    n = put(app_menu, sizeof app_menu, n, "1I0Hide Others\t\n1I0Show All\t\n");
    if (focus) put(app_menu, sizeof app_menu, n, "1-0\t\n1I0Quit %s\tSuper+Q\n", name);
    add_title(name, (int)strlen(name), app_menu, NULL, pick_app);
    struct entry e;
    for (const char *p = focus ? focus->menu[0].s : desk_menus(), *q; (q = parse(p, &e)); p = q) if (!e.depth && e.kind == 'M') add_title(e.label, e.nl, q, focus, focus ? NULL : desk_pick);
    int off = focus ? 0 : CMD_OFF, fixed = !focus || focus->flags & WIN_FIXED ? CMD_OFF : 0;
    n = put(win_menu, sizeof win_menu, 0, "1I%dMinimise\tSuper+M\n1I%dZoom\tSuper+Up\n1-0\t\n1I%dTile Left\tSuper+Left\n1I%dTile Right\tSuper+Right\n1I%dCentre\t\n1-0\t\n1I%dClose Window\tSuper+W\n1I%dBring All to Front\t\n", off, fixed, fixed, fixed, off, off, nz ? 0 : CMD_OFF);
    bool first = true;
    for (int i = nz - 1; i >= 0; i--) if (z[i]->shown && (!focus || !strcmp(focus->icon, z[i]->icon))) {
        if (first) n = put(win_menu, sizeof win_menu, n, "1-0\t\n");
        first = false;
        n = put(win_menu, sizeof win_menu, n, "1I%d%s\t\n", z[i] == focus ? CMD_ON : 0, z[i]->title);
    }
    add_title("Window", 6, win_menu, NULL, pick_window);
    add_title("Help", 4, help_menu, NULL, pick_help);
    int x = 16;
    for (int i = 0; i < nt; i++) {
        ti[i].x = x;
        ti[i].len = text_w(i ? i == 1 ? F_BOLD : F_UI : F_MED, ti[i].label) + (i ? 0 : 23);
        x += ti[i].len + (i ? 20 : 22);
    }
}
static void desk_pick(const char *l);

/* ---- open menus ---- */
#define ROW 26
#define SEP 11
static struct level { struct panel p; int from, depth, sel; } lv[4];
static int nlv;
static struct { char text[4200], name[48]; struct win *w; void (*pick)(const char *); int kind, title; u64 at; bool moved; struct rect under; } M;
static void desk_pick(const char *l) { desk_command(M.name, l); }

bool menu_active(void) { return nlv > 0; }
static bool visible(const struct level *l, const struct entry *e) { return e->depth == l->depth; }
static struct entry *entries(const struct level *l, int *n) { /* of one level, in order */
    static struct entry list[64];
    *n = 0;
    struct entry e;
    for (const char *p = M.text + l->from, *q; (q = parse(p, &e)) && e.depth >= l->depth; p = q) if (visible(l, &e) && *n < 64) list[(*n)++] = e;
    return list;
}
static void level_size(const struct level *l, int *w, int *h) {
    int n, tw = 0, kw = 0, on = 0;
    struct entry *e = entries(l, &n);
    *h = 12;
    for (int i = 0; i < n; i++) {
        *h += e[i].kind == '-' ? SEP : ROW;
        tw = MAX(tw, text_wn(F_UI, e[i].label, e[i].nl));
        kw = MAX(kw, e[i].kind == 'S' ? 14 : e[i].nk ? text_wn(F_UI, e[i].keys, e[i].nk) : 0);
        on |= e[i].flags & CMD_ON;
    }
    *w = CLAMP(tw + (kw ? kw + 30 : 0) + (on ? 48 : 34), 150, 460);
}
static void level_frame(struct ui *u) {
    struct level *l = (struct level *)((char *)u - __builtin_offsetof(struct level, p.u));
    int n, y = 6, on = 0;
    ui_glass(u, R(0, 0, u->w, u->h), 13, GLASS_MENU);
    struct entry *e = entries(l, &n);
    for (int i = 0; i < n; i++) on |= e[i].flags & CMD_ON;
    int tx = on ? 30 : 17;
    for (int i = 0; i < n; i++) {
        if (e[i].kind == '-') { g_fill(&u->c, R(17, y + SEP / 2, u->w - 34, 1), T.dark ? 0x24FFFFFF : 0x1C000000); y += SEP; continue; }
        bool off = e[i].flags & CMD_OFF, sel = l->sel == i && !off;
        struct rect r = R(6, y, u->w - 12, ROW);
        if (sel) g_round(&u->c, r, 8, T.accent);
        u32 c = sel ? T.on_accent : off ? T.faint : T.text, k = sel ? 0xD0FFFFFF : off ? T.faint : T.muted;
        char t[96];
        strlcpy(t, e[i].label, MIN(sizeof t, (size_t)e[i].nl + 1));
        if (e[i].flags & CMD_ON) sym_draw(&u->c, "check", 18.5f, (float)y + ROW / 2, 14, c);
        g_text_fit(&u->c, F_UI, R(tx, y, u->w - tx - 14 - (e[i].nk ? text_wn(F_UI, e[i].keys, e[i].nk) + 12 : 0), ROW), t, c, -1);
        if (e[i].kind == 'S') sym_draw(&u->c, "chevron.right", (float)u->w - 18, (float)y + ROW / 2, 14, k);
        if (e[i].nk) { strlcpy(t, e[i].keys, MIN(sizeof t, (size_t)e[i].nk + 1)); g_text_fit(&u->c, F_UI, R(tx, y, u->w - tx - 16, ROW), t, k, 1); }
        y += ROW;
    }
}
static int row_at(const struct level *l, int y) {
    int n, yy = 6;
    struct entry *e = entries(l, &n);
    for (int i = 0; i < n; i++) { int h = e[i].kind == '-' ? SEP : ROW; if (y >= yy && y < yy + h) return e[i].kind == '-' ? -1 : i; yy += h; }
    return -1;
}
static int row_y(const struct level *l, int row) {
    int n, y = 6;
    struct entry *e = entries(l, &n);
    for (int i = 0; i < row && i < n; i++) y += e[i].kind == '-' ? SEP : ROW;
    return y;
}
static void close_from(int i) { while (nlv > i) panel_close(&lv[--nlv].p); }
static void open_level(int from, int depth, int x, int y, bool flip) {
    if (nlv == (int)ARRAY_LEN(lv)) return;
    struct level *l = &lv[nlv];
    int w, h;
    l->from = from; l->depth = depth; l->sel = -1;
    level_size(l, &w, &h);
    if (x + w > scr.w - 6) x = flip ? lv[nlv - 1].p.l.r.x - w + 4 : scr.w - 6 - w;
    if (y + h > scr.h - 6) y = nlv || M.title >= 0 ? scr.h - 6 - h : MAX(BAR_H, y - h); /* a context menu opens upwards */
    nlv++;
    if (l->p.l.fx.kind) layer_show(&l->p.l, false);
    l->p.u.mx = l->p.u.my = -1;
    panel_place(&l->p, R(MAX(x, 6), MAX(y, BAR_H - 1), w, h));
    layer_show(&l->p.l, true);
}
static void begin(const char *body, int n, const char *name, struct win *w, void (*pick)(const char *), int kind, int title) {
    close_from(0);
    n = MIN(n, (int)sizeof M.text - 1);
    memcpy(M.text, body, (size_t)n);
    M.text[n] = 0;
    strlcpy(M.name, name, sizeof M.name);
    M.w = w; M.pick = pick; M.kind = kind; M.title = title; M.at = clock_ms(); M.moved = false;
}
static void open_title(int i) {
    const char *end = ti[i].body, *q;
    struct entry e;
    while ((q = parse(end, &e)) && e.depth) end = q;
    begin(ti[i].body, (int)(end - ti[i].body), ti[i].label, ti[i].w, ti[i].pick, 0, i);
    open_level(0, 1, ti[i].x - 14, BAR_H, false);
    bar.dirty = true;
}
void menu_open_bar(void) { if (nlv) menu_close(); else { overlays_close(); open_title(0); lv[0].sel = 0; } }
void menu_popup(const char *script, int x, int y, struct win *w, void (*pick)(const char *)) {
    struct entry e = {0};
    const char *body = script;
    if (script[0] == '0') { body = parse(script, &e); if (!body) return; } /* the first line carries the name */
    char name[48];
    strlcpy(name, e.nl ? e.label : "", MIN(sizeof name, (size_t)e.nl + 1));
    begin(body, (int)strlen(body), name, w, pick, 1, -1);
    if (*M.text) open_level(0, 1, x + 1, y, false);
    bar.dirty = true;
}
void menu_close(void) {
    if (!nlv) return;
    if (M.w && M.kind == 1) to_client(M.w, GUI_COMMAND, 1, 0, 0, 0, 0, 0);
    close_from(0);
    bar.dirty = true;
    hit_dirty = true;
}
static void choose(int li, int row) {
    int n;
    struct entry e = entries(&lv[li], &n)[row];
    if (row < 0 || row >= n || e.flags & CMD_OFF || e.kind != 'I') return;
    char label[96];
    strlcpy(label, e.label, MIN(sizeof label, (size_t)e.nl + 1));
    struct win *w = M.w;
    close_from(0);
    bar.dirty = true;
    hit_dirty = true;
    if (w) to_client(w, GUI_COMMAND, M.kind, (int)menu_hash(M.name, label), 0, 0, 0, 0);
    else if (M.pick) M.pick(label);
}
static void select_row(int li, int row) {
    struct level *l = &lv[li];
    int n;
    if (l->sel == row && nlv <= li + 2) return;
    close_from(li + 1);
    l->sel = row;
    l->p.dirty = true;
    struct entry *e = entries(l, &n);
    if (row < 0 || row >= n || e[row].kind != 'S' || e[row].flags & CMD_OFF) return;
    const char *next = e[row].label;
    while (*next && *next++ != '\n');
    open_level((int)(next - M.text), l->depth + 1, l->p.l.r.x + l->p.l.r.w - 4, l->p.l.r.y + row_y(l, row) - 6, true);
}
static int title_at(int x, int y) {
    if (y >= BAR_H) return -1;
    for (int i = 0; i < nt; i++) if (x >= ti[i].x - 10 && x < ti[i].x + ti[i].len + 10) return i;
    return -1;
}
void menu_mouse(int down, int up, bool moved) {
    int li = nlv - 1, t = title_at(mx, my);
    while (li >= 0 && !r_has(lv[li].p.l.r, mx, my)) li--;
    if (moved) M.moved = true;
    if (li >= 0) {
        int row = row_at(&lv[li], my - lv[li].p.l.r.y);
        if (moved || down) { if (row >= 0 || nlv == li + 1) select_row(li, row); }
        if (up && row >= 0 && (M.moved || clock_ms() - M.at > 250)) choose(li, row);
        return;
    }
    if (moved && nlv && lv[nlv - 1].sel >= 0) { lv[nlv - 1].sel = -1; lv[nlv - 1].p.dirty = true; }
    if (M.title >= 0 && t >= 0) {
        if (down && t == M.title) menu_close(); else if (t != M.title) open_title(t);
        return;
    }
    if (down || (up && M.moved && clock_ms() - M.at > 350)) menu_close();
}
void menu_key(const struct key_event *k) {
    int li = nlv - 1, n;
    struct level *l = &lv[li];
    struct entry *e = entries(l, &n);
    int dir = k->code == KEY_DOWN ? 1 : k->code == KEY_UP ? -1 : 0, row = l->sel;
    if (dir) {
        for (int i = 0; i < n; i++) { row = row < 0 && dir < 0 ? n - 1 : (row + dir + n) % n; if (e[row].kind != '-' && !(e[row].flags & CMD_OFF)) break; }
        close_from(li + 1);
        l->sel = row; /* with the arrows a submenu opens only on demand */
        l->p.dirty = true;
        return;
    }
    switch (k->code) {
    case KEY_ESC: if (li) { close_from(li); } else menu_close(); return;
    case KEY_LEFT: if (li) close_from(li); else if (M.title >= 0) open_title((M.title + nt - 1) % nt); return;
    case KEY_RIGHT: case KEY_ENTER: case KEY_KPENTER:
        if (l->sel >= 0 && e[l->sel].kind == 'S') { row = l->sel; l->sel = -1; select_row(li, row); if (nlv > li + 1) { lv[nlv - 1].sel = 0; lv[nlv - 1].p.dirty = true; } }
        else if (k->code == KEY_RIGHT) { if (M.title >= 0) { open_title((M.title + 1) % nt); lv[0].sel = 0; } }
        else if (l->sel >= 0) choose(li, l->sel);
        return;
    }
    if (k->ch > 32) for (int i = 1; i <= n; i++) {
        int r = (l->sel + i + n) % n;
        if (e[r].kind != '-' && !(e[r].flags & CMD_OFF) && tolower(e[r].label[0]) == tolower(k->ch)) { l->sel = r; l->p.dirty = true; return; }
    }
}

/* ---- the bar itself ---- */
static const struct { int id; } status[] = {{ST_CONTROL}, {ST_SEARCH}, {ST_POWER}, {ST_NETWORK}, {ST_WIFI}, {ST_VOLUME}}; /* right to left, next to the clock */
static u32 has_battery;
static const char *symbol(int id) {
    switch (id) {
    case ST_CONTROL: return "controls";
    case ST_SEARCH: return "search";
    case ST_POWER: return has_battery ? "battery" : "plug";
    case ST_NETWORK: return net.configured && !net.wireless ? "network" : "network.off";
    case ST_WIFI: return air.s.state == WIFI_OFF ? "wifi.off" : air.s.state == WIFI_JOINED ? wifi_symbol(air.s.signal) : "wifi";
    }
    return !snd.present || snd.muted || !snd.volume ? "speaker.0" : snd.volume < 34 ? "speaker.1" : snd.volume < 67 ? "speaker.2" : "speaker.3";
}
static bool present(int id) { return id == ST_WIFI ? air.there : id != ST_NETWORK || !air.there || (net.up && !net.wireless); } /* a cable only if there is one, when there is another way */
static void label(struct ui *u, int f, int x, const char *s, u32 c) {
    int y = (BAR_H - font_get(f)->height) / 2;
    if (light) g_text(&u->c, f, x, y, s, c); else g_text_shadow(&u->c, f, x, y, s, c, 0x46000000, 2);
}
static void mark(struct ui *u, struct rect r) { g_round(&u->c, r, r.h / 2, light ? 0x1E000000 : 0x38FFFFFF); }
static void frame(struct ui *u) {
    u32 c = light ? 0xE6000000 : 0xFFFFFFFF;
    for (int i = 0; i < nt; i++) {
        if (nlv && M.title == i) mark(u, R(ti[i].x - 10, 3, ti[i].len + 20, BAR_H - 6));
        if (!i) sym_draw(&u->c, "star", (float)ti[i].x + 8, BAR_H / 2.f, 18, c);
        label(u, i ? i == 1 ? F_BOLD : F_UI : F_MED, ti[i].x + (i ? 0 : 23), ti[i].label, c);
    }
    int open = status_open(), w = text_w(F_MED, clock_text), x = u->w - 16 - w;
    struct rect r = R(x - 9, 3, w + 18, BAR_H - 6);
    if (open == ST_CLOCK) mark(u, r);
    label(u, F_MED, x, clock_text, c);
    if (u->pressed && r_has(R(r.x, 0, r.w, BAR_H), u->mx, u->my)) status_toggle(ST_CLOCK, r.x + r.w / 2);
    x -= 8;
    for (int i = 0; i < (int)ARRAY_LEN(status); i++) {
        if (!present(status[i].id)) continue;
        x -= 33;
        r = R(x, 3, 33, BAR_H - 6);
        if (open == status[i].id) mark(u, r);
        if (!light) sym_draw(&u->c, symbol(status[i].id), (float)x + 16.5f, BAR_H / 2.f + 1, 18, 0x38000000);
        sym_draw(&u->c, symbol(status[i].id), (float)x + 16.5f, BAR_H / 2.f, 18, (status[i].id == ST_VOLUME && !snd.present) || (status[i].id == ST_WIFI && (air.s.state == WIFI_IDLE || air.s.state == WIFI_JOINING)) ? ALPHA(c, 120) : c);
        if (u->pressed && r_has(R(x, 0, 33, BAR_H), u->mx, u->my)) status_toggle(status[i].id, x + 16);
        if (u->wheel && status[i].id == ST_VOLUME && r_has(r, u->mx, u->my)) volume_change(u->wheel * 4, false);
    }
    if (u->pressed && !nlv) { int t = title_at(u->mx, u->my); if (t >= 0) open_title(t); }
}
static bool bar_hit(struct layer *l, int x, int y) { return y < BAR_H; }

void bar_changed(void) { if (!bar.px.px) return; build(); bar.dirty = true; }
void bar_layout(void) { light = bar_on_light(); panel_place(&bar, R(0, 0, scr.w, BAR_H)); bar_changed(); }
void bar_tick(void) {
    static const char *const mon[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"}, *const day[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    static int was;
    static struct audioinfo old;
    struct date m;
    char t[32];
    time_split(time_now() + timezone_offset(), &m);
    snprintf(t, sizeof t, "%s %d %s  %02d:%02d", day[m.wday], m.day, mon[m.mon - 1], m.hour, m.min);
    SC(netinfo, &net);
    wifi_tick();
    SC(audio, AUDIO_INFO, &snd);
    int now_ = net.configured | net.up << 1 | net.wireless << 2 | air.there << 3 | (int)air.s.state << 4 | (air.s.signal > -67) << 8 | (air.s.signal > -78) << 9;
    if (!strcmp(t, clock_text) && was == now_ && old.volume == snd.volume && old.muted == snd.muted) return;
    strlcpy(clock_text, t, sizeof clock_text);
    was = now_;
    old = snd;
    bar.dirty = true;
}
void bar_init(void) {
    if (!SC(hwinfo, &hw)) has_battery = hw.battery;
    panel_init(&bar, Z_BAR, SH_NONE, frame);
    bar.l.hit = bar_hit;
    for (int i = 0; i < (int)ARRAY_LEN(lv); i++) panel_init(&lv[i].p, Z_MENU + i, SH_MENU, level_frame);
    bar_tick();
    bar_layout();
    layer_show(&bar.l, true);
}
