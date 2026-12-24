/* Web Viewer: reads pages over HTTP or from the disk and lays out basic HTML: text, lists, tables, forms, bitmaps. */
#include <gui.h>
#include <picture.h>
#include <tls.h>

enum kind { WORD, FIELD, BUTTON, PICTURE, BULLET, BREAK, PARA, RULE, IN, OUT, PRE, PRE_END, QUOTE, QUOTE_END, CENTER, CENTER_END, TABLE, ROW, CELL, CELL_END, TABLE_END };
enum { S_BOLD = 1, S_ITALIC = 2, S_MONO = 4, S_CODE = 8, S_KEY = 16, S_SMALL = 32, S_MUTED = 64, S_DATA = 128 };
struct item { u8 kind, style, head, sp; i16 link; int len, x, y, w, h, end; const char *s; }; /* sp: spaces before a word; end: where a block closes */
static struct item *it;
static int n, cap, height, laid_w = -1, off, zoom = 100;
static char *links[1024], *text;
static int nlinks, sel_a = -1, sel_b = -1;
static struct { char name[40]; int item; } anchors[128];
static struct form { char action[512]; bool post; } forms[16];
static struct input { int form; bool hidden; char name[48], value[160]; } inputs[64];
static struct pic { char url[512]; struct canvas c, fit; bool asked; } pics[24]; /* fit: the copy that is as wide as the page allows */
static int widest = 720;                                 /* no picture is wider than the text */
static int nanchors, nforms, ninputs, npics;

/* ---- reading HTML ---- */
static struct { int bold, italic, mono, key, small, quote, pre, head, link, sp, cur; char *w; } S;
static struct item *emit(int kind) {
    if (n == cap) { struct item *g = realloc(it, sizeof *it * (size_t)(cap = cap ? cap * 2 : 1024)); if (!g) die("out of memory"); it = g; }
    it[n] = (struct item){.kind = (u8)kind, .link = -1};
    return &it[n++];
}
static void end_word(void) { if (S.cur >= 0) it[S.cur].len = (int)(S.w - it[S.cur].s); S.cur = -1; }
static struct item *block(int kind) { end_word(); S.sp = 0; return emit(kind); }
static void para(int gap) { block(PARA)->len = gap; }
static struct item *inl(int kind) { /* something in the line of text */
    end_word();
    struct item *t = emit(kind);
    t->style = (u8)((S.bold ? S_BOLD : 0) | (S.italic ? S_ITALIC : 0) | (S.mono || S.pre || S.key ? S_MONO : 0) | (S.mono && !S.pre ? S_CODE : 0) | (S.key ? S_KEY : 0) | (S.small ? S_SMALL : 0) | (S.quote ? S_MUTED : 0));
    t->head = (u8)S.head; t->link = (i16)S.link; t->sp = (u8)MIN(S.sp, 200);
    t->s = S.w;
    S.sp = 0;
    return t;
}
static void put(u32 cp) { if (S.cur < 0) { inl(WORD); S.cur = n - 1; } S.w += utf8_put(S.w, cp); }
static bool is(const char *t, size_t l, const char *name) { size_t i = 0; while (i < l && name[i] && tolower(t[i]) == name[i]) i++; return i == l && !name[i]; }
static bool one_of(const char *t, size_t l, const char *names) { /* names separated by spaces */
    for (const char *p = names; *p;) { size_t k = 0; while (p[k] && p[k] != ' ') k++; if (k == l) { size_t i = 0; while (i < l && tolower(t[i]) == p[i]) i++; if (i == l) return true; } p += k; while (*p == ' ') p++; }
    return false;
}
static u32 entity(const char **p, const char *e) {
    static const struct { const char *n; u32 c; } tab[] = {{"amp", '&'}, {"lt", '<'}, {"gt", '>'}, {"quot", '"'}, {"apos", '\''}, {"nbsp", 0xA0}, {"copy", 0xA9}, {"reg", 0xAE}, {"mdash", 0x2014}, {"ndash", 0x2013}, {"hellip", 0x2026}, {"euro", 0x20AC}, {"pound", 0xA3}, {"middot", 0xB7}, {"bull", 0x2022},
        {"auml", 0xE4}, {"ouml", 0xF6}, {"uuml", 0xFC}, {"Auml", 0xC4}, {"Ouml", 0xD6}, {"Uuml", 0xDC}, {"szlig", 0xDF}, {"eacute", 0xE9}, {"egrave", 0xE8}, {"agrave", 0xE0}, {"ccedil", 0xE7}, {"ntilde", 0xF1}, {"rarr", 0x2192}, {"larr", 0x2190}, {"uarr", 0x2191}, {"darr", 0x2193}, {"times", 0xD7}, {"divide", 0xF7}, {"deg", 0xB0},
        {"laquo", 0xAB}, {"raquo", 0xBB}, {"lsquo", 0x2018}, {"rsquo", 0x2019}, {"ldquo", 0x201C}, {"rdquo", 0x201D}, {"bdquo", 0x201E}, {"para", 0xB6}, {"sect", 0xA7}, {"plusmn", 0xB1}, {"frac12", 0xBD}, {"sup2", 0xB2}, {"micro", 0xB5}, {"minus", 0x2212}, {"le", 0x2264}, {"ge", 0x2265}, {"ne", 0x2260}, {"trade", 0x2122}, {"iexcl", 0xA1}, {"iquest", 0xBF}, {"aring", 0xE5}, {"aelig", 0xE6}, {"oslash", 0xF8}, {"Eacute", 0xC9}, {"ecirc", 0xEA}, {"ocirc", 0xF4}, {"iacute", 0xED}, {"oacute", 0xF3}, {"uacute", 0xFA}, {"aacute", 0xE1}};
    const char *s = *p + 1;
    if (*s == '#') {
        char *end;
        u32 c = (u32)(s[1] == 'x' || s[1] == 'X' ? strtol(s + 2, &end, 16) : strtol(s + 1, &end, 10));
        if (end <= e && end > s + 1 && c && c < 0x110000) { *p = end + (end < e && *end == ';'); return c; }
    } else for (int i = 0; i < (int)ARRAY_LEN(tab); i++) {
        size_t l = strlen(tab[i].n);
        if (s + l <= e && !strncmp(s, tab[i].n, l) && (s + l == e || !isalnum(s[l]))) { *p = s + l + (s + l < e && s[l] == ';'); return tab[i].c; }
    }
    ++*p;
    return '&';
}
static bool latin; /* the page is not UTF-8 */
static u32 letter(const char **p) {
    static const u16 win[32] = {0x20AC, 0, 0x201A, 0x192, 0x201E, 0x2026, 0x2020, 0x2021, 0x2C6, 0x2030, 0x160, 0x2039, 0x152, 0, 0x17D, 0, 0, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x2DC, 0x2122, 0x161, 0x203A, 0x153, 0, 0x17E, 0x178};
    if (latin) { u32 c = (u8)*(*p)++; return c >= 0x80 && c < 0xA0 ? (win[c - 0x80] ? win[c - 0x80] : 0xFFFD) : c ? c : ' '; }
    const char *o = *p;
    u32 c = utf8_next(p);
    if (*p == o) { ++*p; return ' '; } /* a zero byte */
    return c;
}
static bool attr(const char *t, const char *e, const char *name, char *out, size_t size) { /* value of an attribute */
    size_t l = strlen(name);
    for (; t + l < e; t++) {
        if (!isspace(t[0]) || !is(t + 1, l, name)) continue;
        const char *a = t + 1 + l;
        while (a < e && isspace(*a)) a++;
        if (a >= e || *a != '=') continue;
        a++;
        while (a < e && isspace(*a)) a++;
        char q = a < e && (*a == '"' || *a == '\'') ? *a++ : 0;
        const char *b = a;
        while (b < e && (q ? *b != q : !isspace(*b))) b++;
        size_t k = 0;
        while (a < b && k + 5 < size) { u32 c = *a == '&' ? entity(&a, b) : letter(&a); if (c >= ' ') k += (size_t)utf8_put(out + k, c); }
        out[k] = 0;
        return true;
    }
    return false;
}
static struct { int table, cell, bold, italic; bool row, data; } tabs[12];
static int ntab;
static void cell_end(void) {
    if (!ntab || tabs[ntab - 1].cell < 0) return;
    int i = (int)(block(CELL_END) - it);
    it[tabs[ntab - 1].cell].end = i;
    tabs[ntab - 1].cell = -1;
    S.bold = tabs[ntab - 1].bold; S.italic = tabs[ntab - 1].italic; S.link = -1; S.head = 0;
}
static void cell_begin(int span, bool centre) {
    if (!ntab) return;
    cell_end();
    if (!tabs[ntab - 1].row) { block(ROW); tabs[ntab - 1].row = true; }
    struct item *t = block(CELL);
    t->h = CLAMP(span, 1, 24); t->len = centre;
    tabs[ntab - 1].cell = n - 1; tabs[ntab - 1].bold = S.bold; tabs[ntab - 1].italic = S.italic;
}
static void table_end(void) {
    if (!ntab) return;
    cell_end();
    ntab--;
    int i = (int)(block(TABLE_END) - it);
    it[tabs[ntab].table].end = i;
    if (tabs[ntab].data) it[tabs[ntab].table].style |= S_DATA;
}
static void parse(const char *p, size_t len, bool html, char *title, size_t tcap) {
    static struct { int count; bool dd; } list[24]; /* open lists: next number or 0; a dl has an open dd */
    static u8 divs[64];
    const char *e = p + len;
    char v[1024];
    int nl = 0, nd = 0, form = -1, centred = 0;
    bool body = !html, in_title = false;
    size_t tl = 0;
    for (int i = 0; i < nlinks; i++) free(links[i]);
    for (int i = 0; i < npics; i++) { canvas_free(&pics[i].c); canvas_free(&pics[i].fit); }
    memset(pics, 0, sizeof pics);
    n = nlinks = nanchors = nforms = ninputs = npics = ntab = 0;
    laid_w = sel_a = sel_b = -1;
    off = 0;
    free(text);
    memset(&S, 0, sizeof S);
    S.w = text = malloc(len * 3 + 16); /* worst case: every byte is invalid and becomes U+FFFD (3 bytes) */
    S.link = S.cur = -1;
    S.pre = !html;
    if (!text) return;
    latin = false;
    for (const char *q = p; q < e && !latin;) { const char *o = q; if (utf8_next(&q) == 0xFFFD && (u8)*o != 0xEF) latin = true; if (q == o) q++; }
    if (html) title[0] = 0;
    while (p < e) {
        if (html && *p == '<' && p + 1 < e && (isalpha(p[1]) || p[1] == '/' || p[1] == '!' || p[1] == '?')) {
            if (e - p > 3 && !strncmp(p, "<!--", 4)) { const char *c = strstr(p + 4, "-->"); p = c && c < e ? c + 3 : e; continue; }
            const char *t = p + 1, *g = t;
            char q = 0;
            while (g < e && (q || *g != '>')) { if (q) { if (*g == q) q = 0; } else if ((*g == '"' || *g == '\'') && g[-1] == '=') q = *g; g++; }
            bool close = *t == '/';
            if (close) t++;
            size_t l = 0;
            while (t + l < g && isalnum(t[l])) l++;
            const char *rest = t + l;
            p = MIN(g + 1, e);
            #define T_(x) is(t, l, x)
            #define COUNT(f) (S.f = MAX(0, S.f + (close ? -1 : 1)))
            if (one_of(t, l, "script style svg noscript select textarea template video audio object") && !close && g[-1] != '/') { /* skip the content */
                char name[16];
                for (size_t i = 0; i <= l; i++) name[i] = i < l ? (char)tolower(t[i]) : 0;
                while (p < e && !(*p == '<' && p[1] == '/' && is(p + 2, l, name))) p++;
                continue;
            }
            if (T_("title")) { in_title = !close; continue; }
            if (one_of(t, l, "body h1 h2 p table div center pre ul")) { body = true; in_title = false; }
            if (!close && nanchors < (int)ARRAY_LEN(anchors) && (attr(rest, g, "id", v, sizeof v) || (T_("a") && attr(rest, g, "name", v, sizeof v)))) { end_word(); strlcpy(anchors[nanchors].name, v, sizeof anchors->name); anchors[nanchors++].item = n; }
            bool mid = !close && attr(rest, g, "align", v, sizeof v) && !strcasecmp(v, "center");
            if (one_of(t, l, "b strong")) { end_word(); COUNT(bold); }
            else if (one_of(t, l, "i em cite var dfn address")) { end_word(); COUNT(italic); }
            else if (one_of(t, l, "code tt samp")) { end_word(); COUNT(mono); }
            else if (T_("kbd")) { end_word(); COUNT(key); }
            else if (one_of(t, l, "small sub sup")) { end_word(); COUNT(small); }
            else if (T_("a")) {
                end_word();
                S.link = -1;
                if (!close && nlinks < (int)ARRAY_LEN(links) && attr(rest, g, "href", v, sizeof v) && (links[nlinks] = strdup(v))) S.link = nlinks++;
            }
            else if (T_("br")) block(BREAK)->len = 1;
            else if (T_("hr")) block(RULE);
            else if (l == 2 && tolower(*t) == 'h' && t[1] >= '1' && t[1] <= '6') {
                para(close ? 8 : t[1] == '1' ? 20 : t[1] == '2' ? 30 : 22);
                S.head = close ? 0 : t[1] - '0';
                if (mid) { block(CENTER); centred++; } else if (close && centred) { block(CENTER_END); centred--; }
            }
            else if (T_("p")) { if (centred) { block(CENTER_END); centred--; } para(14); if (mid) { block(CENTER); centred++; } }
            else if (one_of(t, l, "ul ol menu dir")) {
                if (!close && nl < (int)ARRAY_LEN(list)) { if (!nl) para(10); block(IN); list[nl].dd = false; list[nl++].count = T_("ol") ? attr(rest, g, "start", v, sizeof v) ? MAX(1, atoi(v)) : 1 : 0; }
                else if (close && nl) { block(OUT)->len = nl == 1 ? 14 : 0; nl--; }
            }
            else if (T_("li")) { if (close) block(BREAK); else { block(BULLET)->len = nl && list[nl - 1].count ? list[nl - 1].count++ : 0; if (!nl) block(BREAK); } }
            else if (T_("dl")) {
                if (!close && nl < (int)ARRAY_LEN(list)) { para(14); list[nl].count = 0; list[nl++].dd = false; }
                else if (close && nl) { if (list[--nl].dd) block(OUT); para(14); }
            }
            else if (T_("dt") || T_("dd")) {
                bool dd = T_("dd");
                if (nl && list[nl - 1].dd) { block(OUT); list[nl - 1].dd = false; } else block(BREAK);
                if (dd && !close && nl) { block(IN); list[nl - 1].dd = true; }
            }
            else if (T_("blockquote")) { para(14); COUNT(quote); block(close ? QUOTE_END : QUOTE); if (close) para(14); }
            else if (one_of(t, l, "pre xmp listing")) { para(14); if (!close == !S.pre) { block(close ? PRE_END : PRE); S.pre = !close; } if (close) para(14); else if (p < e && *p == '\n') p++; }
            else if (T_("center")) { block(BREAK); block(close ? CENTER_END : CENTER); }
            else if (T_("div")) {
                block(BREAK);
                if (!close) { if (mid) block(CENTER); if (nd < 64) divs[nd] = mid; nd++; }
                else if (nd) { nd--; if (nd < 64 && divs[nd]) block(CENTER_END); }
            }
            else if (T_("table")) {
                if (close) { table_end(); continue; }
                if (ntab == (int)ARRAY_LEN(tabs)) continue;
                block(BREAK);
                struct item *i = block(TABLE);
                tabs[ntab].table = n - 1; tabs[ntab].cell = -1; tabs[ntab].row = false;
                tabs[ntab].data = attr(rest, g, "border", v, sizeof v) && atoi(v) > 0;
                i->len = attr(rest, g, "width", v, sizeof v) && strchr(v, '%') && atoi(v) > 80; /* fills the line */
                ntab++;
            }
            else if (T_("tr")) { if (ntab) { cell_end(); tabs[ntab - 1].row = false; if (!close) { block(ROW); tabs[ntab - 1].row = true; } } }
            else if (T_("td") || T_("th")) {
                if (close) { cell_end(); continue; }
                int span = attr(rest, g, "colspan", v, sizeof v) ? atoi(v) : 1;
                cell_begin(span, mid);
                if (T_("th") && ntab) { S.bold++; tabs[ntab - 1].data = true; }
            }
            else if (T_("caption")) { if (close) cell_end(); else { if (ntab) tabs[ntab - 1].row = false; cell_begin(24, false); S.italic++; } if (close && ntab) tabs[ntab - 1].row = false; }
            else if (T_("form")) {
                block(BREAK);
                form = -1;
                if (!close && nforms < (int)ARRAY_LEN(forms)) { form = nforms++; forms[form].action[0] = 0; attr(rest, g, "action", forms[form].action, sizeof forms->action); forms[form].post = attr(rest, g, "method", v, sizeof v) && !strcasecmp(v, "post"); }
            }
            else if ((T_("input") || T_("button")) && !close) {
                char type[24] = "";
                attr(rest, g, "type", type, sizeof type);
                if (T_("button")) strlcpy(type, "submit", sizeof type);
                bool text_ = !*type || one_of(type, strlen(type), "text search email url tel number"), sub = !strcasecmp(type, "submit"), hid = !strcasecmp(type, "hidden");
                if (ninputs == (int)ARRAY_LEN(inputs) || !(text_ || sub || hid)) continue;
                struct input *in = &inputs[ninputs];
                memset(in, 0, sizeof *in);
                in->form = form; in->hidden = hid;
                attr(rest, g, "name", in->name, sizeof in->name);
                if (!attr(rest, g, "value", in->value, sizeof in->value) && sub) strlcpy(in->value, "Submit", sizeof in->value);
                if (T_("button")) { /* its label is the text up to the closing tag */
                    size_t k = 0;
                    for (; p < e && !(*p == '<' && p[1] == '/'); p++) { if (*p == '<') { while (p < e && *p != '>') p++; continue; } if (k + 1 < sizeof in->value && (*p > ' ' || (k && in->value[k - 1] != ' '))) in->value[k++] = *p > ' ' ? *p : ' '; }
                    in->value[k] = 0;
                }
                if (!hid) { int id = ninputs; struct item *i = inl(sub ? BUTTON : FIELD); i->link = (i16)id; i->sp = 1; i->w = attr(rest, g, "size", v, sizeof v) ? CLAMP(atoi(v) * 8, 60, 420) : 220; S.sp = 1; }
                ninputs++;
            }
            else if (T_("img") && !close) {
                char src[512];
                if (!attr(rest, g, "src", src, sizeof src)) *src = 0;
                if (picture_name(src) && npics < (int)ARRAY_LEN(pics)) { strlcpy(pics[npics].url, src, sizeof pics->url); struct item *i = inl(PICTURE); i->end = npics++; }
                else if (attr(rest, g, "alt", v, sizeof v) && *v) { S.small++; S.italic++; end_word(); for (const char *c = v; *c;) { u32 ch = utf8_next(&c); if (ch == ' ') { end_word(); S.sp = 1; } else put(ch); } S.small--; S.italic--; end_word(); }
            }
            else if (one_of(t, l, "section article header footer nav main aside figure figcaption details summary fieldset legend tbody thead")) { if (!ntab) block(BREAK); }
            continue;
        }
        u32 cp = html && *p == '&' ? entity(&p, e) : letter(&p);
        if (in_title) { if (tl + 5 < tcap && (cp > ' ' || (tl && title[tl - 1] != ' '))) { tl += (size_t)utf8_put(title + tl, cp <= ' ' ? ' ' : cp); title[tl] = 0; } continue; }
        if ((!body && cp <= ' ') || cp == '\r') continue;
        body = true;
        if (S.pre) {
            if (cp == '\n') { block(BREAK)->len = 1; continue; }
            if (cp == ' ' || cp == '\t') { end_word(); S.sp += cp == ' ' ? 1 : 8; continue; }
        } else if (cp <= ' ') { end_word(); S.sp = 1; continue; }
        if (ntab && tabs[ntab - 1].cell < 0) cell_begin(1, false); /* text between rows */
        put(cp == 0xA0 ? ' ' : cp);
    }
    end_word();
    while (ntab) table_end();
    while (tl && title[tl - 1] == ' ') title[--tl] = 0;
}

/* ---- layout: every item gets its place in the page ---- */
static int Z(int v) { return v * zoom / 100; }
static int font_of(const struct item *t) {
    static const short size[] = {150, 290, 220, 178, 156, 150, 140};
    bool b = t->style & S_BOLD, m = t->style & S_MONO;
    int face = m ? (b || t->head ? MONOBOLD : MONO) : t->head ? BOLD : b ? SEMIBOLD : REGULAR, s = size[MIN(t->head, 6)];
    if (m) s = t->head ? s * 8 / 9 : 133;
    if (t->style & S_KEY) s = 125;
    if (t->style & S_SMALL) s = s * 86 / 100;
    return FT(face | (t->style & S_ITALIC && !m ? SLANTED : 0), s * zoom / 100);
}
static void extent(const struct item *t, int *up, int *down) {
    if (t->kind == PICTURE) { *up = t->h + 4; *down = 6; return; }
    if (t->kind == FIELD || t->kind == BUTTON) { *up = 24; *down = 14; return; }
    struct item plain = {.style = 0};
    const struct font *f = font_get(font_of(t->kind == BULLET || t->style & (S_CODE | S_KEY | S_SMALL) ? &plain : t)); /* small things do not change the line */
    int want = (int)(f->size * 1000 * (t->head ? 1.3f : t->style & S_MONO && !(t->style & S_CODE) ? 1.5f : 1.62f));
    *up = f->ascent + (want - f->height) / 2; *down = want - *up;
}
static void measure(struct item *t) {
    if (t->kind == WORD) t->w = text_wn(font_of(t), t->s, t->len) + (t->style & S_KEY ? 12 : 0);
    else if (t->kind == BUTTON) t->w = text_w(F_MED, inputs[t->link].value) + 34;
    else if (t->kind == PICTURE) { const struct canvas *c = &pics[t->end].c; t->w = c->px ? MIN(c->w, widest) : 32; t->h = c->px ? MAX(1, (int)((i64)c->h * t->w / c->w)) : 32; }
}
static int space(const struct item *t) { struct item plain = {.style = 0}; return t->sp ? t->kind == WORD ? t->sp * text_w(font_of(t->style & (S_CODE | S_KEY) && t->sp == 1 ? &plain : t), " ") : Z(6) : 0; }
static int line(int a, int b, int y, int shift) { /* places what stands in one line; returns where the next one starts */
    int up = 0, down = 0, u, d;
    for (int i = a; i < b; i++) if (it[i].kind <= BULLET) { extent(&it[i], &u, &d); up = MAX(up, u); down = MAX(down, d); }
    for (int i = a; i < b; i++) if (it[i].kind <= BULLET) {
        struct item *t = &it[i];
        t->x += shift;
        t->y = y + up - (t->kind == PICTURE ? t->h : t->kind == FIELD || t->kind == BUTTON ? 20 : t->kind == BULLET ? 0 : font_get(font_of(t))->ascent);
    }
    return y + up + down;
}
static void natural(int a, int b, int *least, int *most) { /* narrowest and widest useful width */
    int run = 0, x = 0;
    *least = *most = 0;
    for (int i = a; i < b; i++) {
        struct item *t = &it[i];
        if (t->kind <= PICTURE) {
            measure(t);
            run = t->sp || t->kind != WORD ? t->w : run + t->w;
            x += (x ? space(t) : 0) + t->w;
        } else {
            if (t->kind == TABLE) {
                int lo = 0, hi = 0, l, m;
                for (int k = i + 1; k <= t->end; k++) {
                    if (it[k].kind == ROW || k == t->end) { run = MAX(run, lo); x = MAX(x, hi); lo = hi = 0; }
                    if (it[k].kind == CELL) { natural(k + 1, it[k].end, &l, &m); lo += l + 24; hi += m + 24; k = it[k].end; }
                }
                i = t->end;
            }
            *least = MAX(*least, run); *most = MAX(*most, x);
            run = x = t->kind == BULLET || t->kind == IN ? Z(26) : 0;
        }
        *least = MAX(*least, run); *most = MAX(*most, x);
    }
}
static int lay(int a, int b, int x0, int x1, int y, int centre) {
    int top = y, start = a, first = -1, indent = 0, x = x0, gap = 0; /* first: first thing in the line, -1 = nothing yet */
    bool bullet = false;
    #define FLUSH(to) do { if (first >= 0 || bullet) y = line(start, to, y, centre && first >= 0 ? MAX(0, (x1 - x) / 2) : 0); first = -1; bullet = false; x = x0 + indent; start = to; } while (0)
    #define GAP() do { if (y > top) y += gap; gap = 0; } while (0)
    for (int i = a; i < b; i++) {
        struct item *t = &it[i];
        switch (t->kind) {
        case WORD: case FIELD: case BUTTON: case PICTURE: {
            measure(t);
            int sp = first < 0 && !(t->style & S_MONO && t->sp > 1) ? 0 : space(t);
            if (first >= 0 && it[i - 1].kind == WORD && (it[i - 1].style ^ t->style) & S_CODE) sp += 4; /* room for the shade behind code */
            if (first >= 0 && x + sp + t->w > x1) { /* words that touch stay together */
                int r = i;
                while (r > first && it[r].kind == WORD && !it[r].sp && it[r - 1].kind == WORD) r--;
                if (r <= first) r = i;
                if (centre) x = it[r - 1].x + it[r - 1].w;
                FLUSH(r);
                i = r - 1;
                continue;
            }
            if (first < 0) { GAP(); first = i; }
            t->x = x + sp;
            x = t->x + t->w;
            break;
        }
        case BULLET: if (first >= 0 || bullet) FLUSH(i); GAP(); start = i; bullet = true; t->x = x0 + indent; break;
        case BREAK:
            if (first >= 0) FLUSH(i);
            else if (t->len) { struct item m = {.style = S.pre ? S_MONO : 0}; int u, d; GAP(); extent(&m, &u, &d); if (!bullet) y += u + d; }
            break;
        case PARA: if (first >= 0) FLUSH(i); if (!bullet) gap = MAX(gap, Z(t->len)); break;
        case RULE: if (first >= 0) FLUSH(i); gap = MAX(gap, Z(14)); GAP(); t->x = x0 + indent; t->w = x1 - t->x; t->y = y; y++; gap = Z(14); break;
        case IN: if (first >= 0) FLUSH(i); indent += Z(26); x = x0 + indent; break;
        case OUT: if (first >= 0) FLUSH(i); indent = MAX(0, indent - Z(26)); x = x0 + indent; gap = MAX(gap, Z(t->len)); break;
        case QUOTE: if (first >= 0) FLUSH(i); GAP(); t->x = x0 + indent; t->y = y; indent += Z(18); x = x0 + indent; t->end = -1; break;
        case QUOTE_END: if (first >= 0) FLUSH(i); for (int k = i; k-- > a;) if (it[k].kind == QUOTE && it[k].end < 0) { it[k].end = i; it[k].h = y - it[k].y; break; } indent = MAX(0, indent - Z(18)); x = x0 + indent; break;
        case PRE: if (first >= 0) FLUSH(i); GAP(); t->x = x0 + indent; t->w = x1 - t->x; t->y = y; y += Z(11); indent += Z(16); x1 -= Z(16); x = x0 + indent; t->end = -1; break;
        case PRE_END: if (first >= 0) FLUSH(i); y += Z(11); for (int k = i; k-- > a;) if (it[k].kind == PRE && it[k].end < 0) { it[k].end = i; it[k].h = y - it[k].y; break; } indent = MAX(0, indent - Z(16)); x1 += Z(16); x = x0 + indent; break;
        case CENTER: case CENTER_END: if (first >= 0) FLUSH(i); centre = MAX(0, centre + (t->kind == CENTER ? 1 : -1)); break;
        case TABLE: {
            int lo[24] = {0}, hi[24] = {0}, w[24], c = 0, cols = 0, slo = 0, shi = 0, l, m, px = t->style & S_DATA ? 12 : 5, py = t->style & S_DATA ? 6 : 2;
            if (first >= 0) FLUSH(i);
            if (t->style & S_DATA) gap = MAX(gap, Z(10));
            GAP();
            for (int k = i + 1; k < t->end; k++) {
                if (it[k].kind == ROW) c = 0;
                if (it[k].kind != CELL) continue;
                if (it[k].h == 1 && c < 24) { natural(k + 1, it[k].end, &l, &m); lo[c] = MAX(lo[c], l + 2 * px); hi[c] = MAX(hi[c], m + 2 * px); }
                c += it[k].h;
                if (it[k].h < 24) cols = MAX(cols, MIN(c, 24));
                k = it[k].end;
            }
            cols = MAX(cols, 1);
            int room = x1 - x0 - indent, used = 0;
            for (c = 0; c < cols; c++) { slo += lo[c]; shi += hi[c]; }
            for (c = 0; c < cols; c++) {
                w[c] = shi <= room ? hi[c] : slo <= room ? lo[c] + (int)((i64)(hi[c] - lo[c]) * (room - slo) / MAX(1, shi - slo)) : (int)((i64)lo[c] * room / slo);
                if (shi <= room && (t->len || t->style & S_DATA)) w[c] += (int)((i64)(room - shi) * hi[c] / MAX(1, shi)); /* fill the line */
                used += w[c];
            }
            int tx = x0 + indent + (centre ? MAX(0, (room - used) / 2) : 0), low = y, cx = tx;
            t->x = tx; t->w = used; t->y = y;
            for (int k = i + 1; k < t->end; k++) {
                if (it[k].kind == ROW) { y = low; cx = tx; c = 0; it[k].x = tx; it[k].y = y; it[k].w = used; }
                if (it[k].kind != CELL) continue;
                int cw = 0;
                for (int q = 0; q < it[k].h && c < cols; q++) cw += w[c++];
                low = MAX(low, lay(k + 1, it[k].end, cx + px, MAX(cx + cw - px, cx + px + 10), y + py, it[k].len) + py);
                cx += cw;
                k = it[k].end;
            }
            y = low;
            t->h = y - t->y;
            i = t->end; start = i + 1;
            if (t->style & S_DATA) gap = Z(14);
            break;
        }
        }
    }
    if (first >= 0 || bullet) FLUSH(b);
    return y;
}

/* ---- loading: every request has its own thread, so the window never waits and requests can be dropped ---- */
struct job { struct thread th; int gen, pic; bool push, sealed, guess; /* guess: the user has not said whether encrypted or not. sealed: a picture of an encrypted page */ char signer[96]; char url[1024]; u8 *body; size_t len; int code; struct canvas c; struct job *next; };
static struct job *jobs;
static int gen;                                         /* only answers to the latest navigation count */
static bool loading, at_start = true, failed;
static char url[1024], bar[1024], title[160] = "Web Viewer";
static struct { char url[1024], title[160]; int off; } hist[48];
static int nh, hi = -1;
static u8 *raw;
static size_t rawlen;
static char *marks;                                     /* bookmarks: lines with address, tab, title */
#define MARKS "/home/.bookmarks"

static void worker(void *arg) {
    struct job *j = arg;
    if (!strncmp(j->url, "file://", 7)) { j->body = read_file(j->url + 7, &j->len); j->code = j->body ? 200 : -ENOENT; }
    else {
        char plain[1024];
        strlcpy(plain, j->url, sizeof plain);
        j->code = http_get(j->url, sizeof j->url, &j->body, &j->len);
        if (j->code == -ECERTISSUER) strlcpy(j->signer, tls_signer(), sizeof j->signer);
        if (j->guess && (j->code == -ECONNREFUSED || j->code == -ECONNRESET || j->code == -ETIMEDOUT || j->code == -ETLS)) { /* a server without encryption. A wrong certificate is no reason to go on without one */
            snprintf(j->url, sizeof j->url, "http://%s", plain + 8);
            j->code = http_get(j->url, sizeof j->url, &j->body, &j->len);
        }
    }
    if (j->sealed && strncasecmp(j->url, "https:", 6)) j->code = -ETLS; /* the server has sent us on to a place without encryption; anybody could have changed that picture */
    if (j->pic >= 0 && j->code == 200) { /* pictures are decoded here too */
        if (!picture_decode(j->body, j->len, 1600, &j->c)) j->c.px = NULL;
    }
}
static struct job *request(const char *u, int pic, bool guess) {
    struct job *j = calloc(1, sizeof *j);
    if (!j) return NULL;
    j->gen = gen; j->pic = pic; j->guess = guess;
    j->sealed = pic >= 0 && !strncasecmp(url, "https:", 6);
    strlcpy(j->url, u, sizeof j->url);
    j->next = jobs; jobs = j;
    if (thread_start(&j->th, worker, j) < 0) { jobs = j->next; free(j); return NULL; }
    return j;
}
static void resolve(const char *l, char *out, size_t size) { /* a link relative to the current page */
    char base[1024];
    out[0] = 0;
    strlcpy(base, url, sizeof base);
    char *h = strchr(base, '#'), *host = strstr(base, "://"), *path = host ? strchr(host + 3, '/') : NULL;
    if (h) *h = 0;
    if (strstr(l, "://") && strstr(l, "://") < l + 8) { strlcpy(out, l, size); return; }
    if (!strncmp(l, "mailto:", 7) || !strncmp(l, "javascript:", 11)) return;
    if (l[0] == '/' && l[1] == '/') { snprintf(out, size, "%s:%s", strncasecmp(base, "https:", 6) ? "http" : "https", l); return; }
    if (*l == '#' || !*l) { snprintf(out, size, "%s%s", base, l); return; }
    if (path) { char *q = strchr(path, '?'); if (q) *q = 0; if (*l == '/') *path = 0; else if (*l != '?') strrchr(path, '/')[1] = 0; }
    snprintf(out, size, "%s%s%s", base, path || *l == '/' ? "" : "/", l);
    char *from = strstr(out, "://");
    for (char *d; from && (d = strstr(from + 3, "/../"));) { char *s = d; while (s > from + 3 && *--s != '/') { } if (*s != '/') { memmove(d, d + 3, strlen(d + 3) + 1); break; } memmove(s, d + 3, strlen(d + 3) + 1); }
    for (char *d; from && (d = strstr(from + 3, "/./"));) memmove(d, d + 2, strlen(d + 2) + 1);
}
static void record(bool push) {
    if (hi >= 0 && hi < nh && !push) return;
    nh = hi + 1;
    if (nh == (int)ARRAY_LEN(hist)) memmove(hist, hist + 1, sizeof *hist * (size_t)--nh);
    strlcpy(hist[nh].url, url, sizeof hist->url); strlcpy(hist[nh].title, title, sizeof hist->title);
    hist[nh].off = 0;
    hi = nh++;
}
static void jump(const char *name) { /* to a place in the page; it is laid out first */
    for (int i = 0; i < nanchors; i++) if (!strcmp(anchors[i].name, name)) { for (int k = anchors[i].item; k < n; k++) if (it[k].kind == WORD) { off = MAX(0, it[k].y - 22); return; } }
}
static char want[64];                                   /* anchor to go to after the next layout */
static int want_off = -1;
static void show_start(bool push) { gen++; loading = false; at_start = true; url[0] = bar[0] = 0; n = 0; off = 0; strlcpy(title, "Start Page", sizeof title); app_title("Web Viewer"); if (push) record(true); app_redraw(); }
static bool percent(char *o, size_t size, const char *s) { /* a text as part of an address; false if it is too long */
    size_t k = 0;
    for (*o = 0; *s && k + 4 <= size; s++) k += (size_t)snprintf(o + k, 4, isalnum(*s) ? "%c" : *s == ' ' ? "+" : "%%%02X", (u8)*s);
    return !*s;
}
static void navigate(const char *u, bool push) {
    char full[1024];
    bool guess = false;
    while (*u == ' ') u++;
    if (!*u) { show_start(push); return; }
    if (u[0] == '/') snprintf(full, sizeof full, "file://%s", u);
    else if (strstr(u, "://")) strlcpy(full, u, sizeof full);
    else if (!strchr(u, ' ') && (strchr(u, '.') || strchr(u, ':') || strchr(u, '/') || !strcmp(u, "localhost"))) {
        char host[256];
        u32 ip;
        strlcpy(host, u, sizeof host);
        host[strcspn(host, "/?#")] = 0;
        guess = strchr(host, '.') && !strchr(host, ':') && !ip_parse(host, &ip); /* a name out in the world; those at home seldom have certificates */
        snprintf(full, sizeof full, "%s://%s", guess ? "https" : "http", u);
    }
    else { /* not an address: search the web */
        size_t k = strlcpy(full, "https://frogfind.com/?q=", sizeof full);
        percent(full + k, sizeof full - k, u);
    }
    if (hi >= 0 && hi < nh) hist[hi].off = off;
    char *h = strchr(full, '#'), *cur = strchr(url, '#');
    strlcpy(want, h ? h + 1 : "", sizeof want);
    if (h) *h = 0;
    if (cur) *cur = 0;
    if (h && !at_start && !strcmp(full, url)) { jump(want); want[0] = 0; app_redraw(); return; } /* within the page */
    gen++;
    loading = true;
    strlcpy(bar, full, sizeof bar);
    struct job *j = request(full, -1, guess);
    if (j) j->push = push; else { loading = false; notify("Web Viewer", "There is not enough memory to load the page."); }
    app_redraw();
}
static void go(int d) { if (hi + d < 0 || hi + d >= nh) return; if (hi >= 0) hist[hi].off = off; hi += d; int o = hist[hi].off; char u[1024]; strlcpy(u, hist[hi].url, sizeof u); navigate(u, false); hist[hi].off = o; want_off = o; }
static void finish(struct job *j) {
    if (j->pic >= 0) { if (j->gen == gen && j->c.px) { canvas_free(&pics[j->pic].c); canvas_free(&pics[j->pic].fit); pics[j->pic].c = j->c; j->c.px = NULL; laid_w = -1; } canvas_free(&j->c); free(j->body); app_redraw(); return; }
    if (j->gen != gen) { free(j->body); return; }
    loading = at_start = false;
    strlcpy(url, j->url, sizeof url);
    free(raw);
    raw = j->body; rawlen = j->len;
    failed = j->code < 0;
    if (j->code < 0 || !j->len) {
        static char b[7000], shown[5 * sizeof url], who[300];
        size_t k = 0;
        for (const char *c = url; *c; c++) k += (size_t)snprintf(shown + k, 6, *c == '&' ? "&amp;" : *c == '<' ? "&lt;" : "%c", *c);
        who[0] = 0;
        if (j->code == -ECERTISSUER && j->signer[0]) snprintf(who, sizeof who, "<p>It was signed by “%s”. If that is a virus scanner or the network of a company, it reads what you send and receive.</p>", j->signer);
        const char *why = j->code == -ENOENT && strncmp(url, "file:", 5) ? "The server was not found. Check the address and the network connection."
            : j->code == -ENOENT ? "The file does not exist." : j->code == -EIO ? "The answer of the server was not complete." : j->code < 0 ? error_text(j->code) : "The server sent an empty answer.";
        snprintf(b, sizeof b, "<title>Not available</title><body><h2>This page could not be opened</h2><p>%s</p>%s<p><small><code>%s</code></small></p>", why, who, shown);
        parse(b, strlen(b), true, title, sizeof title);
    } else {
        const char *b = (const char *)raw;
        size_t i = 0;
        while (i < rawlen && (isspace(b[i]) || (u8)b[i] >= 0xBB)) i++;
        size_t l = strlen(url);
        parse(b, rawlen, i < rawlen && b[i] == '<' && !(l > 4 && !strcmp(url + l - 4, ".txt")), title, sizeof title);
        if (i >= rawlen || b[i] != '<' || !*title) strlcpy(title, path_base(url), sizeof title);
    }
    if (!*title) strlcpy(title, url, sizeof title);
    strlcpy(bar, url, sizeof bar);
    app_title(title);
    record(j->push);
    for (int i = 0; i < npics; i++) { char u[1024]; resolve(pics[i].url, u, sizeof u); if (!strncasecmp(url, "https:", 6) && !strncasecmp(u, "http:", 5) && strlen(u) + 2 < sizeof u) { memmove(u + 5, u + 4, strlen(u + 4) + 1); u[4] = 's'; } /* nothing open on an encrypted page */ if (*u) request(u, i, false); }
    app_redraw();
}
static void tick(void) {
    for (struct job **p = &jobs; *p;) {
        struct job *j = *p;
        if (!j->th.done) { p = &j->next; continue; }
        *p = j->next;
        thread_join(&j->th);
        finish(j);
        free(j);
        p = &jobs; /* finish() may have added requests */
    }
}
static void submit(int k) { /* sends the form that input k belongs to */
    char q[1024], u[1024];
    int f = inputs[k].form;
    if (f < 0) return;
    if (forms[f].post) { notify("Web Viewer", "This form cannot be sent. Only forms that use GET are supported."); return; }
    size_t m = (size_t)snprintf(q, sizeof q, "%s", forms[f].action);
    char *c = strchr(q, '?');
    if (c) m = (size_t)(c - q);
    char sep = '?';
    for (int i = 0; i < ninputs; i++) {
        bool button = false;
        for (int j = 0; j < n; j++) if (it[j].kind == BUTTON && it[j].link == i) button = true;
        if (inputs[i].form != f || !inputs[i].name[0] || (button && i != k) || m + 60 > sizeof q) continue;
        m += (size_t)snprintf(q + m, sizeof q - m, "%c%s=", sep, inputs[i].name);
        for (const char *s = inputs[i].value; *s && m + 4 < sizeof q; s++) m += (size_t)snprintf(q + m, 4, isalnum(*s) ? "%c" : *s == ' ' ? "+" : "%%%02X", (u8)*s);
        sep = '&';
    }
    q[m] = 0;
    resolve(q, u, sizeof u);
    if (*u) navigate(u, true);
}

/* ---- bookmarks ---- */
static bool marked(void) { size_t l = strlen(url); for (const char *p = marks; p && *p; p = strchr(p, '\n') ? strchr(p, '\n') + 1 : NULL) if (!strncmp(p, url, l) && p[l] == '\t') return true; return false; }
static void mark(const char *u, bool on) {
    size_t l = strlen(u), k = marks ? strlen(marks) : 0, m = 0;
    char *o = malloc(k + l + sizeof title + 4);
    if (!o) return;
    for (const char *p = marks; p && *p;) { const char *e = strchr(p, '\n'); size_t c = e ? (size_t)(e - p) + 1 : strlen(p); if (strncmp(p, u, l) || p[l] != '\t') { memcpy(o + m, p, c); m += c; } p += c; }
    if (on) m += (size_t)snprintf(o + m, l + sizeof title + 4, "%s\t%s\n", u, title);
    o[m] = 0;
    int e = write_file(MARKS, o, m);
    if (e) notify("The bookmark was not saved", error_text(e));
    free(marks);
    marks = o;
}

/* ---- drawing ---- */
static int X0, Y0;                                      /* where the page starts in the window */
static const char *hot_link;
static int nearest(int x, int y) { /* word at or before a point */
    int best = -1;
    for (int i = 0; i < n; i++) { struct item *t = &it[i]; if (t->kind == WORD && (t->y < y - 18 || (t->y <= y && t->x <= x))) best = i; }
    return best;
}
static bool chosen(int i) { return sel_a >= 0 && i >= MIN(sel_a, sel_b) && i <= MAX(sel_a, sel_b); }
static void copy_selection(void) {
    size_t c = 0, m = 0;
    for (int i = 0; i < n; i++) if (chosen(i)) c += (size_t)it[i].len + it[i].sp + 2;
    char *o = c ? malloc(c + 1) : NULL;
    if (!o) return;
    for (int i = 0; i < n; i++) {
        if (!chosen(i)) continue;
        if (it[i].kind == WORD) { for (int k = 0; k < it[i].sp && m && o[m - 1] != '\n'; k++) o[m++] = ' '; memcpy(o + m, it[i].s, (size_t)it[i].len); m += (size_t)it[i].len; }
        else if (m && o[m - 1] != '\n' && it[i].kind > BULLET && it[i].kind != CELL && it[i].kind != CELL_END) o[m++] = '\n';
    }
    clip_set(o, m);
    free(o);
}
static void draw(struct ui *u, struct rect v) {
    int hot = -1;
    #define AT(t) R(X0 + (t)->x, Y0 + (t)->y, (t)->w, (t)->kind == WORD ? font_get(font_of(t))->height : (t)->h)
    for (int i = 0; i < n && ui_hover(u, v); i++) if (it[i].kind == WORD && it[i].link >= 0 && r_has(r_inset(AT(&it[i]), -2), u->mx, u->my)) hot = it[i].link;
    for (int i = 0; i < n; i++) {
        struct item *t = &it[i];
        int x = X0 + t->x, y = Y0 + t->y;
        if (y > u->h || t->kind == BREAK || t->kind == PARA) continue;
        switch (t->kind) {
        case PRE: if (y + t->h > 0) g_round(&u->c, R(x, y, t->w, t->h), 10, T.card); break;
        case QUOTE: if (y + t->h > 0) g_round(&u->c, R(x, y + 3, 3, t->h - 6), 1, T.faint); break;
        case RULE: g_fill(&u->c, R(x, y, t->w, 1), T.line); break;
        case ROW: if (i && it[i - 1].kind != TABLE) { int k = i; while (k && !(it[k].kind == TABLE && it[k].end > i)) k--; if (it[k].style & S_DATA) g_fill(&u->c, R(x, y, t->w, 1), T.line); } break;
        case BULLET:
            if (y < -20) break;
            if (!t->len) g_disc(&u->c, (float)x - (float)Z(13), (float)y - (float)Z(5), (float)Z(25) / 10, T.muted);
            else { char b[12]; int f = FT(REGULAR, 150 * zoom / 100), w; snprintf(b, sizeof b, "%d.", t->len); w = text_w(f, b); g_text(&u->c, f, x - w - Z(8), y - font_get(f)->ascent, b, T.muted); }
            break;
        case PICTURE: g_note(&u->c, R(x, y, t->w, t->h), ":picture", -1); if (y + t->h > 0) { struct pic *p = &pics[t->end]; const struct canvas *c = &p->c; if (c->px && c->w != t->w) { if (p->fit.w != t->w) { canvas_free(&p->fit); p->fit = canvas_scaled(c, t->w, t->h); } c = &p->fit; } if (c->px) g_over_round(&u->c, R(x, y, t->w, t->h), 8, x, y, c, R(0, 0, t->w, t->h), 255); else sym_draw(&u->c, "photo", (float)x + 16, (float)y + 16, 22, T.faint); } break;
        case FIELD: if (y > TOOL_H - 30 && ui_field(u, R(x, y, t->w, 30), inputs[t->link].value, sizeof inputs->value, NULL) == 2) { submit(t->link); return; } break;
        case BUTTON: if (y > TOOL_H - 30 && ui_button(u, R(x, y, t->w, 30), inputs[t->link].value)) { submit(t->link); return; } break;
        case WORD: {
            const struct font *f = font_get(font_of(t));
            if (y + f->height < 0) break;
            bool more = i + 1 < n && it[i + 1].kind == WORD && it[i + 1].y == t->y;
            if (t->style & (S_CODE | S_KEY) && !(i && it[i - 1].kind == WORD && it[i - 1].y == t->y && it[i - 1].style & (S_CODE | S_KEY) && !(t->style & S_KEY))) {
                int k = i;
                while (!(t->style & S_KEY) && k + 1 < n && it[k + 1].kind == WORD && it[k + 1].y == t->y && it[k + 1].style & S_CODE) k++;
                struct rect r = R(x - (t->style & S_KEY ? 0 : 4), y, X0 + it[k].x + it[k].w - x + (t->style & S_KEY ? 0 : 8), f->height + 1);
                if (t->style & S_KEY) { g_round(&u->c, R(r.x, r.y + 1, r.w, r.h), 5, T.faint); g_round(&u->c, R(r.x, r.y, r.w, r.h - 1), 5, T.dark ? 0xFF3C3E45 : 0xFFFFFFFF); g_round_border(&u->c, R(r.x, r.y, r.w, r.h), 5, T.line); }
                else g_round(&u->c, r, 5, T.fill);
            }
            if (chosen(i)) g_fill(&u->c, R(x - 1, y, (more && chosen(i + 1) ? it[i + 1].x - t->x : t->w) + 1, f->height), T.select);
            u32 col = t->link >= 0 ? T.accent : t->style & S_MUTED ? T.muted : T.text;
            g_text_n(&u->c, f->id, x + (t->style & S_KEY ? 6 : 0), y, t->s, t->len, col);
            if (t->link >= 0) g_fill(&u->c, R(x, y + f->ascent + 2, more && it[i + 1].link == t->link ? it[i + 1].x - t->x : t->w, 1), ALPHA(col, t->link == hot ? 255 : 70));
        }
        }
    }
    static char target[1024];
    hot_link = NULL;
    if (hot >= 0) {
        resolve(links[hot], target, sizeof target);
        hot_link = *target ? target : links[hot];
        u->cursor = CUR_HAND;
        if (ui_click(u, v)) { u->focus = 0; if (*target) navigate(target, true); else notify("Web Viewer", "This kind of link is not supported."); return; }
    }
    if (ui_hover(u, v) && u->my > TOOL_H) {
        if (u->pressed && hot < 0 && !u->active) { sel_a = sel_b = -1; u->active = (u64)links; } /* not on a field or a button */
        if (u->right) ui_popup_open(u, "page");
    }
    if (u->active == (u64)links && u->down && u->mx >= 0 && (ABS(u->mx - u->press_x) > 4 || ABS(u->my - u->press_y) > 4)) { sel_a = nearest(u->press_x - X0, u->press_y - Y0); sel_b = nearest(u->mx - X0, u->my - Y0); if (sel_a < 0) sel_a = 0; if (sel_b < 0) sel_b = 0; }
    if (u->dbl && u->active == (u64)links) sel_a = sel_b = nearest(u->mx - X0, u->my - Y0);
}
static void start_page(struct ui *u, struct rect v) {
    static char drop[1024];
    int w = MIN(v.w - 60, 680), x = (v.w - w) / 2, y = v.y + 26 - off, cols = MAX(3, w / 112), cw = w / cols, i = 0;
    g_text(&u->c, FT(BOLD, 240), x + 6, y, "Favourites", T.text);
    y += 48;
    for (const char *p = marks; p && *p; i++) {
        char m[1200], *t;
        const char *e = strchr(p, '\n');
        strlcpy(m, p, MIN(sizeof m, e ? (size_t)(e - p) + 1 : sizeof m));
        p = e ? e + 1 : NULL;
        if (!(t = strchr(m, '\t'))) { i--; continue; }
        *t++ = 0;
        struct rect r = R(x + i % cols * cw, y + i / cols * 116, cw, 108), b = R(r.x + (cw - 64) / 2, r.y + 6, 64, 64);
        bool h = ui_hover(u, r);
        if (h) g_round(&u->c, r, 14, T.card);
        const char *icon = !strncmp(m, "file:///sys/help", 16) ? "tile:book:2A8CFF" : !strncmp(m, "file:", 5) ? file_icon(m + 7, FT_FILE) : NULL;
        if (icon) icon_draw(&u->c, icon, (float)b.x, (float)b.y, 64);
        else { char l[8]; const char *q = t; l[utf8_put(l, utf8_next(&q))] = 0; if (*l >= 'a' && *l <= 'z') *l = (char)(*l - 32); g_shadow(&u->c, b, 15, 8, 2, T.dark ? 90 : 40); g_round(&u->c, b, 15, T.dark ? 0xFF3A3C43 : 0xFFFFFFFF); g_text_fit(&u->c, FT(BOLD, 300), b, l, T.accent, 0); }
        g_text_fit(&u->c, F_SMALL, R(r.x + 4, r.y + 80, cw - 8, 18), t, T.text, 0);
        if (ui_click(u, r)) { navigate(m, true); return; }
        if (h && u->right) { strlcpy(drop, m, sizeof drop); ui_popup_open(u, "mark"); }
    }
    if (ui_popup(u, "mark")) { if (ui_command(u, "Open", NULL, 0)) navigate(drop, true); if (ui_command(u, "Remove Bookmark", NULL, 0)) mark(drop, false); ui_popup_end(u); }
    y += (i + cols - 1) / cols * 116 + 20;
    int seen = 0;
    for (int k = nh; k-- > 0 && seen < 6;) {
        bool again = !hist[k].url[0];
        for (int q = k + 1; q < nh && !again; q++) again = !strcmp(hist[q].url, hist[k].url);
        if (again) continue;
        if (!seen++) { g_text(&u->c, FT(BOLD, 180), x + 6, y, "Recently Visited", T.text); y += 34; }
        struct rect r = R(x, y, w, 34);
        if (ui_hover(u, r)) g_round(&u->c, r, 9, T.card);
        sym_draw(&u->c, "clock", (float)x + 18, (float)y + 17, 16, T.muted);
        g_text_fit(&u->c, F_UI, R(x + 36, y, w / 2 - 40, 34), hist[k].title, T.text, -1);
        g_text_fit(&u->c, F_SMALL, R(x + w / 2, y, w / 2 - 12, 34), hist[k].url, T.muted, 1);
        y += 34;
        if (ui_click(u, r)) { char t[1024]; strlcpy(t, hist[k].url, sizeof t); navigate(t, true); return; }
    }
    if (seen) y += 20;
    y += ui_text(u, F_SMALL, R(x + 6, y, w - 12, 0), "Web Viewer shows text and pictures; scripts and style sheets are not supported. A lock next to the address means that the connection is encrypted and the server has proved who it is. Words that are not an address are looked up with FrogFind, which gets to know them.", T.muted, true);
    height = y + off - v.y + 24;
}
static void frame(struct ui *u) {
    static bool opening, saving;
    static char path[PATH_MAX];
    char k[240];
    bool page = !at_start;
    ui_menu(u, "File");
    if (ui_command(u, "New Window", "Ctrl+N", 0)) spawn_simple("/apps/browser", NULL);
    if (ui_command(u, "Open Address…", "Ctrl+L", 0)) { ui_focus(u, bar); ui_select(0, (int)strlen(bar)); }
    if (ui_command(u, "Open File…", "Ctrl+O", 0)) { opening = true; strlcpy(path, "/home/", sizeof path); }
    ui_separator(u);
    if (ui_command(u, "Save Page As…", "Ctrl+S", page && raw ? 0 : CMD_OFF)) { saving = true; const char *b = path_base(url); snprintf(path, sizeof path, "/home/Downloads/%s", *b && !strchr(b, '?') && strchr(b, '.') && b > url + 8 ? b : "page.html"); }
    ui_separator(u);
    if (ui_command(u, "Close Window", "Ctrl+W", 0)) app_quit();
    ui_menu(u, "Edit");
    ui_edit_commands(u);
    ui_menu(u, "View");
    if (ui_command(u, "Reload Page", "Ctrl+R", page && !loading ? 0 : CMD_OFF)) { want_off = off; navigate(url, false); }
    if (ui_command(u, "Stop", NULL, loading ? 0 : CMD_OFF)) { gen++; loading = false; strlcpy(bar, url, sizeof bar); }
    ui_separator(u);
    int z = zoom;
    if (ui_command(u, "Actual Size", "Ctrl+0", zoom == 100 ? CMD_OFF : 0)) zoom = 100;
    if (ui_command(u, "Larger", "Ctrl++", zoom >= 200 ? CMD_OFF : 0)) zoom = MIN(200, zoom + 10);
    if (ui_command(u, "Smaller", "Ctrl+-", zoom <= 60 ? CMD_OFF : 0)) zoom = MAX(60, zoom - 10);
    if (z != zoom) laid_w = -1;
    ui_separator(u);
    if (ui_command(u, "Simplify with FrogFind", NULL, page && !strncmp(url, "http", 4) ? 0 : CMD_OFF)) { char a[1024]; size_t m = strlcpy(a, "https://frogfind.com/read?a=", sizeof a); if (percent(a + m, sizeof a - m, url)) navigate(a, true); }
    if (ui_command(u, "Show Source", "Ctrl+U", page && raw ? 0 : CMD_OFF)) { write_file("/tmp/source.html", raw, rawlen); spawn_simple("/apps/editor", "/tmp/source.html"); }
    ui_menu(u, "History");
    bool back = hi > 0, fwd = hi < nh - 1;
    if (ui_command(u, "Back", "Alt+Left", back ? 0 : CMD_OFF)) go(-1);
    if (ui_command(u, "Forward", "Alt+Right", fwd ? 0 : CMD_OFF)) go(1);
    if (ui_command(u, "Start Page", "Alt+Home", at_start ? CMD_OFF : 0)) show_start(true);
    ui_separator(u);
    for (int i = nh, c = 0; i-- > 0 && c < 10;) {
        bool again = !hist[i].url[0];
        for (int q = i + 1; q < nh && !again; q++) again = !strcmp(hist[q].title, hist[i].title);
        if (again) continue;
        c++;
        if (ui_command(u, hist[i].title, NULL, 0)) { char t[1024]; strlcpy(t, hist[i].url, sizeof t); navigate(t, true); }
    }
    ui_menu(u, "Bookmarks");
    bool on = page && marked();
    if (ui_command(u, on ? "Remove Bookmark" : "Add Bookmark", "Ctrl+D", page ? 0 : CMD_OFF)) { mark(url, !on); on = !on; }
    ui_separator(u);
    for (const char *p = marks; p && *p;) {
        const char *e = strchr(p, '\n'), *t = strchr(p, '\t');
        if (t && (!e || t < e)) { strlcpy(k, t + 1, MIN(sizeof k, e ? (size_t)(e - t) : sizeof k)); if (ui_command(u, k, NULL, 0)) { char a[1024]; strlcpy(a, p, MIN(sizeof a, (size_t)(t - p) + 1)); navigate(a, true); break; } }
        p = e ? e + 1 : NULL;
    }
    if (ui_popup(u, "page")) {
        if (ui_command(u, "Back", NULL, back ? 0 : CMD_OFF)) go(-1);
        if (ui_command(u, "Forward", NULL, fwd ? 0 : CMD_OFF)) go(1);
        if (ui_command(u, "Reload Page", NULL, page ? 0 : CMD_OFF)) navigate(url, false);
        ui_separator(u);
        if (ui_command(u, "Copy", NULL, sel_a >= 0 ? 0 : CMD_OFF)) copy_selection();
        if (ui_command(u, "Show Source", NULL, page && raw ? 0 : CMD_OFF)) { write_file("/tmp/source.html", raw, rawlen); spawn_simple("/apps/editor", "/tmp/source.html"); }
        ui_popup_end(u);
    }

    struct rect v = R(0, TOOL_H, u->w, u->h - TOOL_H), old = u->c.clip;
    int col = MIN(v.w - 64, Z(740));
    if (page && laid_w != col) {
        widest = MAX(col, 40);
        int keep = nearest(0, off + 30), was = keep >= 0 ? it[keep].y - off : 0;
        S.pre = n && it[0].style & S_MONO && !(it[0].style & S_CODE); /* plain text: empty lines have the height of the text */
        height = lay(0, n, 0, col, 24, 0) + 40;
        if (laid_w >= 0 && keep >= 0) off = MAX(0, it[keep].y - was); /* the same text stays in view */
        laid_w = col;
        if (*want) jump(want); else if (want_off >= 0) off = want_off;
        want[0] = 0; want_off = -1;
    }
    if (!u->focus && u->key) switch (u->key) {
        case KEY_DOWN: off += 48; break;
        case KEY_UP: off -= 48; break;
        case KEY_PGDN: case KEY_SPACE: off += v.h - 60; break;
        case KEY_PGUP: off -= v.h - 60; break;
        case KEY_HOME: off = 0; break;
        case KEY_END: off = height; break;
        case KEY_F5: if (page) navigate(url, false); break;
        case KEY_ESC: if (loading) { gen++; loading = false; } sel_a = sel_b = -1; break;
        default: if (u->mods & MOD_CTRL && u->ch == 'c') copy_selection(); if (u->mods & MOD_CTRL && u->ch == 'a' && n) { sel_a = 0; sel_b = n - 1; }
    }
    ui_scroll(u, v, height, &off);
    u->c.clip = r_and(old, R(0, 0, v.w - 12, u->h));
    X0 = (v.w - col) / 2; Y0 = v.y - off;
    if (at_start) start_page(u, v); else draw(u, R(0, TOOL_H, v.w - 12, v.h));
    u->c.clip = old;

    ui_header(u, 0, "", NULL);
    ui_capsule(u, R(92, 11, 72, 34));
    if (ui_tool(u, R(92, 11, 36, 34), "chevron.left", false, back)) go(-1);
    if (ui_tool(u, R(128, 11, 36, 34), "chevron.right", false, fwd)) go(1);
    int right = u->w - 12 - 72;
    ui_capsule(u, R(right, 11, 72, 34));
    if (ui_tool(u, R(right, 11, 36, 34), "star", on, page)) mark(url, !on);
    if (ui_tool(u, R(right + 36, 11, 36, 34), "house", false, page)) show_start(true);
    int bw = MIN(right - 174 - 10, 520), bx = CLAMP((u->w - bw) / 2, 174, right - 10 - bw);
    struct rect b = R(bx, 11, bw, 34), f = R(bx + 34, 11, bw - 68, 34);
    bool typing = u->focus == (u64)bar;
    ui_capsule(u, b);
    if (typing) {
        g_round_border(&u->c, b, 17, T.accent); g_round_border(&u->c, r_inset(b, -1), 18, ALPHA(T.accent, 110));
        sym_draw(&u->c, "search", (float)bx + 19, 28, 15, T.muted);
        if (u->key == KEY_ESC) { u->focus = 0; strlcpy(bar, url, sizeof bar); u->again = true; }
        else if (ui_line(u, f, F_UI, bar, sizeof bar, "Address or search") == 2) { u->focus = 0; navigate(bar, true); }
    } else {
        const char *s = strstr(bar, "://");
        if (!loading && page) strlcpy(bar, url, sizeof bar);
        if (s && strncmp(bar, "file:", 5)) { strlcpy(k, s + 3, sizeof k); k[strcspn(k, "/?#")] = 0; if (!loading && !strncasecmp(bar, "http:", 5) && strlen(k) + 18 < sizeof k) strlcat(k, " – not encrypted", sizeof k); } else if (*bar) strlcpy(k, at_start ? bar : title, sizeof k); else k[0] = 0;
        if (*bar) sym_draw(&u->c, !strncmp(bar, "file:", 5) ? "doc" : !loading && !failed && !strncasecmp(bar, "https:", 6) ? "lock" : "globe", (float)bx + 19, 28, 15, T.muted);
        g_text_fit(&u->c, F_UI, f, *k ? k : "Address or search", *k ? T.text : T.faint, 0);
        if (ui_hover(u, R(b.x, b.y, b.w - 34, b.h))) u->cursor = CUR_TEXT;
        if (ui_hover(u, R(b.x, b.y, b.w - 34, b.h)) && u->pressed) { ui_focus(u, bar); ui_select(0, (int)strlen(bar)); u->again = true; }
        if ((page || loading) && ui_tool(u, R(bx + bw - 35, 11, 34, 34), loading ? "xmark" : "reload", false, true)) { if (loading) { gen++; loading = false; } else { want_off = off; navigate(url, false); } }
    }
    if (loading) { /* a light running along the lower edge of the address */
        float p = (float)(u->now % 1100) / 1100, a = (float)bx + 17, w = (float)bw - 34, x0 = a + w * MAX(0, p * 1.35f - .35f), x1 = a + w * MIN(1, p * 1.35f);
        g_line(&u->c, x0, 43.5f, x1, 43.5f, 2, T.accent);
        u->moving = true;
    }
    if (hot_link && page) { int w = MIN(text_w(F_SMALL, hot_link) + 24, u->w - 40); struct rect r = R(10, u->h - 34, w, 24); g_shadow(&u->c, r, 12, 10, 2, 50); g_glass(&u->c, r, 12, GLASS_MENU, T.dark); g_text_fit(&u->c, F_SMALL, r_inset(r, 0), hot_link, T.muted, 0); }
    if (u->pressed && ui_hover(u, v) && u->focus == (u64)bar) u->focus = 0;

    if (opening) { int r = ui_filedialog(u, "Open File", path, sizeof path, false); if (r >= 0) opening = false; if (r == 1) navigate(path, true); }
    if (saving) { int r = ui_filedialog(u, "Save Page As", path, sizeof path, true); if (r >= 0) saving = false; if (r == 1) { int e = write_file(path, raw, rawlen); if (e) notify("The page was not saved", error_text(e)); } }
}
static void drop(const char *l) { char p[PATH_MAX]; if (next_path(&l, p, sizeof p)) navigate(p, true); }
int main(int argc, char **argv) {
    static struct app a = {.title = "Web Viewer", .icon = "browser", .w = 900, .h = 620, .min_w = 460, .min_h = 300, .frame = frame, .tick = tick, .tick_ms = 50, .on_drop = drop};
    marks = (char *)read_file(MARKS, NULL);
    if (!marks) marks = strdup("file:///sys/help/index.html\tXevyron OS Help\nfile:///home/Welcome.txt\tWelcome\nhttp://info.cern.ch/hypertext/WWW/TheProject.html\tFirst Web Site\nhttps://example.com/\tExample\nhttps://frogfind.com/\tFrogFind\n");
    app_prepare(&a);
    if (argc > 1) navigate(argv[1], true); else show_start(true);
    return app_run(&a);
}
