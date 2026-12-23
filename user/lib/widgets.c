/* Theme and immediate-mode widgets. Used by the applications and by the panels of the desktop itself. */
#include <gui.h>

/* ---- theme ---- */
struct theme T;
static const struct { const char *name; u32 light, dark; } accents[] = {
    {"Blue", 0xFF0A7AFF, 0xFF2A8CFF}, {"Purple", 0xFFA050E0, 0xFFB565F2}, {"Pink", 0xFFF2437F, 0xFFFF5C93}, {"Red", 0xFFF0453A, 0xFFFF5A50},
    {"Orange", 0xFFF58215, 0xFFFF9730}, {"Green", 0xFF2DA84F, 0xFF3CC465}, {"Graphite", 0xFF7C818C, 0xFF9097A3},
};
u32 theme_accent(int i, const char **name) {
    if (i < 0 || i >= (int)ARRAY_LEN(accents)) return 0;
    if (name) *name = accents[i].name;
    return T.dark ? accents[i].dark : accents[i].light;
}
void theme_load(void) {
    char v[32];
    bool dark = config_get("theme", v, sizeof v) && !strcmp(v, "dark");
    int a = config_get("accent", v, sizeof v) ? atoi(v) : 0;
    T = dark ? (struct theme){.dark = true, .bg = 0xFF1D1E21, .card = 0x12FFFFFF, .fill = 0x1FFFFFFF, .hover = 0x2EFFFFFF, .line = 0x1FFFFFFF, .text = 0xF0FFFFFF, .muted = 0x94FFFFFF, .faint = 0x59FFFFFF, .danger = 0xFFFF5A50, .good = 0xFF3CC465}
             : (struct theme){.dark = false, .bg = 0xFFFFFFFF, .card = 0x0A000000, .fill = 0x12000000, .hover = 0x1E000000, .line = 0x17000000, .text = 0xE0000000, .muted = 0x82000000, .faint = 0x4D000000, .danger = 0xFFE5352B, .good = 0xFF2DA84F};
    T.accent = theme_accent(a, NULL) ?: accents[0].light;
    T.on_accent = 0xFFFFFFFF;
    T.select = ALPHA(T.accent, dark ? 0x70 : 0x48);
}

/* ---- input helpers ---- */
u64 ui_id(struct rect r) { return (u64)(u16)r.x << 48 | (u64)(u16)r.y << 32 | (u64)(u16)r.w << 16 | (u16)r.h | 1ull << 63; }
bool ui_hover(struct ui *u, struct rect r) { return r_has(r_and(r, u->c.clip), u->mx, u->my) && r_has(u->live, u->mx, u->my); }
bool ui_click(struct ui *u, struct rect r) {
    u64 id = ui_id(r);
    bool h = ui_hover(u, r);
    if (h && u->pressed) { u->active = id; u->focus = 0; }
    return h && u->released && u->active == id;
}
static bool held(struct ui *u, struct rect r) { return u->down && u->active == ui_id(r) && ui_hover(u, r); }
float ui_anim(struct ui *u, u64 id, float target, float ms) {
    static struct { u64 id, t0, used; float from, to; } tab[160];
    int old = 0;
    for (int i = 0; i < (int)ARRAY_LEN(tab); i++) {
        if (tab[i].id != id) { if (tab[i].used < tab[old].used) old = i; continue; }
        tab[i].used = u->now;
        float t = ms > 0 ? (float)(u->now - tab[i].t0) / ms : 1, v;
        t = CLAMP(t, 0.f, 1.f);
        v = tab[i].from + (tab[i].to - tab[i].from) * (1 - (1 - t) * (1 - t) * (1 - t));
        if (tab[i].to != target) { tab[i].from = v; tab[i].to = target; tab[i].t0 = u->now; t = 0; }
        if (t < 1) u->moving = true;
        return v;
    }
    tab[old].id = id; tab[old].t0 = 0; tab[old].used = u->now; tab[old].from = tab[old].to = target;
    return target;
}

/* ---- window structure ---- */
/* Makes a rounded hole: the desktop draws its glass below. */
static void cut(struct canvas *c, struct rect r, int radius) {
    struct rect v = r_and(r, r_and(c->clip, R(0, 0, c->w, c->h)));
    if (r_empty(v)) return;
    u8 *m = malloc((size_t)v.w * (size_t)v.h);
    if (!m) return;
    path_new(0, 0, 1, 1); path_rrect((float)r.x, (float)r.y, (float)r.w, (float)r.h, (float)radius); path_mask(m, v);
    for (int y = 0; y < v.h; y++) {
        u32 *d = c->px + (v.y + y) * c->stride + v.x;
        const u8 *q = m + y * v.w;
        for (int x = 0; x < v.w; x++) d[x] = q[x] == 255 ? 0 : px_scale(d[x], 255u - q[x]);
    }
    free(m);
}
void ui_glass(struct ui *u, struct rect r, int radius, int style) {
    cut(&u->c, r, radius);
    if (u->ng < (int)ARRAY_LEN(u->g)) u->g[u->ng++] = (struct glass_region){r, radius, style};
}
struct rect ui_sidebar(struct ui *u, int w) {
    struct rect r = R(SIDE_INSET, SIDE_INSET, w, u->h - 2 * SIDE_INSET);
    g_shadow(&u->c, r, WIN_RADIUS - SIDE_INSET, 16, 2, T.dark ? 90 : 34);
    ui_glass(u, r, WIN_RADIUS - SIDE_INSET, GLASS_SIDEBAR);
    u->lx = u->ly = SIDE_INSET + 20;
    u->grip = TOOL_H;
    return R(r.x + 9, r.y + 44, r.w - 18, r.h - 54);
}
void ui_titlebar(struct ui *u, const char *title) { g_text_fit(&u->c, F_BOLD, R(90, 0, u->w - 180, TITLE_H), title, u->focused ? T.text : T.faint, 0); }
void ui_toolbar(struct ui *u, struct rect r) {
    for (int y = 0; y < r.h; y++) { /* solid at the top, clear at the lower edge */
        int t = y * 256 / r.h, a = t < 150 ? 255 - t / 6 : 230 - (t - 150) * 230 / 106;
        g_fill(&u->c, R(r.x, r.y + y, r.w, 1), ALPHA(T.bg, CLAMP(a, 0, 255)));
    }
}
void ui_header(struct ui *u, int right, const char *title, const char *note) {
    u->lx = u->ly = TOOL_H / 2;
    u->grip = TOOL_H;
    ui_toolbar(u, R(0, 0, u->w, TOOL_H + 6));
    int w = right - 96, tw = MIN(text_w(F_TITLE, title), w);
    g_text_fit(&u->c, F_TITLE, R(92, 11, w, 34), title, u->focused ? T.text : T.muted, -1);
    if (note && tw + 24 < w) g_text_fit(&u->c, F_UI, R(92 + tw + 7, 12, w - tw - 7, 34), note, T.muted, -1);
}
void ui_status(struct ui *u, struct rect r, const char *left, const char *right) {
    int rw = right ? text_w(F_SMALL, right) + 4 : 0;
    g_fill(&u->c, r, T.bg);
    g_fill(&u->c, R(r.x + 8, r.y, r.w - 16, 1), T.line);
    if (right) g_text_fit(&u->c, F_SMALL, R(r.x + r.w - rw - 16, r.y, rw, r.h), right, T.muted, -1);
    if (left) g_text_fit(&u->c, F_SMALL, R(r.x + 16, r.y, r.w - rw - 48, r.h), left, T.muted, -1);
}
void ui_capsule(struct ui *u, struct rect r) {
    g_shadow(&u->c, r, r.h / 2, 12, 2, T.dark ? 70 : 32);
    g_glass(&u->c, r, r.h / 2, GLASS_CONTROL, T.dark);
}
bool ui_tool(struct ui *u, struct rect r, const char *s, bool on, bool enabled) {
    bool h = enabled && ui_hover(u, r), hit = enabled && ui_click(u, r);
    struct rect b = r_inset(r, 3);
    if (on || h) g_round(&u->c, b, b.h / 2, held(u, r) ? T.hover : on ? T.fill : T.card);
    sym_draw(&u->c, s, (float)r.x + (float)r.w / 2, (float)r.y + (float)r.h / 2, 18, enabled ? T.text : T.faint);
    return hit;
}
bool ui_side_item(struct ui *u, struct rect r, const char *s, const char *label, bool sel) {
    bool hit = ui_click(u, r);
    if (sel) g_round(&u->c, r, 8, T.fill);
    else if (held(u, r)) g_round(&u->c, r, 8, T.card);
    if (s) sym_draw(&u->c, s, (float)r.x + 17, (float)r.y + (float)r.h / 2, 18, T.accent);
    g_text_fit(&u->c, F_UI, R(r.x + (s ? 33 : 10), r.y, r.w - (s ? 40 : 18), r.h), label, T.text, -1);
    return hit;
}
void ui_heading(struct ui *u, int x, int y, const char *t) { g_text(&u->c, F_SMALLB, x, y, t, T.muted); }
void ui_card(struct ui *u, struct rect r) { g_round(&u->c, r, 14, T.card); }

/* ---- buttons ---- */
bool ui_button2(struct ui *u, struct rect r, const char *label, int kind, bool on) {
    bool h = on && ui_hover(u, r), hit = on && ui_click(u, r);
    u32 c = kind == BTN_PRIMARY ? T.accent : h ? T.hover : T.fill, t = kind == BTN_PRIMARY ? T.on_accent : kind == BTN_DANGER ? T.danger : T.text;
    if (kind == BTN_PRIMARY && h) c = mix(c, 0xFFFFFFFF, 26);
    if (held(u, r)) c = kind == BTN_PRIMARY ? mix(T.accent, 0xFF000000, 36) : T.dark ? 0x40FFFFFF : 0x30000000;
    if (!on) { c = T.card; t = T.faint; }
    g_round(&u->c, r, r.h / 2, c);
    g_text_fit(&u->c, F_MED, R(r.x + 8, r.y, r.w - 16, r.h), label, t, 0);
    return hit;
}
bool ui_button(struct ui *u, struct rect r, const char *label) { return ui_button2(u, r, label, BTN_NORMAL, true); }
static void knob(struct canvas *c, struct rect k) {
    g_shadow(c, k, k.h / 2, 6, 1, 70);
    g_round(c, k, k.h / 2, 0xFFFFFFFF);
}
bool ui_switch(struct ui *u, struct rect r, bool *v) {
    struct rect s = R(r.x + r.w - 42, r.y + (r.h - 24) / 2, 42, 24);
    bool hit = ui_click(u, s);
    if (hit) *v = !*v;
    g_note(&u->c, s, *v ? ":switch on" : ":switch off", -1);
    float t = ui_anim(u, ui_id(s) ^ 1, *v ? 1 : 0, 180);
    g_round(&u->c, s, 12, T.dark ? 0x30FFFFFF : 0x20000000);
    if (t > 0) g_round(&u->c, s, 12, ALPHA(T.accent, (int)(t * 255)));
    knob(&u->c, R(s.x + 2 + (int)(t * 15), s.y + 2, 23, 20));
    return hit;
}
bool ui_slider(struct ui *u, struct rect r, int *v, int max) {
    u64 id = ui_id(r);
    int kw = 26, kh = 18, span = r.w - kw, old = *v;
    if (ui_hover(u, r) && u->pressed) { u->active = id; u->focus = 0; }
    if (u->active == id && (u->down || u->released)) *v = CLAMP((u->mx - r.x - kw / 2) * max + span / 2, 0, span * max) / MAX(span, 1);
    if (ui_hover(u, r) && u->wheel) *v = CLAMP(*v + u->wheel * MAX(1, max / 20), 0, max);
    int x = r.x + span * *v / MAX(max, 1), y = r.y + r.h / 2;
    g_round(&u->c, R(r.x, y - 3, r.w, 6), 3, T.dark ? 0x30FFFFFF : 0x1C000000);
    g_round(&u->c, R(r.x, y - 3, x - r.x + kw / 2, 6), 3, T.accent);
    knob(&u->c, R(x, y - kh / 2, kw, kh));
    if (g_readout) { char t[32]; snprintf(t, sizeof t, ":slider %d of %d", *v, max); g_note(&u->c, r, t, -1); }
    return *v != old;
}
bool ui_segmented(struct ui *u, struct rect r, const char *const *l, int n, int *sel) {
    bool ch = false;
    g_round(&u->c, r, r.h / 2, T.fill);
    float at = ui_anim(u, ui_id(r) ^ 2, (float)*sel, 200), cw = (float)(r.w - 4) / (float)n;
    struct rect k = R(r.x + 2 + (int)(at * cw), r.y + 2, (int)cw, r.h - 4);
    g_shadow(&u->c, k, k.h / 2, 5, 1, 50);
    g_round(&u->c, k, k.h / 2, T.dark ? 0xFF5B5E66 : 0xFFFFFFFF);
    for (int i = 0; i < n; i++) {
        struct rect c = R(r.x + 2 + (int)((float)i * cw), r.y, (int)cw, r.h);
        if (ui_click(u, c) && *sel != i) { *sel = i; ch = true; }
        if (l[i][0] == ':') sym_draw(&u->c, l[i] + 1, (float)c.x + (float)c.w / 2, (float)c.y + (float)c.h / 2, 17, T.text);
        else g_text_fit(&u->c, *sel == i ? F_MED : F_UI, r_inset(c, 4), l[i], T.text, 0);
    }
    return ch;
}

/* ---- text ---- */
static struct { const char *buf; int cur, anchor, sx; } E;
static bool want_next;
static int u_prev(const char *b, int i) { if (i > 0) i--; while (i > 0 && ((u8)b[i] & 0xC0) == 0x80) i--; return i; }
static int u_next(const char *b, int i) { if (b[i]) i++; while (((u8)b[i] & 0xC0) == 0x80) i++; return i; }
static bool wordy(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || (u8)c >= 0x80; }
void ui_focus(struct ui *u, const char *buf) {
    u->focus = (u64)buf;
    E.buf = buf;
    E.sx = E.anchor = 0;
    E.cur = (int)strlen(buf);
}
void ui_select(int from, int to) { E.anchor = from; E.cur = to; }
static int hit_text(int f, const char *s, int x) {
    int i = 0;
    while (s[i]) { int n = u_next(s, i), l = text_wn(f, s, i), r = text_wn(f, s, n); if (x < (l + r) / 2) break; i = n; }
    return i;
}
static bool replace_sel(char *b, size_t cap, const char *ins, size_t n) {
    int a = MIN(E.cur, E.anchor), z = MAX(E.cur, E.anchor);
    size_t len = strlen(b);
    if (len - (size_t)(z - a) + n >= cap) return false;
    memmove(b + a + n, b + z, len - (size_t)z + 1);
    memcpy(b + a, ins, n);
    E.cur = E.anchor = a + (int)n;
    return true;
}
int ui_line(struct ui *u, struct rect r, int font, char *b, size_t cap, const char *hint) {
    bool h = ui_hover(u, r), foc = u->focus == (u64)b;
    int ret = 0, len = (int)strlen(b);
    if (want_next && !foc) { want_next = false; ui_focus(u, b); foc = true; }
    if (h) u->cursor = CUR_TEXT;
    if (h && u->pressed) {
        if (!foc) { u->focus = (u64)b; E.buf = b; E.sx = 0; foc = true; }
        u->active = (u64)b;
        E.cur = hit_text(font, b, u->mx - r.x + E.sx);
        if (!(u->mods & MOD_SHIFT)) E.anchor = E.cur;
        if (u->dbl) { while (E.anchor > 0 && wordy(b[E.anchor - 1])) E.anchor--; while (b[E.cur] && wordy(b[E.cur])) E.cur++; }
    } else if (foc && u->down && u->active == (u64)b && u->mx >= 0 && !u->dbl) E.cur = hit_text(font, b, u->mx - r.x + E.sx);
    if (foc) { E.cur = MIN(E.cur, len); E.anchor = MIN(E.anchor, len); }
    if (foc && u->key) {
        bool sh = u->mods & MOD_SHIFT, ct = u->mods & MOD_CTRL, used = true, sel = E.cur != E.anchor;
        switch (u->key) {
        case KEY_LEFT: E.cur = sel && !sh ? MIN(E.cur, E.anchor) : u_prev(b, E.cur); if (ct) while (E.cur > 0 && !(wordy(b[E.cur]) && !wordy(b[E.cur - 1]))) E.cur--; if (!sh) E.anchor = E.cur; break;
        case KEY_RIGHT: E.cur = sel && !sh ? MAX(E.cur, E.anchor) : u_next(b, E.cur); if (ct) while (b[E.cur] && !(!wordy(b[E.cur]) && wordy(b[E.cur - 1]))) E.cur++; if (!sh) E.anchor = E.cur; break;
        case KEY_HOME: E.cur = 0; if (!sh) E.anchor = E.cur; break;
        case KEY_END: E.cur = len; if (!sh) E.anchor = E.cur; break;
        case KEY_BACKSPACE: if (!sel) E.anchor = u_prev(b, E.cur); if (E.cur != E.anchor) { replace_sel(b, cap, "", 0); ret = 1; } break;
        case KEY_DELETE: if (!sel) E.anchor = u_next(b, E.cur); if (E.cur != E.anchor) { replace_sel(b, cap, "", 0); ret = 1; } break;
        case KEY_ENTER: case KEY_KPENTER: ret = 2; break;
        case KEY_TAB: want_next = true; u->again = true; break;
        default:
            if (ct && u->ch == 'a') { E.anchor = 0; E.cur = len; }
            else if (ct && (u->ch == 'c' || u->ch == 'x') && sel) {
                clip_set(b + MIN(E.cur, E.anchor), (size_t)(MAX(E.cur, E.anchor) - MIN(E.cur, E.anchor)));
                if (u->ch == 'x') { replace_sel(b, cap, "", 0); ret = 1; }
            } else if (ct && u->ch == 'v') {
                char *c = clip_get(), *nl = c ? strchr(c, '\n') : NULL;
                if (nl) *nl = 0;
                if (c && replace_sel(b, cap, c, strlen(c))) ret = 1;
                free(c);
            } else if (u->ch >= 32 && !ct && !(u->mods & (MOD_ALT | MOD_SUPER))) {
                char t[4];
                if (replace_sel(b, cap, t, (size_t)utf8_put(t, (u32)u->ch))) ret = 1;
            } else used = false;
        }
        if (used) { u->key = 0; u->ch = 0; }
    }
    g_note(&u->c, r, foc ? ":field focused" : ":field", -1);
    const struct font *f = font_get(font);
    struct rect old = u->c.clip;
    int base = r.y + (r.h + f->cap) / 2, ty = base - f->ascent, lh = f->height, sx = 0;
    u->c.clip = r_and(old, R(r.x - 1, r.y, r.w + 2, r.h));
    if (foc) {
        int cx = text_wn(font, b, E.cur);
        E.sx = CLAMP(E.sx, MAX(0, cx - r.w + 2), cx);
        sx = E.sx;
        if (E.cur != E.anchor) {
            int a = text_wn(font, b, MIN(E.cur, E.anchor)), z = text_wn(font, b, MAX(E.cur, E.anchor));
            g_round(&u->c, R(r.x + a - sx - 1, ty, z - a + 2, lh), 3, T.select);
        }
        if (u->focused && u->now / 530 % 2 == 0) g_fill(&u->c, R(r.x + cx - sx, base - f->cap - 3, 2, f->cap + 6), T.accent);
    }
    if (!*b && hint) g_text_fit(&u->c, font, r, hint, T.faint, -1);
    g_text(&u->c, font, r.x - sx, ty, b, T.text);
    u->c.clip = old;
    return ret;
}
static void focus_ring(struct ui *u, struct rect r, int rad) {
    for (int i = 0; i < 3; i++) g_round_border(&u->c, r_inset(r, -i - 1), rad + i + 1, ALPHA(T.accent, 120 - i * 34));
}
int ui_field(struct ui *u, struct rect r, char *b, size_t cap, const char *hint) {
    g_round(&u->c, r, 8, T.dark ? 0x14FFFFFF : 0xFFFFFFFF);
    g_round_border(&u->c, r, 8, T.dark ? 0x26FFFFFF : 0x22000000);
    int e = ui_line(u, R(r.x + 10, r.y, r.w - 20, r.h), F_UI, b, cap, hint);
    if (u->focus == (u64)b && u->focused) focus_ring(u, r, 8);
    return e;
}
int ui_password(struct ui *u, struct rect r, char *b, size_t cap, const char *hint, u32 col) {
    int ret = 0, len = (int)strlen(b), n = 0;
    if (want_next && u->focus != (u64)b) { want_next = false; u->focus = (u64)b; }
    if (ui_hover(u, r)) { u->cursor = CUR_TEXT; if (u->pressed) u->focus = (u64)b; }
    bool foc = u->focus == (u64)b;
    if (foc && u->key) {
        bool ct = u->mods & MOD_CTRL, used = true;
        if (u->key == KEY_ENTER || u->key == KEY_KPENTER) ret = 2;
        else if (u->key == KEY_TAB) { want_next = true; u->again = true; }
        else if (u->key == KEY_BACKSPACE) { if (len) { if (ct) memset(b, 0, (size_t)len); else { int p = u_prev(b, len); memset(b + p, 0, (size_t)(len - p)); } ret = 1; } }
        else if (ct && u->ch == 'v') {
            char *c = clip_get();
            if (c) { c[strcspn(c, "\n")] = 0; if (strlen(c) + (size_t)len < cap) strlcat(b, c, cap); ret = 1; }
            free(c);
        } else if (u->ch >= 32 && !ct && !(u->mods & (MOD_ALT | MOD_SUPER))) {
            char t[4];
            int k = utf8_put(t, (u32)u->ch);
            if ((size_t)(len + k) < cap) { memcpy(b + len, t, (size_t)k); b[len + k] = 0; ret = 1; }
        } else used = false;
        if (used) { u->key = 0; u->ch = 0; }
    }
    g_note(&u->c, r, foc ? ":secret focused" : ":secret", -1); /* never what is in it */
    for (const char *p = b; *p; p++) n += (*p & 0xC0) != 0x80;
    if (!n && hint) g_text_fit(&u->c, F_UI, r, hint, ALPHA(col, 130), -1);
    int room = (r.w - 6) / 11, show = MIN(n, room);
    for (int i = 0; i < show; i++) g_disc(&u->c, (float)(r.x + 5 + i * 11), (float)r.y + (float)r.h / 2, 3.5f, col);
    if (foc && u->focused && u->now / 530 % 2 == 0) g_fill(&u->c, R(r.x + show * 11, r.y + r.h / 2 - 8, 2, 16), col);
    return ret;
}
int ui_secret(struct ui *u, struct rect r, char *b, size_t cap, const char *hint) {
    g_round(&u->c, r, 8, T.dark ? 0x14FFFFFF : 0xFFFFFFFF);
    g_round_border(&u->c, r, 8, T.dark ? 0x26FFFFFF : 0x22000000);
    int e = ui_password(u, R(r.x + 10, r.y, r.w - 20, r.h), b, cap, hint, T.text);
    if (u->focus == (u64)b && u->focused) focus_ring(u, r, 8);
    return e;
}
int ui_search(struct ui *u, struct rect r, char *b, size_t cap, const char *hint) {
    ui_capsule(u, r);
    sym_draw(&u->c, "search", (float)r.x + 18, (float)r.y + (float)r.h / 2, 16, T.muted);
    int e = ui_line(u, R(r.x + 32, r.y, r.w - (*b ? 60 : 44), r.h), F_UI, b, cap, hint);
    if (*b) {
        struct rect x = R(r.x + r.w - 28, r.y + (r.h - 20) / 2, 20, 20);
        g_disc(&u->c, (float)x.x + 10, (float)x.y + 10, 7, T.muted);
        sym_draw(&u->c, "xmark", (float)x.x + 10, (float)x.y + 10, 11, T.dark ? 0xFF2A2B2F : 0xFFFFFFFF);
        if (ui_click(u, x)) { b[0] = 0; ui_focus(u, b); e = 1; }
    }
    if (u->focus == (u64)b && u->focused) focus_ring(u, r, r.h / 2);
    return e;
}
int ui_text(struct ui *u, int font, struct rect r, const char *s, u32 col, bool draw) {
    int lh = font_get(font)->height + 2, y = r.y;
    for (const char *p = s; *p; y += lh) {
        int n = 0, last = 0;
        while (p[n] && p[n] != '\n' && text_wn(font, p, u_next(p, n)) <= r.w) { if (p[n] == ' ') last = n; n = u_next(p, n); }
        if (p[n] && p[n] != '\n' && last) n = last;
        if (!n && *p != '\n') n = u_next(p, 0);
        if (draw) g_text_n(&u->c, font, r.x, y, p, n, col);
        p += n;
        if (*p == '\n') p++; else while (*p == ' ') p++;
    }
    return y - r.y;
}

int ui_scroll(struct ui *u, struct rect v, int content, int *off) {
    static int grab;
    int max = MAX(0, content - v.h);
    if (ui_hover(u, v) && u->wheel) *off -= u->wheel * 56;
    struct rect track = R(v.x + v.w - 11, v.y + 3, 8, v.h - 6);
    *off = CLAMP(*off, 0, max);
    if (max) {
        int th = MAX(32, track.h * v.h / content), span = MAX(1, track.h - th);
        struct rect t = R(track.x, track.y + (int)((i64)span * *off / max), 8, th);
        u64 id = ui_id(track);
        bool hot = ui_hover(u, track);
        if (u->pressed && hot) { u->active = id; u->focus = 0; grab = r_has(t, u->mx, u->my) ? u->my - t.y : th / 2; }
        if (u->active == id && u->down) { *off = (int)((i64)(u->my - grab - track.y) * max / span); *off = CLAMP(*off, 0, max); t.y = track.y + (int)((i64)span * *off / max); }
        hot = hot || u->active == id;
        g_round(&u->c, hot ? t : R(t.x + 1, t.y, 6, t.h), 4, hot ? T.muted : T.faint);
    }
    return *off;
}

/* ---- sheets: they get the real input while everything below gets none ---- */
static struct ui real;
static bool open_now, open_last;
static void copy_input(struct ui *d, const struct ui *s) {
    d->mx = s->mx; d->my = s->my; d->down = s->down; d->pressed = s->pressed; d->released = s->released; d->right = s->right;
    d->dbl = s->dbl; d->wheel = s->wheel; d->key = s->key; d->ch = s->ch; d->mods = s->mods;
}
static void hide_input(struct ui *u) { static const struct ui none = {.mx = -1, .my = -1}; copy_input(u, &none); }
bool sheet_open(struct ui *u) { return open_last; }
void sheet_frame_begin(struct ui *u) { copy_input(&real, u); open_now = false; if (open_last) hide_input(u); }
void sheet_frame_end(struct ui *u) { if (open_now != open_last) u->again = true; open_last = open_now; copy_input(u, &real); }
struct rect ui_sheet(struct ui *u, int w, int h) {
    static u64 since;
    if (!open_last && !open_now) since = u->now;
    open_now = true;
    u->live = u->c.clip = R(0, 0, u->w, u->h);
    if (open_last) copy_input(u, &real);
    float t = (float)MIN(u->now - since, 180ull) / 180;
    if (t < 1) u->moving = true;
    g_fill(&u->c, R(0, 0, u->w, u->h), ALPHA(0, (int)(t * (T.dark ? 90 : 46))));
    struct rect r = R((u->w - w) / 2, MAX(8, (u->h - h) * 2 / 5) - (int)((1 - t) * (1 - t) * 22), w, h);
    g_shadow(&u->c, r, 24, 54, 16, T.dark ? 150 : 84);
    g_glass(&u->c, r, 24, GLASS_MENU, T.dark);
    return r;
}
void ui_sheet_end(struct ui *u, bool done) {
    hide_input(u);
    if (done) { open_now = false; u->focus = 0; u->again = true; }
}
int ui_dialog(struct ui *u, const char *icon, const char *title, const char *text, const char *const *btn, int n) {
    int pick = -1, w = MIN(400, u->w - 20), tw = w - 108, th = ui_text(u, F_BOLD, R(0, 0, tw, 0), title, 0, false), mh = ui_text(u, F_UI, R(0, 0, tw, 0), text, 0, false);
    struct rect r = ui_sheet(u, w, MAX(56, th + 6 + mh) + 92);
    icon_draw(&u->c, icon ? icon : "about", (float)r.x + 18, (float)r.y + 20, 58);
    ui_text(u, F_BOLD, R(r.x + 88, r.y + 24, tw, 0), title, T.text, true);
    ui_text(u, F_UI, R(r.x + 88, r.y + 30 + th, tw, 0), text, T.muted, true);
    int x = r.x + r.w - 18;
    for (int i = 0; i < n; i++) {
        int bw = MAX(86, text_w(F_MED, btn[i]) + 32);
        x -= bw;
        if (ui_button2(u, R(x, r.y + r.h - 48, bw, 30), btn[i], i ? BTN_NORMAL : BTN_PRIMARY, true)) pick = i;
        x -= 8;
    }
    if (u->key == KEY_ENTER || u->key == KEY_KPENTER) pick = 0;
    if (u->key == KEY_ESC) pick = n - 1;
    ui_sheet_end(u, pick >= 0);
    return pick;
}
int ui_prompt(struct ui *u, const char *title, char *b, size_t cap, const char *const *btn, bool first) {
    int pick = -1;
    struct rect r = ui_sheet(u, MIN(380, u->w - 20), 152);
    g_text_fit(&u->c, F_BOLD, R(r.x + 22, r.y + 16, r.w - 44, 24), title, T.text, -1);
    if (first) { ui_focus(u, b); char *dot = strrchr(b, '.'); if (dot && dot != b) E.cur = (int)(dot - b); }
    if (ui_field(u, R(r.x + 22, r.y + 52, r.w - 44, 32), b, cap, "") == 2 && *b) pick = 0;
    if (ui_button2(u, R(r.x + r.w - 114, r.y + r.h - 48, 92, 30), btn[0], BTN_PRIMARY, *b)) pick = 0;
    if (ui_button(u, R(r.x + r.w - 214, r.y + r.h - 48, 92, 30), btn[1]) || u->key == KEY_ESC) pick = 1;
    ui_sheet_end(u, pick >= 0);
    return pick;
}

/* ---- file chooser ---- */
int ui_filedialog(struct ui *u, const char *title, char *path, size_t cap, bool save) {
    static const struct { const char *sym, *name, *path; } fav[] = {{"house", "Home", "/home"}, {"desktop", "Desktop", "/home/Desktop"}, {"doc", "Documents", "/home/Documents"}, {"download", "Downloads", "/home/Downloads"}, {"photo", "Pictures", "/home/Pictures"}, {"drive", "Xevyron OS", "/"}};
    static char dir[PATH_MAX], name[NAME_MAX + 1], shown[PATH_MAX];
    static struct dirent *ls;
    static struct volumeinfo vol[16];
    static int n, off, ret, over, nvol;
    static bool open_;
    if (!open_) {
        open_ = true;
        const char *b = path_base(path);
        strlcpy(name, save ? b : "", sizeof name);
        size_t dl = (size_t)(b - path);
        strlcpy(dir, *path && dl ? path : "/home/Documents", dl && *path ? MIN(sizeof dir, dl + 1) : sizeof dir);
        if (strlen(dir) > 1 && dir[strlen(dir) - 1] == '/') dir[strlen(dir) - 1] = 0;
        struct stat st;
        if (stat(dir, &st)) strlcpy(dir, "/home", sizeof dir);
        shown[0] = 0;
        off = over = 0;
        nvol = volumes_mine(vol, (int)ARRAY_LEN(vol));
        ui_focus(u, name);
    }
    if (strcmp(shown, dir)) { free(ls); n = dir_list(dir, &ls, false); strlcpy(shown, dir, sizeof shown); off = 0; }
    ret = -1;
    int w = MIN(620, u->w - 24), h = MIN(440, u->h - 24);
    bool side = w > 460;
    struct rect r = ui_sheet(u, w, h), list = R(r.x + (side ? 172 : 16), r.y + 56, r.w - (side ? 188 : 32), r.h - 160);
    g_text_fit(&u->c, F_BOLD, R(r.x + 20, r.y + 12, 140, 32), title, T.text, -1);
    if (side) for (int i = 0; i < (int)ARRAY_LEN(fav); i++) if (ui_side_item(u, R(r.x + 14, r.y + 56 + i * 30, 146, 28), fav[i].sym, fav[i].name, !strcmp(dir, fav[i].path))) strlcpy(dir, fav[i].path, sizeof dir);
    for (int i = 0; side && i < nvol; i++) {
        struct rect c = R(r.x + 14, r.y + 56 + (i + (int)ARRAY_LEN(fav)) * 30, 146, 28);
        if (c.y + c.h < r.y + r.h - 54 && ui_side_item(u, c, "usb", path_base(vol[i].path), !strcmp(dir, vol[i].path))) strlcpy(dir, vol[i].path, sizeof dir);
    }
    if (ui_tool(u, R(list.x, r.y + 12, 34, 32), "chevron.up", false, strcmp(dir, "/"))) { char *s = strrchr(dir, '/'); if (s == dir) dir[1] = 0; else *s = 0; }
    char where[80];
    file_label(dir, where, sizeof where);
    g_text_fit(&u->c, F_BOLD, R(list.x + 40, r.y + 12, list.w - 44, 32), where, T.text, -1);
    g_round(&u->c, list, 12, T.dark ? 0x40000000 : 0xB4FFFFFF);
    struct rect old = u->c.clip;
    ui_scroll(u, list, n * 28 + 12, &off);
    u->c.clip = r_and(old, r_inset(list, 2));
    bool ok = false;
    for (int i = MAX(0, off / 28 - 1); i < n && i * 28 - off < list.h; i++) {
        struct rect c = R(list.x + 6, list.y + 6 + i * 28 - off, list.w - 20, 27);
        bool sel = !strcmp(ls[i].name, name);
        char full[PATH_MAX];
        path_join(full, sizeof full, dir, ls[i].name);
        if (sel) g_round(&u->c, c, 7, T.accent);
        icon_draw(&u->c, file_icon(full, ls[i].type), (float)c.x + 6, (float)c.y + 3, 21);
        g_text_fit(&u->c, F_UI, R(c.x + 34, c.y, c.w - 40, c.h), ls[i].name, sel ? T.on_accent : T.text, -1);
        if (ui_hover(u, c) && u->pressed) {
            if (ls[i].type == FT_DIR) { if (u->dbl || !save) { strlcpy(dir, full, sizeof dir); shown[0] = 0; break; } }
            else { strlcpy(name, ls[i].name, sizeof name); ui_focus(u, name); if (u->dbl) ok = true; over = 0; }
        }
    }
    if (n <= 0) g_text_fit(&u->c, F_UI, list, "This folder is empty", T.faint, 0);
    u->c.clip = old;
    int f = ui_field(u, R(list.x, r.y + r.h - 92, list.w, 32), name, sizeof name, save ? "File name" : "Choose a file");
    if (f == 1) over = 0;
    if (f == 2) ok = true;
    if (over) g_text_fit(&u->c, F_SMALL, R(r.x + 20, r.y + r.h - 48, r.w - 250, 30), "This file exists. Save again to replace it.", T.danger, -1);
    if (ui_button2(u, R(r.x + r.w - 108, r.y + r.h - 48, 92, 30), save ? "Save" : "Open", BTN_PRIMARY, *name)) ok = true;
    if (ui_button(u, R(r.x + r.w - 208, r.y + r.h - 48, 92, 30), "Cancel") || u->key == KEY_ESC) ret = 0;
    if (ok && *name) {
        char full[PATH_MAX];
        struct stat st;
        if (name[0] == '/') strlcpy(full, name, sizeof full); else path_join(full, sizeof full, dir, name);
        bool ex = !stat(full, &st);
        if (ex && st.type == FT_DIR) { strlcpy(dir, full, sizeof dir); name[0] = 0; }
        else if (save && ex && !over && strcmp(full, path)) over = 1;
        else if (save || ex) { strlcpy(path, full, cap); ret = 1; }
        u->again = true;
    }
    if (strcmp(shown, dir)) u->again = true;
    if (ret >= 0) open_ = false;
    ui_sheet_end(u, ret >= 0);
    return ret;
}
