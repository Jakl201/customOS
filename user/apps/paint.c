/* Paint: brushes, shapes, text, fill, selections, zoom, undo. Pictures are bitmaps (BMP); every picture has its own window. */
#include <gui.h>
#include <picture.h>

enum { SELECT, BRUSH, ERASER, FILL, LINE, BOX, OVAL, TEXT, PICK, TOOLS };
static const struct { const char *name, *sym, *key; } tools[TOOLS] = {{"Select", "select", "S"}, {"Brush", "brush", "B"}, {"Eraser", "eraser", "E"}, {"Fill", "bucket", "F"}, {"Line", "line", "L"}, {"Rectangle", "rect", "R"}, {"Oval", "oval", "O"}, {"Text", "text", "T"}, {"Pick a Colour", "picker", "I"}};
static const u32 pal[] = {0xFF1D1D1F, 0xFF8E8E93, 0xFFFFFFFF, 0xFFE5342B, 0xFFFF9500, 0xFFFFCC00, 0xFF34C759, 0xFF00A99D, 0xFF32ADE6, 0xFF0A7AFF, 0xFF5E5CE6, 0xFFAF52DE, 0xFFFF2D78, 0xFF8B5A35};
#define CLIP_PIC "/tmp/.clipboard.bmp"
enum { D_NONE, D_OPEN, D_SAVE, D_UNSAVED, D_ERROR, D_SIZE };
struct step { struct canvas c; };
static struct canvas pic, lifted;       /* the picture; and what floats above it while a selection is moved */
static struct step undo_[24], redo_[24];
static int nun, nre, tool = BRUSH, width = 5, dlg;
static u32 col = 0xFF0A7AFF;
static bool filled, dirty, drawing, picking, closing, panning;
static float zoom, cx, cy;              /* cx, cy: point of the picture in the middle of the window; zoom 0 = not set yet */
static float x0, y0, x1, y1;            /* current stroke */
static struct rect sel;                 /* in picture coordinates */
static char path[PATH_MAX], err[200], words[200];
static float tx, ty;
static bool typing;

/* ---- the picture ---- */
static const char *name(void) { return *path ? path_base(path) : "Untitled"; }
static struct canvas dup(const struct canvas *c) { struct canvas d = canvas_new(c->w, c->h); if (d.px) for (int y = 0; y < c->h; y++) memcpy(d.px + y * d.stride, c->px + y * c->stride, (size_t)c->w * 4); return d; }
static void drop_steps(struct step *s, int *n) { while (*n) canvas_free(&s[--*n].c); }
static void push(struct step *s, int *n, struct canvas c) {
    size_t sum = 0;
    for (int i = 0; i < *n; i++) sum += (size_t)s[i].c.w * (size_t)s[i].c.h * 4;
    while (*n && (*n == (int)ARRAY_LEN(undo_) || sum > 48u << 20)) { sum -= (size_t)s[0].c.w * (size_t)s[0].c.h * 4; canvas_free(&s[0].c); memmove(s, s + 1, sizeof *s * (size_t)--*n); }
    s[(*n)++].c = c;
}
static void snapshot(void) { struct canvas d = dup(&pic); if (d.px) push(undo_, &nun, d); drop_steps(redo_, &nre); dirty = true; }
static void settle(void) { /* a floating selection becomes part of the picture */
    if (lifted.px) { pic.clip = R(0, 0, pic.w, pic.h); g_over(&pic, sel.x, sel.y, &lifted, R(0, 0, lifted.w, lifted.h), 255); canvas_free(&lifted); }
}
static void deselect(void) { settle(); sel = R(0, 0, 0, 0); }
static void put_text(void) {
    if (typing && *words) { snapshot(); pic.clip = R(0, 0, pic.w, pic.h); g_text(&pic, FT(SEMIBOLD, 120 + width * 30), (int)tx, (int)ty, words, col); }
    typing = false; words[0] = 0;
}
static void step(struct step *from, int *a, struct step *to, int *b) {
    canvas_free(&lifted); sel = R(0, 0, 0, 0); typing = false; words[0] = 0;
    if (!*a) return;
    push(to, b, pic);
    pic = from[--*a].c;
    dirty = true;
}
static void blank(int w, int h) { canvas_free(&pic); pic = canvas_new(w, h); if (!pic.px) die("out of memory"); g_fill(&pic, R(0, 0, w, h), 0xFFFFFFFF); path[0] = 0; dirty = false; zoom = 0; }
static void fail(const char *name, const char *what, const char *why) { snprintf(err, sizeof err, "“%s” %s %s", name, what, why); dlg = D_ERROR; }
static bool flat; /* transparent parts have become white: the file is not replaced without a question */
static bool load(const char *p) {
    struct canvas c;
    if (!picture_load(p, &c)) { fail(path_base(p), "could not be opened.", "It is not a PNG, JPEG or BMP picture."); return false; }
    flat = false;
    for (int i = 0; i < c.stride * c.h && !flat; i++) flat = c.px[i] >> 24 != 255;
    if (flat) picture_ground(&c, 0xFFFFFFFF); /* Paint draws on white paper */
    canvas_free(&pic);
    pic = c; zoom = 0;
    drop_steps(undo_, &nun); drop_steps(redo_, &nre);
    strlcpy(path, p, sizeof path);
    dirty = false;
    app_title(name());
    return true;
}
static void open_file(const char *p) { if (dirty || *path || nun) spawn_simple("/apps/paint", p); else load(p); }
static bool save(void) {
    put_text(); settle();
    if (!*path || flat) { dlg = D_SAVE; return false; }
    int e = picture_save(path, &pic);
    if (e) { fail(path_base(path), "could not be saved.", error_text(e)); return false; }
    dirty = false;
    app_title(name());
    return true;
}
static bool on_close(void) { put_text(); if (!dirty) return true; dlg = D_UNSAVED; closing = true; app_redraw(); return false; }

static int apart(u32 a, u32 b) { int r = (int)(a >> 16 & 255) - (int)(b >> 16 & 255), g = (int)(a >> 8 & 255) - (int)(b >> 8 & 255), l = (int)(a & 255) - (int)(b & 255); return ABS(r) + ABS(g) + ABS(l); }
static void fringe(const u32 *before, u32 old, u32 c) { /* smooth edges are mixed with the old colour: mix them with the new one instead */
    int w = pic.stride;
    for (int y = 0; y < pic.h; y++) for (int x = 0; x < pic.w; x++) {
        int i = y * w + x;
        if (before[i] != old || pic.px[i] != c) continue;
        for (int d = 0; d < 4; d++) {
            int dx = d == 0 ? 1 : d == 1 ? -1 : 0, dy = d == 2 ? 1 : d == 3 ? -1 : 0, nx = x + dx, ny = y + dy, fx = nx + dx, fy = ny + dy;
            if (nx < 0 || ny < 0 || nx >= pic.w || ny >= pic.h) continue;
            int k = ny * w + nx, f = fx < 0 || fy < 0 || fx >= pic.w || fy >= pic.h ? k : fy * w + fx;
            if (before[k] == old || pic.px[k] != before[k]) continue;
            int far = apart(before[f], old), near = apart(before[k], old);
            if (near < far) pic.px[k] = mix(c, before[f], near * 256 / far);
        }
    }
}
static void fill(int x, int y, u32 c) {
    u32 old = pic.px[y * pic.stride + x];
    if (old == c) return;
    struct canvas before = dup(&pic);
    int cap = 4096, k = 0, w = pic.stride, *st = malloc(sizeof(int) * (size_t)cap);
    if (!st) return;
    st[k++] = y * w + x;
    while (k) { /* one line at a time */
        int p = st[--k], row = p / w * w, a = p, b = p;
        if (pic.px[p] != old) continue;
        while (a > row && pic.px[a - 1] == old) a--;
        while (b < row + pic.w - 1 && pic.px[b + 1] == old) b++;
        for (int i = a; i <= b; i++) pic.px[i] = c;
        for (int d = -1; d <= 1; d += 2) {
            int r = row + d * w;
            if (r < 0 || r >= w * pic.h) continue;
            for (int i = a - row; i <= b - row; i++) if (pic.px[r + i] == old && (i == a - row || pic.px[r + i - 1] != old)) {
                if (k == cap) { int *g = realloc(st, sizeof(int) * (size_t)(cap *= 2)); if (!g) { free(st); return; } st = g; }
                st[k++] = r + i;
            }
        }
    }
    free(st);
    if (before.px && before.stride == pic.stride) fringe(before.px, old, c);
    canvas_free(&before);
}
static void shape(struct canvas *c, float ox, float oy, float z) { /* the current line, box or oval; into the picture or, larger or smaller, onto the window */
    struct paint p = solid(col);
    float x = MIN(x0, x1), y = MIN(y0, y1), w = ABS(x1 - x0), h = ABS(y1 - y0);
    path_new(ox, oy, z, z);
    if (tool == LINE) { path_move(x0, y0); path_line(x1, y1); }
    else if (tool == OVAL) path_ellipse(x + w / 2, y + h / 2, w / 2, h / 2, false);
    else { path_move(x, y); path_line(x + w, y); path_line(x + w, y + h); path_line(x, y + h); path_close(); }
    if (filled && tool != LINE) g_path(c, &p); else g_stroke(c, (float)width * z, &p);
}
static void turn(int how) { /* 0, 1: mirror; 2: quarter turn; 3: invert */
    put_text(); deselect(); snapshot();
    struct canvas s = pic, d = canvas_new(how == 2 ? s.h : s.w, how == 2 ? s.w : s.h);
    if (!d.px) return;
    for (int y = 0; y < s.h; y++) for (int x = 0; x < s.w; x++) {
        u32 p = s.px[y * s.stride + x];
        if (how == 2) d.px[x * d.stride + s.h - 1 - y] = p; else d.px[(how == 1 ? s.h - 1 - y : y) * d.stride + (how ? x : s.w - 1 - x)] = how == 3 ? p ^ 0xFFFFFF : p;
    }
    canvas_free(&pic);
    pic = d;
}
static void resize(int w, int h, bool scale) {
    put_text(); deselect(); snapshot();
    struct canvas d = scale && w <= pic.w && h <= pic.h ? canvas_scaled(&pic, w, h) : canvas_new(w, h);
    if (!d.px) return;
    if (!scale) { g_fill(&d, R(0, 0, w, h), 0xFFFFFFFF); g_blit(&d, 0, 0, &pic, R(0, 0, pic.w, pic.h)); }
    else if (w > pic.w || h > pic.h) { g_fill(&d, R(0, 0, w, h), 0xFFFFFFFF); g_scaled(&d, 0, 0, (float)w, (float)h, &pic, 255); }
    canvas_free(&pic);
    pic = d; zoom = 0;
}

/* ---- selection and clipboard ---- */
static void lift(bool keep) {
    if (lifted.px || r_empty(sel)) return;
    snapshot();
    lifted = canvas_new(sel.w, sel.h);
    if (!lifted.px) return;
    g_blit(&lifted, 0, 0, &pic, sel);
    pic.clip = R(0, 0, pic.w, pic.h);
    if (!keep) g_fill(&pic, sel, 0xFFFFFFFF);
}
static void copy(void) {
    if (r_empty(sel)) return;
    struct canvas c = canvas_new(sel.w, sel.h);
    if (!c.px) return;
    g_fill(&c, R(0, 0, c.w, c.h), 0xFFFFFFFF);
    if (lifted.px) g_over(&c, 0, 0, &lifted, R(0, 0, c.w, c.h), 255); else g_blit(&c, 0, 0, &pic, sel);
    int e = bmp_save(CLIP_PIC, &c);
    if (e) notify("Nothing was copied", error_text(e));
    canvas_free(&c);
}
static void erase(void) { if (r_empty(sel)) return; if (lifted.px) canvas_free(&lifted); else { snapshot(); pic.clip = R(0, 0, pic.w, pic.h); g_fill(&pic, sel, 0xFFFFFFFF); } sel = R(0, 0, 0, 0); }
static void paste(void) {
    struct canvas c;
    char *l = clip_get_files(NULL), p[PATH_MAX] = CLIP_PIC;
    const char *q = l;
    if (l) next_path(&q, p, sizeof p);
    free(l);
    if (!picture_load(p, &c)) return;
    put_text(); deselect(); snapshot();
    lifted = c; tool = SELECT;
    sel = R(MAX(0, (int)cx - c.w / 2), MAX(0, (int)cy - c.h / 2), c.w, c.h);
}

/* ---- colours ---- */
static u32 hsv(float h, float s, float v) {
    float k = h * 6, f = k - (float)(int)k, p = v * (1 - s), q = v * (1 - s * f), t = v * (1 - s * (1 - f)), r, g, b;
    switch ((int)k % 6) { case 0: r = v; g = t; b = p; break; case 1: r = q; g = v; b = p; break; case 2: r = p; g = v; b = t; break; case 3: r = p; g = q; b = v; break; case 4: r = t; g = p; b = v; break; default: r = v; g = p; b = q; }
    return 0xFF000000 | (u32)(r * 255 + .5f) << 16 | (u32)(g * 255 + .5f) << 8 | (u32)(b * 255 + .5f);
}
static void picker(struct ui *u, struct rect r) {
    static struct canvas field, strip;
    static float h = .58f, s = .9f, v = 1, made = -1;
    static u32 mine;
    struct rect f = R(r.x + 14, r.y + 14, 212, 124), b = R(f.x, f.y + 136, 212, 14);
    if (mine != col) { /* chosen elsewhere: find it */
        float R_ = (float)(col >> 16 & 255) / 255, G = (float)(col >> 8 & 255) / 255, B = (float)(col & 255) / 255, hi = MAX(R_, MAX(G, B)), lo = MIN(R_, MIN(G, B)), d = hi - lo;
        v = hi; s = hi > 0 ? d / hi : 0;
        if (d > 0) { h = hi == R_ ? (G - B) / d / 6 : hi == G ? (B - R_) / d / 6 + 1.f / 3 : (R_ - G) / d / 6 + 2.f / 3; if (h < 0) h += 1; }
        mine = col;
    }
    if (!strip.px) { strip = canvas_new(b.w, b.h); for (int i = 0; i < b.w; i++) g_fill(&strip, R(i, 0, 1, b.h), hsv((float)i / (float)b.w, 1, 1)); }
    if (made != h) { if (!field.px) field = canvas_new(f.w, f.h); made = h; for (int i = 0; i < f.w; i++) g_vgrad(&field, R(i, 0, 1, f.h), hsv(h, (float)i / (float)(f.w - 1), 1), 0xFF000000); }
    g_shadow(&u->c, r, 20, 26, 6, T.dark ? 130 : 60);
    g_glass(&u->c, r, 20, GLASS_MENU, T.dark);
    g_over_round(&u->c, f, 9, f.x, f.y, &field, R(0, 0, f.w, f.h), 255);
    g_over_round(&u->c, b, 7, b.x, b.y, &strip, R(0, 0, b.w, b.h), 255);
    if (u->pressed && ui_hover(u, f)) u->active = (u64)&field;
    if (u->pressed && ui_hover(u, r_inset(b, -4))) u->active = (u64)&strip;
    if (u->down && u->active == (u64)&field) { s = CLAMP((float)(u->mx - f.x) / (float)f.w, 0.f, 1.f); v = 1 - CLAMP((float)(u->my - f.y) / (float)f.h, 0.f, 1.f); mine = col = hsv(h, s, v); }
    if (u->down && u->active == (u64)&strip) { h = CLAMP((float)(u->mx - b.x) / (float)b.w, 0.f, .999f); mine = col = hsv(h, s, v); }
    g_disc(&u->c, (float)f.x + s * (float)f.w, (float)f.y + (1 - v) * (float)f.h, 8, 0xFFFFFFFF); g_disc(&u->c, (float)f.x + s * (float)f.w, (float)f.y + (1 - v) * (float)f.h, 6, col);
    g_disc(&u->c, (float)b.x + h * (float)b.w, (float)b.y + 7, 9, 0xFFFFFFFF); g_disc(&u->c, (float)b.x + h * (float)b.w, (float)b.y + 7, 7, hsv(h, 1, 1));
    char t[16];
    snprintf(t, sizeof t, "#%06X", col & 0xFFFFFF);
    g_text_fit(&u->c, F_SMALL, R(r.x, b.y + 20, r.w, 18), t, T.muted, 0);
}

/* ---- window ---- */
static void set_zoom(float z, float ax, float ay) { /* the point ax, ay (relative to the middle, in window pixels) stays where it is */
    z = CLAMP(z, .1f, 16.f);
    cx += ax / zoom - ax / z; cy += ay / zoom - ay / z;
    zoom = z;
}
static float zoom_step(int d) { static const float l[] = {.1f, .25f, .5f, .75f, 1, 1.5f, 2, 3, 4, 6, 8, 12, 16}; int i = 0; while (i < 12 && l[i] < zoom - .001f) i++; if (d < 0) return l[MAX(0, i - 1)]; return l[MIN(12, l[i] > zoom + .001f ? i : i + 1)]; }
static void dashes(struct canvas *c, struct rect r, int t) {
    for (int i = 0; i < 2 * (r.w + r.h); i++) {
        int x = i < r.w ? r.x + i : i < r.w + r.h ? r.x + r.w - 1 : i < 2 * r.w + r.h ? r.x + 2 * r.w + r.h - 1 - i : r.x, y = i < r.w ? r.y : i < r.w + r.h ? r.y + i - r.w : i < 2 * r.w + r.h ? r.y + r.h - 1 : r.y + 2 * (r.w + r.h) - 1 - i;
        g_fill(c, R(x, y, 1, 1), (i + t) % 8 < 4 ? 0xFF000000 : 0xFFFFFFFF);
    }
}
static void menus(struct ui *u, float fit) {
    bool has = !r_empty(sel);
    ui_menu(u, "File");
    if (ui_command(u, "New", "Ctrl+N", 0)) spawn_simple("/apps/paint", NULL);
    if (ui_command(u, "Open…", "Ctrl+O", 0)) dlg = D_OPEN;
    ui_separator(u);
    if (ui_command(u, "Save", "Ctrl+S", 0)) save();
    if (ui_command(u, "Save As…", "Ctrl+Shift+S", 0)) dlg = D_SAVE;
    ui_separator(u);
    if (ui_command(u, "Set as Wallpaper", NULL, *path ? 0 : CMD_OFF) && (!dirty || save())) { config_set("wallpaper", path); desktop_send(GUI_RELOAD, 0, 0, 0); }
    if (ui_command(u, "Show in Finder", NULL, *path ? 0 : CMD_OFF)) { char d[PATH_MAX]; strlcpy(d, path, sizeof d); *strrchr(d, '/') = 0; spawn_simple("/apps/files", *d ? d : "/"); }
    ui_separator(u);
    if (ui_command(u, "Close Window", "Ctrl+W", 0) && on_close()) app_quit();
    ui_menu(u, "Edit");
    if (ui_command(u, "Undo", "Ctrl+Z", nun ? 0 : CMD_OFF)) step(undo_, &nun, redo_, &nre);
    if (ui_command(u, "Redo", "Ctrl+Shift+Z", nre ? 0 : CMD_OFF)) step(redo_, &nre, undo_, &nun);
    ui_separator(u);
    if (ui_command(u, "Cut", "Ctrl+X", has ? 0 : CMD_OFF)) { copy(); erase(); }
    if (ui_command(u, "Copy", "Ctrl+C", has ? 0 : CMD_OFF)) copy();
    struct stat st;
    if (ui_command(u, "Paste", "Ctrl+V", clip_has_files() || !stat(CLIP_PIC, &st) ? 0 : CMD_OFF)) paste();
    if (ui_command(u, "Delete", "Delete", has ? 0 : CMD_OFF)) erase();
    ui_separator(u);
    if (ui_command(u, "Select All", "Ctrl+A", 0)) { put_text(); deselect(); tool = SELECT; sel = R(0, 0, pic.w, pic.h); }
    if (ui_command(u, "Select None", "Esc", has ? 0 : CMD_OFF)) deselect();
    ui_menu(u, "View");
    if (ui_command(u, "Larger", "Ctrl++", 0)) set_zoom(zoom_step(1), 0, 0);
    if (ui_command(u, "Smaller", "Ctrl+-", 0)) set_zoom(zoom_step(-1), 0, 0);
    if (ui_command(u, "Actual Size", "Ctrl+0", 0)) set_zoom(1, 0, 0);
    if (ui_command(u, "Fit in Window", "Ctrl+9", 0)) set_zoom(fit, 0, 0);
    ui_menu(u, "Picture");
    if (ui_command(u, "Size…", NULL, 0)) dlg = D_SIZE;
    if (ui_command(u, "Crop to Selection", "Ctrl+K", has ? 0 : CMD_OFF)) {
        settle();
        struct rect r = r_and(sel, R(0, 0, pic.w, pic.h));
        if (!r_empty(r)) { snapshot(); struct canvas d = canvas_new(r.w, r.h); if (d.px) { g_blit(&d, 0, 0, &pic, r); canvas_free(&pic); pic = d; zoom = 0; } }
        sel = R(0, 0, 0, 0);
    }
    ui_separator(u);
    if (ui_command(u, "Mirror Horizontally", NULL, 0)) turn(0);
    if (ui_command(u, "Mirror Vertically", NULL, 0)) turn(1);
    if (ui_command(u, "Turn Right", "Ctrl+R", 0)) turn(2);
    if (ui_command(u, "Invert Colours", "Ctrl+I", 0)) turn(3);
    ui_menu(u, "Tools");
    for (int i = 0; i < TOOLS; i++) if (ui_command(u, tools[i].name, tools[i].key, tool == i ? CMD_ON : 0)) { put_text(); if (i != SELECT) deselect(); tool = i; }
    ui_separator(u);
    if (ui_command(u, "Filled Shapes", NULL, filled ? CMD_ON : 0)) filled = !filled;
}
static void frame(struct ui *u) {
    struct rect F = R(76, TOOL_H + 6, u->w - 76 - 24, u->h - TOOL_H - 6 - 76);
    float fit = MIN(1.f, MIN((float)F.w / (float)pic.w, (float)F.h / (float)pic.h));
    if (typing && u->key) { /* before the menus: the letters are also shortcuts of the tools */
        size_t l = strlen(words);
        if (u->key == KEY_ESC) { typing = false; words[0] = 0; u->key = 0; }
        else if (u->key == KEY_ENTER || u->key == KEY_KPENTER) { put_text(); u->key = 0; }
        else if (u->key == KEY_BACKSPACE) { while (l && ((u8)words[--l] & 0xC0) == 0x80) { } words[l] = 0; u->key = 0; }
        else if (u->ch >= 32 && !(u->mods & (MOD_CTRL | MOD_ALT)) && l + 5 < sizeof words) { words[l + (size_t)utf8_put(words + l, (u32)u->ch)] = 0; u->key = u->ch = 0; }
    }
    if (picking && u->key == KEY_ESC) { picking = false; u->key = 0; }
    menus(u, fit);
    if (!zoom) { zoom = fit; cx = (float)pic.w / 2; cy = (float)pic.h / 2; }

    /* floating palettes, needed first to know what lies below the pointer */
    int swatches = CLAMP((u->w - 420) / 27, 6, (int)ARRAY_LEN(pal)), cw = 60 + swatches * 27 + 236;
    struct rect side = R(14, TOOL_H + (u->h - TOOL_H - (TOOLS * 38 + 12)) / 2, 50, TOOLS * 38 + 12), caps = R((u->w - cw) / 2 + 20, u->h - 62, cw, 48), pick = R(caps.x - 4, caps.y - 206, 240, 196);
    if (side.y < TOOL_H + 2) side.y = TOOL_H + 2;
    bool over = ui_hover(u, R(0, TOOL_H, u->w, u->h - TOOL_H)) && !ui_hover(u, side) && !ui_hover(u, caps) && !(picking && ui_hover(u, pick));

    /* place of the picture */
    float mx = (float)F.x + (float)F.w / 2, my = (float)F.y + (float)F.h / 2;
    if (over && u->wheel) {
        if (u->mods & MOD_CTRL) set_zoom(zoom_step(u->wheel), (float)u->mx - mx, (float)u->my - my);
        else if (u->mods & MOD_SHIFT) cx -= (float)u->wheel * 56 / zoom; else cy -= (float)u->wheel * 56 / zoom;
    }
    float hw = (float)F.w / 2 / zoom, hh = (float)F.h / 2 / zoom, pw = (float)pic.w, ph = (float)pic.h;
    cx = pw <= 2 * hw ? pw / 2 : CLAMP(cx, hw - 24 / zoom, pw - hw + 24 / zoom);
    cy = ph <= 2 * hh ? ph / 2 : CLAMP(cy, hh - 24 / zoom, ph - hh + 24 / zoom);
    float px = (float)floor(mx - cx * zoom + .5f), py = (float)floor(my - cy * zoom + .5f), x = ((float)u->mx + .5f - px) / zoom, y = ((float)u->my + .5f - py) / zoom;
    int ix = (int)floor(x), iy = (int)floor(y);
    bool in = ix >= 0 && iy >= 0 && ix < pic.w && iy < pic.h;

    /* working */
    if (over && u->pressed) {
        u->focus = 0;
        if (picking) picking = false;
        else if (tool == PICK) { if (in) { col = pic.px[iy * pic.stride + ix] | 0xFF000000; tool = BRUSH; } }
        else if (tool == FILL) { if (in) { snapshot(); fill(ix, iy, col); } }
        else if (tool == TEXT) { put_text(); typing = true; tx = x; ty = y - (float)font_get(FT(SEMIBOLD, 120 + width * 30))->height / 2; }
        else if (tool == SELECT) {
            drawing = true; x0 = x; y0 = y;
            panning = !r_empty(sel) && r_has(sel, ix, iy); /* moving what is selected */
            if (panning) lift(u->mods & MOD_CTRL); else deselect();
        } else { snapshot(); drawing = true; x0 = x1 = x; y0 = y1 = y; }
        u->active = (u64)&pic;
    }
    pic.clip = R(0, 0, pic.w, pic.h);
    if (drawing && (u->down || u->released)) {
        if (tool == SELECT && panning) { int dx = (int)floor(x) - (int)floor(x0), dy = (int)floor(y) - (int)floor(y0); sel.x += dx; sel.y += dy; x0 += (float)dx; y0 += (float)dy; }
        else if (tool == SELECT) { int a = CLAMP((int)floor(x0), 0, pic.w), b = CLAMP((int)floor(y0), 0, pic.h), c = CLAMP(ix, 0, pic.w), d = CLAMP(iy, 0, pic.h); sel = R(MIN(a, c), MIN(b, d), ABS(c - a), ABS(d - b)); }
        else if (tool <= ERASER) { float w = tool == ERASER ? (float)width * 2 : (float)width; g_line(&pic, x1, y1, x, y, w, tool == ERASER ? 0xFFFFFFFF : col); x1 = x; y1 = y; }
        else {
            x1 = x; y1 = y;
            if (u->mods & MOD_SHIFT) { /* regular shapes and straight lines */
                float dx = x1 - x0, dy = y1 - y0, m = MAX(ABS(dx), ABS(dy));
                if (tool != LINE) { x1 = x0 + (dx < 0 ? -m : m); y1 = y0 + (dy < 0 ? -m : m); }
                else if (ABS(dx) > 2 * ABS(dy)) y1 = y0; else if (ABS(dy) > 2 * ABS(dx)) x1 = x0; else { x1 = x0 + (dx < 0 ? -m : m); y1 = y0 + (dy < 0 ? -m : m); }
            }
            if (u->released) shape(&pic, 0, 0, 1);
        }
    }
    if (u->released) drawing = panning = false;

    /* drawing */
    u32 desk = T.dark ? 0xFF141518 : 0xFFE6E8EC;
    g_fill(&u->c, R(0, 0, u->w, u->h), desk);
    struct rect P = R((int)px, (int)py, (int)(pw * zoom + .5f), (int)(ph * zoom + .5f)), old = u->c.clip, vis = r_and(r_and(old, P), R(0, 0, u->w, u->h));
    g_shadow(&u->c, P, 2, 22, 5, T.dark ? 150 : 60);
    g_note(&u->c, P, ":picture", -1);
    if (zoom == 1) g_blit(&u->c, P.x, P.y, &pic, R(0, 0, pic.w, pic.h));
    else if (zoom < 1) g_scaled(&u->c, px, py, (float)P.w, (float)P.h, &pic, 255);
    else for (int j = vis.y; j < vis.y + vis.h; j++) { /* enlarged: the pixels stay sharp */
        const u32 *s = pic.px + CLAMP((int)(((float)j + .5f - py) / zoom), 0, pic.h - 1) * pic.stride;
        u32 *d = u->c.px + j * u->c.stride;
        i64 f = (i64)(((float)vis.x + .5f - px) / zoom * 65536), df = (i64)(65536 / zoom);
        for (int i = vis.x; i < vis.x + vis.w; i++, f += df) d[i] = s[MIN((int)(f >> 16), pic.w - 1)];
    }
    u->c.clip = vis;
    struct rect S = R((int)(px + (float)sel.x * zoom), (int)(py + (float)sel.y * zoom), (int)((float)sel.w * zoom), (int)((float)sel.h * zoom));
    if (lifted.px) g_scaled(&u->c, (float)S.x, (float)S.y, (float)S.w, (float)S.h, &lifted, 255);
    if (drawing && u->down && tool >= LINE && tool <= OVAL) shape(&u->c, px, py, zoom);
    if (typing) {
        int f = FT(SEMIBOLD, (int)((float)(120 + width * 30) * zoom)), a = (int)(px + tx * zoom), b = (int)(py + ty * zoom), e = g_text(&u->c, f, a, b, words, col);
        if (u->now / 530 % 2 == 0) g_fill(&u->c, R(e + 1, b + 2, 2, font_get(f)->height - 4), T.accent);
        dashes(&u->c, R(a - 5, b - 3, e - a + 12, font_get(f)->height + 6), 0);
    }
    u->c.clip = old;
    if (!r_empty(sel)) dashes(&u->c, r_inset(S, -1), (int)(u->now / 120 % 8));
    if (over && (tool == BRUSH || tool == ERASER)) { float r = (tool == ERASER ? (float)width : (float)width / 2) * zoom + 1; g_ring(&u->c, (float)u->mx + .5f, (float)u->my + .5f, MAX(r, 2.f), 1.5f, 0xB0FFFFFF); g_ring(&u->c, (float)u->mx + .5f, (float)u->my + .5f, MAX(r, 2.f) + 1, 1, 0x90000000); }
    if (over) u->cursor = tool == SELECT && r_has(sel, ix, iy) ? CUR_MOVE : tool == TEXT ? CUR_TEXT : CUR_CROSS;

    /* tools */
    g_shadow(&u->c, side, 25, 18, 4, T.dark ? 100 : 44);
    g_glass(&u->c, side, 25, GLASS_MENU, T.dark);
    for (int i = 0; i < TOOLS; i++) {
        struct rect r = R(side.x + 6, side.y + 6 + i * 38, 38, 38);
        if (tool == i) g_disc(&u->c, (float)r.x + 19, (float)r.y + 19, 18, T.accent); else if (ui_hover(u, r)) g_disc(&u->c, (float)r.x + 19, (float)r.y + 19, 18, T.fill);
        sym_draw(&u->c, tools[i].sym, (float)r.x + 19, (float)r.y + 19, 19, tool == i ? T.on_accent : T.text);
        if (ui_click(u, r)) { put_text(); if (i != SELECT) deselect(); tool = i; u->again = true; }
    }
    /* colours, thickness, filled or not */
    g_shadow(&u->c, caps, 24, 18, 4, T.dark ? 100 : 44);
    g_glass(&u->c, caps, 24, GLASS_MENU, T.dark);
    struct rect cur = R(caps.x + 8, caps.y + 8, 32, 32);
    g_disc(&u->c, (float)cur.x + 16, (float)cur.y + 16, 15, T.dark ? 0x50FFFFFF : 0x30000000); g_disc(&u->c, (float)cur.x + 16, (float)cur.y + 16, 13.5f, col);
    if (ui_click(u, cur)) picking = !picking;
    g_fill(&u->c, R(caps.x + 49, caps.y + 13, 1, 22), T.line);
    int at = caps.x + 57;
    for (int i = 0; i < swatches; i++, at += 27) {
        float X = (float)at + 13.5f, Y = (float)caps.y + 24;
        if (pal[i] == col) g_ring(&u->c, X, Y, 11.5f, 1.5f, T.text); else if (ui_hover(u, R(at, caps.y + 8, 27, 32))) g_ring(&u->c, X, Y, 11.5f, 1.5f, T.faint);
        g_disc(&u->c, X, Y, 9, T.dark ? 0x40FFFFFF : 0x28000000); g_disc(&u->c, X, Y, 8.3f, pal[i]);
        if (g_readout) { char n[20]; snprintf(n, sizeof n, ":colour %06X", pal[i] & 0xFFFFFF); g_note(&u->c, R(at + 1, caps.y + 12, 25, 24), n, -1); }
        if (ui_click(u, R(at, caps.y + 8, 27, 32))) { col = pal[i]; if (tool == PICK || tool == ERASER || tool == SELECT) { deselect(); tool = BRUSH; } }
    }
    g_fill(&u->c, R(at + 6, caps.y + 13, 1, 22), T.line);
    at += 14;
    g_disc(&u->c, (float)at + 8, (float)caps.y + 24, 2, T.text);
    int w = width - 1;
    if (ui_slider(u, R(at + 18, caps.y + 12, 96, 24), &w, 59)) width = w + 1;
    g_disc(&u->c, (float)at + 126, (float)caps.y + 24, 6, T.text);
    at += 140;
    g_fill(&u->c, R(at + 2, caps.y + 13, 1, 22), T.line);
    for (int i = 0; i < 2; i++) { /* outline or filled */
        struct rect r = R(at + 9 + i * 30, caps.y + 9, 30, 30);
        if (filled == i) g_round(&u->c, r, 15, T.fill); else if (ui_hover(u, r)) g_round(&u->c, r, 15, T.card);
        if (i) g_rrectf(&u->c, (float)r.x + 8, (float)r.y + 8, 14, 14, 3, T.text); else sym_draw(&u->c, "rect", (float)r.x + 15, (float)r.y + 15, 19, T.text);
        if (ui_click(u, r)) filled = i;
    }
    if (picking) picker(u, pick);

    /* title bar */
    if (P.y < TOOL_H) g_vgrad(&u->c, R(0, 0, u->w, TOOL_H + 10), ALPHA(desk, 235), ALPHA(desk, 0));
    u->lx = u->ly = TOOL_H / 2;
    u->grip = TOOL_H;
    char note[64], z[16];
    int right = u->w - 12 - 72;
    ui_capsule(u, R(right, 11, 72, 34));
    if (ui_tool(u, R(right, 11, 36, 34), "undo", false, nun)) step(undo_, &nun, redo_, &nre);
    if (ui_tool(u, R(right + 36, 11, 36, 34), "redo", false, nre)) step(redo_, &nre, undo_, &nun);
    right -= 134;
    ui_capsule(u, R(right, 11, 124, 34));
    if (ui_tool(u, R(right, 11, 36, 34), "minus", false, zoom > .1f)) set_zoom(zoom_step(-1), 0, 0);
    if (ui_tool(u, R(right + 88, 11, 36, 34), "plus", false, zoom < 16)) set_zoom(zoom_step(1), 0, 0);
    snprintf(z, sizeof z, "%d%%", (int)(zoom * 100 + .5f));
    struct rect zr = R(right + 36, 11, 52, 34);
    if (ui_hover(u, zr)) g_round(&u->c, r_inset(zr, 4), 13, T.card);
    g_text_fit(&u->c, F_UI, zr, z, T.text, 0);
    if (ui_click(u, zr)) set_zoom(zoom == 1 ? fit : 1, 0, 0);
    if (r_empty(sel)) snprintf(note, sizeof note, "%d × %d%s", pic.w, pic.h, dirty ? ", edited" : ""); else snprintf(note, sizeof note, "%d × %d selected", sel.w, sel.h);
    int tw = MIN(text_w(F_TITLE, name()), right - 110);
    g_text_fit(&u->c, F_TITLE, R(92, 11, tw + 2, 34), name(), u->focused ? T.text : T.muted, -1);
    if (right - 110 - tw > 60) g_text_fit(&u->c, F_UI, R(100 + tw, 12, right - 112 - tw, 34), note, T.muted, -1);
    if (typing || !r_empty(sel)) u->moving = true;

    /* dialogs */
    static const char *const ok[] = {"OK"}, *const un3[] = {"Save", "Don't Save", "Cancel"};
    static char fp[PATH_MAX], a[128], sw[8], sh[8];
    static int was, mode;
    bool opened = dlg != was;
    if (opened) { strlcpy(fp, dlg == D_SAVE ? *path ? path : "/home/Pictures/Untitled.png" : "/home/Pictures/", sizeof fp); snprintf(sw, sizeof sw, "%d", pic.w); snprintf(sh, sizeof sh, "%d", pic.h); }
    was = dlg;
    if (dlg == D_ERROR) { if (ui_dialog(u, "paint", "That did not work", err, ok, 1) >= 0) dlg = closing = 0; }
    else if (dlg == D_UNSAVED) {
        snprintf(a, sizeof a, "Do you want to save the changes to “%s”?", name());
        int r = ui_dialog(u, "paint", a, "They are lost if you don't save them.", un3, 3);
        if (r >= 0) dlg = 0;
        if (!r) { if (save()) app_quit(); } else if (r == 1) app_quit(); else if (r == 2) closing = false;
    }
    else if (dlg == D_OPEN) { int r = ui_filedialog(u, "Open Picture", fp, sizeof fp, false); if (r >= 0) dlg = 0; if (r == 1) open_file(fp); }
    else if (dlg == D_SAVE) {
        int r = ui_filedialog(u, "Save Picture", fp, sizeof fp, true);
        if (r >= 0) dlg = 0;
        if (r == 1) { if (strcmp(file_icon(fp, FT_FILE), "picture")) strlcat(fp, ".png", sizeof fp); flat = false; strlcpy(path, fp, sizeof path); if (save() && closing) app_quit(); }
        if (r == 0) closing = false;
    }
    else if (dlg == D_SIZE) {
        static const char *const how[] = {"Extend or crop", "Scale"};
        struct rect r = ui_sheet(u, 340, 210);
        g_text(&u->c, F_TITLE, r.x + 22, r.y + 20, "Size of the Picture", T.text);
        ui_segmented(u, R(r.x + 22, r.y + 54, r.w - 44, 30), how, 2, &mode);
        if (opened) ui_focus(u, sw);
        bool enter = u->key == KEY_ENTER || u->key == KEY_KPENTER;
        g_text_fit(&u->c, F_UI, R(r.x + 22, r.y + 102, 50, 30), "Width", T.text, -1); ui_field(u, R(r.x + 74, r.y + 102, 78, 30), sw, sizeof sw, NULL);
        g_text_fit(&u->c, F_UI, R(r.x + 170, r.y + 102, 60, 30), "Height", T.text, -1); ui_field(u, R(r.x + 226, r.y + 102, 78, 30), sh, sizeof sh, NULL);
        int nw = atoi(sw), nh = atoi(sh);
        bool good = nw > 0 && nh > 0 && nw <= 4096 && nh <= 4096, no = ui_button(u, R(r.x + r.w - 206, r.y + r.h - 48, 88, 30), "Cancel") || u->key == KEY_ESC;
        bool yes = ui_button2(u, R(r.x + r.w - 110, r.y + r.h - 48, 88, 30), "Change", BTN_PRIMARY, good) || (enter && good);
        if (yes) resize(nw, nh, mode);
        if (yes || no) dlg = 0;
        ui_sheet_end(u, yes || no);
    }
    if (dlg != was) u->again = true;
}
static void on_drop(const char *l) { char p[PATH_MAX]; while (next_path(&l, p, sizeof p)) open_file(p); }
/* ---- widget: the pictures, one after another ---- */
#define PICTURES "/home/Pictures"
static struct canvas shown_pic;
static char shown_name[PATH_MAX];
static void next_picture(void) {
    struct dirent *l;
    char p[PATH_MAX], before[NAME_MAX + 1];
    strlcpy(before, *shown_name ? path_base(shown_name) : "", sizeof before);
    int n = dir_list(PICTURES, &l, false), at = 0, tried = 0;
    for (int i = 0; i < n; i++) if (!strcmp(l[i].name, before)) at = i + 1;
    canvas_free(&shown_pic);
    shown_name[0] = 0;
    for (; tried < n && !shown_pic.px; tried++, at++) {
        struct canvas c;
        path_join(p, sizeof p, PICTURES, l[at % n].name);
        if (l[at % n].type != FT_FILE || !picture_small(p, 800, &c)) continue;
        struct rect r = widget_size(WIDGET_WIDE);
        float k = MAX((float)r.w / (float)c.w, (float)r.h / (float)c.h); /* fills the tile, the rest is cut off */
        int w = MAX(r.w, (int)((float)c.w * k + .5f)), h = MAX(r.h, (int)((float)c.h * k + .5f));
        shown_pic = canvas_scaled(&c, w, h);
        canvas_free(&c);
        strlcpy(shown_name, p, sizeof shown_name);
    }
    if (n >= 0) free(l);
    app_redraw();
}
static void picture_widget(struct ui *u) {
    static bool looked;
    if (!looked) { looked = true; next_picture(); }
    widget_ground(u, 0);
    struct rect all = R(0, 0, u->w, u->h);
    if (shown_pic.px) g_over_round(&u->c, all, WIDGET_RADIUS, (u->w - shown_pic.w) / 2, (u->h - shown_pic.h) / 2, &shown_pic, R(0, 0, shown_pic.w, shown_pic.h), 255);
    else g_text_fit(&u->c, F_UI, all, "No files in Pictures", T.muted, 0);
    if (ui_click(u, all)) widget_open(*shown_name ? shown_name : NULL);
}

int main(int argc, char **argv) {
    static const struct widget widgets[] = {{"picture", picture_widget, next_picture, 20000}};
    int shown = widget_run(widgets, 1, argc, argv);
    if (shown >= 0) return shown;
    static struct app a = {.title = "Untitled", .icon = "paint", .w = 1000, .h = 660, .min_w = 640, .min_h = 480, .frame = frame, .on_close = on_close, .on_drop = on_drop};
    app_prepare(&a);
    blank(840, 500);
    if (argc > 1) load(argv[1]);
    return app_run(&a);
}
