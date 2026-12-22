/* Text: outline fonts (.nvf) rendered on demand at any size, with quarter-pixel positions, kerning and a glyph cache. */
#include <gfx.h>

struct face_data {
    int glyphs, kerns, asc, desc, xh, cap, mono;
    const struct { u16 cp, adv; u32 off; } *g;
    const struct { u16 a, b; i16 v, pad; } *k;
    const i16 *d;
    u16 ascii[128];
};
struct glyph { int font; u32 key; i16 x, y, w, h; float adv; u8 *cov; };

static const char *const names[] = {"light", "regular", "medium", "semibold", "bold", "mono", "monobold"};
static const struct face_data *face_get(int id) {
    static struct face_data all[SYMBOLS];
    struct face_data *f = &all[id];
    if (f->g) return f;
    char p[64];
    snprintf(p, sizeof p, "/sys/fonts/%s.nvf", names[id]);
    u8 *d = read_file(p, NULL);
    if (!d || memcmp(d, "NVF1", 4)) die("cannot load font %s", p);
    const i16 *h = (const i16 *)(d + 4);
    f->glyphs = (u16)h[0]; f->kerns = (u16)h[1]; f->asc = h[3]; f->desc = h[4]; f->xh = h[5]; f->cap = h[6]; f->mono = h[7];
    f->g = (const void *)(d + 24);
    f->k = (const void *)(f->g + f->glyphs);
    f->d = (const i16 *)(f->k + f->kerns);
    for (int i = 0; i < f->glyphs; i++) if (f->g[i].cp < 128) f->ascii[f->g[i].cp] = (u16)(i + 1);
    return f;
}
static int find(const struct face_data *f, u32 cp) {
    if (cp < 128 && f->ascii[cp]) return f->ascii[cp] - 1;
    int lo = 0, hi = f->glyphs - 1;
    while (lo <= hi) { int m = (lo + hi) / 2; if (f->g[m].cp == cp) return m; if (f->g[m].cp < cp) lo = m + 1; else hi = m - 1; }
    return cp == 0xFFFD ? f->ascii['?'] - 1 : find(f, 0xFFFD);
}
static int kern(const struct face_data *f, u32 a, u32 b) {
    int lo = 0, hi = f->kerns - 1;
    while (lo <= hi) {
        int m = (lo + hi) / 2;
        u32 k = (u32)f->k[m].a << 16 | f->k[m].b, w = a << 16 | b;
        if (k == w) return f->k[m].v;
        if (k < w) lo = m + 1; else hi = m - 1;
    }
    return 0;
}
const struct font *font_get(int id) {
    static struct font tab[64];
    static int n;
    static const struct font *last;
    if (last && last->id == id) return last;
    for (int i = 0; i < n; i++) if (tab[i].id == id) return last = &tab[i];
    struct font *f = &tab[n < (int)ARRAY_LEN(tab) ? n++ : (int)ARRAY_LEN(tab) - 1];
    const struct face_data *d = face_get(id >> 16 & 15);
    float s = (float)(id & 0xFFFF) / 10, xh = (float)d->xh * s / 1000, fit = s < 20 ? (float)(int)(xh + .5f) / xh : 1; /* small sizes: whole-pixel x-height */
    *f = (struct font){id, (int)((float)(d->asc - d->desc) * s / 1000 + .5f), (int)((float)d->asc * s / 1000 + .5f), (int)(xh * fit + .5f),
                       (int)((float)d->cap * s * fit / 1000 + .5f), s / 1000, s * fit / 1000, (float)d->mono * s / 1000, id >> 16 & SLANTED ? .19f : 0, d};
    return last = f;
}

/* ---- glyph cache ---- */
#define SLOTS 4096
static struct glyph *slot;
static int used;
static void outline(const struct face_data *f, int g, float x, float sx, float sy, float slant) {
    const i16 *d = f->d + f->g[g].off;
    path_new(x, 0, sx, -sy);
    for (int c = *d++; c > 0; c--) {
        int n = *d++;
        const i16 *p = d;
        d += n * 2;
#define PY(i) ((float)p[((i) % n) * 2 + 1])
#define PX(i) ((float)(p[((i) % n) * 2] >> 1) + PY(i) * slant)
#define ON(i) (p[((i) % n) * 2] & 1)
        int s = 0;
        while (s < n && !ON(s)) s++;
        if (s == n) { s = 0; path_move((PX(0) + PX(n - 1)) / 2, (PY(0) + PY(n - 1)) / 2); s = n - 1; }
        else path_move(PX(s), PY(s));
        for (int i = 1; i <= n; i++) {
            int a = s + i;
            if (ON(a)) { path_line(PX(a), PY(a)); continue; }
            if (ON(a + 1)) { path_quad(PX(a), PY(a), PX(a + 1), PY(a + 1)); i++; }
            else path_quad(PX(a), PY(a), (PX(a) + PX(a + 1)) / 2, (PY(a) + PY(a + 1)) / 2);
        }
        path_close();
    }
}
static struct rect path_box(float grow) {
    float b[4];
    path_bounds(b);
    if (b[2] < b[0]) return R(0, 0, 0, 0);
    int x = (int)floor(b[0] - grow), y = (int)floor(b[1] - grow);
    return R(x, y, (int)ceil(b[2] + grow) - x, (int)ceil(b[3] + grow) - y);
}
u8 *sym_mask(int index, float size, struct rect *box);
static const struct glyph *glyph_get(int font, u32 cp, int phase) {
    if (!slot && !(slot = calloc(SLOTS, sizeof *slot))) die("no memory for glyphs");
    u32 key = cp << 2 | (u32)phase, h = (key * 2654435761u ^ (u32)font * 40503u * 65537u);
    for (h = (h ^ h >> 15) & (SLOTS - 1); slot[h].font; h = (h + 1) & (SLOTS - 1)) if (slot[h].font == font && slot[h].key == key) return &slot[h];
    if (used > SLOTS * 3 / 4) { /* start over instead of evicting single entries */
        for (int i = 0; i < SLOTS; i++) free(slot[i].cov);
        memset(slot, 0, SLOTS * sizeof *slot);
        used = 0;
        return glyph_get(font, cp, phase);
    }
    struct glyph *g = &slot[h];
    struct rect b = {0};
    float adv = 0;
    u8 *m = NULL;
    if (font >> 16 == SYMBOLS) m = sym_mask((int)cp, (float)(font & 0xFFFF) / 10, &b);
    else {
        const struct font *f = font_get(font);
        int i = find(f->d, cp);
        adv = (float)f->d->g[i].adv * f->size;
        outline(f->d, i, (float)phase / 4, f->size, f->ysize, f->slant);
        b = path_box(0);
        if (!r_empty(b) && (m = malloc((size_t)b.w * (size_t)b.h))) path_mask(m, b);
    }
    if (!m) b = R(0, 0, 0, 0);
    *g = (struct glyph){font, key, (i16)b.x, (i16)b.y, (i16)b.w, (i16)b.h, adv, m};
    used++;
    return g;
}

/* Dark text on light ground looks thinner than the reverse at the same coverage; this evens it out. */
static const u8 *contrast(u32 col) {
    static u8 dark[256];
    if (luma(col) > 140) return NULL;
    if (!dark[255]) for (int i = 0; i < 256; i++) dark[i] = (u8)(pow(i / 255.0, .80) * 255 + .5);
    return dark;
}
static void put(struct canvas *c, const struct glyph *g, int x, int y, u32 premultiplied, const u8 *lut) {
    struct rect r = R(x + g->x, y + g->y, g->w, g->h), v = r_and(r_and(r, c->clip), R(0, 0, c->w, c->h));
    if (!g->w || r_empty(v)) return;
    for (int j = v.y; j < v.y + v.h; j++) {
        const u8 *s = g->cov + (j - r.y) * r.w + v.x - r.x;
        u32 *d = c->px + j * c->stride + v.x;
        for (int i = 0; i < v.w; i++) {
            u32 a = s[i];
            if (!a) continue;
            if (lut) a = lut[a];
            d[i] = px_over(d[i], a == 255 ? premultiplied : px_scale(premultiplied, a));
        }
    }
}
/* Lays out one run; with c == NULL it only measures. */
static float run(struct canvas *c, int id, float x, int base, const char *s, const char *e, u32 col) {
    const struct font *f = font_get(id);
    u32 prev = 0, p = premul(col);
    const u8 *lut = c ? contrast(col) : NULL;
    while (s < e && *s) {
        u32 cp = utf8_next(&s);
        if (prev && f->d->kerns) x += (float)kern(f->d, prev, cp) * f->size;
        prev = cp;
        if (!c) { x += (float)f->d->g[find(f->d, cp)].adv * f->size; continue; }
        float q = (float)floor(x * 4 + .5f) / 4;
        int ix = (int)floor(q);
        const struct glyph *g = glyph_get(id, cp, (int)((q - (float)ix) * 4));
        put(c, g, ix, base, p, lut);
        x += g->adv;
    }
    return x;
}
#define END(s, n) ((n) < 0 ? (const char *)~0ull : (s) + (n))
struct readout *g_readout;
static int quiet; /* parts of a text that has been noted as a whole */
void readout_line(struct readout *o, int x, int y, int w, int h, const char *s, int n) {
    int k = snprintf(o->s + o->n, o->cap - o->n, "%d %d %d %d %.*s\n", x, y, w, h, n < 0 ? (int)strlen(s) : n, s);
    if (k > 0 && o->n + (size_t)k < o->cap) o->n += (size_t)k; /* otherwise it is full */
}
void g_note(const struct canvas *c, struct rect r, const char *s, int n) {
    struct readout *o = g_readout;
    if (!o || quiet || !*s || !n || c->px != o->px || r_empty(r_and(r, r_and(c->clip, R(0, 0, c->w, c->h))))) return;
    readout_line(o, r.x + o->dx, r.y + o->dy, r.w, r.h, s, n);
}
int g_text_n(struct canvas *c, int f, int x, int y, const char *s, int n, u32 col) {
    int e = (int)ceil(run(c, f, (float)x, y + font_get(f)->ascent, s, END(s, n), col));
    if (g_readout) g_note(c, R(x, y, e - x, font_get(f)->height), s, n);
    return e;
}
int g_text(struct canvas *c, int f, int x, int y, const char *s, u32 col) { return g_text_n(c, f, x, y, s, -1, col); }
int g_glyph(struct canvas *c, int f, int x, int y, u32 cp, u32 col) {
    const struct glyph *g = glyph_get(f, cp, 0);
    put(c, g, x, y + font_get(f)->ascent, premul(col), contrast(col));
    return x + (int)(g->adv + .5f);
}
int text_wn(int f, const char *s, int n) { return (int)(run(NULL, f, 0, 0, s, END(s, n), 0) + .9f); }
int text_w(int f, const char *s) { return text_wn(f, s, -1); }
void g_text_fit(struct canvas *c, int id, struct rect r, const char *s, u32 col, int align) {
    const struct font *f = font_get(id);
    int w = text_w(id, s), y = r.y + (r.h + f->cap) / 2 - f->ascent;
    if (w <= r.w) { g_text(c, id, align < 0 ? r.x : align ? r.x + r.w - w : r.x + (r.w - w) / 2, y, s, col); return; }
    int dots = text_w(id, "…"), n = 0, len = (int)strlen(s);
    if (r.w < dots) return;
    g_note(c, R(r.x, y, r.w, f->height), s, -1);
    quiet++;
    for (int i = 0; i < len;) {
        i++;
        while (i < len && ((u8)s[i] & 0xC0) == 0x80) i++;
        if (text_wn(id, s, i) + dots > r.w) break;
        n = i;
    }
    while (n && s[n - 1] == ' ') n--;
    g_text(c, id, g_text_n(c, id, r.x, y, s, n, col), y, "…", col);
    quiet--;
}
void g_text_shadow(struct canvas *c, int f, int x, int y, const char *s, u32 col, u32 shadow, int blur) {
    int w = text_w(f, s) + blur * 6 + 2, h = font_get(f)->height + blur * 6 + 2;
    struct canvas t = canvas_new(w, h);
    if (t.px) {
        g_text(&t, f, blur * 3 + 1, blur * 3 + 1, s, RGB(shadow));
        g_blur(&t, R(0, 0, w, h), blur);
        for (int i = 0; i < 2; i++) g_over(c, x - blur * 3 - 1, y - blur * 3 - 1 + 1, &t, R(0, 0, w, h), (int)(shadow >> 24));
        canvas_free(&t);
    }
    g_text(c, f, x, y, s, col);
}

/* ---- line symbols, cached like glyphs ---- */
int sym_index(const char *name);
void sym_draw(struct canvas *c, const char *name, float cx, float cy, float size, u32 col) {
    int i = sym_index(name);
    if (i < 0) return;
    const struct glyph *g = glyph_get(FT(SYMBOLS, (int)(size * 10 + .5f)), (u32)i, 0);
    put(c, g, (int)floor(cx - size / 2 + .5f), (int)floor(cy - size / 2 + .5f), premul(col), NULL);
    if (g_readout) { char t[40]; snprintf(t, sizeof t, ":%s", name); g_note(c, R((int)(cx - size / 2), (int)(cy - size / 2), (int)size, (int)size), t, -1); }
}
