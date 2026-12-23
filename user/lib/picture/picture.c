/* Pictures in files, see picture.h. What comes out of a file is never trusted: every size is checked, and the libraries come back here after an error. */
#include <gui.h>
#include <picture.h>
#include <stdio.h>
#include <setjmp.h>
#include <png.h>
#include <jpeglib.h>

static bool sane(u64 w, u64 h) { return w && h && w <= PICTURE_MAX && h <= PICTURE_MAX && w * h <= 64000000; }

/* ---- PNG ---- */
static bool png_in(const u8 *d, size_t n, struct canvas *c) {
    png_image m;
    memset(&m, 0, sizeof m);
    m.version = PNG_IMAGE_VERSION;
    if (!png_image_begin_read_from_memory(&m, d, n)) return false;
    bool clear = m.format & PNG_FORMAT_FLAG_ALPHA, ok = false;
    m.format = PNG_FORMAT_BGRA;
    if (sane(m.width, m.height) && (*c = canvas_new((int)m.width, (int)m.height)).px) ok = png_image_finish_read(&m, NULL, c->px, c->stride * 4, NULL) != 0;
    png_image_free(&m);
    if (!ok) { canvas_free(c); return false; }
    for (int i = 0; clear && i < c->w * c->h; i++) c->px[i] = premul(c->px[i]);
    return true;
}
static u32 straight(u32 p) {
    u32 a = p >> 24;
    if (a == 255 || !a) return p;
    #define UP(s) MIN(((p >> (s) & 255) * 255 + a / 2) / a, 255u) << (s)
    return a << 24 | UP(16) | UP(8) | UP(0);
}
static int png_out(const struct canvas *c, bool quick, u8 **out, size_t *n) {
    png_image m;
    memset(&m, 0, sizeof m);
    m.version = PNG_IMAGE_VERSION; m.width = (u32)c->w; m.height = (u32)c->h;
    bool clear = false;
    for (int y = 0; y < c->h && !clear; y++) for (int x = 0; x < c->w; x++) if (c->px[y * c->stride + x] >> 24 != 255) { clear = true; break; }
    m.format = clear ? PNG_FORMAT_BGRA : PNG_FORMAT_BGR;
    if (quick) m.flags = PNG_IMAGE_FLAG_FAST;
    int bpp = clear ? 4 : 3;
    u8 *raw = malloc((size_t)c->w * (size_t)c->h * (size_t)bpp), *o = raw;
    if (!raw) return -ENOMEM;
    for (int y = 0; y < c->h; y++) for (int x = 0; x < c->w; x++, o += bpp) { u32 p = straight(c->px[y * c->stride + x]); memcpy(o, &p, (size_t)bpp); }
    png_alloc_size_t size = PNG_IMAGE_PNG_SIZE_MAX(m);
    *out = malloc(size);
    int ok = *out && png_image_write_to_memory(&m, *out, &size, 0, raw, 0, NULL);
    png_image_free(&m);
    free(raw);
    if (!ok) { free(*out); *out = NULL; return -ENOMEM; }
    *n = size;
    return 0;
}

/* ---- JPEG ---- */
struct trap { struct jpeg_error_mgr e; jmp_buf back; };
static void jpeg_failed(j_common_ptr j) { longjmp(((struct trap *)j->err)->back, 1); }
static void jpeg_quiet(j_common_ptr j) { (void)j; }
static u32 exif(const u8 *p, size_t n, bool big, int bytes) { u32 v = 0; if ((size_t)bytes > n) return 0; for (int i = 0; i < bytes; i++) v |= (u32)p[i] << 8 * (big ? bytes - 1 - i : i); return v; }
static int turned(const struct jpeg_decompress_struct *j) { /* how the camera was held: 1 to 8, from the first list of the Exif data */
    for (jpeg_saved_marker_ptr m = j->marker_list; m; m = m->next) {
        const u8 *d = m->data;
        size_t n = m->data_length;
        if (m->marker != JPEG_APP0 + 1 || n < 14 || memcmp(d, "Exif\0", 6)) continue;
        d += 6; n -= 6;
        bool big = *d == 'M';
        size_t at = exif(d + 4, n - 4, big, 4);
        if (at > n - 2 || at < 8) return 1;
        u32 count = exif(d + at, 2, big, 2);
        for (at += 2; count-- && at + 12 <= n; at += 12) if (exif(d + at, 2, big, 2) == 0x112) { u32 v = exif(d + at + 8, 2, big, 2); return v >= 1 && v <= 8 ? (int)v : 1; }
        return 1;
    }
    return 1;
}
static bool turn(struct canvas *c, int how) {
    if (how == 1) return true;
    int w = c->w, h = c->h;
    struct canvas o = how > 4 ? canvas_new(h, w) : canvas_new(w, h);
    if (!o.px) return false;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        int a = how == 2 || how == 3 || how == 7 || how == 8 ? w - 1 - x : x, b = how == 3 || how == 4 || how == 6 || how == 7 ? h - 1 - y : y;
        o.px[how > 4 ? a * o.stride + b : b * o.stride + a] = c->px[y * c->stride + x];
    }
    canvas_free(c);
    *c = o;
    return true;
}
static bool jpeg_in(const u8 *d, size_t n, int fit, struct canvas *out) {
    struct jpeg_decompress_struct j;
    struct trap t;
    struct canvas *volatile c = out; /* read again after longjmp */
    u8 *volatile line = NULL;
    memset(&j, 0, sizeof j);
    c->px = NULL;
    j.err = jpeg_std_error(&t.e);
    t.e.error_exit = jpeg_failed; t.e.output_message = jpeg_quiet;
    if (setjmp(t.back)) { jpeg_destroy_decompress(&j); free(line); if (c->px) canvas_free(c); return false; }
    jpeg_create_decompress(&j);
    jpeg_mem_src(&j, d, n);
    jpeg_save_markers(&j, JPEG_APP0 + 1, 0xFFFF);
    jpeg_read_header(&j, TRUE);
    if (!sane(j.image_width, j.image_height)) jpeg_failed((j_common_ptr)&j);
    bool four = j.num_components == 4;
    j.out_color_space = four ? JCS_CMYK : JCS_EXT_BGRA;
    u32 side = MAX(j.image_width, j.image_height);
    for (u32 k = 8; fit > 0 && k > 1; k /= 2) if (side / k >= (u32)fit) { j.scale_num = 1; j.scale_denom = k; break; }
    jpeg_start_decompress(&j);
    *c = canvas_new((int)j.output_width, (int)j.output_height);
    if (!c->px || (four && !(line = malloc((size_t)j.output_width * 4)))) jpeg_failed((j_common_ptr)&j);
    while (j.output_scanline < j.output_height) {
        u32 *to = c->px + (int)j.output_scanline * c->stride;
        JSAMPROW row = four ? line : (JSAMPROW)to;
        jpeg_read_scanlines(&j, &row, 1);
        bool ink = !j.saw_Adobe_marker; /* Adobe writes these colours the other way round: 255 is no ink */
        for (int x = 0; four && x < c->w; x++) {
            u32 v[4];
            for (int i = 0; i < 4; i++) v[i] = ink ? 255u - row[x * 4 + i] : row[x * 4 + i];
            to[x] = RGB(v[0] * v[3] / 255 << 16 | v[1] * v[3] / 255 << 8 | v[2] * v[3] / 255);
        }
    }
    int how = turned(&j);
    jpeg_finish_decompress(&j);
    jpeg_destroy_decompress(&j);
    free(line);
    if (turn(c, how)) return true;
    canvas_free(c);
    return false;
}
static int jpeg_out(const struct canvas *c, u8 **out, size_t *n) {
    struct jpeg_compress_struct j;
    struct trap t;
    unsigned long size = 0;
    unsigned char *mem = NULL;
    memset(&j, 0, sizeof j);
    j.err = jpeg_std_error(&t.e);
    t.e.error_exit = jpeg_failed; t.e.output_message = jpeg_quiet;
    if (setjmp(t.back)) { jpeg_destroy_compress(&j); return -ENOMEM; }
    jpeg_create_compress(&j);
    jpeg_mem_dest(&j, &mem, &size);
    j.image_width = (u32)c->w; j.image_height = (u32)c->h; j.input_components = 4; j.in_color_space = JCS_EXT_BGRX;
    jpeg_set_defaults(&j);
    jpeg_set_quality(&j, 92, TRUE);
    jpeg_start_compress(&j, TRUE);
    while (j.next_scanline < j.image_height) { JSAMPROW row = (JSAMPROW)(c->px + (int)j.next_scanline * c->stride); jpeg_write_scanlines(&j, &row, 1); }
    jpeg_finish_compress(&j);
    jpeg_destroy_compress(&j);
    *out = mem;
    *n = size;
    return 0;
}

/* ---- all of them ---- */
bool picture_decode(const u8 *d, size_t n, int fit, struct canvas *c) {
    memset(c, 0, sizeof *c);
    if (n > 8 && !png_sig_cmp(d, 0, 8)) return png_in(d, n, c);
    if (n > 3 && d[0] == 0xFF && d[1] == 0xD8 && d[2] == 0xFF) return jpeg_in(d, n, fit, c);
    return bmp_decode(d, n, c);
}
bool picture_name(const char *name) {
    static const char *const ends[] = {".png", ".jpg", ".jpeg", ".bmp"};
    size_t n = strcspn(name, "?#");
    for (int i = 0; i < (int)ARRAY_LEN(ends); i++) { size_t k = strlen(ends[i]); if (n > k && !strncasecmp(name + n - k, ends[i], k)) return true; }
    return false;
}
bool picture_small(const char *path, int fit, struct canvas *c) {
    size_t n;
    u8 *d = read_file(path, &n);
    memset(c, 0, sizeof *c);
    bool ok = d && picture_decode(d, n, fit, c);
    free(d);
    return ok;
}
bool picture_load(const char *path, struct canvas *c) { return picture_small(path, 0, c); }
int picture_save(const char *path, const struct canvas *c) {
    const char *e = strrchr(path_base(path), '.');
    u8 *d;
    size_t n;
    bool png = e && !strcasecmp(e, ".png");
    if (!png && !(e && (!strcasecmp(e, ".jpg") || !strcasecmp(e, ".jpeg")))) return bmp_save(path, c);
    int r = png ? png_out(c, false, &d, &n) : jpeg_out(c, &d, &n);
    if (r) return r;
    r = write_file(path, d, n);
    free(d);
    return r;
}
int picture_save_quick(const char *path, const struct canvas *c) {
    u8 *d;
    size_t n;
    int r = png_out(c, true, &d, &n);
    if (r) return r;
    r = write_file(path, d, n);
    free(d);
    return r;
}
void picture_ground(struct canvas *c, u32 colour) { for (int i = 0; i < c->stride * c->h; i++) if (c->px[i] >> 24 != 255) c->px[i] = px_over(colour, c->px[i]); }
