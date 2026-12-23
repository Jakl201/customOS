/* 2D drawing. Pixels in a canvas are premultiplied 0xAARRGGBB; colours passed to functions are straight 0xAARRGGBB. */
#pragma once
#include <xev.h>

struct rect { int x, y, w, h; };
static inline struct rect R(int x, int y, int w, int h) { return (struct rect){x, y, w, h}; }
static inline bool r_empty(struct rect r) { return r.w <= 0 || r.h <= 0; }
static inline bool r_has(struct rect r, int x, int y) { return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }
static inline struct rect r_and(struct rect a, struct rect b) {
    int x = MAX(a.x, b.x), y = MAX(a.y, b.y);
    return R(x, y, MIN(a.x + a.w, b.x + b.w) - x, MIN(a.y + a.h, b.y + b.h) - y);
}
static inline struct rect r_or(struct rect a, struct rect b) {
    if (r_empty(a)) return b;
    if (r_empty(b)) return a;
    int x = MIN(a.x, b.x), y = MIN(a.y, b.y);
    return R(x, y, MAX(a.x + a.w, b.x + b.w) - x, MAX(a.y + a.h, b.y + b.h) - y);
}
static inline struct rect r_inset(struct rect r, int d) { return R(r.x + d, r.y + d, r.w - 2 * d, r.h - 2 * d); }
static inline struct rect r_move(struct rect r, int dx, int dy) { return R(r.x + dx, r.y + dy, r.w, r.h); }
static inline bool r_within(struct rect in, struct rect out) { return in.x >= out.x && in.y >= out.y && in.x + in.w <= out.x + out.w && in.y + in.h <= out.y + out.h; }
static inline bool r_eq(struct rect a, struct rect b) { return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h; }

struct canvas { u32 *px; int w, h, stride; struct rect clip; };
struct canvas canvas_new(int w, int h);                             /* transparent */
void canvas_free(struct canvas *c);
struct canvas canvas_scaled(const struct canvas *s, int w, int h);  /* smaller copy, every pixel is an average */

#define RGB(v) (0xFF000000u | (v))
#define ALPHA(c, a) (((c) & 0xFFFFFF) | (u32)(a) << 24)
static inline u32 px_scale(u32 p, u32 a) {                          /* all channels times a/255 */
    u32 rb = (p & 0xFF00FF) * a + 0x800080, ag = (p >> 8 & 0xFF00FF) * a + 0x800080;
    return ((rb + (rb >> 8 & 0xFF00FF)) >> 8 & 0xFF00FF) | ((ag + (ag >> 8 & 0xFF00FF)) & 0xFF00FF00);
}
static inline u32 px_over(u32 d, u32 s) { return s + px_scale(d, 255 - (s >> 24)); }
static inline u32 premul(u32 c) { u32 a = c >> 24; return a == 255 ? c : (px_scale(c, a) & 0xFFFFFF) | a << 24; }
u32 mix(u32 a, u32 b, int t);                                       /* t: 0..256 */
int luma(u32 c);                                                    /* 0..255 */

void g_clear(struct canvas *c, struct rect r, u32 premultiplied);   /* replaces the pixels */
void g_fill(struct canvas *c, struct rect r, u32 col);
void g_vgrad(struct canvas *c, struct rect r, u32 top, u32 bottom);
void g_blit(struct canvas *c, int x, int y, const struct canvas *src, struct rect from);          /* copies */
void g_over(struct canvas *c, int x, int y, const struct canvas *src, struct rect from, int alpha); /* blends */
void g_over_round(struct canvas *c, struct rect body, int radius, int x, int y, const struct canvas *src, struct rect from, int alpha);
void g_scaled(struct canvas *c, float x, float y, float w, float h, const struct canvas *src, int alpha);
void g_round(struct canvas *c, struct rect r, int radius, u32 col);
void g_round_border(struct canvas *c, struct rect r, int radius, u32 col);  /* one pixel, inside r */
void g_shadow(struct canvas *c, struct rect r, int radius, int blur, int dy, int alpha); /* only outside r */
void g_dim(u32 *px, int n, const u16 mul[3]);                       /* b g r factors, 256 = unchanged */

/* ---- paths: float geometry with exact coverage ---- */
struct paint { u32 c[3]; float x0, y0, x1, y1; u8 kind, stops; };
static inline struct paint solid(u32 c) { return (struct paint){{c}, 0, 0, 0, 0, 0, 1}; }
static inline struct paint linear(u32 a, u32 b, float x0, float y0, float x1, float y1) { return (struct paint){{a, b}, x0, y0, x1, y1, 1, 2}; }
static inline struct paint linear3(u32 a, u32 b, u32 d, float x0, float y0, float x1, float y1) { return (struct paint){{a, b, d}, x0, y0, x1, y1, 1, 3}; }
static inline struct paint radial(u32 a, u32 b, float x, float y, float r) { return (struct paint){{a, b}, x, y, r, 0, 2, 2}; }
void path_new(float ox, float oy, float sx, float sy);              /* transform for the points that follow */
void path_move(float x, float y);
void path_line(float x, float y);
void path_quad(float x1, float y1, float x, float y);
void path_cubic(float x1, float y1, float x2, float y2, float x, float y);
void path_close(void);                                              /* only matters for strokes */
void path_rrect(float x, float y, float w, float h, float r);       /* continuous corners when there is room */
void path_ellipse(float cx, float cy, float rx, float ry, bool hole);
void path_arc(float cx, float cy, float r, float a0, float a1);     /* open polyline, radians, clockwise on screen */
void g_path(struct canvas *c, const struct paint *p);
void g_stroke(struct canvas *c, float width, const struct paint *p); /* round caps and joins; width in pixels */
void path_mask(u8 *out, struct rect box);                           /* 0..255 coverage of the filled path */
void path_stroke_mask(u8 *out, struct rect box, float width);
void path_bounds(float b[4]);
void g_mask(struct canvas *c, int x, int y, int w, int h, const u8 *cov, u32 col);
void g_line(struct canvas *c, float x0, float y0, float x1, float y1, float width, u32 col);
void g_disc(struct canvas *c, float x, float y, float r, u32 col);
void g_ring(struct canvas *c, float x, float y, float r, float width, u32 col);
void g_poly(struct canvas *c, const float *xy, int n, u32 col);
void g_rrectf(struct canvas *c, float x, float y, float w, float h, float r, u32 col);
#ifdef __XCC__
static inline float fsqrt(float v) { return (float)sqrt(v); }
#else
static inline float fsqrt(float v) { __asm__("sqrtss %0, %0" : "+x"(v)); return v; }
#endif

/* ---- blur and glass ---- */
enum glass { GLASS_MENU, GLASS_PANEL, GLASS_DOCK, GLASS_SIDEBAR, GLASS_CONTROL, GLASS_WINDOW, GLASS_CLEAR, GLASS_DARK, GLASS_COUNT };
struct backdrop { struct canvas c; struct rect area; int room; };   /* quarter-size blurred copy of area */
int  glass_reach(int style);                                        /* how far around it a surface looks */
void g_blur(struct canvas *c, struct rect r, int radius);           /* in place, three box passes */
void backdrop_take(struct backdrop *b, const struct canvas *src, struct rect around, int style, bool dark);
void glass_plate(struct canvas *out, struct rect r, int radius, int style, bool dark, const struct backdrop *b); /* radius < 0: corners not cut */
void g_glass(struct canvas *c, struct rect r, int radius, int style, bool dark); /* frosts what is already drawn below r */

/* ---- text (UTF-8) ---- */
enum face { LIGHT, REGULAR, MEDIUM, SEMIBOLD, BOLD, MONO, MONOBOLD, SYMBOLS, FACES };
#define SLANTED 16                                                  /* added to a face */
#define FT(face, size10) ((face) << 16 | (size10))                  /* size in tenths of a pixel */
#define F_UI FT(REGULAR, 130)
#define F_MED FT(MEDIUM, 130)
#define F_BOLD FT(SEMIBOLD, 130)
#define F_SMALL FT(REGULAR, 110)
#define F_SMALLB FT(SEMIBOLD, 110)
#define F_TITLE FT(SEMIBOLD, 150)
#define F_LARGE FT(BOLD, 220)
#define F_HUGE FT(LIGHT, 480)
#define F_MONO FT(MONO, 133)
#define F_MONOBOLD FT(MONOBOLD, 133)
struct font { int id, height, ascent, xheight, cap; float size, ysize, mono, slant; const struct face_data *d; };
const struct font *font_get(int f);
int  g_text(struct canvas *c, int f, int x, int y, const char *s, u32 col);  /* y is the top of the line; returns the end x */
int  g_text_n(struct canvas *c, int f, int x, int y, const char *s, int bytes, u32 col);
int  g_glyph(struct canvas *c, int f, int x, int y, u32 cp, u32 col);
int  text_w(int f, const char *s);
int  text_wn(int f, const char *s, int bytes);
void g_text_fit(struct canvas *c, int f, struct rect r, const char *s, u32 col, int align); /* align -1 0 1; centred on the capitals; ellipsis */
void g_text_shadow(struct canvas *c, int f, int x, int y, const char *s, u32 col, u32 shadow, int blur);
/* While g_readout is set, all texts and symbols that are drawn into its canvas are also written down, one per line: "x y w h text".
 * This is how `windows -l` and the tests know what a window shows. Symbols start with a colon.
 * mark: where the current window began; a frame that is drawn a second time starts over there. */
struct readout { char *s; size_t n, mark, cap; const u32 *px; int dx, dy; };
extern struct readout *g_readout;
void readout_line(struct readout *o, int x, int y, int w, int h, const char *s, int bytes); /* bytes -1: all of it */
void g_note(const struct canvas *c, struct rect r, const char *s, int bytes);

/* ---- pictures ---- */
void icon_draw(struct canvas *c, const char *name, float x, float y, float size); /* full colour, cached */
const struct canvas *icon_get(const char *name, int size);
void sym_draw(struct canvas *c, const char *name, float cx, float cy, float size, u32 col); /* line symbols, centred */
void logo_star(float cx, float cy, float r);                        /* adds the logo outline to the current path */
