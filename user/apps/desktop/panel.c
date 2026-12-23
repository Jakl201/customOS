/* Shell surfaces drawn with the toolkit. Every panel is a layer with its own canvas and input state. */
#include "desktop.h"

static struct panel *P[64];
static int np;

static void run(struct panel *p) {
    struct ui *u = &p->u;
    struct layer *l = &p->l;
    p->dirty = false;
    if (!p->px.px || p->drawing) return;
    p->drawing = true;
    for (int i = 0; i < 6; i++) {
        u->now = clock_ms();
        u->c = p->px;
        u->w = p->px.w; u->h = p->px.h;
        u->cursor = CUR_ARROW;
        u->again = u->moving = false;
        u->live = R(0, 0, u->w, u->h);
        u->ng = 0;
        u->focused = p->keys;
        g_clear(&u->c, u->live, 0);
        if (g_readout) g_readout->n = g_readout->mark;
        p->frame(u);
        if (u->released) u->active = 0;
        u->pressed = u->released = u->right = u->dbl = false;
        u->wheel = u->key = u->ch = 0;
        if (!u->again || p->moved) break;
    }
    p->drawing = false;
    if (l->ng != u->ng || memcmp(l->g, u->g, (size_t)u->ng * sizeof *l->g)) {
        layer_damage(l);
        for (int i = 0; i < u->ng; i++) { if (i >= l->ng || l->g[i].style != u->g[i].style || l->g[i].radius != u->g[i].radius) l->p[i].dirty = true; l->g[i] = u->g[i]; }
        l->ng = u->ng;
        layer_damage(l);
        hit_dirty = true;
    } else if (l->on) damage(l->r, l->z);
    if (p->moved) { p->moved = false; panel_place(p, p->next); }
}
void panel_mouse(struct layer *l, int kind, int x, int y, int btn, int wheel, int clicks) {
    struct panel *p = (struct panel *)l;
    struct ui *u = &p->u;
    u->mx = x; u->my = y;
    u->carry = btn & 64;
    switch (kind) {
    case MOUSE_DOWN:
        if (btn & 2) u->right = true; else { u->pressed = u->down = true; u->dbl = clicks >= 2; }
        u->press_x = x; u->press_y = y;
        break;
    case MOUSE_UP: if (!u->down) return; u->down = false; u->released = true; break;
    case MOUSE_WHEEL: u->wheel = wheel; break;
    case MOUSE_LEAVE: u->mx = u->my = -1; p->dirty = true; return;
    default: p->dirty = true; return;
    }
    run(p);
    cursor_set(u->cursor);
}
void panel_init(struct panel *p, int lz, int shadow, void (*frame)(struct ui *)) {
    p->l.z = lz;
    p->l.shadow = shadow;
    p->l.px = &p->px;
    p->l.mouse = panel_mouse;
    p->frame = frame;
    p->u.mx = p->u.my = -1;
    layer_add(&p->l);
    if (np < (int)ARRAY_LEN(P)) P[np++] = p;
}
void panel_place(struct panel *p, struct rect r) {
    if (p->drawing) { p->next = r; p->moved = true; return; } /* the frame still draws into the canvas; a click in it had this effect */
    if (!r_eq(p->l.r, r)) { layer_damage(&p->l); p->l.r = r; layer_damage(&p->l); hit_dirty = true; }
    if (p->px.w != r.w || p->px.h != r.h) { canvas_free(&p->px); p->px = canvas_new(r.w, r.h); }
    p->dirty = true;
}
static struct frect shrunk(const struct panel *p, float k) {
    struct frect f = FR(p->l.r);
    return (struct frect){f.x + f.w * p->ax * (1 - k), f.y + f.h * p->ay * (1 - k), f.w * k, f.h * k};
}
void panel_open(struct panel *p, struct rect r, float ax, float ay) {
    p->ax = ax; p->ay = ay;
    p->u.down = false; p->u.active = 0;
    bool in = r_has(r, mx, my);
    p->u.mx = in ? mx - r.x : -1; p->u.my = in ? my - r.y : -1;
    if (p->l.fx.kind) layer_show(&p->l, false);
    panel_place(p, r);
    run(p);
    layer_fx(&p->l, FX_SCALE, 180, shrunk(p, .9f), FR(r), 0, 1, NULL);
}
static void gone(struct layer *l) { layer_show(l, false); }
bool panel_shown(const struct panel *p) { return p->l.on && !(p->l.fx.kind && p->l.fx.fb == 0); }
void panel_close(struct panel *p) { if (panel_shown(p)) layer_fx(&p->l, FX_SCALE, 130, FR(p->l.r), shrunk(p, .95f), 1, 0, gone); }
void panel_key(struct panel *p, const struct key_event *k) {
    p->u.mods = k->mods;
    if (!k->down) return;
    p->u.key = k->code; p->u.ch = k->ch;
    run(p);
}
int panels_run(void) {
    int wait = 1000, blink = (int)(now / 530 & 1);
    for (int i = 0; i < np; i++) {
        struct panel *p = P[i];
        if (!p->l.on) continue;
        if (p->u.focus && p->keys) { if (blink != p->blink) p->dirty = true; p->blink = blink; wait = MIN(wait, 530 - (int)(now % 530)); }
        if (p->u.moving && now >= p->u.now + 14) p->dirty = true;
        if (p->dirty) run(p);
        if (p->u.moving) wait = MIN(wait, 15);
    }
    return wait;
}
void panels_read(struct readout *o) { /* the visible ones, from the bottom to the top */
    g_readout = o;
    for (int z0 = guard_active() ? Z_GUARD : 0; z0 <= Z_GUARD; z0 += 1000) for (int i = 0; i < np; i++) {
        struct panel *p = P[i];
        if (p->l.z / 1000 * 1000 != z0 || !panel_shown(p)) continue;
        static const char *const names[] = {"=widget", "=window", "=snap", "=dock", "=bar", "=panel", "=menu", "=note", "=dialog", "=dialog", "=guard"};
        readout_line(o, p->l.r.x, p->l.r.y, p->l.r.w, p->l.r.h, names[MIN(z0 / 1000, 10)], -1);
        o->mark = o->n;
        o->px = p->px.px; o->dx = p->l.r.x; o->dy = p->l.r.y;
        run(p);
    }
    g_readout = NULL;
}
void panels_dirty(void) { for (int i = 0; i < np; i++) P[i]->dirty = true; }
