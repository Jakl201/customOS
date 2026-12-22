/* Paths, filled with exact pixel coverage: every edge adds its signed area to an accumulation buffer. */
#include <gfx.h>

static struct pt { float x, y; } *P;
static int np, cap, *S, ns, caps;               /* points, and the start index of every subpath */
static bool *closed_;
static float ox, oy, kx = 1, ky = 1, lx, ly;    /* transform; last point in user units */
static float *acc;
static size_t acc_n;

static void add(float x, float y) {
    if (np == cap) { cap = cap ? cap * 2 : 256; P = realloc(P, (size_t)cap * sizeof *P); }
    P[np++] = (struct pt){ox + x * kx, oy + y * ky};
    lx = x; ly = y;
}
void path_new(float x, float y, float sx, float sy) { np = ns = 0; ox = x; oy = y; kx = sx; ky = sy; }
void path_move(float x, float y) {
    if (ns == caps) { caps = caps ? caps * 2 : 32; S = realloc(S, (size_t)caps * sizeof *S); closed_ = realloc(closed_, (size_t)caps); }
    closed_[ns] = false;
    S[ns++] = np;
    add(x, y);
}
void path_line(float x, float y) { add(x, y); }
void path_close(void) { if (ns) closed_[ns - 1] = true; }
static int steps(float len) { float l = len * MAX(ABS(kx), ABS(ky)); return CLAMP((int)(fsqrt(l) * 1.3f) + 2, 3, 40); }
void path_quad(float x1, float y1, float x, float y) {
    float x0 = lx, y0 = ly;
    int n = steps(ABS(x1 - x0) + ABS(y1 - y0) + ABS(x - x1) + ABS(y - y1));
    for (int i = 1; i <= n; i++) {
        float t = (float)i / (float)n, u = 1 - t;
        add(u * u * x0 + 2 * u * t * x1 + t * t * x, u * u * y0 + 2 * u * t * y1 + t * t * y);
    }
}
void path_cubic(float x1, float y1, float x2, float y2, float x, float y) {
    float x0 = lx, y0 = ly;
    int n = steps(ABS(x1 - x0) + ABS(y1 - y0) + ABS(x2 - x1) + ABS(y2 - y1) + ABS(x - x2) + ABS(y - y2));
    for (int i = 1; i <= n; i++) {
        float t = (float)i / (float)n, u = 1 - t, a = u * u * u, b = 3 * u * u * t, c = 3 * u * t * t, d = t * t * t;
        add(a * x0 + b * x1 + c * x2 + d * x, a * y0 + b * y1 + c * y2 + d * y);
    }
}
/* One corner with continuous curvature; (cx, cy) is the sharp corner, u and v point along the edges away from it. */
static void corner(float cx, float cy, float ux, float uy, float vx, float vy, float r) {
#define AT(a, b) cx + (ux * (a) + vx * (b)) * r, cy + (uy * (a) + vy * (b)) * r
    path_cubic(AT(1.08849296f, 0), AT(.86840694f, 0), AT(.63149379f, .07491139f));
    path_cubic(AT(.37282383f, .16905956f), AT(.16905956f, .37282383f), AT(.07491139f, .63149379f));
    path_cubic(AT(0, .86840694f), AT(0, 1.08849296f), AT(0, 1.52866498f));
#undef AT
}
void path_rrect(float x, float y, float w, float h, float r) {
    float m = MIN(w, h) / 2, k = 1.52866498f;
    r = MIN(r, m);
    if (r <= 0) { path_move(x, y); path_line(x + w, y); path_line(x + w, y + h); path_line(x, y + h); path_close(); return; }
    if (r * k <= m) {
        path_move(x + r * k, y);
        path_line(x + w - r * k, y); corner(x + w, y, -1, 0, 0, 1, r);
        path_line(x + w, y + h - r * k); corner(x + w, y + h, 0, -1, -1, 0, r);
        path_line(x + r * k, y + h); corner(x, y + h, 1, 0, 0, -1, r);
        path_line(x, y + r * k); corner(x, y, 0, 1, 1, 0, r);
    } else {
        float q = r * .44771525f;
        path_move(x + r, y);
        path_line(x + w - r, y); path_cubic(x + w - q, y, x + w, y + q, x + w, y + r);
        path_line(x + w, y + h - r); path_cubic(x + w, y + h - q, x + w - q, y + h, x + w - r, y + h);
        path_line(x + r, y + h); path_cubic(x + q, y + h, x, y + h - q, x, y + h - r);
        path_line(x, y + r); path_cubic(x, y + q, x + q, y, x + r, y);
    }
    path_close();
}
void path_ellipse(float cx, float cy, float rx, float ry, bool hole) {
    float k = .55228475f, s = hole ? -1.f : 1.f;
    path_move(cx + rx, cy);
    path_cubic(cx + rx, cy + s * ry * k, cx + rx * k, cy + s * ry, cx, cy + s * ry);
    path_cubic(cx - rx * k, cy + s * ry, cx - rx, cy + s * ry * k, cx - rx, cy);
    path_cubic(cx - rx, cy - s * ry * k, cx - rx * k, cy - s * ry, cx, cy - s * ry);
    path_cubic(cx + rx * k, cy - s * ry, cx + rx, cy - s * ry * k, cx + rx, cy);
    path_close();
}
void path_arc(float cx, float cy, float r, float a0, float a1) {
    int n = MAX(3, (int)(ABS(a1 - a0) * (float)steps(r * 2) * .7f));
    for (int i = 0; i <= n; i++) {
        double a = a0 + (a1 - a0) * (float)i / (float)n;
        float x = cx + (float)cos(a) * r, y = cy + (float)sin(a) * r;
        if (i) path_line(x, y); else path_move(x, y);
    }
}
void path_bounds(float b[4]) {
    b[0] = b[1] = 1e9f; b[2] = b[3] = -1e9f;
    for (int i = 0; i < np; i++) { b[0] = MIN(b[0], P[i].x); b[1] = MIN(b[1], P[i].y); b[2] = MAX(b[2], P[i].x); b[3] = MAX(b[3], P[i].y); }
}
static struct rect bounds(float grow) {
    float b[4];
    if (!np) return R(0, 0, 0, 0);
    path_bounds(b);
    int x = (int)floor(b[0] - grow), y = (int)floor(b[1] - grow);
    return R(x, y, (int)ceil(b[2] + grow) - x, (int)ceil(b[3] + grow) - y);
}

static void edge(float *a, int w, int h, float x0, float y0, float x1, float y1) {
    float d = 1;
    if (y0 == y1) return;
    if (y0 > y1) { float t = x0; x0 = x1; x1 = t; t = y0; y0 = y1; y1 = t; d = -1; }
    if (y1 <= 0 || y0 >= (float)h) return;
    float m = (x1 - x0) / (y1 - y0), x = x0, W = (float)w;
    if (y0 < 0) { x -= y0 * m; y0 = 0; }
    int ye = MIN(h, (int)ceil(y1));
    for (int y = (int)y0; y < ye; y++) {
        float dy = MIN((float)(y + 1), y1) - MAX((float)y, y0), xn = x + m * dy, dd = dy * d;
        float l = MIN(x, xn), r = MAX(x, xn), *q = a + y * (w + 2);
        x = xn;
        l = CLAMP(l, 0, W); r = CLAMP(r, 0, W);
        int c = (int)l;
        if (r <= (float)(c + 1)) { float f = (l + r) * .5f - (float)c; q[c] += dd * (1 - f); q[c + 1] += dd * f; continue; }
        float s = .5f / (r - l), pv = 0, pt = 0;
        for (; (float)c < r; c++) { /* area to the right of the edge, column by column */
            float e = (float)(c + 1) - l, g = (float)(c + 1) - r, tot = (e * e - (g > 0 ? g * g : 0)) * s, cov = tot - pt;
            q[c] += dd * (cov - pv);
            pv = cov; pt = tot;
        }
        q[c] += dd * (1 - pv);
    }
}
static float *room(size_t n) { if (n > acc_n) { free(acc); acc = malloc((acc_n = n) * sizeof *acc); } return acc; }
void path_mask(u8 *out, struct rect b) {
    size_t row = (size_t)b.w + 2;
    float *a = room(row * (size_t)b.h), X = (float)b.x, Y = (float)b.y;
    memset(a, 0, row * (size_t)b.h * sizeof *a);
    for (int s = 0; s < ns; s++) {
        int i0 = S[s], i1 = s + 1 < ns ? S[s + 1] : np;
        for (int i = i0, j = i1 - 1; i < i1; j = i++) edge(a, b.w, b.h, P[j].x - X, P[j].y - Y, P[i].x - X, P[i].y - Y);
    }
    for (int y = 0; y < b.h; y++) {
        float sum = 0, *q = a + (size_t)y * row;
        for (int x = 0; x < b.w; x++) { sum += q[x]; float v = ABS(sum); *out++ = v >= 1 ? 255 : (u8)(v * 255 + .5f); }
    }
}
void path_stroke_mask(u8 *out, struct rect b, float w) {
    size_t n = (size_t)b.w * (size_t)b.h;
    float *a = room(n), r = w / 2 + 1, X = (float)b.x, Y = (float)b.y;
    for (size_t i = 0; i < n; i++) a[i] = 1e9f;
    for (int s = 0; s < ns; s++) {
        int i0 = S[s], i1 = s + 1 < ns ? S[s + 1] : np;
        for (int i = i0 + (i1 - i0 > 1 && !closed_[s]); i < i1; i++) { /* squared distance to every segment */
            int j = i == i0 ? i1 - 1 : i - 1;
            float ax = P[j].x - X, ay = P[j].y - Y, dx = P[i].x - X - ax, dy = P[i].y - Y - ay, L = dx * dx + dy * dy, inv = L > 1e-9f ? 1 / L : 0;
            int x0 = MAX(0, (int)floor(MIN(ax, ax + dx) - r)), x1 = MIN(b.w, (int)ceil(MAX(ax, ax + dx) + r));
            int y0 = MAX(0, (int)floor(MIN(ay, ay + dy) - r)), y1 = MIN(b.h, (int)ceil(MAX(ay, ay + dy) + r));
            for (int y = y0; y < y1; y++)
                for (int x = x0; x < x1; x++) {
                    float px = (float)x + .5f - ax, py = (float)y + .5f - ay, t = (px * dx + py * dy) * inv;
                    t = CLAMP(t, 0.f, 1.f);
                    px -= t * dx; py -= t * dy;
                    float d = px * px + py * py, *q = &a[y * b.w + x];
                    if (d < *q) *q = d;
                }
        }
    }
    float k = MIN(w, 1.f); /* lines thinner than a pixel get lighter instead of vanishing */
    for (size_t i = 0; i < n; i++) { float v = a[i] > 1e8f ? 0 : (MAX(w, 1.f) / 2 + .5f - fsqrt(a[i])) * k; out[i] = v <= 0 ? 0 : v >= 1 ? 255 : (u8)(v * 255 + .5f); }
}

static u32 lerp_px(u32 a, u32 b, float t) {
    u32 k = (u32)(t * 256);
    u32 rb = ((a & 0xFF00FF) * (256 - k) + (b & 0xFF00FF) * k) >> 8 & 0xFF00FF, ag = (a >> 8 & 0xFF00FF) * (256 - k) + (b >> 8 & 0xFF00FF) * k;
    return rb | (ag & 0xFF00FF00);
}
static void paint_mask(struct canvas *c, struct rect b, const u8 *m, const struct paint *p) {
    if (!p->kind) { g_mask(c, b.x, b.y, b.w, b.h, m, p->c[0]); return; }
    u32 k[3] = {premul(p->c[0]), premul(p->c[1]), premul(p->c[2])};
    float dx = p->x1 - p->x0, dy = p->y1 - p->y0, L = dx * dx + dy * dy, inv = L > 0 ? 1 / L : 0;
    if (p->kind == 2) inv = p->x1 > 0 ? 1 / p->x1 : 0;
    for (int y = 0; y < b.h; y++) {
        u32 *d = c->px + (b.y + y) * c->stride + b.x;
        for (int x = 0; x < b.w; x++, m++) {
            if (!*m) continue;
            float px = (float)(b.x + x) + .5f - p->x0, py = (float)(b.y + y) + .5f - p->y0, t = p->kind == 2 ? fsqrt(px * px + py * py) * inv : (px * dx + py * dy) * inv;
            t = CLAMP(t, 0.f, 1.f);
            u32 s = p->stops == 3 ? (t < .5f ? lerp_px(k[0], k[1], t * 2) : lerp_px(k[1], k[2], t * 2 - 1)) : lerp_px(k[0], k[1], t);
            d[x] = px_over(d[x], *m == 255 ? s : px_scale(s, *m));
        }
    }
}
static u8 *mask;
static size_t mask_n;
static u8 *mask_room(struct rect b) { size_t n = (size_t)b.w * (size_t)b.h; if (n > mask_n) { free(mask); mask = malloc(mask_n = n); } return mask; }
void g_path(struct canvas *c, const struct paint *p) {
    struct rect b = r_and(bounds(0), r_and(c->clip, R(0, 0, c->w, c->h)));
    if (r_empty(b)) return;
    path_mask(mask_room(b), b);
    paint_mask(c, b, mask, p);
}
void g_stroke(struct canvas *c, float w, const struct paint *p) {
    struct rect b = r_and(bounds(w / 2 + 1), r_and(c->clip, R(0, 0, c->w, c->h)));
    if (r_empty(b)) return;
    path_stroke_mask(mask_room(b), b, w);
    paint_mask(c, b, mask, p);
}

/* ---- shorthand ---- */
void g_line(struct canvas *c, float x0, float y0, float x1, float y1, float w, u32 col) {
    struct paint p = solid(col);
    path_new(0, 0, 1, 1); path_move(x0, y0); path_line(x1, y1);
    g_stroke(c, w, &p);
}
void g_disc(struct canvas *c, float x, float y, float r, u32 col) {
    struct paint p = solid(col);
    path_new(0, 0, 1, 1); path_ellipse(x, y, r, r, false);
    g_path(c, &p);
}
void g_ring(struct canvas *c, float x, float y, float r, float w, u32 col) {
    struct paint p = solid(col);
    path_new(0, 0, 1, 1); path_ellipse(x, y, r + w / 2, r + w / 2, false); path_ellipse(x, y, r - w / 2, r - w / 2, true);
    g_path(c, &p);
}
void g_poly(struct canvas *c, const float *v, int n, u32 col) {
    struct paint p = solid(col);
    path_new(0, 0, 1, 1);
    for (int i = 0; i < n; i++) if (i) path_line(v[i * 2], v[i * 2 + 1]); else path_move(v[0], v[1]);
    g_path(c, &p);
}
void g_rrectf(struct canvas *c, float x, float y, float w, float h, float r, u32 col) {
    struct paint p = solid(col);
    path_new(0, 0, 1, 1); path_rrect(x, y, w, h, r);
    g_path(c, &p);
}
