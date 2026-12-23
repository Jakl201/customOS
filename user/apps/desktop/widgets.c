/* Widgets on the desktop: which ones lie where, moving them, adding and removing them, and the programs that draw them.
 *
 * Every widget is a tile. A few are drawn by the desktop itself (builtins in desk.c); for the others the program that offers them is started
 * with "--widget NAME SIZE" and gets a surface like a window, but no place among the windows. The arrangement is kept in CONF, one line
 * for each: key|x|y, see struct widgetinfo for the key. */
#include "desktop.h"

#define CONF "/home/.config/widgets.conf"
#define SPACE 18                        /* between two widgets that lie side by side */
#define EDGE 26
#define TOP (BAR_H + 20)
#define KINDS 96
#define BADGE 14                        /* centre of the button that removes a widget */

static struct tile {
    bool used, failed;
    struct widgetinfo k;
    int x, y;                           /* where the user put it; on a smaller screen it lies somewhere else for the time being */
    struct rect r;                      /* where it is */
    struct panel p;                     /* the picture of a builtin, or what is seen while the program does not show one */
    void (*frame)(struct ui *);
    int every;
    struct win *w;
    int pid, tries;
    u64 begun, again;
    i64 made;                           /* the program was installed then */
} T_[24];
static struct widgetinfo kinds[KINDS];
static int nkinds, scroll;
static bool on, editing;
static struct panel gallery;
static struct { struct tile *t; int ox, oy; struct rect from; bool moving; } held;
static struct tile *asked;              /* the one with the menu */

/* ---- places ---- */
static struct layer *layer_of(struct tile *t) { return t->w && t->w->shown ? &t->w->l : &t->p.l; }
static struct rect bounds(void) { return R(8, BAR_H + 8, scr.w - 16, scr.h - BAR_H - 16); }
static struct rect inside(struct rect r) {
    struct rect b = bounds();
    r.x = CLAMP(r.x, b.x, MAX(b.x, b.x + b.w - r.w)); r.y = CLAMP(r.y, b.y, MAX(b.y, b.y + b.h - r.h));
    return r;
}
static bool is_free(const struct tile *me, struct rect r) {
    for (int i = 0; i < (int)ARRAY_LEN(T_); i++) if (T_[i].used && &T_[i] != me && !r_empty(r_and(T_[i].r, r))) return false;
    return true;
}
static int lines(const struct tile *me, bool vertical, int size, int *out) { /* coordinates at which a widget is in line with the others */
    int n = 0, step = 158 + SPACE, from = vertical ? TOP : EDGE, end = vertical ? scr.h : scr.w;
    for (int i = 0; i < (int)ARRAY_LEN(T_); i++) if (T_[i].used && &T_[i] != me) {
        int a = vertical ? T_[i].r.y : T_[i].r.x, l = vertical ? T_[i].r.h : T_[i].r.w;
        int c[] = {a, a + l + SPACE, a - SPACE - size, a + l - size};
        for (int k = 0; k < 4; k++) out[n++] = c[k];
    }
    for (int a = from; a + size <= end - 8 && n < 126; a += step) out[n++] = a;
    out[n++] = end - EDGE - size;
    return n;
}
/* The free place that is nearest to r. add: a new one, from the top left and not on icons. */
static bool nearest(const struct tile *me, struct rect *r, bool add) {
    int xs[128], ys[128], nx = lines(me, false, r->w, xs), ny = lines(me, true, r->h, ys);
    i64 best = -1;
    struct rect to = *r;
    for (int i = 0; i < nx; i++) for (int k = 0; k < ny; k++) {
        struct rect q = R(xs[i], ys[k], r->w, r->h);
        i64 dx = q.x - r->x, dy = q.y - r->y, d = add ? dy * 4096 + dx : dx * dx + dy * dy;
        if ((best >= 0 && d >= best) || d < 0 || !r_eq(q, inside(q)) || q.y + q.h > scr.h - dock_space() || !is_free(me, q) || (add && desk_covers(q))) continue;
        best = d; to = q;
    }
    *r = to;
    return best >= 0;
}
static void put(struct tile *t, struct rect r) {
    t->r = r;
    panel_place(&t->p, r);
    if (!t->w) return;
    layer_damage(&t->w->l);
    t->w->l.r = t->w->want = r;
    layer_damage(&t->w->l);
    hit_dirty = true;
}
static void stack(struct tile *t, int up) { t->p.l.z = Z_WIDGET + up + (int)(t - T_) * 2; if (t->w) t->w->l.z = t->p.l.z + 1; layer_sort(); }

/* ---- the file ---- */
static void save(void) {
    char s[ARRAY_LEN(T_) * 100];
    size_t n = 0;
    s[0] = 0;
    for (int i = 0; i < (int)ARRAY_LEN(T_); i++) if (T_[i].used) n += (size_t)snprintf(s + n, sizeof s - n, "%s|%d|%d\n", T_[i].k.key, T_[i].x, T_[i].y);
    mkdir("/home/.config");
    int e = write_file(CONF ".new", s, n);
    if (!e) e = rename(CONF ".new", CONF);
    if (e) toast("The arrangement of the widgets was not saved", error_text(e));
}

/* ---- the programs ---- */
static void start(struct tile *t) {
    char size[4], *a[] = {"--widget", t->k.name, size, NULL};
    struct stat st = {0};
    snprintf(size, sizeof size, "%d", t->k.size);
    stat(t->k.exec, &st);
    t->made = st.mtime;
    t->begun = now;
    t->again = 0;
    t->pid = app_start(t->k.exec, a);
    if (t->pid <= 0) { t->pid = 0; t->failed = true; t->p.dirty = true; layer_show(&t->p.l, true); }
}
static void stop(struct tile *t) {
    int pid = t->pid;
    t->pid = 0;                         /* its end is no news then */
    if (t->w) { widget_window_free(t->w); t->w = NULL; }
    if (pid) kill(pid);
}
static void waiting_frame(struct ui *u) { /* the program has not drawn anything, or cannot */
    struct tile *t = NULL;
    for (int i = 0; i < (int)ARRAY_LEN(T_); i++) if (&T_[i].p.u == u) t = &T_[i];
    widget_ground(u, 0);
    icon_draw(&u->c, t->k.icon, (float)u->w / 2 - 24, (float)u->h / 2 - 42, 48);
    g_text_fit(&u->c, F_MED, R(12, u->h / 2 + 14, u->w - 24, 18), t->k.title, T.text, 0);
    if (t->failed) g_text_fit(&u->c, F_SMALL, R(12, u->h / 2 + 33, u->w - 24, 16), "Does not work", T.muted, 0);
}
static void begin(struct tile *t) { if (t->frame) { t->p.dirty = true; layer_show(&t->p.l, true); } else if (!t->pid) { t->tries = 0; t->failed = false; start(t); } }
static void take_away(struct tile *t) { stop(t); layer_show(&t->p.l, false); t->used = false; if (held.t == t) held.t = NULL; if (asked == t) asked = NULL; }
static struct tile *lay(const char *key, struct rect r, bool add) {
    struct tile *t = NULL;
    const struct widgetinfo *k = NULL;
    for (int i = 0; i < (int)ARRAY_LEN(T_) && !t; i++) if (!T_[i].used) t = &T_[i];
    for (int i = 0; i < nkinds && !k; i++) if (!strcmp(kinds[i].key, key)) k = &kinds[i];
    if (!t || !k) return NULL;
    struct rect size = widget_size(k->size);
    r.w = size.w; r.h = size.h;
    t->k = *k;
    t->x = r.x; t->y = r.y;
    t->frame = NULL; t->failed = false; t->pid = 0;
    r = inside(r);
    if ((add || !is_free(t, r)) && !nearest(t, &r, add) && add) return NULL;
    if (add) { t->x = r.x; t->y = r.y; }
    t->used = true;
    if (!strcmp(k->exec, "desktop")) for (const struct builtin *b = builtins; b->name; b++) if (!strcmp(b->name, k->name)) { t->frame = b->frame; t->every = b->every; }
    t->p.frame = t->frame ? t->frame : waiting_frame;
    put(t, r);
    stack(t, 0);
    if (on) begin(t);
    return t;
}

/* ---- pointer: a press that stays where it is belongs to the widget, one that moves takes it along ---- */
static struct tile *tile_of(const struct layer *l) { for (int i = 0; i < (int)ARRAY_LEN(T_); i++) if (T_[i].used && (l == &T_[i].p.l || (T_[i].w && l == &T_[i].w->l))) return &T_[i]; return NULL; }
static void pass(struct tile *t, struct layer *l, int kind, int x, int y, int btn, int wheel, int clicks) {
    if (l == &t->p.l) panel_mouse(l, kind, x, y, btn, wheel, clicks); else if (t->w) { widget_mouse(t->w, kind, x, y, btn, wheel, clicks); if (kind == MOUSE_MOVE) cursor_set(t->w->cursor); }
}
static bool open_line(const struct tile *t, char *s, size_t cap) { /* what its menu offers to open */
    const struct appinfo *a = app_find(t->k.exec);
    if (a) snprintf(s, cap, "Open %s", a->name);
    return a;
}
static void pick(const char *l) {
    struct tile *t = asked;
    asked = NULL;
    if (!strcmp(l, "Edit Widgets…")) widgets_edit(true);
    else if (t && !strncmp(l, "Open ", 5)) launch(t->k.exec, NULL);
    else if (t && !strcmp(l, "Remove Widget")) { take_away(t); save(); gallery.dirty = true; }
}
static void move_to(struct tile *t, int x, int y) { /* with a slight pull towards the lines of the others */
    int at[128], n, bx = 9, by = 9;
    struct rect r = R(x, y, t->r.w, t->r.h), q = r;
    n = lines(t, false, r.w, at);
    for (int i = 0; i < n; i++) if (ABS(at[i] - r.x) < bx) { bx = ABS(at[i] - r.x); q.x = at[i]; }
    n = lines(t, true, r.h, at);
    for (int i = 0; i < n; i++) if (ABS(at[i] - r.y) < by) { by = ABS(at[i] - r.y); q.y = at[i]; }
    put(t, inside(q));
}
static void mouse(struct layer *l, int kind, int x, int y, int btn, int wheel, int clicks) {
    struct tile *t = tile_of(l);
    if (!t) return;
    switch (kind) {
    case MOUSE_DOWN:
        desk_unselect();
        if (btn & 2) {
            static char s[256];
            char o[64];
            asked = t;
            if (open_line(t, o, sizeof o)) snprintf(s, sizeof s, "1I0%s\t\n1-0\t\n1I0Remove Widget\t\n1I0Edit Widgets…\t\n", o); else strlcpy(s, "1I0Remove Widget\t\n1I0Edit Widgets…\t\n", sizeof s);
            menu_popup(s, mx, my, NULL, pick);
            return;
        }
        if (editing && ABS(x - BADGE) < 13 && ABS(y - BADGE) < 13) { take_away(t); save(); gallery.dirty = true; return; }
        held.t = t; held.ox = mx; held.oy = my; held.from = t->r; held.moving = false;
        if (!editing) pass(t, l, kind, x, y, btn, wheel, clicks);
        return;
    case MOUSE_MOVE:
        if (held.t != t) break;
        if (!held.moving) {
            if (ABS(mx - held.ox) + ABS(my - held.oy) < 6) return;
            held.moving = true;
            if (!editing) { pass(t, l, MOUSE_UP, -1, -1, 1, 0, 0); pass(t, l, MOUSE_LEAVE, -1, -1, 0, 0, 0); } /* it was no click */
            stack(t, 100);
        }
        cursor_set(CUR_MOVE);
        move_to(t, held.from.x + mx - held.ox, held.from.y + my - held.oy);
        return;
    case MOUSE_UP:
        if (held.t != t) break;
        held.t = NULL;
        if (!held.moving) { if (!editing) pass(t, l, kind, x, y, btn, wheel, clicks); return; }
        held.moving = false;
        struct rect is = t->r, to = is;
        if (!is_free(t, to) && !nearest(t, &to, false)) to = held.from;
        put(t, to);
        stack(t, 0);
        if (!r_eq(is, to)) layer_fx(layer_of(t), FX_SCALE, 180, FR(is), FR(to), 1, 1, NULL);
        t->x = to.x; t->y = to.y;
        save();
        cursor_set(CUR_ARROW);
        return;
    }
    if (!editing) pass(t, l, kind, x, y, btn, wheel, clicks);
}
static void over(struct layer *l, struct canvas *c) {
    if (!editing) return;
    float x = (float)l->r.x + BADGE, y = (float)l->r.y + BADGE;
    g_disc(c, x, y + 1, 11.5f, 0x40000000);
    g_disc(c, x, y, 11, 0xFFE9E9EE);
    g_line(c, x - 4.5f, y, x + 4.5f, y, 2, 0xFF26262B);
}

/* ---- gallery ---- */
#define COLS 3
#define ROW 76
static void gallery_frame(struct ui *u) {
    ui_glass(u, R(0, 0, u->w, u->h), 28, GLASS_PANEL);
    g_text(&u->c, F_TITLE, 24, 16, "Widgets", T.text);
    g_text_fit(&u->c, F_UI, R(118, 17, u->w - 250, 24), "Drag the ones on the desktop to where you want them.", T.muted, -1);
    if (ui_button2(u, R(u->w - 112, 14, 90, 30), "Done", BTN_PRIMARY, true)) { widgets_edit(false); return; }
    struct rect view = R(0, 56, u->w, u->h - 64), old = u->c.clip;
    int cw = (u->w - 36) / COLS;
    ui_scroll(u, view, (nkinds + COLS - 1) / COLS * ROW + 4, &scroll);
    u->c.clip = r_and(old, view);
    u->live = view;
    for (int i = 0; i < nkinds; i++) {
        static const char *const sizes[] = {"Small", "Wide", "Large"};
        struct rect r = r_inset(R(18 + i % COLS * cw, view.y + i / COLS * ROW - scroll, cw, ROW), 4);
        char t[96];
        int have = 0;
        for (int k = 0; k < (int)ARRAY_LEN(T_); k++) have += T_[k].used && !strcmp(T_[k].k.key, kinds[i].key);
        ui_card(u, r);
        icon_draw(&u->c, kinds[i].icon, (float)r.x + 12, (float)r.y + 14, 40);
        g_text_fit(&u->c, F_BOLD, R(r.x + 62, r.y + 9, r.w - 130, 18), kinds[i].title, T.text, -1);
        snprintf(t, sizeof t, "%s, %s", kinds[i].app, sizes[kinds[i].size]);
        g_text_fit(&u->c, F_SMALL, R(r.x + 62, r.y + 27, r.w - 130, 16), t, T.muted, -1);
        g_text_fit(&u->c, F_SMALL, R(r.x + 62, r.y + 44, r.w - 76, 16), kinds[i].desc, T.faint, -1);
        if (ui_button2(u, R(r.x + r.w - 66, r.y + 10, 56, 26), "Add", have ? BTN_NORMAL : BTN_PRIMARY, true)) {
            struct tile *n = lay(kinds[i].key, R(EDGE, TOP, 0, 0), true);
            if (n) { save(); layer_fx(layer_of(n), FX_SCALE, 200, grown(n->r, .8f), FR(n->r), 0, 1, NULL); } else toast("There is no room for this widget", "Remove or move one of the others.");
        }
    }
    u->c.clip = old;
    u->live = R(0, 0, u->w, u->h);
}
bool widgets_editing(void) { return editing; }
void widgets_edit(bool yes) {
    if (yes == editing) return;
    editing = yes;
    if (yes) {
        int w = MIN(scr.w - 40, 940), h = MIN(300, scr.h / 2);
        if (!on) { setting_store("widgets", 1); widgets_show(true); }
        nkinds = widgets_load(kinds, KINDS);
        for (int i = 0; i < nz; i++) if (win_visible(z[i])) { show_desktop(); break; }
        editing = true; /* giving up the focus has not ended it */
        scroll = 0;
        panel_open(&gallery, R((scr.w - w) / 2, scr.h - dock_space() - h - 14, w, h), .5f, 1);
    } else panel_close(&gallery);
    for (int i = 0; i < (int)ARRAY_LEN(T_); i++) if (T_[i].used) layer_damage(layer_of(&T_[i]));
}
bool widgets_key(const struct key_event *k) {
    if (!editing || !k->down || (k->code != KEY_ESC && k->code != KEY_ENTER)) return false;
    widgets_edit(false);
    return true;
}

/* ---- from the other parts of the desktop ---- */
bool widgets_shown(void) { return on; }
void widgets_show(bool yes) {
    if (yes == on) return;
    on = yes;
    if (!on) widgets_edit(false);
    for (int i = 0; i < (int)ARRAY_LEN(T_); i++) if (T_[i].used) { if (on) begin(&T_[i]); else { stop(&T_[i]); layer_show(&T_[i].p.l, false); } }
}
bool widget_create(const struct msg *m) {
    if (!(m->d[3] & WIN_WIDGET)) return false;
    for (int i = 0; i < (int)ARRAY_LEN(T_); i++) {
        struct tile *t = &T_[i];
        if (!t->used || !t->pid || t->pid != m->pid || t->w) continue;
        if (!(t->w = widget_window(m, t->r, t))) break;
        t->w->l.mouse = mouse;
        t->w->l.over = over;
        stack(t, 0);
        break;
    }
    return true; /* a program that calls itself a widget without being asked gets no answer */
}
void widget_ready(struct win *w) {
    struct tile *t = w->tile;
    layer_show(&t->p.l, false);
    layer_fx(&w->l, FX_SCALE, 160, grown(t->r, .96f), FR(t->r), 0, 1, NULL);
}
void widget_launch(struct win *w, const char *arg) { launch_for(w->tile->k.exec, arg); }
bool widget_gone(int pid) {
    for (int i = 0; i < (int)ARRAY_LEN(T_); i++) {
        struct tile *t = &T_[i];
        if (!t->used || !pid || t->pid != pid) continue;
        t->pid = 0;
        if (t->w) { widget_window_free(t->w); t->w = NULL; }
        if (now > t->begun + 60000) t->tries = 0; /* it had worked for a while */
        if (++t->tries < 4) t->again = now + (u64)t->tries * 1000; else t->failed = true;
        if (on) { t->p.dirty = true; layer_show(&t->p.l, true); }
        return true;
    }
    return false;
}
struct win *widget_by_id(int id) { for (int i = 0; i < (int)ARRAY_LEN(T_); i++) if (T_[i].used && T_[i].w && T_[i].w->id == id) return T_[i].w; return NULL; }
void widgets_theme(void) { for (int i = 0; i < (int)ARRAY_LEN(T_); i++) if (T_[i].used && T_[i].w) to_client(T_[i].w, GUI_THEME, 0, 0, 0, 0, 0, 0); }
void widgets_tick(void) {
    static int seconds;
    seconds++;
    for (int i = 0; i < (int)ARRAY_LEN(T_); i++) {
        struct tile *t = &T_[i];
        if (!t->used || !on) continue;
        if (t->frame) { if (seconds % t->every == 0) t->p.dirty = true; continue; }
        if (t->again && now >= t->again) start(t);
        if (t->pid && !layer_of(t)->on && now > t->begun + 700) { t->p.dirty = true; layer_show(&t->p.l, true); } /* it takes its time */
    }
}
void widgets_layout(void) {
    nkinds = widgets_load(kinds, KINDS);
    for (int i = 0; i < (int)ARRAY_LEN(T_); i++) {
        struct tile *t = &T_[i];
        const struct widgetinfo *k = NULL;
        struct stat st = {0};
        if (!t->used) continue;
        for (int j = 0; j < nkinds; j++) if (!strcmp(kinds[j].key, t->k.key)) k = &kinds[j];
        if (!k) { take_away(t); continue; } /* its application was removed */
        if (!t->frame && !stat(k->exec, &st) && st.mtime != t->made) { t->k = *k; stop(t); t->failed = false; t->tries = 0; if (on) start(t); }
        struct rect want = inside(R(t->x, t->y, t->r.w, t->r.h));
        if (r_eq(want, t->r)) continue;
        t->r = R(-9999, 0, t->r.w, t->r.h);
        if (!is_free(t, want)) nearest(t, &want, false);
        put(t, want);
    }
    if (editing) { int w = gallery.l.r.w, h = gallery.l.r.h; panel_place(&gallery, R((scr.w - w) / 2, scr.h - dock_space() - h - 14, w, h)); }
}
void widgets_read(struct readout *o) { /* those of other programs: their contents are asked for like those of a window */
    for (int i = 0; i < (int)ARRAY_LEN(T_); i++) {
        struct tile *t = &T_[i];
        if (!t->used || !on || !t->w || !t->w->shown) continue;
        char s[96];
        snprintf(s, sizeof s, ":widget %s %d", t->k.key, t->w->id);
        o->px = NULL; o->dx = o->dy = 0;
        readout_line(o, t->r.x, t->r.y, t->r.w, t->r.h, "=widget", -1);
        readout_line(o, t->r.x, t->r.y, t->r.w, t->r.h, s, -1);
    }
}
void widgets_init(void) {
    static const char *const first[] = {"desktop/clock", "desktop/calendar", "desktop/system"};
    for (int i = 0; i < (int)ARRAY_LEN(T_); i++) { panel_init(&T_[i].p, Z_WIDGET + i * 2, SH_TILE, waiting_frame); T_[i].p.l.mouse = mouse; T_[i].p.l.over = over; }
    panel_init(&gallery, Z_PANEL + 2, SH_PANEL, gallery_frame);
    nkinds = widgets_load(kinds, KINDS);
    char *f = (char *)read_file(CONF, NULL), *p = f;
    if (!f) for (int i = 0; i < 3; i++) lay(first[i], R(EDGE + i * (158 + SPACE), TOP, 0, 0), false);
    while (p && *p) {
        char *e = strchr(p, '\n'), *x, *y;
        if (e) *e = 0;
        if ((x = strchr(p, '|')) && (y = strchr(x + 1, '|'))) { *x = *y = 0; lay(p, R(atoi(x + 1), atoi(y + 1), 0, 0), false); }
        if (!e) break;
        p = e + 1;
    }
    free(f);
}
