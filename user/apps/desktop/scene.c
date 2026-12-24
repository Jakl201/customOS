/* The scene: layers from the wallpaper up to the cursor, their glass, shadows and animations, and the copy to the screen. */
#include "desktop.h"
#include <picture.h>

struct canvas scr, wall;
u64 now;
bool hit_dirty;
int bright = 256, warm, fade = 0;
static struct canvas scratch;           /* what lies below a glass surface is painted here */
static struct display_info di;
static struct layer *L[256];
static int nl;
static struct { struct rect r; int z; } D[96];
static int nd;

bool display_open(void) {
    static size_t mapped;
    if (di.fb) munmap(di.fb, mapped);
    int e = (int)SC(display_acquire, &di);
    if (e) { printf("desktop: no display: %s\n", strerror(e)); return false; }
    mapped = (size_t)di.pitch * di.height;
    canvas_free(&scr); canvas_free(&wall); canvas_free(&scratch);
    scr = canvas_new((int)di.width, (int)di.height);
    wall = canvas_new(scr.w, scr.h);
    scratch = canvas_new(scr.w, scr.h);
    return scr.px && wall.px && scratch.px;
}

/* ---- shadows ---- */
static const struct { int blur, dy, light, dark, blur2, alpha2; } shadows[SH_COUNT] = {
    [SH_WINDOW] = {58, 20, 96, 150, 4, 62}, [SH_IDLE] = {36, 12, 54, 96, 4, 44}, [SH_MENU] = {36, 10, 72, 130, 3, 46},
    [SH_PANEL] = {60, 18, 76, 136, 4, 40}, [SH_DOCK] = {34, 8, 58, 104, 3, 26}, [SH_TILE] = {22, 5, 44, 86, 2, 26},
};
static int reach(int s) { return s ? shadows[s].blur / 2 * 3 + shadows[s].dy + 1 : 0; }
static void cast(struct canvas *c, struct rect r, int radius, int s) {
    if (!s) return;
    g_shadow(c, r, radius, shadows[s].blur, shadows[s].dy, T.dark ? shadows[s].dark : shadows[s].light);
    g_shadow(c, r, radius, shadows[s].blur2, 1, shadows[s].alpha2);
}

/* ---- layers ---- */
void layer_sort(void) { hit_dirty = true; for (int i = 1; i < nl; i++) { struct layer *l = L[i]; int j = i; for (; j && L[j - 1]->z > l->z; j--) L[j] = L[j - 1]; L[j] = l; } }
void layer_add(struct layer *l) { if (l->added || nl == (int)ARRAY_LEN(L)) return; l->added = true; L[nl++] = l; layer_sort(); }
void layer_remove(struct layer *l) {
    if (!l->added) return;
    layer_damage(l);
    int i = 0;
    while (L[i] != l) i++;
    memmove(L + i, L + i + 1, (size_t)(--nl - i) * sizeof *L);
    l->added = false;
    for (int k = 0; k < MAX_GLASS; k++) canvas_free(&l->p[k].c);
    canvas_free(&l->fx.pic);
}
struct frect grown(struct rect r, float k) { float w = (float)r.w * k, h = (float)r.h * k; return (struct frect){(float)r.x + ((float)r.w - w) / 2, (float)r.y + ((float)r.h - h) / 2, w, h}; }
static float progress(const struct layer *l, float *raw) {
    float t = l->fx.ms ? (float)(now - l->fx.t0) / (float)l->fx.ms : 1;
    t = now < l->fx.t0 ? 0 : MIN(t, 1.f);
    if (raw) *raw = t;
    return 1 - (1 - t) * (1 - t) * (1 - t);
}
static struct frect fx_rect(const struct layer *l, float *alpha) {
    float e = progress(l, NULL);
    const struct frect *a = &l->fx.a, *b = &l->fx.b;
    if (alpha) *alpha = l->fx.fa + (l->fx.fb - l->fx.fa) * e;
    return (struct frect){a->x + (b->x - a->x) * e, a->y + (b->y - a->y) * e, a->w + (b->w - a->w) * e, a->h + (b->h - a->h) * e};
}
static struct rect extent(const struct layer *l) {
    int m = reach(l->shadow);
    if (l->fx.kind == FX_SCALE) {
        struct frect f = fx_rect(l, NULL);
        float k = f.w / (float)MAX(l->r.w, 1) * (float)l->fx.margin + 2;
        return R((int)(f.x - k), (int)(f.y - k), (int)(f.w + 2 * k) + 2, (int)(f.h + 2 * k) + 2);
    }
    if (l->fx.kind == FX_GENIE) {
        const struct frect *a = &l->fx.a, *b = &l->fx.b;
        int x0 = (int)MIN(a->x, b->x), y0 = (int)MIN(a->y, b->y), x1 = (int)MAX(a->x + a->w, b->x + b->w), y1 = (int)MAX(a->y + a->h, b->y + b->h);
        return r_inset(R(x0, y0, x1 - x0, y1 - y0), -m);
    }
    if (l->window || !l->ng) return r_inset(l->r, -m);
    struct rect r = l->r; /* panels: the content may be larger than the glass */
    for (int i = 0; i < l->ng; i++) r = r_or(r, r_inset(r_move(l->g[i].r, l->r.x, l->r.y), -m));
    return r;
}
void layer_damage(struct layer *l) { if (l->on) damage(extent(l), l->z); }
void layer_show(struct layer *l, bool on) {
    if (l->on == on) return;
    hit_dirty = true;
    if (!on) { layer_damage(l); l->on = false; l->fx.kind = FX_NONE; canvas_free(&l->fx.pic); return; }
    l->on = true;
    layer_damage(l);
}
/* The part of the body that hides everything below it. */
static bool covers(const struct layer *l, struct rect d) {
    if (!l->on || l->fx.kind || !l->solid || !l->px->px || !r_within(d, r_and(l->r, R(l->r.x, l->r.y, l->px->w, l->px->h)))) return false;
    int k = l->radius ? l->radius * 3 / 2 + 1 : 0, x1 = l->r.x + l->r.w - k, y1 = l->r.y + l->r.h - k;
    if ((d.x < l->r.x + k || d.x + d.w > x1) && (d.y < l->r.y + k || d.y + d.h > y1)) return false;
    for (int i = 0; i < l->ng; i++) if (!r_empty(r_and(d, r_move(l->g[i].r, l->r.x, l->r.y)))) return false;
    return true;
}
struct layer *layer_at(int x, int y) {
    for (int i = nl - 1; i >= 0; i--) {
        struct layer *l = L[i];
        if (!l->on || !l->mouse || (l->fx.kind && l->fx.fb < .5f)) continue;
        if (l->hit) { if (l->hit(l, x - l->r.x, y - l->r.y)) return l; continue; }
        for (int k = 0; k < l->ng; k++) if (r_has(l->g[k].r, x - l->r.x, y - l->r.y)) return l;
    }
    return NULL;
}

/* ---- drawing one layer ---- */
/* Window sinking into the dock: every line of the picture gets its own width, the lower ones close in first. */
static void draw_genie(struct canvas *c, struct layer *l) {
    float t, e;
    progress(l, &t);
    if (l->fx.fb > l->fx.fa) t = 1 - t; /* coming back */
    const struct frect *w = l->fx.fb > l->fx.fa ? &l->fx.b : &l->fx.a, *d = l->fx.fb > l->fx.fa ? &l->fx.a : &l->fx.b;
    float bend = CLAMP(t / .5f, 0.f, 1.f), slide = CLAMP((t - .22f) / .78f, 0.f, 1.f);
    bend = bend * bend * (3 - 2 * bend); slide = slide * slide * (3 - 2 * slide);
    float end = d->y + d->h, top = w->y + (end - w->y) * slide, bottom = w->y + w->h + (end - w->y - w->h) * bend, H = MAX(bottom - top, 1.f), span = MAX(end - w->y, 1.f);
    const struct canvas *s = &l->fx.pic;
    int m = l->fx.margin, y0 = MAX(c->clip.y, (int)top), y1 = MIN(c->clip.y + c->clip.h, (int)MIN(bottom, end));
    for (int y = y0; y < y1; y++) {
        e = CLAMP(((float)y - w->y) / span, 0.f, 1.f);
        e = e * e * (3 - 2 * e) * bend;
        float x = w->x + (d->x - w->x) * e, ww = w->w + (d->w - w->w) * e, v = ((float)y + .5f - top) / H * w->h;
        int row = CLAMP((int)v + m, 0, s->h - 1), ix0 = MAX(c->clip.x, (int)x), ix1 = MIN(c->clip.x + c->clip.w, (int)(x + ww));
        const u32 *p = s->px + row * s->stride + m;
        u32 *o = c->px + y * c->stride;
        i32 du = (i32)(w->w / MAX(ww, 1.f) * 65536);
        i64 u = (i64)((((float)ix0 + .5f - x) * w->w / MAX(ww, 1.f) - .5f) * 65536);
        for (int i = ix0; i < ix1; i++, u += du) {
            int k = CLAMP((int)(u >> 16), 0, (int)w->w - 2);
            o[i] = px_over(o[i], mix(p[k], p[k + 1], (int)(u >> 8 & 255)));
        }
    }
}
static void draw_body(struct canvas *c, struct layer *l) {
    struct rect b = l->r;
    if (l->window) cast(c, b, l->radius, l->shadow);
    for (int i = 0; i < l->ng; i++) {
        struct rect g = r_move(l->g[i].r, b.x, b.y);
        const struct canvas *p = &l->p[i].c;
        if (!l->window) cast(c, g, l->g[i].radius, l->shadow);
        if (!p->px || !r_eq(R(0, 0, l->p[i].at.w, l->p[i].at.h), R(0, 0, g.w, g.h))) continue;
        if (l->window) g_over_round(c, b, l->radius, g.x, g.y, p, R(0, 0, g.w, g.h), 255); else g_over(c, g.x, g.y, p, R(0, 0, g.w, g.h), 255);
    }
    if (l->under) l->under(l, c);
    if (l->px && l->px->px) {
        if (l->window) g_over_round(c, b, l->radius, b.x, b.y, l->px, R(0, 0, l->px->w, l->px->h), 255);
        else g_over(c, b.x, b.y, l->px, R(0, 0, l->px->w, l->px->h), 255);
    }
    if (l->over) l->over(l, c);
}
static void draw_layer(struct canvas *c, struct layer *l) {
    if (r_empty(r_and(c->clip, extent(l)))) return;
    if (l->fx.kind == FX_GENIE) draw_genie(c, l);
    else if (l->fx.kind) {
        float a;
        struct frect f = fx_rect(l, &a);
        float k = f.w / (float)MAX(l->r.w, 1), ky = f.h / (float)MAX(l->r.h, 1), m = (float)l->fx.margin;
        g_scaled(c, f.x - m * k, f.y - m * ky, f.w + 2 * m * k, f.h + 2 * m * ky, &l->fx.pic, (int)(a * 255));
    } else draw_body(c, l);
}
/* Everything below layer number `upto` inside d. */
static void paint(struct canvas *c, struct rect d, int upto) {
    int i = upto - 1;
    while (i >= 0 && !covers(L[i], d)) i--;
    c->clip = d;
    if (i < 0) { g_blit(c, d.x, d.y, &wall, d); i = 0; }
    for (; i < upto; i++) if (L[i]->on) draw_layer(c, L[i]);
    c->clip = R(0, 0, c->w, c->h);
}

/* ---- glass ---- */
static void render_plate(int i, int k) {
    static struct backdrop b;
    struct layer *l = L[i];
    struct glass_region *g = &l->g[k];
    struct plate *p = &l->p[k];
    struct rect s = r_move(g->r, l->r.x, l->r.y);
    p->at = s;
    p->dirty = false;
    if (r_empty(s)) return;
    if (p->c.w != s.w || p->c.h != s.h) { canvas_free(&p->c); p->c = canvas_new(s.w, s.h); if (!p->c.px) return; }
    paint(&scratch, r_and(r_inset(s, -glass_reach(g->style) - 4), R(0, 0, scr.w, scr.h)), i);
    backdrop_take(&b, &scratch, s, g->style, T.dark);
    glass_plate(&p->c, s, l->window ? -g->radius : g->radius, g->style, T.dark, &b);
}
static void refresh_glass(int i) {
    struct layer *l = L[i];
    if (!l->on || l->fx.kind) return;
    for (int k = 0; k < l->ng; k++) {
        struct plate *p = &l->p[k];
        struct rect s = r_move(l->g[k].r, l->r.x, l->r.y), near = r_inset(s, -glass_reach(l->g[k].style));
        if (!r_eq(p->at, s)) p->dirty = true;
        for (int j = 0; j < nd && !p->dirty; j++) if (D[j].z < l->z && !r_empty(r_and(D[j].r, near))) p->dirty = true;
        s = r_and(s, R(0, 0, scr.w, scr.h));
        if (!p->dirty || r_empty(s)) continue;
        bool hidden = false;
        for (int j = i + 1; j < nl && !hidden; j++) hidden = covers(L[j], s);
        if (hidden) continue; /* stays dirty until it can be seen */
        render_plate(i, k);
        damage(s, l->z);
    }
}

/* ---- damage ---- */
void damage(struct rect r, int lz) {
    r = r_and(r, R(0, 0, scr.w, scr.h));
    if (r_empty(r)) return;
    for (int i = 0; i < nd; i++) if (D[i].z == lz && r_within(r, D[i].r)) return;
    if (nd == (int)ARRAY_LEN(D)) { D[nd - 1].r = r_or(D[nd - 1].r, r); D[nd - 1].z = MIN(D[nd - 1].z, lz); return; }
    D[nd].r = r;
    D[nd++].z = lz;
}
void damage_all(void) { damage(R(0, 0, scr.w, scr.h), -1); }

/* ---- animation: a layer is drawn once into a picture, which then moves ---- */
void layer_fx(struct layer *l, int kind, int ms, struct frect from, struct frect to, float fa, float fb, void (*done)(struct layer *)) {
    if (!l->added) return;
    int i = 0;
    while (L[i] != l) i++;
    if (l->fx.kind == FX_SCALE && kind == FX_SCALE) { from = fx_rect(l, &fa); layer_damage(l); } /* continue from where it is */
    else {
        l->on = true;
        l->fx.kind = FX_NONE;
        layer_damage(l);
        int m = l->fx.margin = reach(l->shadow);
        canvas_free(&l->fx.pic);
        l->fx.pic = canvas_new(l->r.w + 2 * m, l->r.h + 2 * m);
        if (!l->fx.pic.px) { if (done) done(l); return; }
        for (int k = 0; k < l->ng; k++) render_plate(i, k);
        struct rect keep = l->r;
        l->r.x = l->r.y = m;
        draw_body(&l->fx.pic, l);
        l->r = keep;
    }
    l->fx.kind = kind; l->fx.ms = ms; l->fx.t0 = clock_ms(); l->fx.a = from; l->fx.b = to; l->fx.fa = fa; l->fx.fb = fb; l->fx.done = done;
    layer_damage(l);
}
bool scene_tick(void) {
    static u64 last;
    bool busy = false;
    u64 t = now;
    for (int i = 0; i < nl; i++) {
        struct layer *l = L[i];
        if (!l->fx.kind) continue;
        now = last; layer_damage(l); now = t; layer_damage(l); /* where it was, where it is */
        if (t < l->fx.t0 + (u64)l->fx.ms) { busy = true; continue; }
        l->fx.kind = FX_NONE;
        canvas_free(&l->fx.pic);
        layer_damage(l);
        int n = nl;
        if (l->fx.done) l->fx.done(l);
        if (nl != n) i = -1; /* the layer may be gone */
    }
    last = t;
    return busy;
}

/* ---- the software cursor ---- */
static struct { struct canvas c; int hx, hy; } cur[CUR_NONE + 1]; /* that of CUR_NONE stays empty */
static int shape;
static void outline_cursor(struct canvas *c) { /* the current path: black with a white edge and a soft shadow */
    struct paint white = solid(0xFFFFFFFF), black = solid(0xFF0B0B0D);
    struct canvas t = canvas_new(c->w, c->h);
    g_stroke(&t, 2.6f, &black); g_path(&t, &black);
    g_blur(&t, R(0, 0, t.w, t.h), 1);
    g_over(c, 0, 1, &t, R(0, 0, t.w, t.h), 90);
    canvas_free(&t);
    g_stroke(c, 2.4f, &white); g_path(c, &white); g_path(c, &black);
}
static void bars(struct canvas *c, float w1, float w2, void (*path)(void)) {
    struct paint white = solid(0xFFFFFFFF), black = solid(0xFF0B0B0D), sh = solid(0x48000000);
    path_new(0, 1, 1, 1); path(); g_stroke(c, w1 + .8f, &sh);
    path_new(0, 0, 1, 1); path(); g_stroke(c, w1, &white); path_new(0, 0, 1, 1); path(); g_stroke(c, w2, &black);
}
static void p_text(void) { path_move(9, 5); path_quad(12, 5, 12, 7.5f); path_line(12, 18.5f); path_quad(12, 21, 9, 21); path_move(15, 5); path_quad(12, 5, 12, 7.5f); path_move(12, 18.5f); path_quad(12, 21, 15, 21); }
static void p_h(void) { path_move(4, 12); path_line(20, 12); path_move(8, 8); path_line(4, 12); path_line(8, 16); path_move(16, 8); path_line(20, 12); path_line(16, 16); }
static void p_v(void) { path_move(12, 4); path_line(12, 20); path_move(8, 8); path_line(12, 4); path_line(16, 8); path_move(8, 16); path_line(12, 20); path_line(16, 16); }
static void p_nwse(void) { path_move(6, 6); path_line(18, 18); path_move(6, 11.5f); path_line(6, 6); path_line(11.5f, 6); path_move(18, 12.5f); path_line(18, 18); path_line(12.5f, 18); }
static void p_nesw(void) { path_move(18, 6); path_line(6, 18); path_move(12.5f, 6); path_line(18, 6); path_line(18, 11.5f); path_move(6, 12.5f); path_line(6, 18); path_line(11.5f, 18); }
static void p_move(void) { p_h(); p_v(); }
static void p_cross(void) { path_move(12, 4); path_line(12, 20); path_move(4, 12); path_line(20, 12); }
static void cursors_make(void) {
    static void (*const lines[])(void) = {[CUR_TEXT] = p_text, [CUR_H] = p_h, [CUR_V] = p_v, [CUR_NWSE] = p_nwse, [CUR_NESW] = p_nesw, [CUR_MOVE] = p_move, [CUR_CROSS] = p_cross};
    for (int i = 0; i <= CUR_NONE; i++) {
        cur[i].c = canvas_new(26, 28);
        cur[i].hx = cur[i].hy = 12;
        if (i == CUR_ARROW) {
            path_new(3, 3, 1.02f, 1.02f);
            path_move(0, 0); path_line(0, 16.2f); path_line(3.9f, 12.6f); path_line(6.6f, 18.7f); path_line(9.2f, 17.6f); path_line(6.5f, 11.6f); path_line(11.8f, 11.6f); path_close();
            outline_cursor(&cur[i].c);
            cur[i].hx = cur[i].hy = 3;
        } else if (i == CUR_HAND) {
            path_new(2, 2, 1, 1);
            path_move(8, 12.4f); path_line(8, 3.4f); path_quad(8, 1.6f, 9.7f, 1.6f); path_quad(11.4f, 1.6f, 11.4f, 3.4f); path_line(11.4f, 8.4f); path_line(17.4f, 9.8f); path_quad(19.4f, 10.4f, 19, 12.6f); path_line(17.8f, 18.4f); path_quad(17.4f, 20.6f, 15.2f, 20.6f); path_line(10.6f, 20.6f);
            path_quad(9, 20.6f, 8, 19.2f); path_line(4.2f, 14.2f); path_quad(3.2f, 12.6f, 4.6f, 11.8f); path_quad(5.8f, 11.2f, 6.8f, 12); path_close();
            outline_cursor(&cur[i].c);
            cur[i].hx = 11; cur[i].hy = 4;
        } else if (i != CUR_NONE) bars(&cur[i].c, 3.6f, 1.7f, lines[i]);
    }
}
static struct rect cursor_rect(int x, int y) { return R(x - cur[shape].hx, y - cur[shape].hy, cur[shape].c.w, cur[shape].c.h); }

/* ---- to the screen, with brightness, night light and the cursor ---- */
static void present(struct rect r) {
    static u32 line[4096];
    r = r_and(r, R(0, 0, MIN(scr.w, 4096), scr.h));
    if (r_empty(r)) return;
    int b = bright * fade >> 8;
    u16 k[3] = {(u16)(b * (256 - warm * 110 / 256) >> 8), (u16)(b * (256 - warm * 42 / 256) >> 8), (u16)b};
    bool dim = b != 256 || warm;
    struct rect cr = cursor_rect(mx, my);
    struct canvas *cc = &cur[shape].c;
    for (int y = r.y; y < r.y + r.h; y++) {
        u32 *s = scr.px + y * scr.stride + r.x, *d = (u32 *)((u8 *)di.fb + (size_t)y * di.pitch) + r.x;
        bool ptr = y >= cr.y && y < cr.y + cr.h && cr.x < r.x + r.w && cr.x + cr.w > r.x && fade;
        if (!dim && !ptr && !di.swapped) { memcpy(d, s, (size_t)r.w * 4); continue; }
        memcpy(line, s, (size_t)r.w * 4);
        if (ptr) for (int x = 0; x < cr.w; x++) { int q = cr.x + x - r.x; if (q >= 0 && q < r.w) line[q] = px_over(line[q], cc->px[(y - cr.y) * cc->stride + x]); }
        if (dim) g_dim(line, r.w, k);
        if (di.swapped) for (int x = 0; x < r.w; x++) line[x] = (line[x] & 0xFF00FF00) | (line[x] >> 16 & 0xFF) | (line[x] & 0xFF) << 16;
        memcpy(d, line, (size_t)r.w * 4);
    }
}
void scene_expose(void) { present(R(0, 0, scr.w, scr.h)); }
void cursor_set(int s) {
    if (s == shape) return;
    struct rect old = cursor_rect(mx, my);
    shape = s;
    present(r_or(old, cursor_rect(mx, my)));
}
void cursor_moved(int ox, int oy) {
    struct rect a = cursor_rect(ox, oy), b = cursor_rect(mx, my);
    if (r_empty(r_and(a, b))) { present(a); present(b); } else present(r_or(a, b));
}

bool scene_pending(void) { return nd > 0; }
static struct { u64 since, sum, longest; int n; } drawn;
void scene_frame(void) {
    if (!cur[0].c.px) cursors_make();
    if (!nd) return;
    u64 t = clock_ns();
    for (int i = 0; i < nl; i++) refresh_glass(i); /* bottom to top, so changes travel through stacked glass */
    struct rect u[24];
    int n = 0;
    for (int i = 0; i < nd; i++) { /* join what overlaps */
        struct rect r = D[i].r;
        for (int k = 0; k < n; k++) if (!r_empty(r_and(r_inset(u[k], -8), r))) { r = r_or(u[k], r); u[k] = u[--n]; k = -1; }
        if (n == (int)ARRAY_LEN(u)) r = r_or(r, u[--n]);
        u[n++] = r;
    }
    nd = 0;
    for (int i = 0; i < n; i++) { paint(&scr, u[i], nl); present(u[i]); }
    t = clock_ns() - t;
    drawn.n++; drawn.sum += t; drawn.longest = MAX(drawn.longest, t);
}
void scene_report(int reply) {
    struct msg m = {.type = GUI_FRAMES};
    u64 t = clock_ns();
    m.d[0] = drawn.n; m.d[1] = (int)(drawn.sum / (u64)MAX(drawn.n, 1) / 1000); m.d[2] = (int)(drawn.longest / 1000); m.d[3] = (int)((t - drawn.since) / 1000000);
    port_send(reply, &m);
    memset(&drawn, 0, sizeof drawn);
    drawn.since = t;
}

/* ---- wallpaper ---- */
void wallpaper_make(void) {
    char v[PATH_MAX] = "flow";
    struct canvas p;
    config_get("wallpaper", v, sizeof v);
    if (v[0] == '/' && picture_small(v, 2 * MAX(wall.w, wall.h), &p)) { /* fill the screen, keep the proportions */
        g_fill(&wall, R(0, 0, wall.w, wall.h), 0xFF000000); /* below what is transparent */
        float k = MAX((float)wall.w / (float)p.w, (float)wall.h / (float)p.h), w = (float)p.w * k, h = (float)p.h * k;
        g_scaled(&wall, ((float)wall.w - w) / 2, ((float)wall.h - h) / 2, w, h, &p, 255);
        canvas_free(&p);
    } else wallpaper_draw(&wall, v, T.dark);
    for (int i = 0; i < nl; i++) for (int k = 0; k < L[i]->ng; k++) L[i]->p[k].dirty = true;
    damage_all();
}
bool bar_on_light(void) {
    u64 sum = 0;
    int n = 0;
    for (int y = 4; y < BAR_H; y += 6) for (int x = 0; x < wall.w; x += 16, n++) sum += (u64)luma(wall.px[y * wall.stride + x]);
    return n && sum / (u64)n > 172;
}
void farewell(const char *text) { /* fade to black, then the logo */
    for (int i = 0, f0 = fade; i <= 12; i++) { fade = f0 * (12 - i) / 12; present(R(0, 0, scr.w, scr.h)); sleep_ms(14); }
    g_fill(&scr, R(0, 0, scr.w, scr.h), 0xFF000000);
    struct paint p = solid(0xFFF5F7FA);
    path_new(0, 0, 1, 1); logo_star((float)scr.w / 2, (float)scr.h * .4f, 50); g_path(&scr, &p);
    g_text_fit(&scr, FT(REGULAR, 150), R(0, scr.h * 2 / 3 - 14, scr.w, 28), text, 0xFF9A9CA3, 0);
    fade = 256; bright = 256; warm = 0;
    mx = my = -100;
    present(R(0, 0, scr.w, scr.h));
}
