/* Text Editor: flat UTF-8 buffer with an index of screen rows; undo, search and replace, wrapping, syntax colours. */
#include <gui.h>

#define DOC 1ull                /* focus id of the text itself */
#define FOOT 30
static char *t;                 /* text, always NUL terminated */
static int len, cap, ver;       /* ver counts the changes */
struct row { int at, num; u8 st; };     /* start of a screen row; line number, 0 = continues the row above; state of the highlighter */
static struct row *rw;
static int nr, rcap, lines, wide, cols; /* rows, lines, width of the widest row, columns to wrap at (0 = never) */
static int cur, anchor, want = -1, offy, offx, saved_at, dlg, cell = 8, mono, follow;
static char path[PATH_MAX], find[128], repl[128], label[NAME_MAX + 1], msg[PATH_MAX + 64];
static bool finding, drag, closing, numbers = true, wrap = true, colours = true;
static u64 typed;               /* when the cursor moved last: it stays visible for a moment */
enum { D_NONE, D_OPEN, D_SAVE, D_UNSAVED, D_ERROR, D_REVERT, D_LINE };
enum { SHOW = 1, CENTRE };      /* follow: bring the cursor into view */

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
static const struct lang *lang;

/* Classifies the characters a..b (cls may be NULL) and returns the state behind them. */
static u8 scan(int a, int b, u8 st, u8 *cls) {
    const struct lang *l = lang;
    int lo = l->open ? (int)strlen(l->open) : 0, lc = lo ? (int)strlen(l->close) : 0, ll = l->line ? (int)strlen(l->line) : 0;
    bool html = lo && *l->open == '<', conf = !l->words && !html;
    for (int i = a, n; i < b; i += n) {
        char c = t[i];
        u8 k = C_TEXT;
        n = 1;
        if (st == S_BLOCK) { k = C_COMMENT; if (!strncmp(t + i, l->close, (size_t)lc)) { n = lc; st = S_TEXT; } }
        else if (st == S_LINE) { k = C_COMMENT; n = b - i; }
        else if (st == S_DQ || st == S_SQ) { k = C_STRING; if (c == '\\' && !html) n = 2; else if (c == (st == S_DQ ? '"' : '\'')) st = html ? S_TAG : S_TEXT; }
        else if (lo && !strncmp(t + i, l->open, (size_t)lo)) { k = C_COMMENT; n = lo; st = S_BLOCK; }
        else if (ll && !strncmp(t + i, l->line, (size_t)ll) && (!conf || i == a)) { k = C_COMMENT; n = b - i; st = S_LINE; }
        else if ((c == '"' || c == '\'') && !conf && (!html || st == S_TAG)) { k = C_STRING; st = c == '"' ? S_DQ : S_SQ; }
        else if (html) {
            if (c == '<') { st = S_TAG; k = C_WORD; while (i + n < b && (isalnum(t[i + n]) || t[i + n] == '/' || t[i + n] == '!')) n++; }
            else if (c == '>' && st == S_TAG) { st = S_TEXT; k = C_WORD; }
        } else if (conf) {
            if (i == a) { while (i + n < b && t[i + n] != '=' && t[i + n] != '|') n++; if (i + n < b) k = C_WORD; }
        } else if (isdigit(c)) { k = C_NUMBER; while (i + n < b && (isalnum(t[i + n]) || t[i + n] == '.')) n++; }
        else if (isalpha(c) || c == '_' || (c == '#' && !ll)) {
            char w[24];
            while (i + n < b && (isalnum(t[i + n]) || t[i + n] == '_')) n++;
            if (n < 20) { snprintf(w, sizeof w, " %.*s ", n, t + i); if (strstr(l->words, w)) k = C_WORD; }
        } else if (c == '#') { k = C_PRE; while (i + n < b && isalpha(t[i + n])) n++; }
        n = MIN(n, b - i);
        if (cls) memset(cls + i - a, k, (size_t)n);
    }
    return st;
}
static u32 paint(u8 k) {
    static const u32 c[2][6] = {{0, 0, 0xFFB3362B, 0xFF1F63D8, 0xFF8A3FC4, 0xFF9A6400}, {0, 0, 0xFFFF9A8B, 0xFF8FB8FF, 0xFFCBA2FF, 0xFFF2C76E}};
    return k == C_TEXT ? T.text : k == C_COMMENT ? T.muted : c[T.dark][k];
}
static void set_lang(void) {
    char e[16];
    const char *dot = strrchr(path_base(path), '.');
    lang = NULL;
    if (dot && snprintf(e, sizeof e, "%s.", dot) < (int)sizeof e) for (int i = 0; i < (int)ARRAY_LEN(langs); i++) if (strstr(langs[i].ext, e)) lang = &langs[i];
}

/* ---- rows ---- */
static int prev(int i) { if (i > 0) i--; while (i > 0 && ((u8)t[i] & 0xC0) == 0x80) i--; return i; }
static int next(int i) { if (i < len) i++; while (i < len && ((u8)t[i] & 0xC0) == 0x80) i++; return i; }
static void add_row(int at, int num, u8 st) {
    if (nr == rcap && !(rw = realloc(rw, sizeof *rw * (size_t)(rcap = rcap ? rcap * 2 : 1024)))) die("out of memory");
    rw[nr++] = (struct row){at, num, st};
}
static void index_rows(void) {
    bool hl = colours && lang && len < 2 << 20;
    int col = 0, gap = 0;       /* gap: behind the last space, where the row can be broken */
    u8 st = S_TEXT;
    nr = wide = 0;
    lines = 1;
    add_row(0, 1, st);
    for (int i = 0;; i++) {
        u8 c = (u8)t[i];
        int s = rw[nr - 1].at;
        if ((c & 0xC0) == 0x80) continue;
        if (c == '\n' || i == len) {
            wide = MAX(wide, col);
            if (i == len) break;
            if (hl && (st = scan(s, i, st, NULL)) != S_BLOCK && st != S_TAG) st = S_TEXT;
            add_row(i + 1, ++lines, st);
            col = 0;
            continue;
        }
        if (cols && col >= cols && c != ' ' && i > s) { /* spaces may hang over the edge */
            int p = gap > s ? gap : i;
            if (hl) st = scan(s, p, st, NULL);
            add_row(p, 0, st);
            col = 0;
            i = p - 1;
            continue;
        }
        col = c == '\t' ? (col | 3) + 1 : col + 1;
        if (c == ' ' || c == '\t') gap = i + 1;
    }
}
static int row_of(int p) { int lo = 0, hi = nr - 1; while (lo < hi) { int m = (lo + hi + 1) / 2; if (rw[m].at <= p) lo = m; else hi = m - 1; } return lo; }
static int row_lim(int r) { return r + 1 == nr ? len : rw[r + 1].num ? rw[r + 1].at - 1 : rw[r + 1].at; }  /* behind the last character */
static int row_end(int r) { return r + 1 < nr && !rw[r + 1].num ? prev(rw[r + 1].at) : row_lim(r); }         /* last place for the cursor */
static int line_start(int p) { int r = row_of(p); while (!rw[r].num) r--; return rw[r].at; }
static int col_of(int from, int to) { int c = 0; for (int i = from; i < to; i = next(i)) c = t[i] == '\t' ? (c | 3) + 1 : c + 1; return c; }
static int at_x(int r, int x) {
    int i = rw[r].at, e = row_end(r), c = 0;
    while (i < e) { int n = t[i] == '\t' ? (c | 3) + 1 : c + 1; if (x < (c + n) * cell / 2) break; c = n; i = next(i); }
    return i;
}

/* ---- changes and undo ---- */
struct edit { int pos, del, ins; char *text; int cur; }; /* text = deleted bytes followed by inserted bytes */
static struct edit *un;
static int nun, unpos, uncap;
static bool merge;

static bool dirty(void) { return unpos != saved_at; }
static void set_title(void) { strlcpy(label, *path ? path_base(path) : "Untitled", sizeof label); app_title(label); }
static bool fail(const char *name, const char *what, const char *why) { snprintf(msg, sizeof msg, *name ? "“%s” %s %s" : "%s%s %s", name, what, why); dlg = D_ERROR; return false; }
static bool raw_replace(int pos, int del, const char *ins, int n) {
    if (len - del + n + 1 > cap) {
        int c = (len + n) * 3 / 2 + 4096;
        char *g = realloc(t, (size_t)c);
        if (!g) return fail("", "The change was not made.", error_text(ENOMEM));
        t = g; cap = c;
    }
    memmove(t + pos + n, t + pos + del, (size_t)(len - pos - del) + 1);
    memcpy(t + pos, ins, (size_t)n);
    len += n - del;
    ver++;
    index_rows();
    return true;
}
static void place(int p) { cur = anchor = p; want = -1; follow = SHOW; }
static void replace(int pos, int del, const char *ins, int n) {
    if (!del && !n) return;
    while (nun > unpos) free(un[--nun].text);
    if (saved_at > unpos) saved_at = -1; /* the saved state can no longer be reached */
    struct edit *e = nun ? &un[nun - 1] : NULL;
    if (merge && e && unpos != saved_at && !del && !e->del && e->pos + e->ins == pos && n <= 4 && *ins != '\n') { /* typing: extend the last step */
        char *g = realloc(e->text, (size_t)(e->ins + n));
        if (!g) return;
        memcpy(g + e->ins, ins, (size_t)n);
        e->text = g; e->ins += n;
    } else {
        if (nun == uncap) un = realloc(un, sizeof *un * (size_t)(uncap = uncap ? uncap * 2 : 64));
        char *copy = malloc((size_t)(del + n) + 1);
        if (!un || !copy) { fail("", "The change was not made.", error_text(ENOMEM)); return; }
        memcpy(copy, t + pos, (size_t)del);
        memcpy(copy + del, ins, (size_t)n);
        un[nun++] = (struct edit){pos, del, n, copy, cur};
        unpos = nun;
    }
    merge = !del && *ins != '\n';
    raw_replace(pos, del, ins, n);
    place(pos + n);
}
static void undo(void) { if (!unpos) return; struct edit *e = &un[--unpos]; raw_replace(e->pos, e->ins, e->text, e->del); place(e->pos + e->del); merge = false; }
static void redo(void) { if (unpos == nun) return; struct edit *e = &un[unpos++]; raw_replace(e->pos, e->del, e->text + e->del, e->ins); place(e->pos + e->ins); merge = false; }

/* ---- files ---- */
#define NOT_OPENED "could not be opened."
static bool load(const char *p) {
    size_t n, w = 0;
    struct stat st;
    int e = stat(p, &st);
    char *f = NULL;
    if (e != -ENOENT) { /* a new name is created when it is saved */
        if (e || st.type != FT_FILE || st.size > 64u << 20) return fail(path_base(p), NOT_OPENED, e ? error_text(e) : st.type != FT_FILE ? error_text(EISDIR) : error_text(EFBIG));
        if (!(f = (char *)read_file(p, &n))) return fail(path_base(p), NOT_OPENED, "It could not be read.");
        for (size_t i = 0; i < n; i++) { if (!f[i]) { free(f); return fail(path_base(p), NOT_OPENED, "It is not a text file."); } if (f[i] != '\r') f[w++] = f[i]; }
    }
    strlcpy(path, p, sizeof path);
    set_lang();
    raw_replace(0, len, f ? f : "", (int)w);
    free(f);
    while (nun) free(un[--nun].text);
    unpos = saved_at = cur = anchor = offx = offy = 0;
    merge = false;
    set_title();
    return true;
}
static bool save(void) {
    if (!*path) { dlg = D_SAVE; return false; }
    int e = write_file(path, t, (size_t)len);
    if (e) return fail(path_base(path), "could not be saved.", error_text(e));
    saved_at = unpos;
    merge = false;
    set_title();
    return true;
}
static void open_file(const char *p) { if (!len && !*path && !dirty()) load(p); else spawn_simple("/apps/editor", p); }
static void on_drop(const char *paths) { char p[PATH_MAX]; while (next_path(&paths, p, sizeof p)) open_file(p); }
static bool on_close(void) { if (!dirty()) return true; closing = true; dlg = D_UNSAVED; return false; }

/* ---- search ---- */
static int *hit, nhit, hcap;
static void look(void) { /* all matches, looked up again when the text or the words changed */
    static int seen = -1;
    static char last[sizeof find];
    if (seen == ver && !strcmp(last, find)) return;
    seen = ver;
    strlcpy(last, find, sizeof last);
    nhit = 0;
    int n = (int)strlen(find), c = tolower(find[0]);
    for (int i = 0; n && i + n <= len; i++) {
        if (tolower(t[i]) != c || strncasecmp(t + i, find, (size_t)n)) continue;
        if (nhit == hcap) { int *g = realloc(hit, sizeof *hit * (size_t)(hcap = hcap ? hcap * 2 : 256)); if (!g) return; hit = g; }
        hit[nhit++] = i;
        i += n - 1;
    }
}
static int hit_at(int p) { int lo = 0, hi = nhit; while (lo < hi) { int m = (lo + hi) / 2; if (hit[m] < p) lo = m + 1; else hi = m; } return lo; } /* first match from p on */
static bool on_hit(void) { int a = MIN(cur, anchor), i = hit_at(a); return i < nhit && hit[i] == a && ABS(cur - anchor) == (int)strlen(find); }
static void jump(int dir) { /* 1 next, -1 previous, 0 while typing: the first one from the selection on */
    look();
    if (!nhit) return;
    int a = MIN(cur, anchor), i = hit_at(dir > 0 && on_hit() ? a + 1 : a);
    if (dir < 0) i += nhit - 1;
    i %= nhit;
    anchor = hit[i]; cur = anchor + (int)strlen(find);
    want = -1; merge = false; follow = CENTRE;
}
static void replace_one(void) { look(); if (on_hit()) { merge = false; replace(MIN(cur, anchor), ABS(cur - anchor), repl, (int)strlen(repl)); merge = false; } jump(1); }
static void replace_all(void) { /* a single undo step */
    look();
    int f = (int)strlen(find), r = (int)strlen(repl), n = nhit, from = 0, w = 0;
    char *o = n ? malloc((size_t)(len + n * MAX(r - f, 0)) + 1) : NULL, text[64];
    if (!o) return;
    for (int i = 0; i < n; i++) { memcpy(o + w, t + from, (size_t)(hit[i] - from)); w += hit[i] - from; memcpy(o + w, repl, (size_t)r); w += r; from = hit[i] + f; }
    memcpy(o + w, t + from, (size_t)(len - from));
    w += len - from;
    int keep = MIN(cur, w);
    merge = false;
    replace(0, len, o, w);
    free(o);
    place(keep);
    snprintf(text, sizeof text, "%d replaced", n);
    notify(label, text);
}
static void find_open(void) {
    int a = MIN(cur, anchor), n = ABS(cur - anchor);
    finding = true;
    if (n && n < 100 && !memchr(t + a, '\n', (size_t)n)) { memcpy(find, t + a, (size_t)n); find[n] = 0; }
}

/* ---- keys ---- */
static bool wordch(int c) { return isalnum(c) || c == '_' || (u8)c >= 0x80; }
static void copy(void) { if (cur != anchor) clip_set(t + MIN(cur, anchor), (size_t)ABS(cur - anchor)); }
static void insert(const char *s, int n) { replace(MIN(cur, anchor), ABS(cur - anchor), s, n); }
static void paste(void) { char *c = clip_get(); if (c) { merge = false; insert(c, (int)strlen(c)); merge = false; } free(c); }
static void indent(bool more) { /* all selected lines */
    int a = line_start(MIN(cur, anchor)), b = MAX(cur, anchor), w = 0;
    if (b > a && t[b - 1] == '\n') b--;
    char *o = malloc((size_t)(b - a) * 5 + 8);
    if (!o) return;
    for (int i = a; i <= b;) {
        int e = i, skip = 0;
        while (e < b && t[e] != '\n') e++;
        if (more && e > i) { memcpy(o + w, "    ", 4); w += 4; }
        while (!more && skip < 4 && i + skip < e && t[i + skip] == ' ') skip++;
        if (!more && !skip && i < e && t[i] == '\t') skip = 1;
        memcpy(o + w, t + i + skip, (size_t)(e - i - skip));
        w += e - i - skip;
        if (e < b) o[w++] = '\n';
        i = e + 1;
    }
    merge = false;
    replace(a, b - a, o, w);
    anchor = a;
    free(o);
}
static void go_row(int d) {
    int l = row_of(cur), g = l + d;
    if (want < 0) want = col_of(rw[l].at, cur) * cell;
    cur = g < 0 ? 0 : g >= nr ? len : at_x(g, want);
}
static void key(struct ui *u, int page) {
    bool sh = u->mods & MOD_SHIFT, ct = u->mods & MOD_CTRL && !(u->mods & MOD_ALTGR), sel = cur != anchor, nav = true;
    int l = row_of(cur), w = want;
    want = -1;
    typed = u->now;
    follow = SHOW;
    switch (u->key) {
    case KEY_LEFT: if (sel && !sh) cur = MIN(cur, anchor); else if (ct) { while (cur > 0 && !wordch(t[prev(cur)])) cur = prev(cur); while (cur > 0 && wordch(t[prev(cur)])) cur = prev(cur); } else cur = prev(cur); break;
    case KEY_RIGHT: if (sel && !sh) cur = MAX(cur, anchor); else if (ct) { while (cur < len && wordch(t[cur])) cur = next(cur); while (cur < len && !wordch(t[cur])) cur = next(cur); } else cur = next(cur); break;
    case KEY_UP: want = w; go_row(-1); break;
    case KEY_DOWN: want = w; go_row(1); break;
    case KEY_PGUP: want = w; go_row(-page); break;
    case KEY_PGDN: want = w; go_row(page); break;
    case KEY_HOME: if (ct) cur = 0; else { int i = rw[l].at; while (rw[l].num && (t[i] == ' ' || t[i] == '\t')) i++; cur = cur == i ? rw[l].at : i; } break;
    case KEY_END: cur = ct ? len : row_end(l); break;
    default: nav = false;
    }
    if (nav) { if (!sh) anchor = cur; merge = false; return; }
    switch (u->key) {
    case KEY_BACKSPACE:
        if (!sel) { anchor = prev(cur); if (ct) while (anchor > 0 && wordch(t[prev(anchor)])) anchor = prev(anchor); }
        insert("", 0);
        return;
    case KEY_DELETE: if (!sel) { anchor = next(cur); if (ct) while (anchor < len && wordch(t[anchor])) anchor = next(anchor); } insert("", 0); return;
    case KEY_ENTER: case KEY_KPENTER: { /* keep the indentation */
        char b[128] = "\n";
        int n = 1, e = MIN(cur, anchor), i = line_start(e);
        while (i < e && (t[i] == ' ' || t[i] == '\t') && n < 127) b[n++] = t[i++];
        insert(b, n);
        return;
    }
    case KEY_TAB:
        if (sh || (sel && row_of(cur) != row_of(anchor))) indent(!sh);
        else insert("    ", 4 - (col_of(line_start(MIN(cur, anchor)), MIN(cur, anchor)) & 3));
        return;
    case KEY_ESC: anchor = cur; if (finding) finding = false; return;
    }
    if (ct) switch (u->ch) {
        case 'a': anchor = 0; cur = len; follow = 0; return;
        case 'c': copy(); follow = 0; return;
        case 'x': copy(); if (sel) insert("", 0); return;
        case 'v': paste(); return;
        default: follow = 0; return;
    }
    if (u->ch >= 32 && !(u->mods & MOD_ALT)) { char b[4]; insert(b, utf8_put(b, (u32)u->ch)); } else follow = 0;
}

/* ---- window ---- */
static void store_view(void) { char v[8]; snprintf(v, sizeof v, "%d%d%d%c", numbers, wrap, colours, 'a' + cell); config_set("editor", v); }
static void view_commands(struct ui *u) {
    int was = cell;
    if (ui_command(u, "Bigger Text", "Ctrl++", cell < 16 ? 0 : CMD_OFF)) cell++;
    if (ui_command(u, "Smaller Text", "Ctrl+-", cell > 6 ? 0 : CMD_OFF)) cell--;
    if (ui_command(u, "Default Size", "Ctrl+0", 0)) cell = 8;
    if (was != cell) { follow = SHOW; store_view(); }
    ui_separator(u);
    if (ui_command(u, "Line Numbers", NULL, numbers ? CMD_ON : 0)) { numbers = !numbers; store_view(); }
    if (ui_command(u, "Wrap Lines", NULL, wrap ? CMD_ON : 0)) { wrap = !wrap; offx = 0; follow = SHOW; store_view(); }
    if (ui_command(u, "Syntax Colours", NULL, colours ? CMD_ON : 0)) { colours = !colours; index_rows(); store_view(); }
}
static void menus(struct ui *u) {
    ui_menu(u, "File");
    if (ui_command(u, "New Window", "Ctrl+N", 0)) spawn_simple("/apps/editor", NULL);
    if (ui_command(u, "Open…", "Ctrl+O", 0)) dlg = D_OPEN;
    ui_separator(u);
    if (ui_command(u, "Save", "Ctrl+S", 0)) save();
    if (ui_command(u, "Save As…", "Ctrl+Shift+S", 0)) dlg = D_SAVE;
    if (ui_command(u, "Revert to Saved", NULL, *path && dirty() ? 0 : CMD_OFF)) dlg = D_REVERT;
    ui_separator(u);
    if (ui_command(u, "Show in Finder", NULL, *path ? 0 : CMD_OFF)) { char d[PATH_MAX]; strlcpy(d, path, sizeof d); char *s = strrchr(d, '/'); if (s) s[s == d] = 0; spawn_simple("/apps/files", d); }
    if (ui_command(u, "Close Window", "Ctrl+W", 0) && on_close()) app_quit();
    ui_menu(u, "Edit");
    if (ui_command(u, "Undo", "Ctrl+Z", unpos ? 0 : CMD_OFF)) undo();
    if (ui_command(u, "Redo", "Ctrl+Shift+Z", unpos < nun ? 0 : CMD_OFF) || (u->key && key_matches("Ctrl+Y", u->key, u->ch, u->mods))) { redo(); u->key = u->ch = 0; }
    ui_separator(u);
    ui_edit_commands(u);
    ui_separator(u);
    if (ui_command(u, "Find and Replace…", "Ctrl+F", 0)) { find_open(); ui_focus(u, find); ui_select(0, (int)strlen(find)); }
    if (ui_command(u, "Find Next", "F3", *find ? 0 : CMD_OFF)) jump(1);
    if (ui_command(u, "Find Previous", "Shift+F3", *find ? 0 : CMD_OFF)) jump(-1);
    ui_menu(u, "View");
    view_commands(u);
    ui_menu(u, "Go");
    if (ui_command(u, "Go to Line…", "Ctrl+L", 0)) dlg = D_LINE;
    if (ui_command(u, "Beginning of Document", "Ctrl+Home", 0)) place(0);
    if (ui_command(u, "End of Document", "Ctrl+End", 0)) place(len);
    if (ui_popup(u, "text")) {
        if (ui_command(u, "Undo", NULL, unpos ? 0 : CMD_OFF)) undo();
        ui_separator(u);
        ui_edit_commands(u);
        ui_popup_end(u);
    }
    if (ui_popup(u, "view")) { view_commands(u); ui_popup_end(u); }
}
static void text(struct ui *u, struct rect v, int gut, int lh) {
    static u8 cls[4096];
    int tx = gut - offx, l = row_of(cur), a = MIN(cur, anchor), b = MAX(cur, anchor), fl = finding ? (int)strlen(find) : 0;
    struct rect old = u->c.clip, all = R(0, 0, u->w, u->h - FOOT);
    bool doc = u->focus == DOC && u->focused;
    if (fl) look();
    for (int i = MAX(0, (offy - v.y) / lh - 1); i < nr; i++) {
        int y = v.y + 8 + i * lh - offy, s = rw[i].at, e = row_lim(i), c = 0;
        char num[12];
        if (y > u->h - FOOT) break;
        u->c.clip = r_and(old, all);
        if (i == l && a == b && doc) g_fill(&u->c, R(numbers ? gut - 8 : 0, y - 1, u->w, lh), T.card);
        if (numbers && rw[i].num) { snprintf(num, sizeof num, "%d", rw[i].num); g_text(&u->c, mono, gut - 18 - text_w(mono, num), y, num, i == l ? T.muted : T.faint); }
        u->c.clip = r_and(old, R(gut - 4, 0, u->w - gut - 8, all.h));
        for (int h = fl ? hit_at(s - fl + 1) : nhit; h < nhit && hit[h] < e; h++) {
            int p = MAX(hit[h], s), q = MIN(hit[h] + fl, e);
            g_round(&u->c, R(tx + col_of(s, p) * cell - 1, y, col_of(p, q) * cell + 2, lh - 2), 3, T.dark ? 0x70C79A2A : 0x80FFD84D);
        }
        if (a < b && b > s && (a < e || (a == e && i + 1 < nr && rw[i + 1].num))) { /* a selected line break shows as half a character */
            int p = MAX(a, s), q = MIN(b, e), x0 = col_of(s, p) * cell, x1 = col_of(s, q) * cell + (b > e && i + 1 < nr ? cell / 2 : 0);
            g_fill(&u->c, R(tx + x0, y - 1, x1 - x0, lh), T.select);
        }
        bool hl = colours && lang && e - s <= (int)sizeof cls && len < 2 << 20;
        if (hl) scan(s, e, rw[i].st, cls);
        for (const char *p = t + s, *end = t + e; p < end && tx + c * cell < u->w;) {
            int at = (int)(p - t) - s;
            u32 cp = utf8_next(&p);
            if (cp == '\t') { c = (c | 3) + 1; continue; }
            if (cp > ' ' && tx + (c + 1) * cell > gut - 4) g_glyph(&u->c, mono, tx + c * cell, y, cp, hl ? paint(cls[at]) : T.text);
            c++;
        }
        if (g_readout) g_note(&u->c, R(tx, y, u->w - tx, lh), t + s, e - s - (e > s && t[e - 1] == '\n'));
        if (i == l && doc && (u->now / 530 % 2 == 0 || u->now - typed < 500)) g_fill(&u->c, R(tx + col_of(s, cur) * cell - 1, y, 2, lh - 2), T.accent);
    }
    u->c.clip = old;
}
static void find_bar(struct ui *u) {
    int y = TOOL_H, n = (int)strlen(find);
    char s[40];
    g_fill(&u->c, R(0, y, u->w, 44), T.bg);
    g_fill(&u->c, R(8, y + 43, u->w - 16, 1), T.line);
    if ((u->focus == (u64)find || u->focus == (u64)repl) && u->key == KEY_ESC) { finding = false; u->focus = DOC; u->key = 0; u->again = true; return; }
    int r = ui_search(u, R(14, y + 3, 220, 32), find, sizeof find, "Find");
    if (r == 1) jump(0);
    if (r == 2) jump(u->mods & MOD_SHIFT ? -1 : 1);
    ui_capsule(u, R(242, y + 3, 68, 32));
    if (ui_tool(u, R(242, y + 3, 34, 32), "chevron.up", false, nhit > 0)) jump(-1);
    if (ui_tool(u, R(276, y + 3, 34, 32), "chevron.down", false, nhit > 0)) jump(1);
    look();
    if (!n) s[0] = 0; else if (!nhit) strlcpy(s, "Not found", sizeof s); else if (on_hit()) snprintf(s, sizeof s, "%d of %d", hit_at(MIN(cur, anchor)) + 1, nhit); else snprintf(s, sizeof s, "%d found", nhit);
    g_text_fit(&u->c, F_SMALL, R(318, y + 3, 78, 32), s, T.muted, -1);
    if (u->w >= 740) {
        if (ui_field(u, R(398, y + 4, 146, 30), repl, sizeof repl, "Replace with") == 2) replace_one();
        if (ui_button2(u, R(552, y + 4, 76, 30), "Replace", BTN_NORMAL, nhit > 0)) replace_one();
        if (ui_button2(u, R(634, y + 4, 44, 30), "All", BTN_NORMAL, nhit > 0)) replace_all();
    }
    if (ui_button(u, R(u->w - 68, y + 4, 54, 30), "Done")) finding = false;
}
static void dialogs(struct ui *u) {
    static const char *const ok[] = {"OK"}, *const ask[] = {"Save", "Don't Save", "Cancel"}, *const rev[] = {"Revert", "Cancel"}, *const go[] = {"Go", "Cancel"};
    static char fp[PATH_MAX], q[PATH_MAX + 80];
    static int was;
    bool first = dlg != was;
    if (first) strlcpy(fp, *path ? path : dlg == D_SAVE ? "/home/Documents/Untitled.txt" : "/home/Documents/", sizeof fp);
    was = dlg;
    int d = dlg, r;
    switch (d) {
    case D_ERROR: if (ui_dialog(u, "editor", "That did not work", msg, ok, 1) >= 0) dlg = D_NONE; break;
    case D_UNSAVED:
        snprintf(q, sizeof q, "Do you want to save the changes to “%s”?", label);
        if ((r = ui_dialog(u, "editor", q, "They are lost if you don't save them.", ask, 3)) < 0) break;
        dlg = D_NONE;
        if (r == 1 || (r == 0 && save())) app_quit();
        if (r == 2) closing = false;
        break;
    case D_REVERT:
        if ((r = ui_dialog(u, "editor", "Go back to the saved version?", "All changes since you saved the document last are lost.", rev, 2)) < 0) break;
        dlg = D_NONE;
        if (!r) { strlcpy(fp, path, sizeof fp); load(fp); }
        break;
    case D_OPEN: if ((r = ui_filedialog(u, "Open", fp, sizeof fp, false)) >= 0) dlg = D_NONE; if (r == 1) open_file(fp); break;
    case D_SAVE:
        if ((r = ui_filedialog(u, "Save As", fp, sizeof fp, true)) < 0) break;
        dlg = D_NONE;
        if (r == 1) { strlcpy(path, fp, sizeof path); set_lang(); index_rows(); if (save() && closing) app_quit(); }
        closing = false;
        break;
    case D_LINE:
        if (first) fp[0] = 0;
        if ((r = ui_prompt(u, "Go to line", fp, 12, go, first)) < 0) break;
        dlg = D_NONE;
        if (!r) { int n = CLAMP(atoi(fp), 1, lines), i = 0; while (rw[i].num != n) i++; place(rw[i].at); follow = CENTRE; }
        break;
    }
    if (dlg != was) u->again = true;
}
static void frame(struct ui *u) {
    if (!u->focus) u->focus = DOC;
    menus(u);
    mono = FT(MONO, cell * 1000 / 60);
    int lh = font_get(mono)->height + 4, top = TOOL_H + (finding ? 44 : 0), dg = 2;
    for (int n = lines; n >= 100; n /= 10) dg++;
    int gut = numbers ? dg * cell + 34 : 18;
    struct rect v = R(0, top, u->w, u->h - top - FOOT);
    int c = wrap ? MAX(10, (v.w - gut - 18) / cell) : 0;
    if (c != cols) { int keep = nr ? rw[CLAMP(offy / lh, 0, nr - 1)].at : 0; cols = c; index_rows(); offy = offy ? row_of(keep) * lh : 0; }
    if (u->key && u->focus == DOC) { key(u, MAX(1, v.h / lh - 1)); u->key = u->ch = 0; }
    if (follow) {
        int l = row_of(cur), y = l * lh, x = col_of(rw[l].at, cur) * cell, room = v.w - gut - 30;
        if (follow == CENTRE && (y < offy || y + lh > offy + v.h - 16)) offy = y - v.h / 3;
        if (y < offy) offy = y;
        if (y + lh + 16 > offy + v.h) offy = y + lh + 16 - v.h;
        if (wrap) offx = 0; else if (x < offx) offx = MAX(0, x - 60); else if (x > offx + room) offx = x - room + 60;
        follow = 0;
    }
    if (!wrap && u->mods & MOD_SHIFT && u->wheel) { offx = CLAMP(offx - u->wheel * 40, 0, MAX(0, (wide + 4) * cell - (v.w - gut))); u->wheel = 0; }
    ui_scroll(u, v, nr * lh + 20, &offy);
    bool in = ui_hover(u, v) && u->mx < v.w - 12;
    int ml = CLAMP((u->my - v.y - 7 + offy) / lh, 0, nr - 1), mx = u->mx - gut + offx;
    if (in) u->cursor = CUR_TEXT;
    if (in && u->pressed) {
        u->focus = u->active = DOC;
        cur = at_x(ml, mx);
        if (!(u->mods & MOD_SHIFT)) anchor = cur;
        if (u->dbl) { while (anchor > 0 && wordch(t[prev(anchor)])) anchor = prev(anchor); while (cur < len && wordch(t[cur])) cur = next(cur); } else drag = true;
        want = -1; merge = false; typed = u->now;
    } else if (drag && u->down) {
        if (u->my < v.y || u->my > v.y + v.h) { offy = CLAMP(offy + (u->my < v.y ? -lh / 2 : lh / 2), 0, MAX(0, nr * lh + 20 - v.h)); u->moving = true; }
        cur = at_x(ml, mx);
    }
    if (!u->down) drag = false;
    if (in && u->right) {
        int p = at_x(ml, mx);
        u->focus = DOC;
        if (p < MIN(cur, anchor) || p >= MAX(cur, anchor)) { cur = anchor = p; merge = false; }
        ui_popup_open(u, "text");
    }
    text(u, v, gut, lh);

    int r = u->w - 12 - 34, y = 11;
    if (finding) g_fill(&u->c, R(0, 0, u->w, TOOL_H), T.bg);
    ui_header(u, r - 134, label, dirty() ? "Edited" : NULL);
    if (finding) find_bar(u);
    ui_capsule(u, R(r, y, 34, 34));
    if (ui_tool(u, R(r, y, 34, 34), "search", finding, true)) { if (finding) finding = false; else { find_open(); ui_focus(u, find); ui_select(0, (int)strlen(find)); } u->again = true; }
    r -= 44;
    ui_capsule(u, R(r, y, 34, 34));
    if (ui_tool(u, R(r, y, 34, 34), "textsize", false, true)) ui_popup_open(u, "view");
    r -= 82;
    ui_capsule(u, R(r, y, 72, 34));
    if (ui_tool(u, R(r, y, 36, 34), "undo", false, unpos > 0)) { undo(); u->again = true; }
    if (ui_tool(u, R(r + 36, y, 36, 34), "redo", false, unpos < nun)) { redo(); u->again = true; }

    char s[96];
    int l = row_of(cur), n = l;
    while (!rw[n].num) n--;
    if (cur != anchor) { int k = 0; for (int i = MIN(cur, anchor); i < MAX(cur, anchor); i = next(i)) k++; snprintf(s, sizeof s, "%d characters selected", k); }
    else snprintf(s, sizeof s, "Line %d, Column %d", rw[n].num, col_of(rw[n].at, cur) + 1);
    ui_status(u, R(0, u->h - FOOT, u->w, FOOT), *path ? path : "Not saved yet", s);
    if (ui_click(u, R(u->w - text_w(F_SMALL, s) - 24, u->h - FOOT, 200, FOOT))) dlg = D_LINE;
    dialogs(u);
    if (follow) u->again = true;
}

int main(int argc, char **argv) {
    static struct app a = {.title = "Untitled", .icon = "editor", .w = 780, .h = 560, .min_w = 500, .min_h = 260, .frame = frame, .on_close = on_close, .on_drop = on_drop};
    char v[8];
    if (config_get("editor", v, sizeof v) && strlen(v) == 4) { numbers = v[0] == '1'; wrap = v[1] == '1'; colours = v[2] == '1'; cell = CLAMP(v[3] - 'a', 6, 16); }
    if (!(t = calloc(cap = 4096, 1))) die("out of memory");
    index_rows();
    app_prepare(&a);
    set_title();
    if (argc > 1) load(argv[1]);
    return app_run(&a);
}
