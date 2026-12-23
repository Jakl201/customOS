/* A field for program text and other long texts, with everything an editor needs. See code.h */
#include "code.h"

/* ---- syntax colours ---- */
enum { S_TEXT, S_BLOCK, S_LINE, S_DQ, S_SQ, S_TAG };            /* state between two characters */
enum { C_TEXT, C_COMMENT, C_STRING, C_NUMBER, C_WORD, C_PRE };  /* what a character belongs to */
static const struct lang { const char *ext, *line, *open, *close, *words; } langs[] = {
    {".c.h.cpp.", "//", "/*", "*/", " auto bool break case char const continue default do double else enum extern false float for goto if inline int long NULL register return short signed sizeof static struct switch true typedef union unsigned void volatile while u8 u16 u32 u64 i8 i16 i32 i64 size_t ssize_t "},
    {".py.", "#", NULL, NULL, " and as assert break class continue def del elif else except False finally for from global if import in is lambda None nonlocal not or pass raise return self True try while with yield "},
    {".js.json.", "//", "/*", "*/", " break case class const continue else export false for function if import let new null return switch this true typeof var while "},
    {".sh.", "#", NULL, NULL, " cd echo exit false help history sh true "},
    {".asm.", ";", NULL, NULL, " add and call cli cmp db dd dq dw equ extern global hlt inc iretq ja jae jb jbe je jmp jne jnz jz lea lgdt lidt mov movzx or out pop push ret section shl shr sti sub syscall test xor "},
    {".html.htm.xml.svg.", NULL, "<!--", "-->", NULL},
    {".conf.list.ini.", "#", NULL, NULL, NULL},
};

/* Classifies the characters a..b (cls may be NULL) and returns the state behind them. */
static u8 scan(const struct code *d, int a, int b, u8 st, u8 *cls) {
    const struct lang *l = d->lang;
    int lo = l->open ? (int)strlen(l->open) : 0, lc = lo ? (int)strlen(l->close) : 0, ll = l->line ? (int)strlen(l->line) : 0;
    bool html = lo && *l->open == '<', conf = !l->words && !html;
    for (int i = a, n; i < b; i += n) {
        char c = d->t[i];
        u8 k = C_TEXT;
        n = 1;
        if (st == S_BLOCK) { k = C_COMMENT; if (!strncmp(d->t + i, l->close, (size_t)lc)) { n = lc; st = S_TEXT; } }
        else if (st == S_LINE) { k = C_COMMENT; n = b - i; }
        else if (st == S_DQ || st == S_SQ) { k = C_STRING; if (c == '\\' && !html) n = 2; else if (c == (st == S_DQ ? '"' : '\'')) st = html ? S_TAG : S_TEXT; }
        else if (lo && !strncmp(d->t + i, l->open, (size_t)lo)) { k = C_COMMENT; n = lo; st = S_BLOCK; }
        else if (ll && !strncmp(d->t + i, l->line, (size_t)ll) && (!conf || i == a)) { k = C_COMMENT; n = b - i; st = S_LINE; }
        else if ((c == '"' || c == '\'') && !conf && (!html || st == S_TAG)) { k = C_STRING; st = c == '"' ? S_DQ : S_SQ; }
        else if (html) {
            if (c == '<') { st = S_TAG; k = C_WORD; while (i + n < b && (isalnum(d->t[i + n]) || d->t[i + n] == '/' || d->t[i + n] == '!')) n++; }
            else if (c == '>' && st == S_TAG) { st = S_TEXT; k = C_WORD; }
        } else if (conf) {
            if (i == a) { while (i + n < b && d->t[i + n] != '=' && d->t[i + n] != '|') n++; if (i + n < b) k = C_WORD; }
        } else if (isdigit(c)) { k = C_NUMBER; while (i + n < b && (isalnum(d->t[i + n]) || d->t[i + n] == '.')) n++; }
        else if (isalpha(c) || c == '_' || (c == '#' && !ll)) {
            char w[24];
            while (i + n < b && (isalnum(d->t[i + n]) || d->t[i + n] == '_')) n++;
            if (n < 20) { snprintf(w, sizeof w, " %.*s ", n, d->t + i); if (strstr(l->words, w)) k = C_WORD; }
        } else if (c == '#') { k = C_PRE; while (i + n < b && isalpha(d->t[i + n])) n++; }
        n = MIN(n, b - i);
        if (cls) memset(cls + i - a, k, (size_t)n);
    }
    return st;
}
static u32 paint(u8 k) {
    static const u32 c[2][6] = {{0, 0, 0xFFB3362B, 0xFF1F63D8, 0xFF8A3FC4, 0xFF9A6400}, {0, 0, 0xFFFF9A8B, 0xFF8FB8FF, 0xFFCBA2FF, 0xFFF2C76E}};
    return k == C_TEXT ? T.text : k == C_COMMENT ? T.muted : c[T.dark][k];
}
void code_lang(struct code *d, const char *path) {
    char e[16];
    const char *dot = strrchr(path_base(path), '.');
    d->lang = NULL;
    if (dot && snprintf(e, sizeof e, "%s.", dot) < (int)sizeof e) for (int i = 0; i < (int)ARRAY_LEN(langs); i++) if (strstr(langs[i].ext, e)) d->lang = &langs[i];
}

/* ---- rows ---- */
static int prev(const struct code *d, int i) { if (i > 0) i--; while (i > 0 && ((u8)d->t[i] & 0xC0) == 0x80) i--; return i; }
int code_next(const struct code *d, int i) { if (i < d->len) i++; while (i < d->len && ((u8)d->t[i] & 0xC0) == 0x80) i++; return i; }
static void add_row(struct code *d, int at, int num, u8 st) {
    if (d->nr == d->rcap && !(d->rw = realloc(d->rw, sizeof *d->rw * (size_t)(d->rcap = d->rcap ? d->rcap * 2 : 1024)))) die("not enough memory");
    d->rw[d->nr++] = (struct code_row){at, num, st};
}
void code_index(struct code *d) {
    bool hl = d->colours && d->lang && d->len < 2 << 20;
    int col = 0, gap = 0;       /* gap: behind the last space, where the row can be broken */
    u8 st = S_TEXT;
    d->nr = d->wide = 0;
    d->lines = 1;
    add_row(d, 0, 1, st);
    for (int i = 0;; i++) {
        u8 c = (u8)d->t[i];
        int s = d->rw[d->nr - 1].at;
        if ((c & 0xC0) == 0x80) continue;
        if (c == '\n' || i == d->len) {
            d->wide = MAX(d->wide, col);
            if (i == d->len) break;
            if (hl && (st = scan(d, s, i, st, NULL)) != S_BLOCK && st != S_TAG) st = S_TEXT;
            add_row(d, i + 1, ++d->lines, st);
            col = 0;
            continue;
        }
        if (d->cols && col >= d->cols && c != ' ' && i > s) { /* spaces may hang over the edge */
            int p = gap > s ? gap : i;
            if (hl) st = scan(d, s, p, st, NULL);
            add_row(d, p, 0, st);
            col = 0;
            i = p - 1;
            continue;
        }
        col = c == '\t' ? (col | 3) + 1 : col + 1;
        if (c == ' ' || c == '\t') gap = i + 1;
    }
}
int code_row(const struct code *d, int p) { int lo = 0, hi = d->nr - 1; while (lo < hi) { int m = (lo + hi + 1) / 2; if (d->rw[m].at <= p) lo = m; else hi = m - 1; } return lo; }
static int row_lim(const struct code *d, int r) { return r + 1 == d->nr ? d->len : d->rw[r + 1].num ? d->rw[r + 1].at - 1 : d->rw[r + 1].at; }  /* behind the last character */
static int row_end(const struct code *d, int r) { return r + 1 < d->nr && !d->rw[r + 1].num ? prev(d, d->rw[r + 1].at) : row_lim(d, r); }         /* last place for the cursor */
int code_line_start(const struct code *d, int p) { int r = code_row(d, p); while (!d->rw[r].num) r--; return d->rw[r].at; }
int code_column(const struct code *d, int from, int to) { int c = 0; for (int i = from; i < to; i = code_next(d, i)) c = d->t[i] == '\t' ? (c | 3) + 1 : c + 1; return c; }
static int at_x(const struct code *d, int r, int x) {
    int i = d->rw[r].at, e = row_end(d, r), c = 0;
    while (i < e) { int n = d->t[i] == '\t' ? (c | 3) + 1 : c + 1; if (x < (c + n) * d->cell / 2) break; c = n; i = code_next(d, i); }
    return i;
}

/* ---- changes and undo ---- */
bool code_dirty(const struct code *d) { return d->unpos != d->saved_at; }
static bool raw_replace(struct code *d, int pos, int del, const char *ins, int n) {
    if (d->len - del + n + 1 > d->cap) {
        int c = (d->len + n) * 3 / 2 + 4096;
        char *g = realloc(d->t, (size_t)c);
        if (!g) { d->failed = -ENOMEM; return false; }
        d->t = g; d->cap = c;
    }
    memmove(d->t + pos + n, d->t + pos + del, (size_t)(d->len - pos - del) + 1);
    memcpy(d->t + pos, ins, (size_t)n);
    d->len += n - del;
    d->ver++;
    code_index(d);
    return true;
}
void code_place(struct code *d, int p) { d->cur = d->anchor = p; d->want = -1; d->follow = CODE_SHOW; }
void code_replace(struct code *d, int pos, int del, const char *ins, int n) {
    if (!del && !n) return;
    while (d->nun > d->unpos) free(d->un[--d->nun].text);
    if (d->saved_at > d->unpos) d->saved_at = -1; /* the saved state can no longer be reached */
    struct code_edit *e = d->nun ? &d->un[d->nun - 1] : NULL;
    if (d->merge && e && d->unpos != d->saved_at && !del && !e->del && e->pos + e->ins == pos && n <= 4 && *ins != '\n') { /* typing: extend the last step */
        char *g = realloc(e->text, (size_t)(e->ins + n));
        if (!g) return;
        memcpy(g + e->ins, ins, (size_t)n);
        e->text = g; e->ins += n;
    } else {
        if (d->nun == d->uncap) d->un = realloc(d->un, sizeof *d->un * (size_t)(d->uncap = d->uncap ? d->uncap * 2 : 64));
        char *copy = malloc((size_t)(del + n) + 1);
        if (!d->un || !copy) { d->failed = -ENOMEM; return; }
        memcpy(copy, d->t + pos, (size_t)del);
        memcpy(copy + del, ins, (size_t)n);
        d->un[d->nun++] = (struct code_edit){pos, del, n, copy, d->cur};
        d->unpos = d->nun;
    }
    d->merge = !del && *ins != '\n';
    raw_replace(d, pos, del, ins, n);
    code_place(d, pos + n);
}
void code_undo(struct code *d) { if (!d->unpos) return; struct code_edit *e = &d->un[--d->unpos]; raw_replace(d, e->pos, e->ins, e->text, e->del); code_place(d, e->pos + e->del); d->merge = false; }
void code_redo(struct code *d) { if (d->unpos == d->nun) return; struct code_edit *e = &d->un[d->unpos++]; raw_replace(d, e->pos, e->del, e->text + e->del, e->ins); code_place(d, e->pos + e->ins); d->merge = false; }

/* ---- search ---- */
void code_look(struct code *d) { /* all matches, looked up again when the text or the words changed */
    if (d->seen == d->ver && !strcmp(d->last, d->find)) return;
    d->seen = d->ver;
    strlcpy(d->last, d->find, sizeof d->last);
    d->nhit = 0;
    int n = (int)strlen(d->find), c = tolower(d->find[0]);
    for (int i = 0; n && i + n <= d->len; i++) {
        if (tolower(d->t[i]) != c || strncasecmp(d->t + i, d->find, (size_t)n)) continue;
        if (d->nhit == d->hcap) { int *g = realloc(d->hit, sizeof *d->hit * (size_t)(d->hcap = d->hcap ? d->hcap * 2 : 256)); if (!g) return; d->hit = g; }
        d->hit[d->nhit++] = i;
        i += n - 1;
    }
}
int code_hit(const struct code *d, int p) { int lo = 0, hi = d->nhit; while (lo < hi) { int m = (lo + hi) / 2; if (d->hit[m] < p) lo = m + 1; else hi = m; } return lo; } /* first match from p on */
bool code_on_hit(const struct code *d) { int a = MIN(d->cur, d->anchor), i = code_hit(d, a); return i < d->nhit && d->hit[i] == a && ABS(d->cur - d->anchor) == (int)strlen(d->find); }
void code_find(struct code *d, int dir) { /* 1 next, -1 previous, 0 while typing: the first one from the selection on */
    code_look(d);
    if (!d->nhit) return;
    int a = MIN(d->cur, d->anchor), i = code_hit(d, dir > 0 && code_on_hit(d) ? a + 1 : a);
    if (dir < 0) i += d->nhit - 1;
    i %= d->nhit;
    d->anchor = d->hit[i]; d->cur = d->anchor + (int)strlen(d->find);
    d->want = -1; d->merge = false; d->follow = CODE_CENTRE;
}
void code_replace_one(struct code *d) { code_look(d); if (code_on_hit(d)) { d->merge = false; code_replace(d, MIN(d->cur, d->anchor), ABS(d->cur - d->anchor), d->repl, (int)strlen(d->repl)); d->merge = false; } code_find(d, 1); }
int code_replace_all(struct code *d) { /* a single undo step */
    code_look(d);
    int f = (int)strlen(d->find), r = (int)strlen(d->repl), n = d->nhit, from = 0, w = 0;
    char *o = n ? malloc((size_t)(d->len + n * MAX(r - f, 0)) + 1) : NULL;
    if (!o) return 0;
    for (int i = 0; i < n; i++) { memcpy(o + w, d->t + from, (size_t)(d->hit[i] - from)); w += d->hit[i] - from; memcpy(o + w, d->repl, (size_t)r); w += r; from = d->hit[i] + f; }
    memcpy(o + w, d->t + from, (size_t)(d->len - from));
    w += d->len - from;
    int keep = MIN(d->cur, w);
    d->merge = false;
    code_replace(d, 0, d->len, o, w);
    free(o);
    code_place(d, keep);
    return n;
}
/* ---- keys ---- */
static bool wordch(int c) { return isalnum(c) || c == '_' || (u8)c >= 0x80; }
static void copy(struct code *d) { if (d->cur != d->anchor) clip_set(d->t + MIN(d->cur, d->anchor), (size_t)ABS(d->cur - d->anchor)); }
void code_insert(struct code *d, const char *s, int n) { code_replace(d, MIN(d->cur, d->anchor), ABS(d->cur - d->anchor), s, n); }
static void paste(struct code *d) { char *c = clip_get(); if (c) { d->merge = false; code_insert(d, c, (int)strlen(c)); d->merge = false; } free(c); }
static void indent(struct code *d, bool more) { /* all selected lines */
    int a = code_line_start(d, MIN(d->cur, d->anchor)), b = MAX(d->cur, d->anchor), w = 0;
    if (b > a && d->t[b - 1] == '\n') b--;
    char *o = malloc((size_t)(b - a) * 5 + 8);
    if (!o) return;
    for (int i = a; i <= b;) {
        int e = i, skip = 0;
        while (e < b && d->t[e] != '\n') e++;
        if (more && e > i) { memcpy(o + w, "    ", 4); w += 4; }
        while (!more && skip < 4 && i + skip < e && d->t[i + skip] == ' ') skip++;
        if (!more && !skip && i < e && d->t[i] == '\t') skip = 1;
        memcpy(o + w, d->t + i + skip, (size_t)(e - i - skip));
        w += e - i - skip;
        if (e < b) o[w++] = '\n';
        i = e + 1;
    }
    d->merge = false;
    code_replace(d, a, b - a, o, w);
    d->anchor = a;
    free(o);
}
static void go_row(struct code *d, int by) {
    int l = code_row(d, d->cur), g = l + by;
    if (d->want < 0) d->want = code_column(d, d->rw[l].at, d->cur) * d->cell;
    d->cur = g < 0 ? 0 : g >= d->nr ? d->len : at_x(d, g, d->want);
}
static void press(struct code *d, struct ui *u, int page) {
    bool sh = u->mods & MOD_SHIFT, ct = u->mods & MOD_CTRL && !(u->mods & MOD_ALTGR), sel = d->cur != d->anchor, nav = true;
    int l = code_row(d, d->cur), w = d->want;
    d->want = -1;
    d->typed = u->now;
    d->follow = CODE_SHOW;
    switch (u->key) {
    case KEY_LEFT: if (sel && !sh) d->cur = MIN(d->cur, d->anchor); else if (ct) { while (d->cur > 0 && !wordch(d->t[prev(d, d->cur)])) d->cur = prev(d, d->cur); while (d->cur > 0 && wordch(d->t[prev(d, d->cur)])) d->cur = prev(d, d->cur); } else d->cur = prev(d, d->cur); break;
    case KEY_RIGHT: if (sel && !sh) d->cur = MAX(d->cur, d->anchor); else if (ct) { while (d->cur < d->len && wordch(d->t[d->cur])) d->cur = code_next(d, d->cur); while (d->cur < d->len && !wordch(d->t[d->cur])) d->cur = code_next(d, d->cur); } else d->cur = code_next(d, d->cur); break;
    case KEY_UP: d->want = w; go_row(d, -1); break;
    case KEY_DOWN: d->want = w; go_row(d, 1); break;
    case KEY_PGUP: d->want = w; go_row(d, -page); break;
    case KEY_PGDN: d->want = w; go_row(d, page); break;
    case KEY_HOME: if (ct) d->cur = 0; else { int i = d->rw[l].at; while (d->rw[l].num && (d->t[i] == ' ' || d->t[i] == '\t')) i++; d->cur = d->cur == i ? d->rw[l].at : i; } break;
    case KEY_END: d->cur = ct ? d->len : row_end(d, l); break;
    default: nav = false;
    }
    if (nav) { if (!sh) d->anchor = d->cur; d->merge = false; return; }
    switch (u->key) {
    case KEY_BACKSPACE:
        if (!sel) { d->anchor = prev(d, d->cur); if (ct) while (d->anchor > 0 && wordch(d->t[prev(d, d->anchor)])) d->anchor = prev(d, d->anchor); }
        code_insert(d, "", 0);
        return;
    case KEY_DELETE: if (!sel) { d->anchor = code_next(d, d->cur); if (ct) while (d->anchor < d->len && wordch(d->t[d->anchor])) d->anchor = code_next(d, d->anchor); } code_insert(d, "", 0); return;
    case KEY_ENTER: case KEY_KPENTER: { /* keep the indentation */
        char b[128] = "\n";
        int n = 1, e = MIN(d->cur, d->anchor), i = code_line_start(d, e);
        while (i < e && (d->t[i] == ' ' || d->t[i] == '\t') && n < 127) b[n++] = d->t[i++];
        code_insert(d, b, n);
        return;
    }
    case KEY_TAB:
        if (sh || (sel && code_row(d, d->cur) != code_row(d, d->anchor))) indent(d, !sh);
        else code_insert(d, "    ", 4 - (code_column(d, code_line_start(d, MIN(d->cur, d->anchor)), MIN(d->cur, d->anchor)) & 3));
        return;
    case KEY_ESC: d->anchor = d->cur; if (d->finding) d->finding = false; return;
    }
    if (ct) switch (u->ch) {
        case 'a': d->anchor = 0; d->cur = d->len; d->follow = 0; return;
        case 'c': copy(d); d->follow = 0; return;
        case 'x': copy(d); if (sel) code_insert(d, "", 0); return;
        case 'v': paste(d); return;
        default: d->follow = 0; return;
    }
    if (u->ch >= 32 && !(u->mods & MOD_ALT)) { char b[4]; code_insert(d, b, utf8_put(b, (u32)u->ch)); } else d->follow = 0;
}

static void text(struct ui *u, struct rect v, struct code *d, int gut, int lh) {
    static u8 cls[4096];
    int tx = v.x + gut - d->offx, l = code_row(d, d->cur), a = MIN(d->cur, d->anchor), b = MAX(d->cur, d->anchor), fl = d->finding ? (int)strlen(d->find) : 0;
    struct rect old = u->c.clip, all = R(v.x, v.y - d->under, v.w, v.h + d->under);
    bool doc = u->focus == (u64)d && u->focused;
    if (fl) code_look(d);
    for (int i = MAX(0, (d->offy - v.y) / lh - 1); i < d->nr; i++) {
        int y = v.y + 8 + i * lh - d->offy, s = d->rw[i].at, e = row_lim(d, i), c = 0;
        char num[12];
        if (y > v.y + v.h) break;
        int line = d->rw[i].num, mark = 0;
        if (d->marks) { for (int k = i; !line; k--) line = d->rw[k - 1].num; mark = d->marks(d->marks_arg, line); }
        u->c.clip = r_and(old, all);
        if (mark & (CODE_HERE | CODE_ERROR)) g_fill(&u->c, R(v.x, y - 1, v.w, lh), mark & CODE_HERE ? T.dark ? 0x4DF2C76E : 0x59FFD84D : T.dark ? 0x40FF6B5E : 0x33FF3B30);
        else if (i == l && a == b && doc) g_fill(&u->c, R(v.x + (d->numbers ? gut - 8 : 0), y - 1, v.w, lh), T.card);
        if (mark & CODE_BREAK && d->rw[i].num) g_round(&u->c, R(v.x + 5, y, gut - 18, lh - 2), 5, T.accent);
        if (d->numbers && d->rw[i].num) { snprintf(num, sizeof num, "%d", d->rw[i].num); g_text(&u->c, d->mono, v.x + gut - 18 - text_w(d->mono, num), y, num, mark & CODE_BREAK ? 0xFFFFFFFF : mark & CODE_ERROR ? T.dark ? 0xFFFF9A8B : 0xFFB3362B : i == l ? T.muted : T.faint); }
        u->c.clip = r_and(old, R(v.x + gut - 4, all.y, v.w - gut - 8, all.h));
        for (int h = fl ? code_hit(d, s - fl + 1) : d->nhit; h < d->nhit && d->hit[h] < e; h++) {
            int p = MAX(d->hit[h], s), q = MIN(d->hit[h] + fl, e);
            g_round(&u->c, R(tx + code_column(d, s, p) * d->cell - 1, y, code_column(d, p, q) * d->cell + 2, lh - 2), 3, T.dark ? 0x70C79A2A : 0x80FFD84D);
        }
        if (a < b && b > s && (a < e || (a == e && i + 1 < d->nr && d->rw[i + 1].num))) { /* a selected line break shows as half a character */
            int p = MAX(a, s), q = MIN(b, e), x0 = code_column(d, s, p) * d->cell, x1 = code_column(d, s, q) * d->cell + (b > e && i + 1 < d->nr ? d->cell / 2 : 0);
            g_fill(&u->c, R(tx + x0, y - 1, x1 - x0, lh), T.select);
        }
        bool hl = d->colours && d->lang && e - s <= (int)sizeof cls && d->len < 2 << 20;
        if (hl) scan(d, s, e, d->rw[i].st, cls);
        for (const char *p = d->t + s, *end = d->t + e; p < end && tx + c * d->cell < v.x + v.w;) {
            int at = (int)(p - d->t) - s;
            u32 cp = utf8_next(&p);
            if (cp == '\t') { c = (c | 3) + 1; continue; }
            if (cp > ' ' && tx + (c + 1) * d->cell > v.x + gut - 4) g_glyph(&u->c, d->mono, tx + c * d->cell, y, cp, hl ? paint(cls[at]) : T.text);
            c++;
        }
        if (g_readout) g_note(&u->c, R(tx, y, v.x + v.w - tx, lh), d->t + s, e - s - (e > s && d->t[e - 1] == '\n'));
        if (i == l && doc && (u->now / 530 % 2 == 0 || u->now - d->typed < 500)) g_fill(&u->c, R(tx + code_column(d, s, d->cur) * d->cell - 1, y, 2, lh - 2), T.accent);
    }
    u->c.clip = old;
}

/* ---- the field ---- */
void code_new(struct code *d) {
    memset(d, 0, sizeof *d);
    d->want = -1; d->seen = -1; d->cell = 8; d->numbers = d->wrap = d->colours = true;
    if (!(d->t = calloc((size_t)(d->cap = 4096), 1))) die("not enough memory");
    code_index(d);
}
void code_free(struct code *d) { while (d->nun) free(d->un[--d->nun].text); free(d->un); free(d->t); free(d->rw); free(d->hit); memset(d, 0, sizeof *d); }
void code_set(struct code *d, const char *s, int n) {
    raw_replace(d, 0, d->len, s, n);
    while (d->nun) free(d->un[--d->nun].text);
    d->unpos = d->saved_at = d->cur = d->anchor = d->offx = d->offy = 0;
    d->merge = false;
}
void code_saved(struct code *d) { d->saved_at = d->unpos; d->merge = false; }
int code_line(const struct code *d, int at) { int r = code_row(d, at); while (!d->rw[r].num) r--; return d->rw[r].num; }
void code_goto(struct code *d, int line) { int i = 0; line = CLAMP(line, 1, d->lines); while (d->rw[i].num != line) i++; code_place(d, d->rw[i].at); d->follow = CODE_CENTRE; }
void code_find_selection(struct code *d) {
    int a = MIN(d->cur, d->anchor), n = ABS(d->cur - d->anchor);
    d->finding = true;
    if (n && n < 100 && !memchr(d->t + a, '\n', (size_t)n)) { memcpy(d->find, d->t + a, (size_t)n); d->find[n] = 0; }
}
int ui_code(struct ui *u, struct rect v, struct code *d) {
    d->mono = FT(MONO, d->cell * 1000 / 60);
    int lh = font_get(d->mono)->height + 4, dg = 2, hit = 0;
    for (int n = d->lines; n >= 100; n /= 10) dg++;
    int gut = d->numbers ? dg * d->cell + 34 : 18, c = d->wrap ? MAX(10, (v.w - gut - 18) / d->cell) : 0;
    if (c != d->cols) { int keep = d->nr ? d->rw[CLAMP(d->offy / lh, 0, d->nr - 1)].at : 0; d->cols = c; code_index(d); d->offy = d->offy ? code_row(d, keep) * lh : 0; }
    if (u->key && u->focus == (u64)d) { press(d, u, MAX(1, v.h / lh - 1)); u->key = u->ch = 0; }
    if (d->follow) {
        int l = code_row(d, d->cur), y = l * lh, x = code_column(d, d->rw[l].at, d->cur) * d->cell, room = v.w - gut - 30;
        if (d->follow == CODE_CENTRE && (y < d->offy || y + lh > d->offy + v.h - 16)) d->offy = y - v.h / 3;
        if (y < d->offy) d->offy = y;
        if (y + lh + 16 > d->offy + v.h) d->offy = y + lh + 16 - v.h;
        if (d->wrap) d->offx = 0; else if (x < d->offx) d->offx = MAX(0, x - 60); else if (x > d->offx + room) d->offx = x - room + 60;
        d->follow = 0;
    }
    if (!d->wrap && u->mods & MOD_SHIFT && u->wheel && ui_hover(u, v)) { d->offx = CLAMP(d->offx - u->wheel * 40, 0, MAX(0, (d->wide + 4) * d->cell - (v.w - gut))); u->wheel = 0; }
    ui_scroll(u, v, d->nr * lh + 20, &d->offy);
    bool in = ui_hover(u, v) && u->mx < v.x + v.w - 12, side = in && d->marks && u->mx < v.x + gut - 8;
    int ml = CLAMP((u->my - v.y - 7 + d->offy) / lh, 0, d->nr - 1), mx = u->mx - v.x - gut + d->offx;
    if (in && !side) u->cursor = CUR_TEXT;
    if (side && u->pressed) { while (!d->rw[ml].num) ml--; hit = d->rw[ml].num; u->active = (u64)d; }
    else if (in && u->pressed) {
        u->focus = u->active = (u64)d;
        d->cur = at_x(d, ml, mx);
        if (!(u->mods & MOD_SHIFT)) d->anchor = d->cur;
        if (u->dbl) { while (d->anchor > 0 && wordch(d->t[prev(d, d->anchor)])) d->anchor = prev(d, d->anchor); while (d->cur < d->len && wordch(d->t[d->cur])) d->cur = code_next(d, d->cur); } else d->drag = true;
        d->want = -1; d->merge = false; d->typed = u->now;
    } else if (d->drag && u->down) {
        if (u->my < v.y || u->my > v.y + v.h) { d->offy = CLAMP(d->offy + (u->my < v.y ? -lh / 2 : lh / 2), 0, MAX(0, d->nr * lh + 20 - v.h)); u->moving = true; }
        d->cur = at_x(d, ml, mx);
    }
    if (!u->down) d->drag = false;
    if (in && u->right) {
        int p = at_x(d, ml, mx);
        u->focus = (u64)d;
        if (p < MIN(d->cur, d->anchor) || p >= MAX(d->cur, d->anchor)) { d->cur = d->anchor = p; d->merge = false; }
        ui_popup_open(u, "text");
    }
    text(u, v, d, gut, lh);
    if (d->follow) u->again = true;
    return hit;
}
