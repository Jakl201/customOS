/* Windows: requests from clients, stacking, geometry, pointer and keyboard. */
#include "desktop.h"

struct win *z[MAX_WINS];
int nz;
struct win *focus;
int mx, my;
static int mods, buttons, next_id = 1;
static struct layer *hot, *grab;        /* below the pointer; owner of the pressed button */
static struct { struct win *w; int edge, ox, oy; struct rect start; bool moved; } drag; /* edge 0 moves the window */
static struct { u32 t; int x, y, n; struct layer *l; int ux, uy; bool up; } click; /* the last press: where, on what, and where the button was let go */
static struct { struct win *w; int hot, down; } lights = {NULL, -1, -1};
static struct layer snap;
static struct { struct layer l; struct canvas px; char paths[DRAG_MAX]; } file;
enum { E_L = 1, E_R = 2, E_T = 4, E_B = 8 };

/* ---- helpers ---- */
static void drop(struct canvas *c) { if (c->px) munmap(c->px, (size_t)c->w * (size_t)c->h * 4); c->px = NULL; }
static struct win *by_id(int id) { for (int i = 0; i < nz; i++) if (z[i]->id == id) return z[i]; return widget_by_id(id); }
bool win_visible(const struct win *w) { return w->shown && !w->minimized && !w->hidden; }
static struct win *top_visible(void) { for (int i = nz - 1; i >= 0; i--) if (win_visible(z[i])) return z[i]; return NULL; }
void to_client(struct win *w, int type, int a, int b, int c, int d, int e, int f) {
    struct msg m = {.type = (u32)type};
    m.d[0] = w->id; m.d[1] = a; m.d[2] = b; m.d[3] = c; m.d[4] = d; m.d[5] = e; m.d[6] = f;
    port_send(w->port, &m); /* a full queue drops the event; the desktop never waits for a client */
}
struct rect work_area(void) { return R(GAP, BAR_H + 4, scr.w - 2 * GAP, scr.h - BAR_H - 4 - dock_space() - GAP); }

/* ---- the frame: buttons, outline, edges ---- */
static void glyph(struct canvas *c, int i, float x, float y, bool full) {
    u32 k = 0x96000000;
    if (i == 0) { g_line(c, x - 2.6f, y - 2.6f, x + 2.6f, y + 2.6f, 1.35f, k); g_line(c, x + 2.6f, y - 2.6f, x - 2.6f, y + 2.6f, 1.35f, k); }
    if (i == 1) g_line(c, x - 3.2f, y, x + 3.2f, y, 1.4f, k);
    if (i == 2) { /* two corners, pointing outwards or inwards */
        float a = 3.2f, b = full ? .7f : 3.2f, s = full ? -1 : 1;
        float t[] = {x - b, y - b, x - b + s * 4.2f * (full ? 1 : 1), y - b, x - b, y - b + s * 4.2f}, q[] = {x + b, y + b, x + b - s * 4.2f, y + b, x + b, y + b - s * 4.2f};
        (void)a;
        g_poly(c, t, 3, k); g_poly(c, q, 3, k);
    }
}
static void win_over(struct layer *l, struct canvas *c) {
    static const u32 col[] = {0xFFFF5F57, 0xFFFEBC2E, 0xFF28C840};
    struct win *w = (struct win *)l;
    if (w->full) return;
    if (T.dark) g_round_border(c, l->r, l->radius, 0x24FFFFFF);
    if (r_empty(r_and(c->clip, R(l->r.x + w->lx - 9, l->r.y + w->ly - 9, 62, 18)))) return;
    for (int i = 0; i < 3; i++) {
        float x = (float)(l->r.x + w->lx + i * 21), y = (float)(l->r.y + w->ly);
        bool off = i == 2 && w->flags & WIN_FIXED, lit = (w == focus || lights.w == w) && !off;
        u32 k = lit ? col[i] : T.dark ? 0x3CFFFFFF : 0x26000000;
        if (lights.w == w && lights.down == i && lights.hot == i) k = mix(k, 0xFF000000, 56);
        g_disc(c, x, y, 6.6f, k);
        g_ring(c, x, y, 6.4f, .8f, 0x1C000000);
        if (lights.w == w && !off) glyph(c, i, x, y, w->maximized);
    }
}
static void win_under(struct layer *l, struct canvas *c) { /* only visible while a client is too slow to follow a new size */
    if (!l->px->px || l->px->w < l->r.w || l->px->h < l->r.h) g_round(c, l->r, l->radius, T.bg);
}
static int light_at(const struct win *w, int x, int y) {
    x -= w->lx - 10; y -= w->ly - 9;
    return !w->full && x >= 0 && x < 63 && y >= 0 && y < 18 ? x / 21 : -1;
}
static int edge_at(const struct win *w, int x, int y) {
    int W = w->l.r.w, H = w->l.r.h, r = w->l.radius, c = 20, e = 0;
    if (w->flags & WIN_FIXED || w->maximized || w->full || x < -6 || y < -6 || x >= W + 6 || y >= H + 6) return 0;
    bool near = x < 3 || y < 2 || x >= W - 3 || y >= H - 3;
    int dx = x < r ? r - x : x >= W - r ? x - W + r + 1 : 0, dy = y < r ? r - y : y >= H - r ? y - H + r + 1 : 0;
    if (dx && dy && dx * dx + dy * dy > (r - 3) * (r - 3)) near = true; /* along the rounding */
    if (!near) return 0;
    if (x < c) e |= E_L; else if (x >= W - c) e |= E_R;
    if (y < c) e |= E_T; else if (y >= H - c) e |= E_B;
    return e;
}
static bool win_hit(struct layer *l, int x, int y) {
    int r = l->radius, W = l->r.w, H = l->r.h;
    if (edge_at((struct win *)l, x, y)) return true;
    if (x < 0 || y < 0 || x >= W || y >= H) return false;
    int dx = x < r ? r - x : x >= W - r ? x - W + r + 1 : 0, dy = y < r ? r - y : y >= H - r ? y - H + r + 1 : 0;
    return !dx || !dy || dx * dx + dy * dy <= r * r;
}
static void lights_set(struct win *w, int i) {
    if (lights.w == w && lights.hot == i) return;
    struct win *old = lights.w;
    lights.w = w; lights.hot = i;
    if (old && old != w) damage(R(old->l.r.x + old->lx - 9, old->l.r.y + old->ly - 9, 62, 18), old->l.z);
    if (w) damage(R(w->l.r.x + w->lx - 9, w->l.r.y + w->ly - 9, 62, 18), w->l.z);
}

/* ---- stacking and focus ---- */
static void restack(void) {
    for (int i = 0; i < nz; i++) z[i]->l.z = z[i]->full && z[i] == focus ? Z_BAR + 1 : Z_WIN + i * 2; /* above the menu bar and the Dock, below panels and messages */
    layer_sort();
}
static void raise(struct win *w) {
    int i = 0;
    while (z[i] != w) i++;
    if (i == nz - 1) return;
    layer_damage(&w->l); /* with the old position in the stack: glass above it has to follow */
    for (; i < nz - 1; i++) z[i] = z[i + 1];
    z[nz - 1] = w;
    restack();
    layer_damage(&w->l);
}
static void reveal(struct win *w) {
    if (w->minimized) {
        struct rect from = dock_slot(w);
        w->minimized = false;
        layer_fx(&w->l, FX_GENIE, 340, FR(from), FR(w->l.r), 0, 1, NULL);
        canvas_free(&w->thumb);
        dock_layout();
    } else if (w->hidden) {
        w->hidden = false;
        layer_fx(&w->l, FX_SCALE, 160, grown(w->l.r, .97f), FR(w->l.r), 0, 1, NULL);
    }
}
void win_focus(struct win *w) {
    if (w) { reveal(w); raise(w); desk_unselect(); widgets_edit(false); }
    if (focus == w) return;
    struct win *old = focus;
    focus = w;
    if (old) { to_client(old, GUI_FOCUS, 0, 0, 0, 0, 0, 0); layer_damage(&old->l); old->l.shadow = SH_IDLE; }
    if (w) { to_client(w, GUI_FOCUS, 1, 0, 0, 0, 0, 0); w->l.shadow = SH_WINDOW; layer_damage(&w->l); }
    if ((old && old->full) || (w && w->full)) { restack(); damage_all(); }
    bar_changed();
    dock_layout();
}

/* ---- geometry: a new size becomes visible together with the surface the client has drawn for it ---- */
static void set_rect(struct win *w, struct rect r) {
    if (r_eq(w->l.r, r)) return;
    layer_damage(&w->l);
    w->l.r = r;
    layer_damage(&w->l);
    hit_dirty = true;
}
static void ask_size(struct win *w) {
    if (w->waiting || (w->buf.w == w->want.w && w->buf.h == w->want.h)) return;
    w->waiting = true;
    w->asked = w->want;
    w->asked_at = clock_ms();
    to_client(w, GUI_RESIZE, w->want.w, w->want.h, w->full, 0, 0, 0);
}
static void place(struct win *w, struct rect r) {
    w->want = r;
    if (w->buf.w == r.w && w->buf.h == r.h) set_rect(w, r); else ask_size(w);
}
static void glide(struct win *w, struct rect to) { /* zooming and tiling: the client redraws all the way */
    if (!win_visible(w)) { place(w, to); return; }
    w->anim.from = w->want; w->anim.to = to; w->anim.t0 = clock_ms(); w->anim.ms = 210;
}
static struct rect target(const struct win *w) { return w->anim.ms ? w->anim.to : w->want; }
void win_full(struct win *w, bool on) {
    if (w->full == on || w->tile) return;
    if (on && !w->maximized && !w->snapped) w->restore = target(w);
    if (on) w->maximized = w->snapped = false;
    w->full = on;
    w->l.radius = on ? 0 : WIN_RADIUS;
    restack();
    damage_all();
    struct rect a = work_area(), r = on ? R(0, 0, scr.w, scr.h) : w->restore;
    if (!on) { r.w = MIN(r.w, a.w); r.h = MIN(r.h, a.h); r.x = CLAMP(r.x, a.x, a.x + a.w - r.w); r.y = CLAMP(r.y, a.y, a.y + a.h - r.h); } /* the resolution may be another one by now */
    w->anim.ms = 0;
    w->waiting = false;
    if (w->buf.w == r.w && w->buf.h == r.h) to_client(w, GUI_RESIZE, r.w, r.h, on, 0, 0, 0); /* it has to know, though its size stays */
    place(w, r);
}
void win_maximize(struct win *w, bool on) {
    if (w->full) win_full(w, false);
    if (w->flags & WIN_FIXED || w->maximized == on) return;
    if (on && !w->snapped) w->restore = target(w);
    w->maximized = on;
    w->snapped = false;
    glide(w, on ? work_area() : w->restore);
}
void win_snap(struct win *w, int side) {
    struct rect a = work_area();
    int half = (a.w - GAP) / 2;
    if (w->flags & WIN_FIXED || w->min_w > half) return;
    if (w->full) win_full(w, false);
    if (!w->maximized && !w->snapped) w->restore = target(w);
    w->maximized = false;
    w->snapped = true;
    glide(w, R(side < 0 ? a.x : a.x + a.w - half, a.y, half, a.h));
}
void win_center(struct win *w) {
    if (w->full) win_full(w, false);
    struct rect a = work_area(), r = target(w);
    if (w->maximized || w->snapped) r = w->restore;
    w->maximized = w->snapped = false;
    glide(w, R(a.x + (a.w - r.w) / 2, a.y + (a.h - r.h) / 2, r.w, r.h));
}
void windows_refit(void) { /* after a change of the resolution */
    struct rect a = work_area();
    for (int i = 0; i < nz; i++) {
        struct rect r = target(z[i]);
        z[i]->anim.ms = 0;
        z[i]->snapped = false;
        if (z[i]->full) r = R(0, 0, scr.w, scr.h);
        else if (z[i]->maximized) r = a;
        else { r.w = MIN(r.w, a.w); r.h = MIN(r.h, a.h); r.x = CLAMP(r.x, a.x, a.x + a.w - r.w); r.y = CLAMP(r.y, a.y, a.y + a.h - r.h); }
        place(z[i], r);
    }
}

/* ---- coming and going ---- */
static void hide_layer(struct layer *l) { layer_show(l, false); }
void win_minimize(struct win *w) {
    if (!win_visible(w)) return;
    struct rect r = w->l.r;
    float k = MIN(50.f / (float)r.w, 44.f / (float)r.h);
    w->minimized = true; /* the dock makes room first, then it knows the destination */
    dock_layout();
    struct rect slot = dock_slot(w);
    layer_fx(&w->l, FX_GENIE, 380, FR(r), FR(slot), 1, 0, hide_layer);
    canvas_free(&w->thumb);
    if (w->l.fx.pic.px) {
        int m = w->l.fx.margin;
        struct canvas in = {w->l.fx.pic.px + m * w->l.fx.pic.stride + m, r.w, r.h, w->l.fx.pic.stride, {0, 0, r.w, r.h}};
        w->thumb = canvas_scaled(&in, MAX((int)((float)r.w * k * 2), 8), MAX((int)((float)r.h * k * 2), 8)); /* twice the size: stays sharp when magnified */
    }
    if (focus == w) win_focus(top_visible());
    dock_layout();
}
void win_close(struct win *w) {
    if (!w->kill_at) w->kill_at = clock_ms() + 3000; /* cleared by the client's answer */
    to_client(w, GUI_CLOSE, 0, 0, 0, 0, 0, 0);
}
static void win_free(struct layer *l) { layer_remove(l); free(l); }
static void let_go(struct win *w) { /* nothing points to it any more */
    if (hot == &w->l) hot = NULL;
    if (grab == &w->l) grab = NULL;
    if (click.l == &w->l) click.l = NULL;
}
static void win_destroy(struct win *w) {
    int i = 0;
    while (z[i] != w) i++;
    memmove(z + i, z + i + 1, (size_t)(--nz - i) * sizeof *z);
    if (drag.w == w) { drag.w = NULL; layer_show(&snap, false); }
    let_go(w);
    if (lights.w == w) lights.w = NULL;
    if (menu_active()) menu_close();
    w->l.mouse = NULL;
    bool vis = win_visible(w);
    if (vis) layer_fx(&w->l, FX_SCALE, 140, FR(w->l.r), grown(w->l.r, .95f), 1, 0, win_free);
    drop(&w->buf);
    drop(&w->next);
    canvas_free(&w->thumb);
    if (focus == w) { focus = NULL; win_focus(top_visible()); bar_changed(); }
    if (!vis) win_free(&w->l);
    dock_layout();
    hit_dirty = true;
}
void process_gone(int pid) {
    if (widget_gone(pid)) return;
    char icon[48] = "";
    for (int i = nz - 1; i >= 0; i--) if (z[i]->pid == pid) { strlcpy(icon, z[i]->icon, sizeof icon); win_destroy(z[i]); }
    if (*icon) crashed(pid, icon);
}
void show_desktop(void) {
    static int ids[MAX_WINS], n;
    if (top_visible()) {
        n = 0;
        for (int i = 0; i < nz; i++) if (win_visible(z[i])) {
            z[i]->hidden = true;
            ids[n++] = z[i]->id;
            layer_fx(&z[i]->l, FX_SCALE, 160, FR(z[i]->l.r), grown(z[i]->l.r, .96f), 1, 0, hide_layer);
        }
        win_focus(NULL);
    } else for (int i = 0; i < n; i++) { struct win *w = by_id(ids[i]); if (w) win_focus(w); }
}
void app_hide(const char *icon, bool others) {
    for (int i = 0; i < nz; i++) if (win_visible(z[i]) && !strcmp(z[i]->icon, icon) != others) {
        z[i]->hidden = true;
        layer_fx(&z[i]->l, FX_SCALE, 140, FR(z[i]->l.r), grown(z[i]->l.r, .97f), 1, 0, hide_layer);
    }
    if (focus && focus->hidden) win_focus(top_visible());
}
void app_show(const char *icon) {
    struct win *list[MAX_WINS];
    int n = 0;
    for (int i = 0; i < nz; i++) if (z[i]->shown && (!icon || !strcmp(z[i]->icon, icon))) list[n++] = z[i];
    for (int i = 0; i < n; i++) if (!list[i]->minimized) { reveal(list[i]); raise(list[i]); }
    for (int i = n - 1; i >= 0; i--) if (win_visible(list[i])) { win_focus(list[i]); return; }
    if (n && icon) win_focus(list[n - 1]); /* all of them are in the dock: bring one back */
}
void app_quit_all(const char *icon) { for (int i = nz - 1; i >= 0; i--) if (!strcmp(z[i]->icon, icon)) win_close(z[i]); }

/* ---- requests from clients ---- */
static void win_mouse(struct layer *l, int kind, int x, int y, int btn, int wheel, int clicks);
static void drag_window(struct win *w);
static void create(const struct msg *m) {
    struct win *w = nz < MAX_WINS ? calloc(1, sizeof *w) : NULL;
    static int cascade;
    if (!w) return;
    struct rect a = work_area();
    w->id = next_id++;
    w->pid = m->pid;
    w->port = m->d[0];
    w->flags = (u32)m->d[3];
    w->min_w = CLAMP(m->d[4], 160, a.w); w->min_h = CLAMP(m->d[5], 80, a.h);
    int W = CLAMP(m->d[1], w->min_w, a.w), H = CLAMP(m->d[2], w->min_h, a.h), k = nz ? ++cascade % 6 : (cascade = 0); /* the first one in the middle, the next ones beside it */
    w->want = w->restore = R(CLAMP(a.x + (a.w - W) / 2 + k * 28, a.x, a.x + a.w - W), CLAMP(a.y + (a.h - H) * 2 / 5 + k * 28, a.y, a.y + a.h - H), W, H);
    w->l = (struct layer){.r = w->want, .radius = WIN_RADIUS, .shadow = SH_IDLE, .window = true, .solid = true, .px = &w->buf, .under = win_under, .over = win_over, .hit = win_hit, .mouse = win_mouse};
    w->lx = w->ly = TITLE_H / 2;
    strlcpy(w->icon, "program", sizeof w->icon);
    z[nz++] = w;
    restack();
    layer_add(&w->l);
    to_client(w, GUI_CREATED, W, H, 0, 0, 0, 0);
}
struct win *widget_window(const struct msg *m, struct rect r, struct tile *t) {
    struct win *w = calloc(1, sizeof *w);
    if (!w) return NULL;
    w->id = next_id++;
    w->pid = m->pid;
    w->port = m->d[0];
    w->flags = WIN_FIXED | WIN_WIDGET;
    w->tile = t;
    w->want = w->restore = r;
    w->l = (struct layer){.r = r, .radius = WIDGET_RADIUS, .shadow = SH_TILE, .window = true, .solid = true, .px = &w->buf, .under = win_under};
    layer_add(&w->l);
    to_client(w, GUI_CREATED, r.w, r.h, 0, 0, 0, 0);
    return w;
}
void widget_window_free(struct win *w) {
    let_go(w);
    layer_show(&w->l, false);
    drop(&w->buf);
    drop(&w->next);
    win_free(&w->l);
    hit_dirty = true;
}
void widget_mouse(struct win *w, int kind, int x, int y, int btn, int wheel, int clicks) { to_client(w, GUI_MOUSE, kind, x, y, btn | mods << 8, wheel, clicks); }
static void present(struct win *w, struct rect r) {
    if (!w->buf.px && !w->next.px) return;
    if (w->next.px) {
        drop(&w->buf);
        w->buf = w->next;
        w->next.px = NULL;
        struct rect now_r = w->waiting && w->asked.w == w->buf.w && w->asked.h == w->buf.h ? w->asked : R(w->want.x, w->want.y, w->buf.w, w->buf.h);
        w->waiting = false;
        if (w->want.w == w->buf.w && w->want.h == w->buf.h) now_r = w->want;
        if (!w->tile) set_rect(w, now_r);
        r = R(0, 0, w->buf.w, w->buf.h);
    }
    if (w->restage) {
        struct rect body = R(0, 0, w->buf.w, w->buf.h);
        w->restage = false;
        w->l.ng = 0;
        for (int i = 0; i < w->nstaged; i++) {
            struct glass_region g = w->staged[i];
            g.r = r_and(g.r, body);
            if (r_empty(g.r)) continue;
            g.radius = CLAMP(g.radius, 0, MIN(g.r.w, g.r.h) / 2);
            g.style = CLAMP(g.style, 0, GLASS_COUNT - 1);
            w->l.p[w->l.ng].dirty = true;
            w->l.g[w->l.ng++] = g;
        }
        r = body;
    }
    if (!w->shown && w->tile) { w->shown = true; widget_ready(w); }
    else if (!w->shown) {
        w->shown = true;
        layer_fx(&w->l, FX_SCALE, 200, grown(w->l.r, .93f), FR(w->l.r), 0, 1, NULL);
        win_focus(w);
        dock_layout();
    } else if (win_visible(w)) damage(r_and(r_move(r, w->l.r.x, w->l.r.y), w->l.r), w->l.z);
    ask_size(w); /* the user may have moved on in the meantime */
}
static void notification(const struct msg *m) {
    static struct { int pid, n; char t[256]; } a[4]; /* parts being assembled, one slot per sender */
    int i = 0;
    while (i < 4 && a[i].pid != m->pid) i++;
    if (i == 4) for (i = 0; i < 3 && a[i].pid; i++);
    if (a[i].pid != m->pid) { a[i].pid = m->pid; a[i].n = 0; }
    for (int k = 4; k < 55 && m->s[k] && a[i].n < 255; k++) a[i].t[a[i].n++] = m->s[k];
    if (!m->d[0]) return;
    a[i].t[a[i].n] = 0;
    a[i].pid = 0;
    char *nl = strchr(a[i].t, '\n');
    if (nl) *nl = 0;
    const char *icon = NULL;
    for (int k = 0; k < nz; k++) if (z[k]->pid == m->pid) icon = z[k]->icon;
    toast_from(icon, a[i].t, nl ? nl + 1 : "");
}
static void list(int port) { /* top to bottom, then the terminator */
    for (int i = nz; i >= 0; i--) {
        struct msg o = {.type = GUI_WINDOW};
        struct win *v = i ? z[i - 1] : NULL;
        if (v && !v->shown) continue;
        if (v) {
            struct rect r = target(v);
            int d[7] = {v->id, v->pid, r.x, r.y, r.w, r.h, (v == focus ? WS_FOCUS : 0) | (v->minimized || v->hidden ? WS_MIN : 0) | (v->maximized ? WS_MAX : 0) | (v->snapped ? WS_SNAP : 0) | (v->full ? WS_FULL : 0) | (v->anim.ms || !r_eq(v->l.r, v->want) ? WS_MOVES : 0)};
            memcpy(o.d, d, sizeof d);
            strlcpy(o.s + 28, v->title, 28);
        }
        port_send(port, &o);
    }
}
static void read_shell(int port) { /* everything outside the windows, and the buttons of the active window */
    static char text[1 << 16];
    struct readout o = {.s = text, .cap = sizeof text};
    struct msg r = {.type = GUI_READ};
    if (!guard_active()) desk_read(&o);
    if (!guard_active()) widgets_read(&o);
    panels_read(&o);
    if (focus && win_visible(focus) && !guard_active()) {
        readout_line(&o, focus->l.r.x, focus->l.r.y, focus->l.r.w, focus->l.r.h, "=buttons", -1);
        for (int i = 0; i < 3; i++) readout_line(&o, focus->l.r.x + focus->lx + i * 21 - 7, focus->l.r.y + focus->ly - 7, 14, 14, (const char *[]){":close", ":minimise", ":zoom"}[i], -1);
    }
    read_answer(text, o.n);
    port_send(port, &r);
}
static bool append(char *to, size_t cap, size_t *n, const struct msg *m) { /* the next 48 bytes of a longer text; true: complete */
    size_t k = strnlen(m->s + 8, 48);
    if (*n + k < cap) { memcpy(to + *n, m->s + 8, k); *n += k; }
    to[*n] = 0;
    return m->d[1] >> 8 & 1;
}
static bool forbidden(int type, u32 denied) { /* what an application with a window could otherwise get around its permissions with */
    if (type == GUI_END || type == GUI_MODE) return denied & DENY_SYSTEM;
    return (type == GUI_READ || type == GUI_LIST) && denied & DENY_FILES; /* what is on the windows of others */
}
void client(struct msg *m) {
    u32 denied = m->type >> 24;
    m->type &= 0xFFFFFF;
    if (forbidden((int)m->type, denied)) return;
    if (login_only && m->type != GUI_READ && m->type != GUI_FRAMES && m->type != GUI_LIST) return; /* nobody is logged in: no windows */
    switch (m->type) { /* these need no window */
    case GUI_CREATE: if (!widget_create(m)) create(m); return;
    case GUI_NOTIFY: notification(m); return;
    case GUI_RELOAD: reload(); return;
    case GUI_LIST: list(m->d[0]); return;
    case GUI_END: session_end(m->d[0] == POWER_REBOOT ? POWER_REBOOT : POWER_OFF); return;
    case GUI_FRAMES: scene_report(m->d[0]); return;
    case GUI_SHOW: m->s[sizeof m->s - 1] = 0; app_show(m->s + 4); return;
    case GUI_READ: {
        struct win *v = NULL;
        for (int i = 0; i < nz; i++) if (z[i]->id == m->d[0]) v = z[i];
        if (!v && m->d[0]) v = widget_by_id(m->d[0]);
        if (v) to_client(v, GUI_READ, m->d[1], 0, 0, 0, 0, 0); else if (!m->d[0]) read_shell(m->d[1]);
        return;
    }
    case GUI_MODE: {
        int e = (int)SC(display_mode, m->d[0], m->d[1]);
        if (e) { toast("The resolution was not changed", error_text(e)); return; }
        if (!display_open()) exit(1);
        wallpaper_make();
        mx = MIN(mx, scr.w - 1); my = MIN(my, scr.h - 1);
        menu_close();
        bar_layout();
        dock_layout();
        desk_layout();
        overlay_refit();
        windows_refit();
        guard_refit();
        damage_all();
        return;
    }
    }
    struct win *w = by_id(m->d[0]);
    if (!w || w->pid != m->pid) return;
    if (w->tile && m->type != GUI_TITLE && m->type != GUI_BUFFER && m->type != GUI_GLASS && m->type != GUI_PRESENT && m->type != GUI_DESTROY && m->type != GUI_CURSOR && m->type != GUI_OPEN) return;
    switch (m->type) {
    case GUI_OPEN: m->s[55] = 0; if (w->tile) widget_launch(w, m->s[4] ? m->s + 4 : NULL); break;
    case GUI_TITLE: case GUI_ICON:
        m->s[55] = 0;
        if (m->type == GUI_TITLE) strlcpy(w->title, m->s + 4, sizeof w->title); else strlcpy(w->icon, m->s + 4, sizeof w->icon);
        if (w == focus) bar_changed();
        dock_layout();
        break;
    case GUI_BUFFER: {
        int bw = m->d[2], bh = m->d[3];
        if (bw <= 0 || bh <= 0 || bw > 8192 || bh > 8192) return;
        i64 p = SC(shm_map, m->d[1], (u64)bw * (u64)bh * 4); /* fails if the memory is smaller than claimed */
        if (p < 0) return;
        drop(&w->next);
        w->next = (struct canvas){(u32 *)p, bw, bh, bw, {0, 0, bw, bh}};
        break;
    }
    case GUI_GLASS: {
        int i = m->d[1];
        w->nstaged = CLAMP(m->d[2], 0, MAX_GLASS);
        if (i >= 0 && i < MAX_GLASS) w->staged[i] = (struct glass_region){R(m->d[3] >> 16, (i16)m->d[3], m->d[4] >> 16, (i16)m->d[4]), m->d[5] >> 16, m->d[5] & 0xFFFF};
        w->restage = true;
        break;
    }
    case GUI_PRESENT: present(w, R(m->d[1], m->d[2], m->d[3], m->d[4])); break;
    case GUI_DESTROY: if (!w->tile) win_destroy(w); break; /* a widget goes with its process */
    case GUI_CLOSE: w->kill_at = 0; break;
    case GUI_CURSOR: w->cursor = CLAMP(m->d[1], 0, CUR_NONE); if (hot == &w->l && !drag.w) cursor_set(w->cursor); break;
    case GUI_LIGHTS: w->lx = CLAMP(m->d[1], 10, 200); w->ly = CLAMP(m->d[2], 10, 100); damage(w->l.r, w->l.z); break;
    case GUI_DRAG: drag_window(w); break;
    case GUI_ZOOM:
        if (m->d[1] == ZOOM_TOGGLE) win_maximize(w, !w->maximized);
        else if (m->d[1] == ZOOM_FULL) { if (w == focus && win_visible(w)) win_full(w, true); } /* nobody takes the screen from another one */
        else if (m->d[1] == ZOOM_BACK) win_full(w, false);
        else if (m->d[1] == ZOOM_WATCHED && w == focus && win_visible(w)) last_input = clock_ms();
        break;
    case GUI_SIZE: {
        struct rect a = work_area(), r = target(w);
        int W = CLAMP(m->d[1], MIN(w->min_w, m->d[1]), a.w), H = CLAMP(m->d[2], 80, a.h);
        if (w->maximized || w->snapped || w->full) break;
        glide(w, R(CLAMP(r.x + (r.w - W) / 2, a.x, a.x + a.w - W), CLAMP(r.y, a.y, a.y + a.h - H), W, H));
        break;
    }
    case GUI_MENU: {
        int k = m->d[1] & 1;
        if (!append(w->menu_in[k].s, sizeof w->menu_in[k].s, &w->menu_in[k].n, m)) break;
        w->menu[k] = w->menu_in[k];
        w->menu_in[k].n = 0;
        if (!k && w == focus) bar_changed();
        break;
    }
    case GUI_POPUP: if (w == focus) menu_popup(w->menu[1].s, w->l.r.x + m->d[1], w->l.r.y + m->d[2], w, NULL); break;
    case GUI_DRAG_FILE: {
        static char path[DRAG_MAX];
        static size_t n;
        if (!append(path, sizeof path, &n, m)) break;
        n = 0;
        if (grab == &w->l && buttons & 1 && path[0] == '/') drag_file(path);
        break;
    }
    }
}

/* ---- pointer ---- */
static void send_mouse(struct win *w, int kind, int btn, int wheel, int clicks) {
    to_client(w, GUI_MOUSE, kind, mx - w->l.r.x, my - w->l.r.y, btn | mods << 8, wheel, clicks);
}
static int edge_cursor(int e) { return e == E_L || e == E_R ? CUR_H : e == E_T || e == E_B ? CUR_V : e == (E_L | E_T) || e == (E_R | E_B) ? CUR_NWSE : CUR_NESW; }
static void win_mouse(struct layer *l, int kind, int x, int y, int btn, int wheel, int clicks) {
    struct win *w = (struct win *)l;
    static struct win *inside;          /* this client knows that the pointer is over it */
    static bool content;                /* the pressed button belongs to the client */
    int e = grab ? 0 : edge_at(w, x, y), b = light_at(w, x, y);
    if (kind == MOUSE_LEAVE) { if (inside == w) { send_mouse(w, MOUSE_LEAVE, 0, 0, 0); inside = NULL; } lights_set(NULL, -1); return; }
    if (kind == MOUSE_DOWN) {
        bool active = w == focus;
        win_focus(w);
        e = edge_at(w, x, y);
        if (btn & 1 && !w->full && (e || mods & MOD_ALT)) { drag.w = w; drag.edge = e; drag.ox = mx; drag.oy = my; drag.start = target(w); drag.moved = e; return; }
        if (btn & 1 && b >= 0) { lights.down = b; lights_set(w, b); damage(w->l.r, w->l.z); return; }
        content = true;
        inside = w;
        (void)active;
        send_mouse(w, MOUSE_DOWN, btn, 0, clicks);
        return;
    }
    if (lights.down >= 0) { /* a window button works when released inside */
        if (kind != MOUSE_UP) { lights_set(w, b == lights.down ? b : -1); return; }
        int act = b == lights.down ? b : -1;
        lights.down = -1;
        damage(w->l.r, w->l.z);
        if (act == 0) win_close(w);
        if (act == 1) win_minimize(w);
        if (act == 2) win_maximize(w, !w->maximized);
        return;
    }
    if (content) {
        send_mouse(w, kind, btn, wheel, 0);
        if (kind == MOUSE_UP && !buttons) content = false;
        return;
    }
    lights_set(b >= 0 && !e ? w : NULL, b);
    if (e || b >= 0) { if (inside == w) { send_mouse(w, MOUSE_LEAVE, 0, 0, 0); inside = NULL; } cursor_set(e ? edge_cursor(e) : CUR_ARROW); return; }
    inside = w;
    send_mouse(w, kind, btn, wheel, 0);
    cursor_set(w->cursor);
}
static void drag_to(void) {
    struct win *w = drag.w;
    int dx = mx - drag.ox, dy = my - drag.oy;
    if (!drag.moved && ABS(dx) < 4 && ABS(dy) < 4) return;
    w->anim.ms = 0; /* not before: a mere press must not stop a window halfway to its new size */
    struct rect r = drag.start, a = work_area();
    if (!drag.edge) {
        if (!drag.moved && (w->maximized || w->snapped)) { /* tear off: keep the pointer over the title bar */
            r = w->restore;
            r.x = mx - (mx - drag.start.x) * r.w / MAX(drag.start.w, 1);
            r.y = drag.start.y;
            w->maximized = w->snapped = false;
            drag.start = r; drag.ox = mx; drag.oy = my;
            dx = dy = 0;
        }
        r.x += dx;
        r.y = CLAMP(r.y + dy, BAR_H, scr.h - 78 - 30);
        place(w, r);
        struct rect p = {0};
        int half = (a.w - GAP) / 2;
        if (!(w->flags & WIN_FIXED)) p = my <= 2 ? a : mx <= 2 ? R(a.x, a.y, half, a.h) : mx >= scr.w - 3 ? R(a.x + a.w - half, a.y, half, a.h) : p;
        if (p.w && (!snap.on || !r_eq(snap.r, p))) {
            snap.r = p;
            snap.ng = 1;
            snap.g[0] = (struct glass_region){R(0, 0, p.w, p.h), WIN_RADIUS, GLASS_CLEAR};
            snap.z = w->l.z - 1;
            layer_sort();
            layer_fx(&snap, FX_SCALE, 150, grown(p, .9f), FR(p), 0, 1, NULL);
        } else if (!p.w && snap.on && snap.fx.fb != 0) layer_fx(&snap, FX_SCALE, 120, FR(snap.r), grown(snap.r, .94f), 1, 0, hide_layer);
    } else {
        if (drag.edge & E_L) { int nw = MAX(r.w - dx, w->min_w); r.x += r.w - nw; r.w = nw; }
        if (drag.edge & E_R) r.w = MAX(r.w + dx, w->min_w);
        if (drag.edge & E_T) { int nh = CLAMP(r.h - dy, w->min_h, r.y + r.h - BAR_H); r.y += r.h - nh; r.h = nh; }
        if (drag.edge & E_B) r.h = MAX(MIN(r.h + dy, scr.h - r.y), w->min_h);
        w->snapped = false;
        place(w, r);
    }
    drag.moved = true;
}
static void drag_end(void) {
    struct win *w = drag.w;
    drag.w = NULL;
    grab = NULL;
    if (!snap.on || snap.fx.fb == 0) return;
    struct rect p = snap.r, a = work_area();
    layer_show(&snap, false);
    w->restore = drag.start;
    w->snapped = true; /* keeps the geometry stored above */
    if (p.w == a.w) { w->maximized = false; win_maximize(w, true); } else win_snap(w, p.x == a.x ? -1 : 1);
}

/* A program found nothing under the press that wants it, so its window moves. Its answer takes a moment: the pointer may be somewhere else by now, or the button released. */
static void drag_window(struct win *w) {
    bool holding = grab == &w->l && buttons & 1;
    if (w->full || drag.w || click.l != &w->l || (!holding && !click.up)) return;
    drag.w = w; drag.edge = 0; drag.ox = click.x; drag.oy = click.y; drag.start = target(w); drag.moved = false;
    if (holding) { drag_to(); return; }
    int x = mx, y = my;
    struct layer *g = grab;
    mx = click.ux; my = click.uy;
    drag_to();
    drag_end();
    mx = x; my = y; grab = g; click.l = NULL;
}

/* ---- files on the pointer ---- */
void drag_file(const char *paths) {
    struct stat st;
    char name[NAME_MAX + 1], path[PATH_MAX], t[PATH_MAX];
    const char *p = paths;
    int count = 0;
    if (!next_path(&p, path, sizeof path) || stat(path, &st)) return;
    for (p = paths; next_path(&p, t, sizeof t);) count++;
    strlcpy(file.paths, paths, sizeof file.paths);
    file_label(path, name, sizeof name);
    int tw = MIN(text_w(F_UI, name), 180), w = MAX(72, tw + 16);
    canvas_free(&file.px);
    file.px = canvas_new(w, 88);
    icon_draw(&file.px, file_icon(path, st.type), (float)(w - 56) / 2, 2, 56);
    g_round(&file.px, R((w - tw) / 2 - 7, 63, tw + 14, 20), 6, T.accent);
    g_text_fit(&file.px, F_UI, R((w - tw) / 2 - 2, 63, tw + 4, 20), name, T.on_accent, 0);
    if (count > 1) {
        snprintf(t, sizeof t, "%d", count);
        int bw = MAX(20, text_w(F_BOLD, t) + 12);
        g_round(&file.px, R(w - bw - 2, 2, bw, 20), 10, 0xFFF0453A);
        g_text_fit(&file.px, F_BOLD, R(w - bw - 2, 2, bw, 20), t, 0xFFFFFFFF, 0);
    }
    for (int i = 0; i < file.px.w * file.px.h; i++) file.px.px[i] = px_scale(file.px.px[i], 216);
    file.l.r = R(mx - w / 2, my - 34, w, 88);
    layer_show(&file.l, true);
    grab = NULL;
}
static void file_moves(int up) {
    layer_damage(&file.l);
    file.l.r.x = mx - file.l.r.w / 2; file.l.r.y = my - 34;
    layer_damage(&file.l);
    struct layer *l = layer_at(mx, my);
    struct win *w = l && l->window && !((struct win *)l)->tile ? (struct win *)l : NULL;
    if (hot && hot != l && hot->mouse) hot->mouse(hot, MOUSE_LEAVE, -1, -1, 0, 0, 0);
    hot = l;
    if (w) send_mouse(w, MOUSE_MOVE, 64, 0, 0); else if (l) l->mouse(l, MOUSE_MOVE, mx - l->r.x, my - l->r.y, 64, 0, 0);
    if (!(up & 1)) return;
    layer_show(&file.l, false);
    if (w) {
        size_t n = strlen(file.paths), i = 0;
        win_focus(w);
        do {
            struct msg m = {.type = GUI_DROP};
            size_t k = MIN(n - i, 48ul);
            memcpy(m.s + 8, file.paths + i, k);
            i += k;
            m.d[0] = w->id; m.d[1] = (i >= n) << 8;
            port_send(w->port, &m);
        } while (i < n);
        send_mouse(w, MOUSE_MOVE, 0, 0, 0);
    } else if (dock_has(l)) dock_drop(file.paths); else if (desk_has(l)) desk_drop(file.paths);
}

int mouse_speed = 100;
void pointer(const struct mouse_event *e) {
    int ox = mx, oy = my;
    last_input = now;
    if (e->abs) { mx = (int)((i64)e->ax * scr.w / 32768); my = (int)((i64)e->ay * scr.h / 32768); }
    else {
        static int rx, ry; /* hundredths of a pixel that are left over */
        rx += e->dx * mouse_speed; ry += e->dy * mouse_speed;
        mx += rx / 100; my += ry / 100;
        rx %= 100; ry %= 100;
    }
    mx = CLAMP(mx, 0, scr.w - 1); my = CLAMP(my, 0, scr.h - 1);
    bool moved = mx != ox || my != oy;
    if (moved) cursor_moved(ox, oy);
    int down = e->buttons & ~buttons, up = buttons & ~e->buttons;
    buttons = e->buttons;
    if (file.l.on) { if (moved || up) file_moves(up); return; }
    if (drag.w) { if (moved) drag_to(); if (up & 1) drag_end(); if (drag.w && drag.edge) cursor_set(edge_cursor(drag.edge)); return; }
    if (menu_active()) {
        cursor_set(CUR_ARROW);
        if (up && !buttons && grab) { /* the press that opened the menu is over for whoever got it */
            struct layer *g = grab;
            grab = NULL;
            if (g->mouse) g->mouse(g, MOUSE_UP, mx - g->r.x, my - g->r.y, up, 0, 0);
        }
        menu_mouse(down, up, moved);
        return;
    }

    struct layer *l = grab ? grab : layer_at(mx, my);
    if (down && !grab && overlays_open() && !overlay_owns(l)) {
        overlays_close();
        if (!dock_has(l) && my >= BAR_H) return; /* this click only dismisses the panel */
    }
    if (!grab && l != hot) {
        if (hot && hot->mouse) hot->mouse(hot, MOUSE_LEAVE, -1, -1, 0, 0, 0);
        hot = l;
        cursor_set(CUR_ARROW);
        moved = true;
    }
    if (!l) return;
    int x = mx - l->r.x, y = my - l->r.y;
    if (down) {
        click.n = e->ms - click.t < 450 && ABS(mx - click.x) < 5 && ABS(my - click.y) < 5 ? click.n + 1 : 1; /* the desktop may have been busy in between */
        click.t = e->ms; click.x = mx; click.y = my; click.l = l; click.up = false;
        grab = l;
        l->mouse(l, MOUSE_DOWN, x, y, down, 0, click.n);
    } else if (up) {
        if (up & 1) { click.up = true; click.ux = mx; click.uy = my; }
        if (!buttons) { l->mouse(l, MOUSE_UP, x, y, up, 0, 0); grab = NULL; hit_dirty = true; }
        else l->mouse(l, MOUSE_UP, x, y, up, 0, 0);
    } else if (moved) l->mouse(l, MOUSE_MOVE, x, y, buttons, 0, 0);
    if (e->wheel && l->mouse) l->mouse(l, MOUSE_WHEEL, x, y, 0, e->wheel, 0);
}
void pointer_refresh(void) {
    hit_dirty = false;
    if (grab || drag.w || file.l.on || menu_active()) return;
    struct layer *l = layer_at(mx, my);
    if (l == hot) return;
    struct mouse_event e = {.buttons = buttons};
    pointer(&e);
}

/* ---- keyboard ---- */
static bool shortcut(const struct key_event *k) {
    static bool super_alone;
    if (k->code == KEY_LSUPER || k->code == KEY_RSUPER) { if (k->down) super_alone = true; else if (super_alone) { super_alone = false; menu_close(); apps_toggle(); } return true; }
    if (k->down) super_alone = false;
    if (switcher_active()) {
        if (!k->down && (k->code == KEY_LALT || k->code == KEY_RALT)) { switcher_commit(); return true; }
        if (k->down && k->code == KEY_TAB) switcher_step(k->mods & MOD_SHIFT ? -1 : 1);
        return true;
    }
    if (!k->down) return false;
    bool game = focus && focus->flags & WIN_KEYS;
    if (k->code == KEY_POWER) { power_button(); return true; }
    if (k->code == KEY_MUTE) { volume_change(0, true); return true; }
    if (k->code == KEY_VOLDOWN || k->code == KEY_VOLUP) { volume_change(k->code == KEY_VOLUP ? 6 : -6, false); return true; }
    if (k->mods & MOD_ALT) {
        if (k->code == KEY_TAB) { switcher_step(k->mods & MOD_SHIFT ? -1 : 1); return true; }
        if (k->code == KEY_F4) { if (focus) win_close(focus); return true; }
    }
    if (!game && (k->mods & MOD_CTRL) && (k->mods & MOD_ALT)) {
        if (k->ch == 't' || k->code == KEY_T) { launch("/apps/terminal", NULL); return true; }
        if (k->code == KEY_DELETE) { launch("/apps/monitor", NULL); return true; }
    }
    if ((k->mods & (game ? MOD_SUPER : MOD_CTRL | MOD_SUPER)) && k->code == KEY_SPACE) { apps_toggle(); return true; }
    if (!game && k->code == KEY_F10 && !k->mods) { menu_open_bar(); return true; }
    if (!(k->mods & MOD_SUPER)) return false;
    switch (k->code) {
    case KEY_LEFT: if (focus) win_snap(focus, -1); return true;
    case KEY_RIGHT: if (focus) win_snap(focus, 1); return true;
    case KEY_UP: if (focus) win_maximize(focus, true); return true;
    case KEY_DOWN: if (focus) { if (focus->full) win_full(focus, false); else if (focus->maximized) win_maximize(focus, false); else win_minimize(focus); } return true;
    }
    switch (k->ch) {
    case 'd': show_desktop(); return true;
    case 'e': launch("/apps/files", NULL); return true;
    case 't': launch("/apps/terminal", NULL); return true;
    case 'l': guard_lock(); return true;
    case 'i': launch("/apps/settings", NULL); return true;
    case 's': screenshot(); return true;
    case 'w': if (focus) win_close(focus); return true;
    case 'm': if (focus) win_minimize(focus); return true;
    case 'h': if (focus) app_hide(focus->icon, false); return true;
    case 'q': if (focus) app_quit_all(focus->icon); return true;
    }
    return false;
}
void keyboard(const struct key_event *k) {
    mods = k->mods;
    last_input = now;
    if (guard_active()) { guard_key(k); return; }
    if (file.l.on && k->down && k->code == KEY_ESC) { layer_show(&file.l, false); return; }
    if (shortcut(k)) return;
    if (menu_active()) { if (k->down) menu_key(k); return; }
    if (overlay_key(k)) return;
    if (focus) to_client(focus, GUI_KEY, k->code, k->down, k->mods, k->ch, 0, 0);
    else if (k->down) desk_key(k);
}

/* ---- time ---- */
int windows_tick(void) {
    int wait = 1000;
    for (int i = 0; i < nz; i++) {
        struct win *w = z[i];
        if (w->anim.ms) {
            float t = MIN((float)(now - w->anim.t0) / (float)w->anim.ms, 1.f), e = 1 - (1 - t) * (1 - t) * (1 - t);
            struct rect a = w->anim.from, b = w->anim.to;
            if (now < w->anim.t0) e = 0;
            #define LERP(f) (a.f + (int)((float)(b.f - a.f) * e))
            struct rect r = t >= 1 ? b : R(LERP(x), LERP(y), LERP(w), LERP(h));
            if (t >= 1) w->anim.ms = 0;
            place(w, r);
            wait = 0;
        }
        if (w->waiting) { /* a client that does not answer still gets moved */
            if (now >= w->asked_at + 400) set_rect(w, w->want); else wait = MIN(wait, (int)(w->asked_at + 400 - now));
        }
        if (!w->kill_at) continue;
        if (now >= w->kill_at) {
            char t[128];
            snprintf(t, sizeof t, "%s did not respond and was closed.", w->title);
            kill(w->pid);
            w->kill_at = now + 3000;
            toast("Program closed", t);
        } else wait = MIN(wait, (int)(w->kill_at - now));
    }
    return wait;
}
void wm_init(void) {
    mx = scr.w / 2; my = scr.h / 2;
    snap = (struct layer){.z = Z_SNAP, .shadow = SH_TILE};
    file.l = (struct layer){.z = Z_DRAG, .px = &file.px};
    layer_add(&snap);
    layer_add(&file.l);
}
