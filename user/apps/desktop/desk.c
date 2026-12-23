/* The desktop itself: icons of /home/Desktop, widgets, and the Finder menus while no window is active. */
#include "desktop.h"

#define DIR "/home/Desktop"
#define CW 104
#define CH 98
static struct layer bg;
static struct icon { char path[PATH_MAX], name[NAME_MAX + 1]; u32 type; bool sel; } *ic;
static int n, own;                      /* own: the first ones are no files: the system, sticks and, in a live system, the installer */
static bool band;                       /* rubber band selection */
static int bx, by, pressed = -1;
static struct panel name_p;
static char rename_buf[NAME_MAX + 1];
static int renaming = -1;

/* ---- icons ---- */
static int per_col(void) { return MAX(1, (scr.h - BAR_H - 110) / CH); }
static struct rect cell(int i) { int k = per_col(); return R(scr.w - 14 - CW - i / k * CW, BAR_H + 12 + i % k * CH, CW, CH); }
bool desk_covers(struct rect r) { for (int i = 0; i < n; i++) if (!r_empty(r_and(cell(i), r))) return true; return false; }
static struct rect image(struct rect c) { return R(c.x + (CW - 64) / 2, c.y + 4, 64, 64); }
static int at(int x, int y) {
    for (int i = 0; i < n; i++) { struct rect c = cell(i); if (r_has(image(c), x, y) || r_has(R(c.x + 6, c.y + 68, CW - 12, 22), x, y)) return i; }
    return -1;
}
void desk_reload(void) {
    struct dirent *l;
    struct stat st;
    static i64 seen = -1;
    static int had = -1;
    int k = stat(DIR, &st) ? 0 : dir_list(DIR, &l, false);
    if (k < 0) k = 0;
    u64 sum = (u64)k;
    for (int i = 0; i < k; i++) for (const char *p = l[i].name; *p; p++) sum = sum * 31 + (u8)*p;
    static struct volumeinfo vol[16];
    int nv = volumes_mine(vol, (int)ARRAY_LEN(vol));
    for (int i = 0; i < nv; i++) sum = sum * 31 + vol[i].number;
    if (k == had && (i64)sum == seen) { if (k) free(l); return; }
    had = k; seen = (i64)sum;
    free(ic);
    ic = calloc((size_t)(k + nv) + 2, sizeof *ic);
    n = 0;
    if (!ic) return;
    struct hwinfo hw;
    ic[n++] = (struct icon){.path = "/", .name = "Xevyron OS", .type = FT_DIR};
    if (!SC(hwinfo, &hw) && hw.live) ic[n++] = (struct icon){.path = INSTALLER, .name = "Install to Disk", .type = FT_FILE};
    for (int i = 0; i < nv; i++) { strlcpy(ic[n].path, vol[i].path, PATH_MAX); strlcpy(ic[n].name, path_base(vol[i].path), sizeof ic->name); ic[n++].type = FT_DIR; }
    own = n;
    for (int i = 0; i < k; i++) { path_join(ic[n].path, PATH_MAX, DIR, l[i].name); strlcpy(ic[n].name, l[i].name, sizeof ic->name); ic[n++].type = l[i].type; }
    if (k) free(l);
    panel_close(&name_p);
    renaming = pressed = -1;
    damage(bg.r, Z_DESK);
}
static void draw_icons(struct layer *l, struct canvas *c) {
    for (int i = 0; i < n; i++) {
        struct rect r = cell(i), p = image(r);
        if (r_empty(r_and(r, c->clip))) continue;
        if (ic[i].sel) { g_round(c, r_inset(p, -4), 14, 0x3C000000); g_round_border(c, r_inset(p, -4), 14, 0x50FFFFFF); }
        icon_draw(c, file_icon(ic[i].path, ic[i].type), (float)p.x + 2, (float)p.y + 2, 60);
        if (i == renaming) continue;
        char t[64];
        strlcpy(t, ic[i].name, sizeof t);
        int w = text_w(F_MED, t);
        if (w > CW - 12) { while (*t && text_w(F_MED, t) > CW - 24) { int e = (int)strlen(t) - 1; while (e > 0 && ((u8)t[e] & 0xC0) == 0x80) e--; t[e] = 0; } strlcat(t, "…", sizeof t); w = text_w(F_MED, t); }
        int x = r.x + (CW - w) / 2;
        if (ic[i].sel) { g_round(c, R(x - 7, r.y + 70, w + 14, 20), 6, T.accent); g_text(c, F_MED, x, r.y + 72, t, 0xFFFFFFFF); }
        else g_text_shadow(c, F_MED, x, r.y + 72, t, 0xFFFFFFFF, 0xB0000000, 3);
    }
    if (band) {
        struct rect b = R(MIN(bx, mx), MIN(by, my), ABS(mx - bx), ABS(my - by));
        g_fill(c, b, 0x2EFFFFFF);
        g_fill(c, R(b.x, b.y, b.w, 1), 0xA0FFFFFF); g_fill(c, R(b.x, b.y + b.h - 1, b.w, 1), 0xA0FFFFFF);
        g_fill(c, R(b.x, b.y, 1, b.h), 0xA0FFFFFF); g_fill(c, R(b.x + b.w - 1, b.y, 1, b.h), 0xA0FFFFFF);
    }
}
static void redraw(int i) { damage(r_inset(cell(i), -8), Z_DESK); }
void desk_read(struct readout *o) {
    struct canvas c = {.w = scr.w, .h = scr.h, .clip = {0, 0, scr.w, scr.h}};
    g_readout = o;
    o->px = NULL; o->dx = o->dy = 0;
    readout_line(o, 0, 0, scr.w, scr.h, "=desktop", -1);
    for (int i = 0; i < n; i++) g_note(&c, cell(i), ic[i].name, -1);
    g_readout = NULL;
}
static void select(int i, bool add) {
    for (int k = 0; k < n; k++) { bool s = k == i ? !add || !ic[k].sel : add && ic[k].sel; if (s != ic[k].sel) { ic[k].sel = s; redraw(k); } }
    bar_changed();
}
void desk_unselect(void) { bool any = false; for (int i = 0; i < n; i++) any |= ic[i].sel; if (any) select(-1, false); }
static int selected(void) { for (int i = 0; i < n; i++) if (ic[i].sel) return i; return -1; }
bool desk_has(struct layer *l) { return l == &bg; }
static struct { struct thread th; bool on; char *list; int err; } copy; /* from a stick: that can take long */
static void copy_all(void *arg) {
    char to[PATH_MAX], path[PATH_MAX];
    const char *l = copy.list;
    while (!copy.err && next_path(&l, path, sizeof path)) {
        unique_path(to, sizeof to, DIR, path_base(path));
        if ((copy.err = copy_tree(path, to))) remove_tree(to); /* rather nothing than half of it */
    }
}
static void copy_done(void) {
    if (copy.th.done == 1) thread_join(&copy.th);
    copy.on = false;
    if (copy.err) toast("Not everything was copied", error_text(copy.err));
    desk_reload();
}
void desk_finish(void) { while (copy.on && !copy.th.done) sleep_ms(20); if (copy.on) copy_done(); }
static bool copy_start(const char *paths) {
    if (copy.on) { toast("The Desktop is still copying", "Try again when that is finished."); return false; }
    free(copy.list);
    copy.list = strdup(paths);
    copy.err = copy.list ? 0 : -ENOMEM;
    copy.on = true;
    if (thread_start(&copy.th, copy_all, NULL) < 0) { copy_all(NULL); copy.th.done = 2; }
    return true;
}
bool desk_drop(const char *paths) {
    char to[PATH_MAX], path[PATH_MAX];
    size_t d = strlen(DIR);
    int e = 0;
    mkdir(DIR);
    if (volume_part(paths)) return copy_start(paths);
    while (!e && next_path(&paths, path, sizeof path)) {
        if (!strncmp(path, DIR "/", d + 1) && !strchr(path + d + 1, '/')) continue; /* it is already here */
        unique_path(to, sizeof to, DIR, path_base(path));
        e = move_tree(path, to);
    }
    if (e) toast("The item could not be moved", error_text(e));
    desk_reload();
    return !e;
}

/* ---- renaming in place ---- */
static void name_frame(struct ui *u) {
    static int fresh;
    if (!u->focus) { ui_focus(u, rename_buf); char *dot = strrchr(rename_buf, '.'); ui_select(0, dot && dot != rename_buf ? (int)(dot - rename_buf) : (int)strlen(rename_buf)); fresh = 1; }
    if (u->key == KEY_ESC) { panel_close(&name_p); redraw(renaming); renaming = -1; u->key = 0; return; }
    ui_glass(u, R(0, 0, u->w, u->h), 9, GLASS_MENU);
    if (ui_field(u, R(4, 4, u->w - 8, u->h - 8), rename_buf, sizeof rename_buf, "") != 2) return;
    char to[PATH_MAX];
    int i = renaming;
    panel_close(&name_p);
    renaming = -1;
    if (i < 0 || i >= n) return;
    redraw(i);
    if (!*rename_buf || !strcmp(rename_buf, ic[i].name)) return;
    struct stat st;
    path_join(to, sizeof to, DIR, rename_buf);
    int e = strchr(rename_buf, '/') ? -EINVAL : !stat(to, &st) ? -EEXIST : rename(ic[i].path, to);
    if (e) toast("The name was not changed", error_text(e));
    desk_reload();
    (void)fresh;
}
static void start_rename(int i) {
    if (i < own) return;
    struct rect c = cell(i);
    renaming = i;
    strlcpy(rename_buf, ic[i].name, sizeof rename_buf);
    name_p.u.focus = 0;
    panel_place(&name_p, R(CLAMP(c.x + CW / 2 - 80, 4, scr.w - 168), c.y + 66, 160, 34));
    layer_show(&name_p.l, true);
    redraw(i);
}

/* ---- menus ---- */
static void open_icon(int i) { if (!strcmp(ic[i].path, INSTALLER)) launch(INSTALLER, NULL); else open_path(ic[i].path); }
static void to_trash(void) {
    int e = 0;
    for (int i = own; i < n && !e; i++) if (ic[i].sel) e = trash_put(ic[i].path);
    if (e) toast("The item was not moved to the Trash", error_text(e));
    desk_reload();
    dock_badge();
}
static void new_folder(void) {
    char p[PATH_MAX];
    mkdir(DIR);
    unique_path(p, sizeof p, DIR, "New Folder");
    int e = mkdir(p);
    if (e) { toast("The folder was not created", error_text(e)); return; }
    desk_reload();
    for (int i = 0; i < n; i++) if (!strcmp(ic[i].path, p)) { select(i, false); start_rename(i); }
}
void desk_command(const char *menu, const char *l) {
    int i = selected();
    if (!strcmp(l, "Eject")) { if (i >= 0 && volume_part(ic[i].path)) stick_eject(ic[i].path); return; }
    static const struct { const char *label, *exec, *arg; } go[] = {
        {"New Finder Window", "/apps/files", NULL}, {"Home", "/apps/files", "/home"}, {"Desktop", "/apps/files", DIR}, {"Documents", "/apps/files", "/home/Documents"}, {"Downloads", "/apps/files", "/home/Downloads"},
        {"Pictures", "/apps/files", "/home/Pictures"}, {"Applications", "/apps/files", "/apps"}, {"Computer", "/apps/files", "/"}, {"Trash", "/apps/files", TRASH}, {"Open Terminal", "/apps/terminal", NULL}, {"Change Wallpaper…", "/apps/settings", "desktop"},
    };
    for (int k = 0; k < (int)ARRAY_LEN(go); k++) if (!strcmp(l, go[k].label)) { if (go[k].arg && !strncmp(go[k].arg, "/home/", 6)) mkdir(go[k].arg); launch(go[k].exec, go[k].arg); return; }
    if (!strcmp(l, "New Folder")) new_folder();
    else if (!strcmp(l, "Open") && i >= 0) { for (int k = 0; k < n; k++) if (ic[k].sel) open_icon(k); }
    else if (!strcmp(l, "Rename") && i >= 0) start_rename(i);
    else if (!strcmp(l, "Get Info") && i >= 0) { char a[PATH_MAX + 8]; snprintf(a, sizeof a, "info:%s", ic[i].path); launch("/apps/files", a); }
    else if (!strcmp(l, "Move to Trash")) to_trash();
    else if (!strcmp(l, "Select All")) { for (int k = 0; k < n; k++) { ic[k].sel = true; redraw(k); } bar_changed(); }
    else if (!strcmp(l, "Show Widgets")) { setting_store("widgets", !widgets_shown()); desk_settings(); }
    else if (!strcmp(l, "Edit Widgets…")) widgets_edit(true);
    else if (!strcmp(l, "Show Desktop")) show_desktop();
}
static void pick(const char *l) { desk_command("", l); }
const char *desk_menus(void) {
    static char s[1200];
    int i = selected(), o = i < 0 ? CMD_OFF : 0, f = i < own ? CMD_OFF : 0, e = i >= 0 && volume_part(ic[i].path) ? 0 : CMD_OFF;
    snprintf(s, sizeof s, "0M0File\t\n1I0New Finder Window\t\n1I0New Folder\t\n1-0\t\n1I%dOpen\tEnter\n1I%dGet Info\t\n1I%dRename\tF2\n1-0\t\n1I%dEject\t\n1I%dMove to Trash\tDelete\n"
        "0M0Edit\t\n1I0Select All\tCtrl+A\n0M0View\t\n1I%dShow Widgets\t\n1I0Edit Widgets…\t\n1-0\t\n1I0Show Desktop\tSuper+D\n1-0\t\n1I0Change Wallpaper…\t\n"
        "0M0Go\t\n1I0Home\t\n1I0Desktop\t\n1I0Documents\t\n1I0Downloads\t\n1I0Pictures\t\n1-0\t\n1I0Applications\t\n1I0Computer\t\n1I0Trash\t\n", o, o, f, e, f, widgets_shown() ? CMD_ON : 0);
    return s;
}
bool desk_key(const struct key_event *k) {
    if (name_p.l.on) { panel_key(&name_p, k); return true; }
    if (widgets_key(k)) return true;
    int i = selected();
    switch (k->code) {
    case KEY_ENTER: case KEY_KPENTER: if (i >= 0) desk_command("", "Open"); return true;
    case KEY_F2: if (i >= 0) start_rename(i); return true;
    case KEY_DELETE: case KEY_BACKSPACE: to_trash(); return true;
    case KEY_ESC: desk_unselect(); return true;
    case KEY_UP: if (n) select(i < 0 ? 0 : MAX(i - 1, 0), false); return true;
    case KEY_DOWN: if (n) select(i < 0 ? 0 : MIN(i + 1, n - 1), false); return true;
    case KEY_LEFT: if (n) select(i < 0 ? 0 : MIN(i + per_col(), n - 1), false); return true;
    case KEY_RIGHT: if (n) select(i < 0 ? 0 : MAX(i - per_col(), 0), false); return true;
    }
    if (k->mods & MOD_CTRL && k->ch == 'a') { desk_command("", "Select All"); return true; }
    return false;
}

/* ---- pointer ---- */
static bool everywhere(struct layer *l, int x, int y) { return true; }
static void mouse(struct layer *l, int kind, int x, int y, int btn, int wheel, int clicks) {
    static int px_, py_;
    static bool was;
    int i = at(x, y);
    switch (kind) {
    case MOUSE_DOWN:
        if (name_p.l.on) { panel_close(&name_p); redraw(renaming); renaming = -1; }
        win_focus(NULL);
        if (btn & 2) {
            if (i >= 0 && !ic[i].sel) select(i, false); else if (i < 0) desk_unselect();
            static char s[512];
            if (i >= 0 && volume_part(ic[i].path)) strlcpy(s, "1I0Open\t\n1I0Get Info\t\n1-0\t\n1I0Eject\t\n", sizeof s);
            else if (i >= 0) snprintf(s, sizeof s, "1I0Open\t\n1I0Get Info\t\n1I%dRename\t\n1-0\t\n1I%dMove to Trash\t\n", i < own ? CMD_OFF : 0, i < own ? CMD_OFF : 0);
            else snprintf(s, sizeof s, "1I0New Folder\t\n1I0New Finder Window\t\n1I0Open Terminal\t\n1-0\t\n1I%dShow Widgets\t\n1I0Edit Widgets…\t\n1I0Change Wallpaper…\t\n", widgets_shown() ? CMD_ON : 0);
            menu_popup(s, mx, my, NULL, pick);
            return;
        }
        pressed = i; px_ = x; py_ = y;
        was = i >= 0 && ic[i].sel;
        if (i < 0) { desk_unselect(); band = true; bx = x; by = y; return; }
        if (!was) select(i, false);
        if (clicks == 2) { open_icon(i); pressed = -1; }
        return;
    case MOUSE_MOVE:
        if (band) {
            static struct rect old;
            struct rect b = R(MIN(bx, x), MIN(by, y), ABS(x - bx) + 1, ABS(y - by) + 1);
            damage(r_or(old, b), Z_DESK);
            old = b;
            for (int k = 0; k < n; k++) { bool s = !r_empty(r_and(image(cell(k)), b)); if (s != ic[k].sel) { ic[k].sel = s; redraw(k); } }
        } else if (pressed >= own && ABS(x - px_) + ABS(y - py_) > 8) {
            static char p[DRAG_MAX];
            strlcpy(p, ic[pressed].path, sizeof p); /* the one under the pointer first, then the rest of the selection */
            for (int k = own; k < n; k++) if (ic[k].sel && k != pressed && strlen(p) + strlen(ic[k].path) + 2 < sizeof p) { strlcat(p, "\n", sizeof p); strlcat(p, ic[k].path, sizeof p); }
            pressed = -1;
            drag_file(p);
        }
        return;
    case MOUSE_UP:
        if (band) { band = false; damage(bg.r, Z_DESK); bar_changed(); }
        else if (pressed >= 0 && was) select(pressed, false);
        pressed = -1;
        return;
    }
}

/* ---- the widgets that the desktop draws itself; widgets.c takes care of them ---- */
#define WS 158
static void clock_frame(struct ui *u) {
    struct date m;
    float c = WS / 2.f, r = 63;
    u32 ink = T.dark ? 0xF4FFFFFF : 0xE8101218, soft = T.dark ? 0x70FFFFFF : 0x66000000;
    time_split(time_now() + timezone_offset(), &m);
    ui_glass(u, R(0, 0, WS, WS), 30, GLASS_CLEAR);
    g_disc(&u->c, c, c, r + 5, T.dark ? 0x5C101116 : 0xB8FFFFFF);
    for (int i = 0; i < 60; i++) {
        float a = (float)(i * PI / 30), s = (float)sin(a), k = (float)cos(a);
        bool big = i % 5 == 0;
        if (big) g_line(&u->c, c + s * (r - 6), c - k * (r - 6), c + s * r, c - k * r, 2, ink); else g_line(&u->c, c + s * (r - 2.5f), c - k * (r - 2.5f), c + s * r, c - k * r, 1, soft);
    }
    for (int i = 1; i <= 12; i++) {
        char t[4];
        float a = (float)(i * PI / 6);
        snprintf(t, sizeof t, "%d", i);
        g_text_fit(&u->c, FT(SEMIBOLD, 125), R((int)(c + sin(a) * (r - 16)) - 12, (int)(c - cos(a) * (r - 16)) - 9, 25, 18), t, ink, 0);
    }
    float hh = (float)((m.hour % 12 + m.min / 60.0) * PI / 6), mm = (float)((m.min + m.sec / 60.0) * PI / 30), ss = (float)(m.sec * PI / 30);
    #define HAND(a, from, to, w, col) g_line(&u->c, c + (float)sin(a) * (from), c - (float)cos(a) * (from), c + (float)sin(a) * (to), c - (float)cos(a) * (to), w, col)
    HAND(hh, 0, 10, 2, ink); HAND(hh, 10, 33, 5, ink);
    HAND(mm, 0, 10, 2, ink); HAND(mm, 10, 54, 5, ink);
    HAND(ss, -12, 58, 1.4f, 0xFFFF8A1E);
    g_disc(&u->c, c, c, 3.4f, 0xFFFF8A1E); g_disc(&u->c, c, c, 1.4f, T.dark ? 0xFF202126 : 0xFFFFFFFF);
}
static void cal_frame(struct ui *u) {
    static const char *const mon[] = {"JANUARY", "FEBRUARY", "MARCH", "APRIL", "MAY", "JUNE", "JULY", "AUGUST", "SEPTEMBER", "OCTOBER", "NOVEMBER", "DECEMBER"};
    static const u8 len[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    struct date m;
    time_split(time_now() + timezone_offset(), &m);
    ui_glass(u, R(0, 0, WS, WS), 30, GLASS_CLEAR);
    g_round(&u->c, R(0, 0, WS, WS), 30, T.dark ? 0xD8191A1E : 0xF2FFFFFF);
    g_text(&u->c, FT(BOLD, 110), 18, 15, mon[m.mon - 1], 0xFFFF453A);
    int days = len[m.mon - 1] + (m.mon == 2 && ((m.year % 4 == 0 && m.year % 100) || m.year % 400 == 0)), first = ((m.wday + 6) % 7 - (m.day - 1) % 7 + 7) % 7, rows = (first + days + 6) / 7;
    for (int i = 0; i < 7; i++) { char t[2] = {"MTWTFSS"[i], 0}; g_text_fit(&u->c, FT(SEMIBOLD, 95), R(14 + i * 19, 34, 18, 14), t, i > 4 ? T.faint : T.muted, 0); }
    float step = rows > 5 ? 15.6f : 18.6f;
    for (int d = 1; d <= days; d++) {
        char t[4];
        int c = first + d - 1;
        struct rect r = R(14 + c % 7 * 19, 50 + (int)((float)(c / 7) * step), 18, 16);
        snprintf(t, sizeof t, "%d", d);
        if (d == m.day) g_disc(&u->c, (float)r.x + 9, (float)r.y + 8, 8.6f, 0xFFFF453A);
        g_text_fit(&u->c, FT(d == m.day ? BOLD : MEDIUM, 104), r, t, d == m.day ? 0xFFFFFFFF : c % 7 > 4 ? T.muted : T.text, 0);
    }
    if (ui_click(u, R(0, 0, WS, WS))) status_toggle(ST_CLOCK, scr.w - 60);
}
static float cpu, mem, disk;
static void gauge(struct ui *u, float x, float y, float v, u32 col, const char *sym, const char *label) {
    char t[8];
    struct paint bgp = solid(0x26FFFFFF), fg = solid(col);
    v = CLAMP(v, .01f, 1.f);
    path_new(0, 0, 1, 1); path_arc(x, y, 21, 0, (float)(2 * PI)); g_stroke(&u->c, 5, &bgp);
    path_new(0, 0, 1, 1); path_arc(x, y, 21, (float)(-PI / 2), (float)(-PI / 2 + 2 * PI * v)); g_stroke(&u->c, 5, &fg);
    sym_draw(&u->c, sym, x, y, 17, 0xF0FFFFFF);
    snprintf(t, sizeof t, "%d%%", (int)(v * 100 + .5f));
    g_text_fit(&u->c, FT(SEMIBOLD, 110), R((int)x - 34, (int)y + 25, 68, 14), t, 0xF0FFFFFF, 0);
    (void)label;
}
static void sys_frame(struct ui *u) {
    ui_glass(u, R(0, 0, WS, WS), 30, GLASS_DARK);
    g_round(&u->c, R(0, 0, WS, WS), 30, 0x8C15171C);
    gauge(u, 46, 42, cpu, 0xFF40C8F4, "cpu", "CPU");
    gauge(u, 112, 42, mem, 0xFF4CD964, "memory", "Memory");
    gauge(u, 46, 112, disk, 0xFFFFB340, "drive", "Disk");
    float up = (float)(clock_ms() / 1000);
    char t[24];
    int mi = (int)up / 60;
    snprintf(t, sizeof t, mi < 60 ? "%d min" : "%d h %02d", mi < 60 ? mi : mi / 60, mi % 60);
    g_text_fit(&u->c, FT(SEMIBOLD, 130), R(84, 98, 60, 18), t, 0xF0FFFFFF, 0);
    g_text_fit(&u->c, F_SMALL, R(84, 116, 60, 16), "Uptime", 0x99FFFFFF, 0);
    if (ui_click(u, R(0, 0, WS, WS))) launch("/apps/monitor", NULL);
}
const struct builtin builtins[] = {{"clock", clock_frame, 1}, {"calendar", cal_frame, 30}, {"system", sys_frame, 2}, {NULL, NULL, 0}};
void desk_tick(void) {
    static u64 idle, at_ns, count;
    struct sysinfo s;
    struct statfs f;
    if (copy.on && copy.th.done) copy_done();
    if (count++ % 2 == 0) desk_reload();
    if (widgets_shown() && count % 2 == 0 && !sysinfo(&s)) {
        if (at_ns && s.uptime_ns > at_ns) cpu = 1 - (float)(s.idle_ns - idle) / (float)(s.uptime_ns - at_ns);
        idle = s.idle_ns; at_ns = s.uptime_ns;
        mem = (float)(s.mem_total - s.mem_free) / (float)MAX(s.mem_total, 1ull);
        if (count % 10 == 2 && !SC(statfs, "/", &f) && f.blocks) disk = 1 - (float)f.free_blocks / (float)f.blocks;
    }
    widgets_tick();
}
void desk_layout(void) {
    bg.r = R(0, 0, scr.w, scr.h);
    widgets_layout();
    damage(bg.r, Z_DESK);
}
void desk_settings(void) { /* the widgets may be switched on and off in System Settings too */
    if (setting("widgets", 1) == widgets_shown()) return;
    widgets_show(!widgets_shown());
    desk_tick();
}
void desk_init(void) {
    static const char *const dirs[] = {DIR, "/home/Documents", "/home/Downloads", "/home/Pictures", "/home/Music"};
    for (int i = 0; i < (int)ARRAY_LEN(dirs); i++) mkdir(dirs[i]);
    bg = (struct layer){.z = Z_DESK, .r = R(0, 0, scr.w, scr.h), .under = draw_icons, .hit = everywhere, .mouse = mouse};
    layer_add(&bg);
    panel_init(&name_p, Z_WIDGET + 300, SH_MENU, name_frame);
    name_p.keys = true;
    layer_show(&bg, true);
    desk_reload();
    widgets_init();
    desk_settings();
    desk_tick();
}
