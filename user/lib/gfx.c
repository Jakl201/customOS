/* Fills, blits, rounded shapes, shadows, blur and glass. The inner loops work on four pixels at a time. */
#include <gfx.h>
#include <emmintrin.h>

typedef __m128i V;
static inline V div255(V x) { x = _mm_add_epi16(x, _mm_set1_epi16(128)); return _mm_srli_epi16(_mm_add_epi16(x, _mm_srli_epi16(x, 8)), 8); }
static inline V scale4(V s, V a) { /* a: 0..255 in every 16-bit lane */
    V rb = div255(_mm_mullo_epi16(_mm_and_si128(s, _mm_set1_epi32(0xFF00FF)), a)), ag = div255(_mm_mullo_epi16(_mm_srli_epi16(s, 8), a));
    return _mm_or_si128(rb, _mm_slli_epi16(ag, 8));
}
static inline V alpha4(V s) { V a = _mm_srli_epi32(s, 24); return _mm_or_si128(a, _mm_slli_epi32(a, 16)); }
static inline V over4(V d, V s) { return _mm_add_epi8(s, scale4(d, _mm_sub_epi16(_mm_set1_epi16(255), alpha4(s)))); }
static inline V cov4(const u8 *m) {
    i32 v;
    memcpy(&v, m, 4);
    V x = _mm_unpacklo_epi8(_mm_cvtsi32_si128(v), _mm_setzero_si128());
    return _mm_unpacklo_epi16(x, x);
}
#define LD(p) _mm_loadu_si128((const V *)(p))
#define ST(p, v) _mm_storeu_si128((V *)(p), v)
#define ALL(v) (_mm_movemask_epi8(v) == 0xFFFF)

/* Colours and pixels in the spans are premultiplied. */
static void span_over(u32 *d, const u32 *s, int n) {
    const V full = _mm_set1_epi32((int)0xFF000000), none = _mm_setzero_si128();
    int i = 0;
    for (; i + 4 <= n; i += 4) {
        V v = LD(s + i);
        if (ALL(_mm_cmpeq_epi32(_mm_and_si128(v, full), full))) ST(d + i, v);
        else if (!ALL(_mm_cmpeq_epi32(v, none))) ST(d + i, over4(LD(d + i), v));
    }
    for (; i < n; i++) d[i] = px_over(d[i], s[i]);
}
static void span_over_a(u32 *d, const u32 *s, int n, int alpha) {
    V a = _mm_set1_epi16((i16)alpha);
    int i = 0;
    for (; i + 4 <= n; i += 4) ST(d + i, over4(LD(d + i), scale4(LD(s + i), a)));
    for (; i < n; i++) d[i] = px_over(d[i], px_scale(s[i], (u32)alpha));
}
static void span_over_m(u32 *d, const u32 *s, const u8 *m, int n) {
    int i = 0;
    for (; i + 4 <= n; i += 4) ST(d + i, over4(LD(d + i), scale4(LD(s + i), cov4(m + i))));
    for (; i < n; i++) d[i] = px_over(d[i], px_scale(s[i], m[i]));
}
static void span_fill(u32 *d, u32 c, int n) {
    int i = 0;
    if (c >> 24 == 255) { for (; i < n; i++) d[i] = c; return; }
    V s = _mm_set1_epi32((int)c), k = _mm_sub_epi16(_mm_set1_epi16(255), alpha4(s));
    for (; i + 4 <= n; i += 4) ST(d + i, _mm_add_epi8(s, scale4(LD(d + i), k)));
    for (; i < n; i++) d[i] = px_over(d[i], c);
}
static void span_mask(u32 *d, u32 c, const u8 *m, int n) {
    V s = _mm_set1_epi32((int)c);
    int i = 0;
    for (; i + 4 <= n; i += 4) {
        i32 v;
        memcpy(&v, m + i, 4);
        if (v) ST(d + i, over4(LD(d + i), scale4(s, cov4(m + i))));
    }
    for (; i < n; i++) if (m[i]) d[i] = px_over(d[i], px_scale(c, m[i]));
}

struct canvas canvas_new(int w, int h) {
    w = MAX(w, 1); h = MAX(h, 1);
    struct canvas c = {calloc((size_t)w * (size_t)h, 4), w, h, w, {0, 0, w, h}};
    if (!c.px) c.w = c.h = c.clip.w = c.clip.h = 0;
    return c;
}
void canvas_free(struct canvas *c) { free(c->px); c->px = NULL; c->w = c->h = 0; }
u32 mix(u32 a, u32 b, int t) {
    u32 k = (u32)t, rb = ((a & 0xFF00FF) * (256 - k) + (b & 0xFF00FF) * k) >> 8 & 0xFF00FF, ag = (a >> 8 & 0xFF00FF) * (256 - k) + (b >> 8 & 0xFF00FF) * k;
    return rb | (ag & 0xFF00FF00);
}
int luma(u32 c) { return (int)(((c >> 16 & 255) * 77 + (c >> 8 & 255) * 150 + (c & 255) * 29) >> 8); }

static bool clip(struct canvas *c, struct rect *r) { *r = r_and(r_and(*r, c->clip), R(0, 0, c->w, c->h)); return !r_empty(*r); }
#define ROW(c, y) ((c)->px + (y) * (c)->stride)

void g_clear(struct canvas *c, struct rect r, u32 p) {
    if (!clip(c, &r)) return;
    for (int y = r.y; y < r.y + r.h; y++) { u32 *d = ROW(c, y) + r.x; for (int x = 0; x < r.w; x++) d[x] = p; }
}
void g_fill(struct canvas *c, struct rect r, u32 col) {
    if (!(col >> 24) || !clip(c, &r)) return;
    col = premul(col);
    for (int y = r.y; y < r.y + r.h; y++) span_fill(ROW(c, y) + r.x, col, r.w);
}
void g_vgrad(struct canvas *c, struct rect r, u32 t, u32 b) {
    for (int y = 0; y < r.h; y++) g_fill(c, R(r.x, r.y + y, r.w, 1), mix(t, b, y * 256 / MAX(r.h - 1, 1)));
}
/* Clips a copy from src to (x, y): afterwards r is the target and f its origin in src. */
static bool blit_clip(struct canvas *c, int x, int y, const struct canvas *s, struct rect *f, struct rect *r) {
    struct rect v = r_and(*f, R(0, 0, s->w, s->h));
    *r = R(x + v.x - f->x, y + v.y - f->y, v.w, v.h);
    int rx = r->x, ry = r->y;
    if (!clip(c, r)) return false;
    f->x = v.x + r->x - rx; f->y = v.y + r->y - ry;
    return true;
}
void g_blit(struct canvas *c, int x, int y, const struct canvas *s, struct rect f) {
    struct rect r;
    if (!blit_clip(c, x, y, s, &f, &r)) return;
    for (int j = 0; j < r.h; j++) memcpy(ROW(c, r.y + j) + r.x, ROW(s, f.y + j) + f.x, (size_t)r.w * 4);
}
void g_over(struct canvas *c, int x, int y, const struct canvas *s, struct rect f, int alpha) {
    struct rect r;
    if (alpha <= 0 || !blit_clip(c, x, y, s, &f, &r)) return;
    for (int j = 0; j < r.h; j++) {
        if (alpha >= 255) span_over(ROW(c, r.y + j) + r.x, ROW(s, f.y + j) + f.x, r.w);
        else span_over_a(ROW(c, r.y + j) + r.x, ROW(s, f.y + j) + f.x, r.w, alpha);
    }
}
void g_mask(struct canvas *c, int x, int y, int w, int h, const u8 *m, u32 col) {
    struct rect r = {x, y, w, h};
    if (!(col >> 24) || !clip(c, &r)) return;
    col = premul(col);
    for (int j = r.y; j < r.y + r.h; j++) span_mask(ROW(c, j) + r.x, col, m + (j - y) * w + r.x - x, r.w);
}
/* Bilinear scaling with an antialiased outline, for animations. */
void g_scaled(struct canvas *c, float x, float y, float w, float h, const struct canvas *s, int alpha) {
    struct rect r = {(int)floor(x), (int)floor(y), 0, 0};
    r.w = (int)ceil(x + w) - r.x; r.h = (int)ceil(y + h) - r.y;
    if (w < 1 || h < 1 || alpha <= 0 || !clip(c, &r)) return;
    float kx = (float)s->w / w, ky = (float)s->h / h;
    i32 du = (i32)(kx * 65536);
    u32 a = (u32)MIN(alpha, 255);
    for (int j = r.y; j < r.y + r.h; j++) {
        float v = ((float)j + .5f - y) * ky - .5f;
        i32 V_ = (i32)floor(v * 256), v0 = V_ >> 8, fv = V_ & 255;
        const u32 *p = v0 >= 0 && v0 < s->h ? ROW(s, v0) : NULL, *q = v0 + 1 >= 0 && v0 + 1 < s->h ? ROW(s, v0 + 1) : NULL;
        i64 u = (i64)((((float)r.x + .5f - x) * kx - .5f) * 65536);
        u32 *d = ROW(c, j) + r.x;
        for (int i = 0; i < r.w; i++, u += du) {
            int x0 = (int)(u >> 16), fu = (int)(u >> 8 & 255);
            bool l = x0 >= 0 && x0 < s->w, m = x0 + 1 >= 0 && x0 + 1 < s->w;
            u32 t = mix(p && l ? p[x0] : 0, p && m ? p[x0 + 1] : 0, fu), b = mix(q && l ? q[x0] : 0, q && m ? q[x0 + 1] : 0, fu);
            t = mix(t, b, fv);
            if (t) d[i] = px_over(d[i], a == 255 ? t : px_scale(t, a));
        }
    }
}
struct canvas canvas_scaled(const struct canvas *s, int w, int h) {
    struct canvas o = canvas_new(MAX(w, 1), MAX(h, 1));
    u32 *acc = o.px ? calloc((size_t)o.w * 4, sizeof *acc) : NULL;
    int *at = acc ? malloc((size_t)(o.w + 1) * sizeof *at) : NULL;
    for (int x = 0; at && x <= o.w; x++) at[x] = (int)((i64)x * s->w / o.w);
    for (int y = 0; at && y < o.h; y++) {
        int y0 = (int)((i64)y * s->h / o.h), y1 = MAX(y0 + 1, (int)((i64)(y + 1) * s->h / o.h));
        memset(acc, 0, (size_t)o.w * 4 * sizeof *acc);
        for (int j = y0; j < y1; j++) {
            const u32 *p = ROW(s, j);
            for (int x = 0; x < o.w; x++) for (int i = at[x], e = MAX(i + 1, at[x + 1]); i < e; i++) for (int k = 0; k < 4; k++) acc[x * 4 + k] += p[i] >> k * 8 & 255;
        }
        for (int x = 0; x < o.w; x++) {
            u32 c = (u32)((y1 - y0) * MAX(1, at[x + 1] - at[x])), v = 0;
            for (int k = 0; k < 4; k++) v |= (acc[x * 4 + k] + c / 2) / c << k * 8;
            ROW(&o, y)[x] = v;
        }
    }
    free(acc); free(at);
    return o;
}
void g_dim(u32 *p, int n, const u16 k[3]) {
    V z = _mm_setzero_si128(), f = _mm_setr_epi16((i16)k[0], (i16)k[1], (i16)k[2], 256, (i16)k[0], (i16)k[1], (i16)k[2], 256);
    int i = 0;
    for (; i + 4 <= n; i += 4) {
        V v = LD(p + i);
        ST(p + i, _mm_packus_epi16(_mm_srli_epi16(_mm_mullo_epi16(_mm_unpacklo_epi8(v, z), f), 8), _mm_srli_epi16(_mm_mullo_epi16(_mm_unpackhi_epi8(v, z), f), 8)));
    }
    for (; i < n; i++) p[i] = (p[i] & 255) * k[0] >> 8 | ((p[i] >> 8 & 255) * k[1] >> 8) << 8 | ((p[i] >> 16 & 255) * k[2] >> 8) << 16 | (p[i] & 0xFF000000);
}

/* ---- rounded rectangles: the coverage of one corner is computed once and mirrored ---- */
struct corner { int r, n; bool smooth; u8 *cov; };
static const struct corner *corner_get(int r, int w, int h) {
    static struct corner tab[40];
    static int next;
    int m = MIN(w, h);
    r = MIN(r, m / 2);
    if (r <= 0) return NULL;
    int n = (int)ceil(1.52866498 * r);
    bool smooth = n * 2 <= m;
    if (!smooth) n = r;
    for (int i = 0; i < (int)ARRAY_LEN(tab); i++) if (tab[i].cov && tab[i].r == r && tab[i].smooth == smooth) return &tab[i];
    struct corner *k = &tab[next++ % (int)ARRAY_LEN(tab)];
    free(k->cov);
    *k = (struct corner){r, n, smooth, malloc((size_t)(n * n))};
    path_new(0, 0, 1, 1);
    path_rrect(0, 0, (float)(smooth ? n * 4 : r * 2), (float)(smooth ? n * 4 : r * 2), (float)r);
    path_mask(k->cov, R(0, 0, n, n));
    return k;
}
static u8 rowa[8192], rowb[8192];
/* Coverage of the pixels x0.. in row y of a rounded rectangle; false when the row is covered completely. */
static bool row_cov(u8 *out, struct rect r, const struct corner *k, int y, int x0, int n) {
    int j = MIN(y - r.y, r.y + r.h - 1 - y);
    if (!k || j >= k->n) return false;
    const u8 *m = k->cov + j * k->n;
    memset(out, 255, (size_t)n);
    for (int i = 0; i < k->n; i++) {
        int a = r.x + i - x0, b = r.x + r.w - 1 - i - x0;
        if (a >= 0 && a < n) out[a] = m[i];
        if (b >= 0 && b < n) out[b] = m[i];
    }
    return true;
}
void g_round(struct canvas *c, struct rect r, int rad, u32 col) {
    struct rect v = r;
    if (!(col >> 24) || !clip(c, &v)) return;
    const struct corner *k = corner_get(rad, r.w, r.h);
    col = premul(col);
    for (int y = v.y; y < v.y + v.h; y++) {
        if (row_cov(rowa, r, k, y, v.x, v.w)) span_mask(ROW(c, y) + v.x, col, rowa, v.w);
        else span_fill(ROW(c, y) + v.x, col, v.w);
    }
}
void g_over_round(struct canvas *c, struct rect body, int rad, int x, int y, const struct canvas *s, struct rect f, int alpha) {
    struct rect r;
    if (alpha <= 0 || !blit_clip(c, x, y, s, &f, &r)) return;
    struct rect v = r_and(r, body);
    if (r_empty(v)) return;
    f.x += v.x - r.x; f.y += v.y - r.y;
    const struct corner *k = corner_get(rad, body.w, body.h);
    for (int j = 0; j < v.h; j++) {
        u32 *d = ROW(c, v.y + j) + v.x;
        const u32 *q = ROW(s, f.y + j) + f.x;
        if (row_cov(rowa, body, k, v.y + j, v.x, v.w)) {
            if (alpha < 255) for (int i = 0; i < v.w; i++) rowa[i] = (u8)(rowa[i] * alpha / 255);
            span_over_m(d, q, rowa, v.w);
        } else if (alpha < 255) span_over_a(d, q, v.w, alpha);
        else span_over(d, q, v.w);
    }
}
void g_round_border(struct canvas *c, struct rect r, int rad, u32 col) {
    struct rect v = r, in = r_inset(r, 1);
    if (!(col >> 24) || !clip(c, &v)) return;
    const struct corner *k = corner_get(rad, r.w, r.h), *q = corner_get(rad - 1, in.w, in.h);
    col = premul(col);
    for (int y = v.y; y < v.y + v.h; y++) {
        u32 *d = ROW(c, y);
        bool cut = row_cov(rowa, r, k, y, v.x, v.w);
        if (!cut && y > r.y && y < r.y + r.h - 1) {
            if (r_has(v, r.x, y)) d[r.x] = px_over(d[r.x], col);
            if (r.w > 1 && r_has(v, r.x + r.w - 1, y)) d[r.x + r.w - 1] = px_over(d[r.x + r.w - 1], col);
            continue;
        }
        if (!cut) memset(rowa, 255, (size_t)v.w);
        if (y >= in.y && y < in.y + in.h) {
            if (!row_cov(rowb, in, q, y, v.x, v.w)) memset(rowb, 255, (size_t)v.w);
            for (int x = 0; x < v.w; x++) if (v.x + x >= in.x && v.x + x < in.x + in.w) rowa[x] = rowa[x] > rowb[x] ? rowa[x] - rowb[x] : 0;
        }
        span_mask(d + v.x, col, rowa, v.w);
    }
}

/* ---- blur: three box passes over lines of floats, once along the rows and once along the columns ---- */
static __m128 *line_[2];
static int line_n;
static void lines(int n) {
    static void *raw;
    if (n <= line_n) return;
    free(raw);
    raw = malloc((size_t)n * 32 + 16);
    line_[0] = (__m128 *)(((u64)raw + 15) & ~15ull);
    line_[1] = line_[0] + n;
    line_n = n;
}
static __m128 *box3(int n, int r) {
    __m128 *a = line_[0], *b = line_[1], inv = _mm_set1_ps(1.0f / (float)(2 * r + 1));
    for (int p = 0; p < 3; p++) {
        __m128 s = _mm_mul_ps(a[0], _mm_set1_ps((float)(r + 1)));
        for (int i = 1; i <= r; i++) s = _mm_add_ps(s, a[MIN(i, n - 1)]);
        for (int i = 0; i < n; i++) {
            b[i] = _mm_mul_ps(s, inv);
            s = _mm_add_ps(s, _mm_sub_ps(a[MIN(i + r + 1, n - 1)], a[MAX(i - r, 0)]));
        }
        __m128 *t = a; a = b; b = t;
    }
    return a;
}
static inline __m128 px_ps(u32 p) { V z = _mm_setzero_si128(); return _mm_cvtepi32_ps(_mm_unpacklo_epi16(_mm_unpacklo_epi8(_mm_cvtsi32_si128((int)p), z), z)); }
static inline u32 ps_px(__m128 f) { V i = _mm_cvtps_epi32(f); i = _mm_packs_epi32(i, i); return (u32)_mm_cvtsi128_si32(_mm_packus_epi16(i, i)); }
void g_blur(struct canvas *c, struct rect r, int rad) {
    if (rad <= 0 || !clip(c, &r)) return;
    lines(MAX(r.w, r.h));
    for (int y = 0; y < r.h; y++) {
        u32 *p = ROW(c, r.y + y) + r.x;
        for (int x = 0; x < r.w; x++) line_[0][x] = px_ps(p[x]);
        __m128 *o = box3(r.w, rad);
        for (int x = 0; x < r.w; x++) p[x] = ps_px(o[x]);
    }
    for (int x = 0; x < r.w; x++) {
        u32 *p = ROW(c, r.y) + r.x + x;
        for (int y = 0; y < r.h; y++) line_[0][y] = px_ps(p[y * c->stride]);
        __m128 *o = box3(r.h, rad);
        for (int y = 0; y < r.h; y++) p[y * c->stride] = ps_px(o[y]);
    }
}

/* ---- soft shadows: a small blurred shape is computed once and stretched ---- */
struct shade { int r, blur, dy, bw, bh, ext, tw, th; u8 *a; u64 used; };
static const struct shade *shade_get(struct rect r, int rad, int blur, int dy) {
    static struct shade tab[24];
    static u64 clock_;
    int box = MAX(1, blur / 2), ext = box * 3, core = (int)ceil(rad * 1.53) + ext + 1;
    int bw = MIN(r.w, core * 2 + 1), bh = MIN(r.h, core * 2 + 1 + dy), old = 0;
    for (int i = 0; i < (int)ARRAY_LEN(tab); i++) {
        struct shade *s = &tab[i];
        if (s->a && s->r == rad && s->blur == blur && s->dy == dy && s->bw == bw && s->bh == bh) { s->used = ++clock_; return s; }
        if (s->used < tab[old].used) old = i;
    }
    struct shade *s = &tab[old];
    free(s->a);
    int tw = bw + 2 * ext, th = bh + 2 * ext + dy;
    *s = (struct shade){rad, blur, dy, bw, bh, ext, tw, th, malloc((size_t)(tw * th)), ++clock_};
    u8 *shape = malloc((size_t)(tw * th));
    path_new(0, 0, 1, 1); path_rrect((float)ext, (float)(ext + dy), (float)bw, (float)bh, (float)rad); path_mask(s->a, R(0, 0, tw, th));
    path_new(0, 0, 1, 1); path_rrect((float)ext, (float)ext, (float)bw, (float)bh, (float)rad); path_mask(shape, R(0, 0, tw, th));
    /* four columns or rows share one vector, so the scalar field uses the same box filter as colours */
    lines(MAX(tw, th));
    for (int y = 0; y < th; y += 4) {
        u8 *p[4];
        for (int k = 0; k < 4; k++) p[k] = s->a + MIN(y + k, th - 1) * tw;
        for (int x = 0; x < tw; x++) line_[0][x] = _mm_setr_ps(p[0][x], p[1][x], p[2][x], p[3][x]);
        __m128 *o = box3(tw, box);
        for (int x = 0; x < tw; x++) { u32 v = ps_px(o[x]); for (int k = 0; k < 4; k++) p[k][x] = (u8)(v >> k * 8); }
    }
    for (int x = 0; x < tw; x += 4) {
        int c[4];
        for (int k = 0; k < 4; k++) c[k] = MIN(x + k, tw - 1);
        for (int y = 0; y < th; y++) { u8 *q = s->a + y * tw; line_[0][y] = _mm_setr_ps(q[c[0]], q[c[1]], q[c[2]], q[c[3]]); }
        __m128 *o = box3(th, box);
        for (int y = 0; y < th; y++) { u32 v = ps_px(o[y]); for (int k = 0; k < 4; k++) s->a[y * tw + c[k]] = (u8)(v >> k * 8); }
    }
    for (int i = 0; i < tw * th; i++) s->a[i] = (u8)(s->a[i] * (255 - shape[i]) / 255);
    free(shape);
    return s;
}
void g_shadow(struct canvas *c, struct rect r, int rad, int blur, int dy, int alpha) {
    if (r_empty(r) || alpha <= 0) return;
    rad = MIN(rad, MIN(r.w, r.h) / 2);
    int e = MAX(1, blur / 2) * 3;
    struct rect o = R(r.x - e, r.y - e, r.w + 2 * e, r.h + 2 * e + dy), v = o;
    if (!clip(c, &v)) return;
    const struct shade *s = shade_get(r, rad, blur, dy);
    u32 col = (u32)MIN(alpha, 255) << 24;
    int lx = e + s->bw / 2, grow = r.w - s->bw, ty = e + dy + s->bh / 2, growy = r.h - s->bh; /* where the stretched middle starts */
    for (int y = v.y; y < v.y + v.h; y++) {
        int j = y - o.y;
        if (j >= ty) j = MAX(ty, j - growy);
        const u8 *t = s->a + j * s->tw;
        u32 *d = ROW(c, y);
        int a = o.x + lx, b = a + grow; /* [a, b): repeated column */
        int x0 = v.x, x1 = MIN(a, v.x + v.w);
        if (x1 > x0) span_mask(d + x0, col, t + x0 - o.x, x1 - x0);
        x0 = MAX(a, v.x); x1 = MIN(b, v.x + v.w);
        if (x1 > x0 && t[lx]) span_fill(d + x0, px_scale(col, t[lx]), x1 - x0);
        x0 = MAX(b, v.x); x1 = v.x + v.w;
        if (x1 > x0) span_mask(d + x0, col, t + x0 - o.x - grow, x1 - x0);
    }
}

/* ---- glass ----
 * The backdrop is reduced to a quarter, blurred, made a little more vivid and tinted. The plate enlarges it again; in a
 * band along the outline it samples further inside, like light bent by a rounded edge, and adds a rim that is brightest
 * where the outline faces the light at the top left and, weaker, on the opposite side. */
static const struct gstyle { u8 blur; float vivid; u32 tint[2]; float band, lens, rim[2], glow[2]; } styles[GLASS_COUNT] = {
    [GLASS_MENU]    = {6, 1.7f, {0xC4F8F9FC, 0xB4202126}, 9,  9,  {.75f, .34f}, {.30f, .06f}},
    [GLASS_PANEL]   = {5, 1.45f, {0xAEF6F9FC, 0x8C1E2026}, 14, 16, {.85f, .42f}, {.35f, .08f}},
    [GLASS_DOCK]    = {3, 1.4f, {0x3CFFFFFF, 0x46101218}, 12, 16, {.80f, .46f}, {.28f, .10f}},
    [GLASS_SIDEBAR] = {7, 1.5f, {0xDCF7F8FB, 0xC0222429}, 8,  8,  {.80f, .22f}, {.30f, .04f}},
    [GLASS_CONTROL] = {3, 1.5f, {0xB0FFFFFF, 0x7A46484F}, 7,  7,  {.90f, .34f}, {.40f, .08f}},
    [GLASS_WINDOW]  = {6, 1.7f, {0xD0F9FAFC, 0xC816181D}, 6,  5,  {.60f, .26f}, {.20f, .03f}},
    [GLASS_CLEAR]   = {2, 1.3f, {0x30FFFFFF, 0x34181A20}, 13, 18, {.80f, .50f}, {.28f, .12f}},
    [GLASS_DARK]    = {5, 1.6f, {0x9C1A1C22, 0x9C1A1C22}, 12, 14, {.42f, .42f}, {.08f, .08f}},
};
int glass_reach(int style) { return styles[style].blur * 8; }

void backdrop_take(struct backdrop *b, const struct canvas *s, struct rect around, int style, bool dark) {
    const struct gstyle *g = &styles[style];
    struct rect a = r_and(r_inset(around, -glass_reach(style)), R(0, 0, s->w, s->h));
    int x1 = (a.x + a.w + 3) & ~3, y1 = (a.y + a.h + 3) & ~3; /* a grid fixed to the source, so moving surfaces do not flicker */
    a.x &= ~3; a.y &= ~3; a.w = x1 - a.x; a.h = y1 - a.y;
    int w = MAX(a.w / 4, 1), h = MAX(a.h / 4, 1);
    if (b->room < w * h) { canvas_free(&b->c); b->room = 0; b->c = canvas_new(w, h); if (!b->c.px) return; b->room = w * h; }
    b->c.w = b->c.stride = w; b->c.h = h; b->c.clip = R(0, 0, w, h);
    b->area = a;
    V z = _mm_setzero_si128();
    for (int y = 0; y < h; y++) {
        u32 *d = b->c.px + y * w;
        const u32 *row[4];
        for (int k = 0; k < 4; k++) row[k] = ROW(s, CLAMP(a.y + y * 4 + k, 0, s->h - 1));
        for (int x = 0; x < w; x++) {
            int sx = a.x + x * 4;
            if (sx + 4 > s->w) { d[x] = row[0][CLAMP(sx, 0, s->w - 1)]; continue; }
            V sum = z;
            for (int k = 0; k < 4; k++) { V v = LD(row[k] + sx); sum = _mm_add_epi16(sum, _mm_add_epi16(_mm_unpacklo_epi8(v, z), _mm_unpackhi_epi8(v, z))); }
            sum = _mm_srli_epi16(_mm_add_epi16(_mm_add_epi16(sum, _mm_srli_si128(sum, 8)), _mm_set1_epi16(8)), 4);
            d[x] = (u32)_mm_cvtsi128_si32(_mm_packus_epi16(sum, sum));
        }
    }
    g_blur(&b->c, R(0, 0, w, h), g->blur);
    u32 tint = premul(g->tint[dark]), keep = 255 - (tint >> 24);
    int sat = (int)(g->vivid * 256);
    for (int i = 0; i < w * h; i++) {
        u32 p = b->c.px[i], al = p >> 24;
        int l = luma(p), rgb[3];
        for (int k = 0; k < 3; k++) { int v = l + (((int)(p >> k * 8 & 255) - l) * sat >> 8); rgb[k] = CLAMP(v, 0, (int)al); }
        p = (u32)(rgb[0] | rgb[1] << 8 | rgb[2] << 16) | al << 24;
        b->c.px[i] = tint + px_scale(p, keep);
    }
}
static __m128 sample(const struct canvas *c, float x, float y) {
    x = CLAMP(x, 0.f, (float)(c->w - 1)); y = CLAMP(y, 0.f, (float)(c->h - 1));
    int x0 = (int)x, y0 = (int)y, x1 = MIN(x0 + 1, c->w - 1), y1 = MIN(y0 + 1, c->h - 1);
    __m128 fx = _mm_set1_ps(x - (float)x0), fy = _mm_set1_ps(y - (float)y0);
    const u32 *p = c->px + y0 * c->stride, *q = c->px + y1 * c->stride;
    __m128 a = px_ps(p[x0]), b = px_ps(q[x0]);
    a = _mm_add_ps(a, _mm_mul_ps(_mm_sub_ps(px_ps(p[x1]), a), fx));
    b = _mm_add_ps(b, _mm_mul_ps(_mm_sub_ps(px_ps(q[x1]), b), fx));
    return _mm_add_ps(a, _mm_mul_ps(_mm_sub_ps(b, a), fy));
}
void glass_plate(struct canvas *out, struct rect r, int radius, int style, bool dark, const struct backdrop *b) {
    static u16 *up[2];
    static int up_w, up_y[2];
    static const u8 bayer[16] = {2, 34, 10, 42, 50, 18, 58, 26, 14, 46, 6, 38, 62, 30, 54, 22};
    const struct gstyle *g = &styles[style];
    int w = r.w, h = r.h;
    bool keep = radius < 0; /* the corners stay filled: whatever lies on top has the rounded hole */
    if (keep) radius = -radius;
    if (!b->c.px || w <= 0 || h <= 0) return;
    if (up_w < w) { for (int i = 0; i < 2; i++) { free(up[i]); up[i] = malloc((size_t)(w + 2) * 8); } up_w = w; }
    up_y[0] = up_y[1] = -100;
    V z = _mm_setzero_si128();
    int gx = r.x - b->area.x, gy = r.y - b->area.y; /* position inside the backdrop */
    for (int y = 0; y < h; y++) {
        int py = (gy + y) * 2 - 3, iy = py >> 3, fy = py & 7;
        const u16 *t[2];
        for (int k = 0; k < 2; k++) { /* horizontally enlarged lines are kept for the next rows */
            int want = iy + k, slot = want & 1;
            if (up_y[slot] != want) {
                const u32 *s = b->c.px + CLAMP(want, 0, b->c.h - 1) * b->c.stride;
                up_y[slot] = want;
                for (int x = 0; x < w; x++) {
                    int px = (gx + x) * 2 - 3, ix = px >> 3, fx = px & 7;
                    V p = _mm_unpacklo_epi8(_mm_cvtsi32_si128((int)s[CLAMP(ix, 0, b->c.w - 1)]), z), q = _mm_unpacklo_epi8(_mm_cvtsi32_si128((int)s[CLAMP(ix + 1, 0, b->c.w - 1)]), z);
                    _mm_storel_epi64((V *)(up[slot] + x * 4), _mm_add_epi16(_mm_mullo_epi16(p, _mm_set1_epi16((i16)(8 - fx))), _mm_mullo_epi16(q, _mm_set1_epi16((i16)fx))));
                }
            }
            t[k] = up[slot];
        }
        u32 *d = ROW(out, y);
        const u8 *by = bayer + (y & 3) * 4;
        V ka = _mm_set1_epi16((i16)(8 - fy)), kb = _mm_set1_epi16((i16)fy);
        V d0 = _mm_setr_epi16(by[0], by[0], by[0], by[0], by[1], by[1], by[1], by[1]), d1 = _mm_setr_epi16(by[2], by[2], by[2], by[2], by[3], by[3], by[3], by[3]);
        int x = 0;
        for (; x + 4 <= w; x += 4) {
            V p = _mm_add_epi16(_mm_mullo_epi16(LD(t[0] + x * 4), ka), _mm_mullo_epi16(LD(t[1] + x * 4), kb));
            V q = _mm_add_epi16(_mm_mullo_epi16(LD(t[0] + x * 4 + 8), ka), _mm_mullo_epi16(LD(t[1] + x * 4 + 8), kb));
            ST(d + x, _mm_packus_epi16(_mm_srli_epi16(_mm_add_epi16(p, d0), 6), _mm_srli_epi16(_mm_add_epi16(q, d1), 6)));
        }
        for (; x < w; x++) { u32 v = 0; for (int k = 0; k < 4; k++) v |= (u32)((t[0][x * 4 + k] * (8 - fy) + t[1][x * 4 + k] * fy + 32) >> 6) << k * 8; d[x] = v; }
    }
    /* the bent edge and its light */
    float rad = (float)MIN(radius, MIN(w, h) / 2), band = MIN(g->band, (float)MIN(w, h) / 2), hw = (float)w / 2, hh = (float)h / 2;
    int B = (int)MAX(band, rad), ib = (int)band;
    float rim = g->rim[dark], glow = g->glow[dark];
    for (int y = 0; y < h; y++) {
        bool cap = y < B || y >= h - B, all = y < ib || y >= h - ib;
        u32 *d = ROW(out, y);
        for (int x = 0; x < w; x++) {
            if (!all && x == (cap ? B : ib)) { x = MAX(x, w - (cap ? B : ib)); if (x >= w) break; }
            float ax = (float)x + .5f - hw, ay = (float)y + .5f - hh, sx = ax < 0 ? -1.f : 1.f, sy = ay < 0 ? -1.f : 1.f;
            float qx = ax * sx - hw + rad, qy = ay * sy - hh + rad, dist, nx, ny;
            if (qx > 0 && qy > 0) { float l = fsqrt(qx * qx + qy * qy); dist = rad - l; nx = sx * qx / l; ny = sy * qy / l; }
            else if (qx > qy) { dist = rad - qx; nx = sx; ny = 0; }
            else { dist = rad - qy; nx = 0; ny = sy; }
            if (dist >= band) continue;
            if (dist < 0) dist = 0;
            float k = 1 - dist / band, bend = g->lens * k * k, face = nx * -.55f + ny * -.835f;
            __m128 c = sample(&b->c, ((float)(gx + x) + .5f - nx * bend) * .25f - .5f, ((float)(gy + y) + .5f - ny * bend) * .25f - .5f);
            float light = face > 0 ? face : face * -.62f, line = dist < 1 ? 1 : dist < 2 ? (2 - dist) * .45f : 0;
            float a = line * rim * (.22f + .78f * light) + glow * k * k * k * light;
            c = _mm_add_ps(c, _mm_mul_ps(_mm_sub_ps(_mm_set1_ps(255), c), _mm_set1_ps(MIN(a, 1.f))));
            d[x] = ps_px(c);
        }
    }
    const struct corner *k = keep ? NULL : corner_get(radius, w, h);
    for (int y = 0; k && y < h; y++) {
        if (y == k->n) y = MAX(y, h - k->n);
        u32 *d = ROW(out, y);
        const u8 *m = k->cov + MIN(y, h - 1 - y) * k->n;
        for (int i = 0; i < k->n; i++) { d[i] = px_scale(d[i], m[i]); d[w - 1 - i] = px_scale(d[w - 1 - i], m[i]); }
    }
}
void g_glass(struct canvas *c, struct rect r, int radius, int style, bool dark) {
    static struct backdrop b;
    static struct canvas plate;
    static int room;
    struct rect v = r;
    if (!clip(c, &v)) return;
    if (room < r.w * r.h) { canvas_free(&plate); room = 0; plate = canvas_new(r.w, r.h); if (!plate.px) return; room = r.w * r.h; }
    struct canvas p = {plate.px, r.w, r.h, r.w, {0, 0, r.w, r.h}};
    backdrop_take(&b, c, r, style, dark);
    glass_plate(&p, r, radius, style, dark, &b);
    g_over(c, r.x, r.y, &p, R(0, 0, r.w, r.h), 255);
}
