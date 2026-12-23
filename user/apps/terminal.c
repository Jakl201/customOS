/* Terminal: one shell per tab on a pseudo terminal, ANSI and UTF-8 output, scrollback, selection, search. */
#include <gui.h>

#define MAXCOL 256
#define HIST 3000
#define PAD 12
#define TAB_H 34
enum { A_BOLD = 1, A_INV = 2, A_UL = 4, A_DIM = 8 };
struct cell { u32 cp : 24, attr : 8, fg, bg; };  /* colours: 0 default, 1..256 palette index + 1, otherwise 0xFFrrggbb */
struct term {
    struct cell (*buf)[MAXCOL];
    i64 base;                   /* absolute number of the first line of the screen */
    int cols, rows, cx, cy, view, top, bot, sx, sy, fd;
    struct cell pen, saved;
    bool hide_cursor, priv, news;
    int st, par[16], npar, un, ulen, nosc;
    char u[4], osc[160], title[96];
};
static struct term *tab[8], *t;
static struct app app;
static int cell_w = 8, cell_h, look;    /* look: 0 follows the system, 1 dark, 2 light */
static bool blink = true;
static struct { i64 l0, l1; int c0, c1; bool on, drag; } sel;
static char find[64], out_path[PATH_MAX];
static bool finding, saving;

/* ---- screen ---- */
static struct cell *line(i64 n) { return t->buf[n % HIST]; }
static struct cell *row(int y) { return line(t->base + y); }
static void blank(struct cell *c, int n) { for (int i = 0; i < n; i++) c[i] = (struct cell){' ', 0, 0, t->pen.bg}; }
static void scroll_up(int n) {
    while (n--) {
        if (t->top == 0 && t->bot == t->rows - 1) { t->base++; blank(row(t->rows - 1), MAXCOL); }
        else { for (int y = t->top; y < t->bot; y++) memcpy(row(y), row(y + 1), sizeof *t->buf); blank(row(t->bot), MAXCOL); }
    }
}
static void scroll_down(int n) { while (n--) { for (int y = t->bot; y > t->top; y--) memcpy(row(y), row(y - 1), sizeof *t->buf); blank(row(t->top), MAXCOL); } }
static void newline(void) { if (t->cy == t->bot) scroll_up(1); else if (t->cy < t->rows - 1) t->cy++; }
static void put_cp(u32 cp) {
    if (t->cx >= t->cols) { t->cx = 0; newline(); }
    struct cell c = t->pen;
    c.cp = cp & 0xFFFFFF;
    row(t->cy)[t->cx++] = c;
}
static void reply(const char *s) { write_all(t->fd, s, strlen(s)); }
static void move(int x, int y) { t->cx = CLAMP(x, 0, t->cols - 1); t->cy = CLAMP(y, 0, t->rows - 1); }
static void sgr(void) {
    if (!t->npar) t->par[t->npar++] = 0;
    for (int i = 0; i < t->npar; i++) {
        int p = t->par[i];
        u32 *c = p == 38 ? &t->pen.fg : &t->pen.bg;
        if (!p) t->pen = (struct cell){0};
        else if (p == 1) t->pen.attr |= A_BOLD; else if (p == 2) t->pen.attr |= A_DIM; else if (p == 4) t->pen.attr |= A_UL; else if (p == 7) t->pen.attr |= A_INV;
        else if (p == 22) t->pen.attr &= (u32)~(A_BOLD | A_DIM); else if (p == 24) t->pen.attr &= (u32)~A_UL; else if (p == 27) t->pen.attr &= (u32)~A_INV;
        else if (p >= 30 && p <= 37) t->pen.fg = (u32)p - 29; else if (p == 39) t->pen.fg = 0;
        else if (p >= 40 && p <= 47) t->pen.bg = (u32)p - 39; else if (p == 49) t->pen.bg = 0;
        else if (p >= 90 && p <= 97) t->pen.fg = (u32)p - 81; else if (p >= 100 && p <= 107) t->pen.bg = (u32)p - 91;
        else if ((p == 38 || p == 48) && i + 2 < t->npar && t->par[i + 1] == 5) { *c = (u32)(t->par[i + 2] & 255) + 1; i += 2; }
        else if ((p == 38 || p == 48) && i + 4 < t->npar && t->par[i + 1] == 2) { *c = RGB((u32)(t->par[i + 2] & 255) << 16 | (u32)(t->par[i + 3] & 255) << 8 | (u32)(t->par[i + 4] & 255)); i += 4; }
    }
}
static void csi(char f) {
    int a = t->npar ? t->par[0] : 0, n = MAX(a, 1), cx = t->cx, cy = t->cy, rest = t->cols - cx;
    struct cell *l = row(cy);
    char b[32];
    switch (f) {
    case 'A': move(cx, cy - n); break;
    case 'B': case 'e': move(cx, cy + n); break;
    case 'C': case 'a': move(cx + n, cy); break;
    case 'D': move(cx - n, cy); break;
    case 'E': move(0, cy + n); break;
    case 'F': move(0, cy - n); break;
    case 'G': case '`': move(n - 1, cy); break;
    case 'd': move(cx, n - 1); break;
    case 'H': case 'f': move((t->npar > 1 ? MAX(t->par[1], 1) : 1) - 1, n - 1); break;
    case 'J':
        if (a == 0) { blank(l + cx, MAXCOL - cx); for (int y = cy + 1; y < t->rows; y++) blank(row(y), MAXCOL); }
        else if (a == 1) { for (int y = 0; y < cy; y++) blank(row(y), MAXCOL); blank(l, cx + 1); }
        else for (int y = 0; y < t->rows; y++) blank(row(y), MAXCOL);
        if (a == 3) t->base = 0;
        break;
    case 'K': if (a == 0) blank(l + cx, MAXCOL - cx); else if (a == 1) blank(l, cx + 1); else blank(l, MAXCOL); break;
    case 'L': if (cy >= t->top && cy <= t->bot) { int s = t->top; t->top = cy; scroll_down(MIN(n, t->rows)); t->top = s; } break;
    case 'M':
        if (cy < t->top || cy > t->bot) break;
        for (n = MIN(n, t->bot - cy + 1); n--;) { for (int y = cy; y < t->bot; y++) memcpy(row(y), row(y + 1), sizeof *t->buf); blank(row(t->bot), MAXCOL); }
        break;
    case 'P': n = MIN(n, rest); memmove(l + cx, l + cx + n, (size_t)(rest - n) * sizeof *l); blank(l + t->cols - n, n); break;
    case '@': n = MIN(n, rest); memmove(l + cx + n, l + cx, (size_t)(rest - n) * sizeof *l); blank(l + cx, n); break;
    case 'X': blank(l + cx, MIN(n, rest)); break;
    case 'S': scroll_up(MIN(n, t->rows)); break;
    case 'T': scroll_down(MIN(n, t->rows)); break;
    case 'r': t->top = CLAMP(n - 1, 0, t->rows - 1); t->bot = t->npar > 1 && t->par[1] ? CLAMP(t->par[1] - 1, t->top, t->rows - 1) : t->rows - 1; move(0, 0); break;
    case 's': t->sx = cx; t->sy = cy; break;
    case 'u': move(t->sx, t->sy); break;
    case 'n': if (a == 6) { snprintf(b, sizeof b, "\033[%d;%dR", cy + 1, cx + 1); reply(b); } break;
    case 'c': reply("\033[?1;2c"); break;
    case 'h': case 'l': if (t->priv && a == 25) t->hide_cursor = f == 'l'; break;
    case 'm': sgr(); break;
    }
}
static void show_title(void) {
    static char s[112];
    snprintf(s, sizeof s, "Terminal — %s", t->title);
    app_title(s);
}
static void feed(const u8 *s, size_t n) {
    enum { TEXT, ESC, CSI, OSC, OSC_END, SKIP };
    for (size_t i = 0; i < n; i++) {
        u8 c = s[i];
        switch (t->st) {
        case ESC:
            t->st = TEXT;
            if (c == '[') { t->st = CSI; t->npar = 0; t->priv = false; }
            else if (c == ']') { t->st = OSC; t->nosc = 0; }
            else if (c == '(' || c == ')') t->st = SKIP;
            else if (c == '7') { t->sx = t->cx; t->sy = t->cy; t->saved = t->pen; }
            else if (c == '8') { move(t->sx, t->sy); t->pen = t->saved; }
            else if (c == 'M') { if (t->cy == t->top) scroll_down(1); else if (t->cy) t->cy--; }
            else if (c == 'c') { t->pen = (struct cell){0}; t->hide_cursor = false; t->top = 0; t->bot = t->rows - 1; for (int y = 0; y < t->rows; y++) blank(row(y), MAXCOL); move(0, 0); }
            continue;
        case SKIP: t->st = TEXT; continue;
        case CSI:
            if (isdigit(c)) { if (!t->npar) t->par[t->npar++] = 0; t->par[t->npar - 1] = MIN(t->par[t->npar - 1] * 10 + c - '0', 9999); }
            else if (c == ';') { if (!t->npar) t->par[t->npar++] = 0; if (t->npar < 16) t->par[t->npar++] = 0; }
            else if (c == '?') t->priv = true;
            else if (c >= 0x40) { t->st = TEXT; csi((char)c); }
            continue;
        case OSC:
            if (c != 7 && c != 27) { if (t->nosc < (int)sizeof t->osc - 1) t->osc[t->nosc++] = (char)c; continue; }
            t->osc[t->nosc] = 0;
            if ((t->osc[0] == '0' || t->osc[0] == '2') && t->osc[1] == ';') { strlcpy(t->title, t->osc + 2, sizeof t->title); show_title(); }
            t->st = c == 27 ? OSC_END : TEXT;
            continue;
        case OSC_END: t->st = TEXT; continue;
        }
        if (t->un) { /* inside a UTF-8 sequence */
            t->u[t->un++] = (char)c;
            if (t->un == t->ulen) { char b[5] = {0}; memcpy(b, t->u, (size_t)t->un); const char *p = b; t->un = 0; put_cp(utf8_next(&p)); }
        } else if (c == 27) t->st = ESC;
        else if (c == '\n' || c == 11 || c == 12) newline();
        else if (c == '\r') t->cx = 0;
        else if (c == '\b') { if (t->cx > 0) t->cx--; }
        else if (c == '\t') t->cx = MIN((t->cx | 7) + 1, t->cols - 1);
        else if (c >= 0xC0) { t->ulen = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2; t->u[0] = (char)c; t->un = 1; }
        else if (c >= 32 && c != 127) put_cp(c);
    }
}

/* ---- tabs ---- */
static void switch_to(int i) { t = tab[i]; t->news = false; sel.on = sel.drag = false; show_title(); app_redraw(); }
static int index_of(const struct term *x) { for (int i = 0; i < app.nfds; i++) if (tab[i] == x) return i; return 0; }
static bool open_tab(const char *run) {
    int fd[2];
    if (app.nfds == (int)ARRAY_LEN(tab)) return false;
    struct term *n = calloc(1, sizeof *n);
    if (!n || !(n->buf = mmap(sizeof *n->buf * HIST)) || SC(openpty, fd) < 0) return false;
    n->fd = fd[0];
    strlcpy(n->title, "~", sizeof n->title);
    ttyctl(n->fd, TTY_SETSIZE, 90 << 16 | 28);
    char *sh[] = {"/bin/sh", NULL};
    int io[3] = {fd[1], fd[1], fd[1]}, pid = spawn("/bin/sh", sh, io, SPAWN_FOREGROUND);
    close(fd[1]);
    if (pid < 0) { close(fd[0]); return false; }
    tab[app.nfds] = n;
    app.fds[app.nfds++] = n->fd;
    t = n;
    if (run) { reply(run); reply("\r"); }
    return true;
}
static void close_tab(int i) { /* the shell notices that its terminal is gone */
    struct term *x = tab[i];
    close(x->fd);
    munmap(x->buf, sizeof *x->buf * HIST);
    free(x);
    app.nfds--;
    for (int k = i; k < app.nfds; k++) { tab[k] = tab[k + 1]; app.fds[k] = app.fds[k + 1]; }
    if (!app.nfds) { t = NULL; app_quit(); return; }
    if (x == t) switch_to(MIN(i, app.nfds - 1));
}
static void on_output(int fd) {
    static u8 b[32768];
    u64 end = clock_ns() + 8000000;
    struct term *front = t;
    int i = 0;
    while (i < app.nfds && tab[i]->fd != fd) i++;
    if (i == app.nfds) return;
    t = tab[i];
    for (;;) { /* as much as fits into one frame */
        ssize_t n = read(fd, b, sizeof b);
        if (n <= 0) { t = front; if (n != -EAGAIN) close_tab(i); app_redraw(); return; }
        feed(b, (size_t)n);
        struct pollfd p = {fd, POLLIN, 0};
        if (clock_ns() > end || poll(&p, 1, 0) != 1 || !(p.revents & POLLIN)) break;
    }
    if (t == front) { t->view = 0; blink = true; } else t->news = true;
    t = front;
    app_redraw();
}
static void resize(int c, int r) {
    if (c == t->cols && r == t->rows) return;
    if (t->rows && r < t->rows && t->cy >= r) { t->base += t->cy - r + 1; t->cy = r - 1; } /* keep the line with the cursor */
    else if (r > t->rows && t->rows) { int g = (int)MIN(t->base, r - t->rows); t->base -= g; t->cy += g; }
    t->cols = c; t->rows = r; t->top = 0; t->bot = r - 1;
    u32 bg = t->pen.bg;
    t->pen.bg = 0;
    for (int y = t->cy + 1; y < r; y++) blank(row(y), MAXCOL);
    if (!t->base && !t->cy && !t->cx) blank(row(0), MAXCOL);
    t->pen.bg = bg;
    t->cx = MIN(t->cx, c - 1);
    ttyctl(t->fd, TTY_SETSIZE, (u64)c << 16 | (u64)r);
}

/* ---- text in and out ---- */
static void range(i64 *a, int *ca, i64 *b, int *cb) {
    *a = sel.l0; *b = sel.l1; *ca = sel.c0; *cb = sel.c1;
    if (*a > *b || (*a == *b && *ca > *cb)) { *a = sel.l1; *b = sel.l0; *ca = sel.c1; *cb = sel.c0; }
}
static char *text_of(i64 a, int ca, i64 b, int cb, size_t *len) {
    char *o = malloc((size_t)(b - a + 1) * (MAXCOL * 4 + 1) + 1);
    size_t n = 0;
    for (i64 l = a; o && l <= b; l++) {
        int s = l == a ? ca : 0, e = l == b ? cb : t->cols;
        struct cell *c = line(l);
        while (e > s && c[e - 1].cp <= ' ') e--;
        for (int x = s; x < e; x++) n += (size_t)utf8_put(o + n, c[x].cp ? c[x].cp : ' ');
        if (l != b) o[n++] = '\n';
    }
    if (o) o[n] = 0;
    *len = n;
    return o;
}
static i64 oldest(void) { return MAX(0, t->base + t->rows - HIST + 1); }
static void copy(void) {
    i64 a, b;
    int ca, cb;
    size_t n;
    range(&a, &ca, &b, &cb);
    char *s = text_of(a, ca, b, cb, &n);
    if (s) clip_set(s, n);
    free(s);
}
static void paste(void) {
    char *c = clip_get();
    if (c) { for (char *p = c; *p; p++) if (*p == '\n') *p = '\r'; write_all(t->fd, c, strlen(c)); }
    free(c);
}
static void clear_all(void) {
    sel.on = false;
    struct cell keep[MAXCOL];
    memcpy(keep, row(t->cy), sizeof keep);
    t->base = 0; t->cy = t->view = 0;
    for (int y = 0; y < t->rows; y++) blank(row(y), MAXCOL);
    memcpy(row(0), keep, sizeof keep); /* the prompt stays */
}
static void drop(const char *paths) { /* file names are typed, with quotes where needed */
    char p[PATH_MAX];
    while (next_path(&paths, p, sizeof p)) { bool q = strpbrk(p, " \t'\"&;|<>*?$()") != NULL; if (q) reply("\""); reply(p); reply(q ? "\" " : " "); }
}
static void key(struct ui *u) {
    static const struct { int k; const char *s; } map[] = {
        {KEY_UP, "\033[A"}, {KEY_DOWN, "\033[B"}, {KEY_RIGHT, "\033[C"}, {KEY_LEFT, "\033[D"}, {KEY_HOME, "\033[H"}, {KEY_END, "\033[F"},
        {KEY_DELETE, "\033[3~"}, {KEY_INSERT, "\033[2~"}, {KEY_BACKSPACE, "\177"}, {KEY_ENTER, "\r"}, {KEY_KPENTER, "\r"}, {KEY_TAB, "\t"}, {KEY_ESC, "\033"},
    };
    bool ct = u->mods & MOD_CTRL, sh = u->mods & MOD_SHIFT;
    if (u->key == KEY_PGUP || u->key == KEY_PGDN) { t->view = CLAMP(t->view + (u->key == KEY_PGUP ? t->rows - 1 : 1 - t->rows), 0, (int)(t->base - oldest())); return; }
    if (sh && u->key == KEY_INSERT) { paste(); return; }
    if (ct && u->key == KEY_TAB) { switch_to((index_of(t) + (sh ? app.nfds - 1 : 1)) % app.nfds); return; }
    t->view = 0;
    sel.on = false;
    blink = true;
    for (u32 i = 0; i < ARRAY_LEN(map); i++) if (map[i].k == u->key) { reply(map[i].s); return; }
    if (ct && u->ch >= 'a' && u->ch <= 'z') { char c = (char)(u->ch - 'a' + 1); write(t->fd, &c, 1); }
    else if (u->ch >= 32 && !ct) { char b[5]; b[utf8_put(b, (u32)u->ch)] = 0; reply(b); }
}

/* ---- drawing ---- */
static bool light(void) { return look == 2 || (!look && !T.dark); }
static u32 palette(u32 i) {
    static const u32 c[2][16] = {
        {0x5A6070, 0xFF7A72, 0x7BD88F, 0xF2C76E, 0x74A7FF, 0xC99BFF, 0x6FD6E5, 0xDDE1EA, 0x8A90A0, 0xFF9A94, 0x9DEBAF, 0xFFDD92, 0x9CC2FF, 0xDDBBFF, 0x98EAF5, 0xFFFFFF},
        {0x2B2E36, 0xC9372C, 0x23863A, 0xA06A00, 0x1F63D8, 0x9540C9, 0x0B7C93, 0x8A8F9B, 0x5C616D, 0xE5484D, 0x2EA04F, 0xC28100, 0x3B82F6, 0xAF5AE0, 0x0FA3BF, 0xB9BDC7},
    };
    static const u8 lv[6] = {0, 95, 135, 175, 215, 255};
    if (i < 16) return RGB(c[light()][i]);
    if (i >= 232) { u32 g = 8 + (i - 232) * 10; return RGB(g << 16 | g << 8 | g); }
    i -= 16;
    return RGB((u32)lv[i / 36] << 16 | (u32)lv[i / 6 % 6] << 8 | lv[i % 6]);
}
static u32 colour(u32 c, u32 def) { return !c ? def : c <= 256 ? palette(c - 1) : c; }

/* Lines and blocks are drawn here, so neighbouring cells join without gaps. Four digits per character from U+2500:
 * up, right, down, left; 0 nothing, 1 light, 2 heavy, 3 double. */
static const char arms[] =
    "0101020210102020010102021010202001010202101020200110021001200220"
    "0011001200210022110012002100220010011002200120021110121021101120"
    "2120221012202220101110122011102120212012102220220111011202110212"
    "0121012202210222110111021201120221012102220122021111111212111212"
    "2111112121212112221111221221221212222122222122220101020210102020"
    "0303303003100130033000130031003313003100330010033001300313103130"
    "3330101330313033031301310333130331013303131331313333011000111001"
    "1100000000000000000110000100001000022000020000200201102001022010";
static bool box(struct canvas *c, struct rect r, u32 cp, u32 col) {
    int w = r.w, h = r.h, x = r.x, y = r.y, th = MAX(1, w / 8);
    if (cp >= 0x2500 && cp < 0x2580) {
        const char *a = arms + (cp - 0x2500) * 4;
        int mx = x + w / 2, my = y + h / 2;
        if (cp >= 0x256D && cp <= 0x2570) { /* rounded corners */
            bool right = cp == 0x256D || cp == 0x2570, down = cp <= 0x256E;
            float X = (float)mx + (float)th / 2, Y = (float)my + (float)th / 2, ex = (float)(right ? x + w : x), ey = (float)(down ? y + h : y), k = (float)w / 2;
            struct paint p = solid(col);
            struct rect old = c->clip;
            c->clip = r_and(old, r);
            path_new(0, 0, 1, 1);
            path_move(ex + (right ? 2 : -2), Y); path_line(X + (right ? k : -k), Y); path_quad(X, Y, X, Y + (down ? k : -k)); path_line(X, ey + (down ? 2 : -2));
            g_stroke(c, (float)th, &p);
            c->clip = old;
            return true;
        }
        if (cp >= 0x2571 && cp <= 0x2573) {
            if (cp != 0x2572) g_line(c, (float)x, (float)(y + h), (float)(x + w), (float)y, (float)th * 1.2f, col);
            if (cp != 0x2571) g_line(c, (float)x, (float)y, (float)(x + w), (float)(y + h), (float)th * 1.2f, col);
            return true;
        }
        int d = th + 1, up = a[0] - '0', ri = a[1] - '0', dn = a[2] - '0', le = a[3] - '0';
        for (int dir = 0; dir < 4; dir++) {
            int k = a[dir] - '0', t2 = k == 2 ? th * 2 + 1 : th;
            bool horiz = dir & 1, far = dir == 1 || dir == 2; /* towards larger coordinates */
            if (!k) continue;
            for (int s = k == 3 ? -1 : 0; s <= (k == 3 ? 1 : 0); s += 2) {
                int side = horiz ? (s < 0 ? up : dn) : (s < 0 ? le : ri), other = horiz ? (s < 0 ? dn : up) : (s < 0 ? ri : le);
                int gap = !s ? (MAX(horiz ? up : le, horiz ? dn : ri) == 3 ? d : 0) : side == 3 ? d : other == 3 ? -d : 0;
                if (!s && gap && a[(dir + 2) & 3] != '0') gap = 0; /* a single line passes through */
                int off = s * d - (t2 - th) / 2;
                if (horiz) { int x0 = far ? mx + gap : x, x1 = far ? x + w : mx - gap + th; g_fill(c, R(x0, my + off, x1 - x0, t2), col); }
                else { int y0 = far ? my + gap : y, y1 = far ? y + h : my - gap + th; g_fill(c, R(mx + off, y0, t2, y1 - y0), col); }
                if (!s) break;
            }
        }
        return true;
    }
    if (cp < 0x2580 || cp > 0x259F) return false;
    int hw = w / 2, hh = h / 2;
    static const u8 quad[] = {4, 8, 1, 13, 9, 7, 11, 2, 6, 14}; /* from U+2596: 1 upper left, 2 upper right, 4 lower left, 8 lower right */
    if (cp == 0x2580) g_fill(c, R(x, y, w, hh), col);
    else if (cp <= 0x2588) { int k = (int)(cp - 0x2580) * h / 8; g_fill(c, R(x, y + h - k, w, k), col); }
    else if (cp <= 0x258F) g_fill(c, R(x, y, MAX(1, (int)(0x2590 - cp) * w / 8), h), col);
    else if (cp == 0x2590) g_fill(c, R(x + hw, y, w - hw, h), col);
    else if (cp <= 0x2593) g_fill(c, r, ALPHA(col, (cp - 0x2590) * 64));
    else if (cp == 0x2594) g_fill(c, R(x, y, w, MAX(1, h / 8)), col);
    else if (cp == 0x2595) g_fill(c, R(x + w - MAX(1, w / 8), y, MAX(1, w / 8), h), col);
    else {
        int q = quad[cp - 0x2596];
        if (q & 1) g_fill(c, R(x, y, hw, hh), col);
        if (q & 2) g_fill(c, R(x + hw, y, w - hw, hh), col);
        if (q & 4) g_fill(c, R(x, y + hh, hw, h - hh), col);
        if (q & 8) g_fill(c, R(x + hw, y + hh, w - hw, h - hh), col);
    }
    return true;
}

/* ---- search ---- */
static int needle(u32 *q) { int n = 0; for (const char *p = find; *p && n < 60;) { u32 c = utf8_next(&p); q[n++] = c < 128 ? (u32)tolower((int)c) : c; } return n; }
static bool found_at(const struct cell *l, int x, const u32 *q, int n) {
    if (!n || x + n > t->cols) return false;
    for (int i = 0; i < n; i++) { u32 c = l[x + i].cp; if ((c < 128 ? (u32)tolower((int)c) : c) != q[i]) return false; }
    return true;
}
static void find_next(int dir) { /* scrolls to the next line above or below with a match */
    u32 q[64];
    int n = needle(q);
    i64 from = t->base - t->view + t->rows / 2;
    for (i64 l = from + dir; n && l >= oldest() && l < t->base + t->rows; l += dir) for (int x = 0; x < t->cols; x++) if (found_at(line(l), x, q, n)) {
        t->view = (int)CLAMP(t->base - (l - t->rows / 2), 0, t->base - oldest());
        return;
    }
}

/* ---- window ---- */
static void save_text(void) {
    size_t n;
    char *s = text_of(oldest(), 0, t->base + t->rows - 1, t->cols, &n);
    while (s && n && s[n - 1] == '\n') n--;
    if (s) { s[n++] = '\n'; int e = write_file(out_path, s, n); if (e) notify("The text was not saved", error_text(e)); }
    free(s);
}
static void set_look(int k) { char v[2] = {(char)('0' + k), 0}; look = k; config_set("terminal", v); }
static void menus(struct ui *u) {
    int has = sel.on ? 0 : CMD_OFF;
    ui_menu(u, "File");
    if (ui_command(u, "New Window", "Ctrl+Shift+N", 0)) spawn_simple("/apps/terminal", NULL);
    if (ui_command(u, "New Tab", "Ctrl+Shift+T", app.nfds < (int)ARRAY_LEN(tab) ? 0 : CMD_OFF)) { open_tab(NULL); switch_to(app.nfds - 1); }
    ui_separator(u);
    if (ui_command(u, "Save Text As…", "Ctrl+Shift+S", 0)) { saving = true; strlcpy(out_path, "/home/Documents/Terminal.txt", sizeof out_path); }
    ui_separator(u);
    if (ui_command(u, "Close Tab", "Ctrl+Shift+W", 0)) { close_tab(index_of(t)); if (!t) return; }
    ui_menu(u, "Edit");
    if (ui_command(u, "Copy", "Ctrl+Shift+C", has)) copy();
    if (ui_command(u, "Paste", "Ctrl+Shift+V", 0)) paste();
    if (ui_command(u, "Select All", "Ctrl+Shift+A", 0)) { sel.l0 = oldest(); sel.c0 = 0; sel.l1 = t->base + t->cy; sel.c1 = t->cols; sel.on = true; }
    ui_separator(u);
    if (ui_command(u, "Find…", "Ctrl+Shift+F", 0)) { finding = true; ui_focus(u, find); }
    ui_menu(u, "View");
    if (ui_command(u, "Bigger Text", "Ctrl++", cell_w < 16 ? 0 : CMD_OFF)) cell_w++;
    if (ui_command(u, "Smaller Text", "Ctrl+-", cell_w > 6 ? 0 : CMD_OFF)) cell_w--;
    if (ui_command(u, "Default Size", "Ctrl+0", 0)) cell_w = 8;
    ui_separator(u);
    if (ui_command(u, "Match System Appearance", NULL, look == 0 ? CMD_ON : 0)) set_look(0);
    if (ui_command(u, "Dark", NULL, look == 1 ? CMD_ON : 0)) set_look(1);
    if (ui_command(u, "Light", NULL, look == 2 ? CMD_ON : 0)) set_look(2);
    ui_menu(u, "Shell");
    if (ui_command(u, "Clear", "Ctrl+Shift+K", 0)) clear_all();
    if (ui_command(u, "System Information", NULL, 0)) reply("fastfetch\r");
    ui_separator(u);
    if (ui_command(u, "Interrupt Program", "Ctrl+C", 0)) reply("\003");
    if (ui_command(u, "Send End of File", "Ctrl+D", 0)) reply("\004");
    if (ui_popup(u, "text")) {
        if (ui_command(u, "Copy", NULL, has)) copy();
        if (ui_command(u, "Paste", NULL, 0)) paste();
        ui_separator(u);
        if (ui_command(u, "New Tab", NULL, app.nfds < (int)ARRAY_LEN(tab) ? 0 : CMD_OFF)) { open_tab(NULL); switch_to(app.nfds - 1); }
        if (ui_command(u, "Clear", NULL, 0)) clear_all();
        ui_popup_end(u);
    }
}
static void tabs(struct ui *u, u32 text, u32 muted) {
    int n = app.nfds, w = (u->w - 20) / n;
    for (int i = 0; i < n; i++) {
        struct rect r = R(10 + i * w, TITLE_H - 2, w - 4, TAB_H - 6), x = R(r.x + 7, r.y + 5, 18, 18);
        bool hot = ui_hover(u, r), on = tab[i] == t;
        if (on || hot) g_round(&u->c, r, r.h / 2, on ? (light() ? 0x1A000000 : 0x2CFFFFFF) : (light() ? 0x0C000000 : 0x14FFFFFF));
        g_text_fit(&u->c, on ? F_MED : F_UI, R(r.x + 28, r.y, r.w - 56, r.h), tab[i]->title, on ? text : muted, 0);
        if (tab[i]->news && !hot) g_disc(&u->c, (float)x.x + 9, (float)x.y + 9, 3, T.accent);
        if (hot) { if (ui_hover(u, x)) g_disc(&u->c, (float)x.x + 9, (float)x.y + 9, 9, light() ? 0x18000000 : 0x28FFFFFF); sym_draw(&u->c, "xmark", (float)x.x + 9, (float)x.y + 9, 12, muted); }
        if (hot && ui_click(u, x)) { close_tab(i); u->again = true; return; }
        if (ui_click(u, r) && !on) { switch_to(i); u->again = true; }
    }
}
static void frame(struct ui *u) {
    menus(u);
    if (!t) return;
    int size = cell_w * 1000 / 60, font = FT(MONO, size), bold = FT(MONOBOLD, size), head = TITLE_H + (app.nfds > 1 ? TAB_H : 0);
    cell_h = font_get(font)->height + 1;
    bool li = light();
    u32 fg = li ? 0xFF1D1F24 : 0xFFE6E9F0, muted = li ? 0x90000000 : 0x90FFFFFF;
    ui_glass(u, R(0, 0, u->w, u->h), WIN_RADIUS, li == !T.dark ? GLASS_WINDOW : li ? GLASS_SIDEBAR : GLASS_DARK);
    if (li == T.dark) g_fill(&u->c, R(0, 0, u->w, u->h), li ? 0xD8F6F7FA : 0x90101217);
    resize(CLAMP((u->w - 2 * PAD) / cell_w, 10, MAXCOL), CLAMP((u->h - head - PAD + 4) / cell_h, 2, 400));
    if (finding && u->focus == (u64)find && u->key == KEY_ESC) { finding = false; find[0] = 0; u->focus = 0; u->key = 0; }
    if (u->key && !u->focus) key(u);
    if (!t) return;
    int maxv = (int)(t->base - oldest()), off = (maxv - CLAMP(t->view, 0, maxv)) * cell_h;
    struct rect v = R(0, head, u->w, u->h - head);
    if (u->wheel && ui_hover(u, v)) off -= u->wheel * 3 * cell_h;
    int wheel = u->wheel;
    u->wheel = 0;
    ui_scroll(u, R(v.x, v.y, v.w - 1, v.h - 8), (maxv + t->rows) * cell_h + (v.h - 8 - t->rows * cell_h), &off);
    u->wheel = wheel;
    t->view = CLAMP(maxv - (off + cell_h / 2) / cell_h, 0, maxv);
    i64 first = t->base - t->view;

    bool in = ui_hover(u, R(0, head, u->w - 12, v.h));
    struct rect fb = R(u->w - 312, head + 4, 300, 34);
    if (finding && r_has(fb, u->mx, u->my)) in = false;
    int mc = CLAMP((u->mx - PAD + cell_w / 2) / cell_w, 0, t->cols);
    i64 ml = first + CLAMP((u->my - head) / cell_h, 0, t->rows - 1);
    if (in && u->pressed) {
        u->focus = 0;
        u->active = 1;
        if (u->mods & MOD_SHIFT && sel.on) { sel.l1 = ml; sel.c1 = mc; sel.drag = true; }
        else if (u->dbl) { /* a word */
            struct cell *l = line(ml);
            int a = CLAMP((u->mx - PAD) / cell_w, 0, t->cols - 1), b = a;
            while (a > 0 && l[a - 1].cp > ' ') a--;
            while (b < t->cols && l[b].cp > ' ') b++;
            sel.l0 = sel.l1 = ml; sel.c0 = a; sel.c1 = b; sel.on = b > a; sel.drag = false;
        } else { sel.l0 = sel.l1 = ml; sel.c0 = sel.c1 = mc; sel.drag = true; sel.on = false; }
    } else if (sel.drag && u->down) {
        sel.l1 = ml; sel.c1 = mc; sel.on = sel.l0 != ml || sel.c0 != mc;
        if (u->my < head || u->my > u->h - 4) { t->view = CLAMP(t->view + (u->my < head ? 1 : -1), 0, maxv); u->moving = true; }
    }
    if (u->released) sel.drag = false;
    if (in) u->cursor = CUR_TEXT;
    if (in && u->right) ui_popup_open(u, "text");

    i64 a, b;
    int ca, cb;
    u32 q[64];
    int nq = finding ? needle(q) : 0;
    range(&a, &ca, &b, &cb);
    struct rect old = u->c.clip;
    u->c.clip = R(0, head, u->w, u->h - head);
    for (int y = 0; y < t->rows; y++) {
        i64 n = first + y;
        struct cell *l = line(n);
        for (int x = 0, mark = 0; x < t->cols; x++) {
            struct cell c = l[x];
            struct rect r = R(PAD + x * cell_w, head + y * cell_h, cell_w, cell_h);
            u32 f = colour(c.fg, fg), g = colour(c.bg, 0);
            if (c.attr & A_INV) { u32 s = f; f = g ? g : li ? 0xFFFFFFFF : 0xFF16181D; g = s; }
            if (c.attr & A_DIM) f = ALPHA(f, 150);
            if (found_at(l, x, q, nq)) mark = nq;
            if (g) g_fill(&u->c, r, g);
            if (mark > 0) { g_fill(&u->c, r, 0xFFF5C542); f = 0xFF1D1F24; mark--; }
            if (sel.on && (n > a || (n == a && x >= ca)) && (n < b || (n == b && x < cb))) g_fill(&u->c, r, T.select);
            if (!t->view && !t->hide_cursor && y == t->cy && x == MIN(t->cx, t->cols - 1)) {
                if (!u->focused || u->focus) g_round_border(&u->c, r, 2, T.accent);
                else if (blink) { g_round(&u->c, r, 2, T.accent); f = T.on_accent; }
            }
            if (c.cp > ' ' && !box(&u->c, r, c.cp, f)) g_glyph(&u->c, c.attr & A_BOLD ? bold : font, r.x, r.y, c.cp, f);
            if (c.attr & A_UL) g_fill(&u->c, R(r.x, r.y + cell_h - 2, cell_w, 1), f);
        }
        if (g_readout) { /* the line as text */
            char s[MAXCOL * 4 + 4];
            int k = 0, end = 0;
            for (int x = 0; x < t->cols; x++) { k += utf8_put(s + k, MAX(l[x].cp, ' ')); if (l[x].cp > ' ') end = k; }
            g_note(&u->c, R(PAD, head + y * cell_h, t->cols * cell_w, cell_h), s, end);
        }
    }
    u->c.clip = old;
    char s[128];
    snprintf(s, sizeof s, "%s — %d×%d", t->title, t->cols, t->rows);
    g_text_fit(&u->c, F_BOLD, R(90, 0, u->w - 180, TITLE_H), s, u->focused ? fg : muted, 0);
    if (app.nfds > 1) tabs(u, fg, muted);
    if (!t) return;
    if (finding) {
        int e = ui_search(u, R(fb.x, fb.y, 220, 34), find, sizeof find, "Find");
        ui_capsule(u, R(fb.x + 228, fb.y, 72, 34));
        if (ui_tool(u, R(fb.x + 228, fb.y, 36, 34), "chevron.up", false, *find) || e == 2) find_next(-1);
        if (ui_tool(u, R(fb.x + 264, fb.y, 36, 34), "chevron.down", false, *find)) find_next(1);
        if (e == 1) t->view = 0;
        if (e) u->again = true;
    }
    if (saving) { int r = ui_filedialog(u, "Save Text", out_path, sizeof out_path, true); if (r == 1) save_text(); if (r >= 0) saving = false; }
}
static void tick(void) { blink = !blink; app_redraw(); }

int main(int argc, char **argv) {
    char v[4];
    struct stat st;
    if (config_get("terminal", v, sizeof v)) look = CLAMP(v[0] - '0', 0, 2);
    cell_h = font_get(F_MONO)->height + 1;
    app = (struct app){.title = "Terminal", .icon = "terminal", .w = 90 * 8 + 2 * PAD, .h = 28 * cell_h + TITLE_H + PAD - 4, .min_w = 300, .min_h = 140, .frame = frame, .tick = tick, .tick_ms = 530, .on_fd = on_output, .on_drop = drop};
    app_prepare(&app);
    if (getcwd(find, sizeof find) < 0 || !strcmp(find, "/")) chdir("/home"); /* started from the dock */
    find[0] = 0;
    if (argc > 2 && !strcmp(argv[1], "-e")) argv[1] = argv[2]; /* a command, whatever it is called */
    else if (argc > 1 && !stat(argv[1], &st) && st.type == FT_DIR) { chdir(argv[1]); argc = 1; }
    if (!open_tab(argc > 1 ? argv[1] : NULL)) die("terminal: cannot start the shell");
    return app_run(&app);
}
