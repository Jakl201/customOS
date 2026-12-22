/* Calculator: a recursive-descent expression evaluator with a basic and a scientific key pad. */
#include <gui.h>

#define KEY 54
#define STEP 62                 /* from key to key */
#define BASIC 272
#define SCI (4 * STEP)
#define TAPE 220
static char expr[160], result[48];
static struct { char expr[160], result[48]; } tape[40];
static int ntape, toff;
static bool fail, fresh, sci, deg, show_tape;
static double ans;
static const char *p;

/* ---- arithmetic ---- */
static double sum(void);
static void ws(void) { while (*p == ' ') p++; }
static bool word(const char *w) { size_t n = strlen(w); if (strncmp(p, w, n)) return false; p += n; return true; }
static double angle(double v) { return deg ? v * PI / 180 : v; }
static double atom(void) {
    ws();
    if (*p == '(') { p++; double v = sum(); ws(); if (*p == ')') p++; else if (*p) fail = true; return v; }
    if (isdigit(*p) || *p == '.') { char *e; double v = strtod(p, &e); if (e == p) { fail = true; return 0; } p = e; return v; }
    if (word("√")) { double v = atom(); if (v < 0) fail = true; return sqrt(v); }
    if (word("π") || word("pi")) return PI;
    if (word("ans")) return ans;
    static const struct { const char *n; double (*f)(double); } fn[] = {{"asin", asin}, {"acos", acos}, {"atan", atan}, {"sin", sin}, {"cos", cos}, {"tan", tan}, {"ln", log}, {"exp", exp}, {"sqrt", sqrt}, {"abs", fabs}};
    for (int i = 0; i < (int)ARRAY_LEN(fn); i++) if (word(fn[i].n)) {
        double v = atom();
        if ((fn[i].f == log && v <= 0) || (fn[i].f == sqrt && v < 0) || ((fn[i].f == asin || fn[i].f == acos) && fabs(v) > 1)) fail = true;
        if (i >= 3 && i <= 5) { double r = fn[i].f(angle(v)); return fabs(r) < 1e-15 ? 0 : r; } /* sin(π) is 0, not 1.2e-16 */
        return i < 3 && deg ? fn[i].f(v) * 180 / PI : fn[i].f(v);
    }
    if (word("log")) { double v = atom(); if (v <= 0) fail = true; return log(v) / log(10); }
    if (*p == 'e') { p++; return exp(1); }
    fail = true;
    return 0;
}
static double unary(void);
static double power(void) {
    double v = atom();
    for (;;) {
        ws();
        if (*p == '!') { p++; if (v < 0 || v > 170 || v != floor(v)) { fail = true; return 0; } double r = 1; for (int i = 2; i <= (int)v; i++) r *= i; v = r; }
        else if (*p == '%') { p++; v /= 100; }
        else if (word("²")) v *= v;
        else break;
    }
    if (*p == '^') { p++; double e = unary(); if ((v < 0 && e != floor(e)) || (v == 0 && e < 0)) fail = true; return pow(v, e); }
    return v;
}
static double unary(void) { ws(); if (*p == '-' || !strncmp(p, "−", 3)) { p += *p == '-' ? 1 : 3; return -unary(); } if (*p == '+') { p++; return unary(); } return power(); }
static double product(void) {
    double v = unary();
    for (;;) {
        ws();
        if (*p == '*' || !strncmp(p, "×", 2)) { p += *p == '*' ? 1 : 2; v *= unary(); }
        else if (*p == '/' || !strncmp(p, "÷", 2)) { p += *p == '/' ? 1 : 2; double d = unary(); if (d == 0) fail = true; v = d ? v / d : 0; }
        else if (*p == '(' || isalpha(*p) || !strncmp(p, "π", 2) || !strncmp(p, "√", 3)) v *= unary(); /* 2π, 3(4+1) */
        else return v;
        if (fail) return 0;
    }
}
static double sum(void) {
    double v = product();
    for (;;) {
        ws();
        if (*p == '+') { p++; v += product(); } else if (*p == '-' || !strncmp(p, "−", 3)) { p += *p == '-' ? 1 : 3; v -= product(); } else return v;
        if (fail) return 0;
    }
}
static bool eval(const char *s, double *v) { p = s; fail = false; *v = sum(); ws(); return !fail && !*p && *v == *v; }

static void show(char *o, size_t cap, double v) { /* up to 12 significant digits, no trailing zeros */
    double a = fabs(v);
    char *q = o;
    if (v < 0) { strlcpy(q, "−", cap); q += 3; cap -= 3; }
    if (a > 1.7e308) { strlcpy(q, "infinity", cap); return; }
    int e = 0;
    bool ex = a && (a >= 1e13 || a < 1e-6);
    if (ex) { while (a >= 10) { a /= 10; e++; } while (a < 1) { a *= 10; e--; } }
    int ip = 1;
    for (double t = a; t >= 10; t /= 10) ip++;
    int dec = a < 1 && a > 0 && !ex ? 13 : MAX(0, 12 - ip);
    double sc = 1;
    for (int i = 0; i < dec; i++) sc *= 10;
    double whole = floor(a), frac = floor((a - whole) * sc + 0.5);
    if (frac >= sc) { whole += 1; frac = 0; }
    if (ex && whole >= 10) { whole /= 10; e++; }
    int n = snprintf(q, cap, "%lu", (unsigned long)whole);
    if (frac > 0) {
        n += snprintf(q + n, cap - (size_t)n, ".%0*lu", dec, (unsigned long)frac);
        while (q[n - 1] == '0') q[--n] = 0;
    }
    if (ex) snprintf(q + n, cap - (size_t)n, "×10^%s%d", e < 0 ? "−" : "", ABS(e));
}
/* The same with thousands separators and air around the operators. */
static void pretty(char *o, size_t cap, const char *s) {
    size_t n = 0;
    bool operand = false, dot = false;
    for (const char *q = s; *q && n + 8 < cap;) {
        if (isdigit(*q)) {
            int left = 0;
            while (!dot && isdigit(q[left])) left++;
            if (!dot) for (; left; left--) { o[n++] = *q++; if (left > 1 && left % 3 == 1 && n + 8 < cap) o[n++] = ','; }
            else o[n++] = *q++;
            operand = true;
            continue;
        }
        const char *b = q;
        u32 c = utf8_next(&q);
        bool op = operand && (c == '+' || c == '-' || c == 0x2212 || c == '*' || c == 0xD7 || c == '/' || c == 0xF7);
        if (op) o[n++] = ' ';
        memcpy(o + n, b, (size_t)(q - b));
        n += (size_t)(q - b);
        if (op) o[n++] = ' ';
        dot = c == '.' || (dot && isdigit((int)c));
        operand = !(op || c == '(' || c == '^');
    }
    o[n] = 0;
}

/* ---- input ---- */
static void clear(void) { expr[0] = result[0] = 0; fresh = false; }
static void enter(void) {
    double v;
    if (!*expr || fresh) return;
    if (!eval(expr, &v)) { strlcpy(result, "Error", sizeof result); return; }
    show(result, sizeof result, v);
    ans = v;
    if (ntape == (int)ARRAY_LEN(tape)) { memmove(tape, tape + 1, sizeof tape - sizeof *tape); ntape--; }
    strlcpy(tape[ntape].expr, expr, sizeof tape->expr);
    strlcpy(tape[ntape++].result, result, sizeof tape->result);
    toff = 1 << 20;
    strlcpy(expr, strchr(result, '^') ? "ans" : result, sizeof expr);
    fresh = true;
}
static bool starts_operand(const char *s) { return isdigit(*s) || *s == '.' || isalpha(*s) || *s == '(' || !strncmp(s, "π", 2) || !strncmp(s, "√", 3); }
static void add(const char *s) {
    if (fresh && starts_operand(s)) expr[0] = 0;
    fresh = false;
    if (!strcmp(result, "Error")) result[0] = 0;
    strlcat(expr, s, sizeof expr);
}
static void back(void) {
    size_t l = fresh ? 0 : strlen(expr);
    if (l && expr[l - 1] == '(') while (l > 1 && isalpha(expr[l - 2])) l--; /* a function goes with its bracket */
    while (l > 0) { l--; if (((u8)expr[l] & 0xC0) != 0x80) break; }
    expr[l] = 0;
    fresh = false;
    result[0] = 0;
}
static void sign(void) { /* of the number typed last */
    size_t l = strlen(expr), i = l;
    char tail[64];
    fresh = false;
    while (i && (isdigit(expr[i - 1]) || expr[i - 1] == '.')) i--;
    if (i == l || l - i >= sizeof tail) { if (!l) add("−"); return; }
    strlcpy(tail, expr + i, sizeof tail);
    if (i >= 4 && !strncmp(expr + i - 4, "(−", 4)) strlcpy(expr + i - 4, tail, sizeof expr - i + 4);
    else if (i == 3 && !strncmp(expr, "−", 3)) strlcpy(expr, tail, sizeof expr);
    else snprintf(expr + i, sizeof expr - i, "%s%s", i ? "(−" : "−", tail);
}
static void copy(void) { const char *s = *result && fresh ? result : expr; char b[200]; size_t n = 0; for (; *s; ) { if (!strncmp(s, "−", 3)) { b[n++] = '-'; s += 3; } else b[n++] = *s++; } clip_set(b, n); }
static void paste(void) { char *q = clip_get(); if (q) { char *nl = strchr(q, '\n'); if (nl) *nl = 0; size_t w = 0; for (char *r = q; *r; r++) if (*r != ',' && *r != ' ') q[w++] = *r; q[w] = 0; add(q); } free(q); }

/* ---- window ---- */
static const struct key { const char *label, *ins; } basic[5][4] = {
    {{":backspace", NULL}, {"AC", NULL}, {"%", "%"}, {":divide", "÷"}}, {{"7", "7"}, {"8", "8"}, {"9", "9"}, {":xmark", "×"}}, {{"4", "4"}, {"5", "5"}, {"6", "6"}, {":minus", "−"}},
    {{"1", "1"}, {"2", "2"}, {"3", "3"}, {":plus", "+"}}, {{"+/−", NULL}, {"0", "0"}, {".", "."}, {":equal", NULL}},
}, more[5][4] = {
    {{"(", "("}, {")", ")"}, {"ans", "ans"}, {"π", "π"}}, {{"sin", "sin("}, {"cos", "cos("}, {"tan", "tan("}, {"e", "e"}}, {{"sin^−1", "asin("}, {"cos^−1", "acos("}, {"tan^−1", "atan("}, {"x!", "!"}},
    {{"x^2", "²"}, {"x^y", "^"}, {":root", "√("}, {"1/x", "1÷("}}, {{"ln", "ln("}, {"log", "log("}, {"e^x", "e^("}, {"|x|", "abs("}},
};
static const char *typed;       /* label of the key that lights up because it was typed */
static u64 typed_at;

static void press(const struct key *k) {
    if (k->ins) add(k->ins);
    else if (!strcmp(k->label, ":backspace")) back();
    else if (!strcmp(k->label, ":equal")) enter();
    else if (*k->label == '+') sign();
    else clear();
}
static void key(struct ui *u, struct rect r, const struct key *k, int kind) { /* 0 digit, 1 function, 2 operator */
    u64 id = ui_id(r);
    bool hit = ui_click(u, r), h = ui_hover(u, r), down = (u->down && u->active == id && h) || (typed && !strcmp(typed, k->label) && u->now - typed_at < 130);
    static const u32 dark[3][3] = {{0x24FFFFFF, 0x34FFFFFF, 0x58FFFFFF}, {0x3CFFFFFF, 0x4CFFFFFF, 0x70FFFFFF}}, light[3][3] = {{0xA0FFFFFF, 0xD0FFFFFF, 0x40000000}, {0x18000000, 0x22000000, 0x44000000}};
    u32 bg = kind == 2 ? (down ? mix(T.accent, 0xFFFFFFFF, 90) : h ? mix(T.accent, 0xFFFFFFFF, 26) : T.accent) : (T.dark ? dark : light)[kind][down ? 2 : h ? 1 : 0], fg = kind == 2 ? T.on_accent : T.text;
    if (typed && u->now - typed_at < 130) u->moving = true;
    if (!T.dark && !kind) g_shadow(&u->c, r, KEY / 2, 5, 1, 34);
    g_round(&u->c, r, KEY / 2, bg);
    const char *l = k->label, *up = strchr(l, '^');
    if (!strcmp(l, "AC") && *expr && !fresh) l = "C";
    if (*l == ':') sym_draw(&u->c, l + 1, (float)r.x + KEY / 2.f, (float)r.y + KEY / 2.f, kind == 2 ? 27 : 22, fg);
    else {
        int f = !l[1] && (isdigit(*l) || *l == '.') ? FT(REGULAR, 230) : FT(MEDIUM, 160), n = up ? (int)(up - l) : (int)strlen(l), w = text_wn(f, l, n), s = FT(MEDIUM, 110), w2 = up ? text_w(s, up + 1) + 1 : 0;
        const struct font *g = font_get(f);
        int x = r.x + (KEY - w - w2) / 2, y = r.y + (KEY + g->cap) / 2 - g->ascent;
        g_text_n(&u->c, f, x, y, l, n, fg);
        if (up) g_text(&u->c, s, x + w + 1, y - 1, up + 1, fg);
    }
    if (hit) press(k);
}
static void keyboard(struct ui *u) {
    static const struct { int ch; const char *label; } map[] = {{'*', ":xmark"}, {'x', ":xmark"}, {'/', ":divide"}, {'-', ":minus"}, {'+', ":plus"}, {'=', ":equal"}, {',', "."}, {'%', "%"}, {'(', "("}, {')', ")"}};
    char c[5];
    if (!u->key || u->mods & (MOD_CTRL | MOD_ALT | MOD_SUPER)) return;
    typed = NULL;
    typed_at = u->now;
    if (u->key == KEY_ENTER || u->key == KEY_KPENTER) typed = ":equal";
    else if (u->key == KEY_BACKSPACE) typed = ":backspace";
    else if (u->key == KEY_ESC || u->key == KEY_DELETE) typed = "AC";
    for (int i = 0; i < (int)ARRAY_LEN(map) && !typed; i++) if (map[i].ch == u->ch) typed = map[i].label;
    c[utf8_put(c, (u32)MAX(u->ch, 0))] = 0;
    for (int i = 0; i < 40; i++) {
        const struct key *k = i < 20 ? &basic[i / 4][i % 4] : &more[(i - 20) / 4][i % 4];
        if (typed ? strcmp(k->label, typed) : strcmp(k->label, c) || !isdigit(*c)) continue;
        typed = k->label;
        press(k);
        return;
    }
    if (u->ch > 32) add(c);     /* letters: functions can be typed */
}
static void resize(void) { char v[4] = {(char)('0' + sci), (char)('0' + show_tape), (char)('0' + deg), 0}; config_set("calculator", v); app_resize(BASIC + (sci ? SCI : 0) + (show_tape ? TAPE : 0), 466); }
static void menus(struct ui *u) {
    ui_menu(u, "File");
    if (ui_command(u, "Close Window", "Ctrl+W", 0)) app_quit();
    ui_menu(u, "Edit");
    if (ui_command(u, "Copy", "Ctrl+C", *expr ? 0 : CMD_OFF)) copy();
    if (ui_command(u, "Paste", "Ctrl+V", 0)) paste();
    ui_separator(u);
    if (ui_command(u, "Clear", "Esc", 0)) clear();
    ui_menu(u, "View");
    if (ui_command(u, "Basic", "Ctrl+1", sci ? 0 : CMD_ON)) { sci = false; resize(); }
    if (ui_command(u, "Scientific", "Ctrl+2", sci ? CMD_ON : 0)) { sci = true; resize(); }
    ui_separator(u);
    if (ui_command(u, "History", "Ctrl+H", show_tape ? CMD_ON : 0)) { show_tape = !show_tape; resize(); }
    if (ui_command(u, "Clear History", NULL, ntape ? 0 : CMD_OFF)) ntape = 0;
    ui_separator(u);
    if (ui_command(u, "Degrees", NULL, deg ? CMD_ON : 0)) { deg = true; resize(); }
    if (ui_command(u, "Radians", NULL, deg ? 0 : CMD_ON)) { deg = false; resize(); }
}
static void number(struct ui *u, struct rect r, const char *s, u32 col) { /* as large as it fits; long input stays visible at its end */
    static const int sizes[] = {420, 360, 300, 240, 190};
    int f = 0;
    for (int i = 0; i < (int)ARRAY_LEN(sizes); i++) { f = FT(REGULAR, sizes[i]); if (text_w(f, s) <= r.w) break; }
    const struct font *g = font_get(f);
    struct rect old = u->c.clip;
    u->c.clip = r_and(old, r);
    g_text(&u->c, f, r.x + r.w - text_w(f, s), r.y + (r.h + g->cap) / 2 - g->ascent, s, col);
    u->c.clip = old;
}
static void frame(struct ui *u) {
    char a[256], b[80];
    double v;
    menus(u);
    keyboard(u);
    int right = MAX(u->w - (show_tape ? TAPE : 0), BASIC), x = right - 16 - 4 * STEP + (STEP - KEY), top = 150;
    ui_glass(u, R(0, 0, u->w, u->h), WIN_RADIUS, GLASS_WINDOW);
    u->grip = top - 8;
    bool err = !strcmp(result, "Error");
    if (err) strlcpy(b, "Error", sizeof b);
    pretty(a, sizeof a, fresh ? result : expr);
    number(u, R(20, 72, right - 40, 58), *a ? a : "0", T.text);
    a[0] = 0;
    if (fresh && ntape) pretty(a, sizeof a, tape[ntape - 1].expr);
    else if (err) strlcpy(a, "This cannot be calculated", sizeof a);
    else if (*expr && eval(expr, &v)) { show(b, sizeof b, v); if (strcmp(b, expr)) { strlcpy(a, "= ", sizeof a); pretty(a + 2, sizeof a - 2, b); } } /* the result so far */
    g_text_fit(&u->c, FT(REGULAR, 150), R(80, 46, right - 100, 24), a, err ? T.danger : T.muted, 1);
    if (sci) g_text_fit(&u->c, F_SMALL, R(20, 46, 60, 24), deg ? "Degrees" : "Radians", T.muted, -1);
    struct rect tr = R(right - 44, 8, 30, 26);
    if (ui_tool(u, tr, "clock", show_tape, true)) { show_tape = !show_tape; resize(); }
    for (int r = 0; r < 5; r++) for (int c = 0; c < 4; c++) {
        key(u, R(x + c * STEP, top + r * STEP, KEY, KEY), &basic[r][c], c == 3 ? 2 : !r ? 1 : 0);
        if (sci && x - SCI + c * STEP > 0) key(u, R(x - SCI + c * STEP, top + r * STEP, KEY, KEY), &more[r][c], 1);
    }
    if (!show_tape || u->w <= right + 40) return;
    struct rect h = R(right, 44, u->w - right - 8, u->h - 56), old = u->c.clip;
    g_fill(&u->c, R(right, 16, 1, u->h - 32), T.line);
    g_text_fit(&u->c, F_BOLD, R(right + 16, 8, 120, 26), "History", T.text, -1);
    ui_scroll(u, h, ntape * 52, &toff);
    u->c.clip = r_and(old, h);
    for (int i = 0; i < ntape; i++) {
        struct rect r = R(h.x + 8, h.y + i * 52 - toff, h.w - 18, 50);
        if (ui_hover(u, r)) g_round(&u->c, r, 10, T.card);
        pretty(a, sizeof a, tape[i].expr);
        g_text_fit(&u->c, F_SMALL, R(r.x + 8, r.y + 5, r.w - 16, 18), a, T.muted, 1);
        pretty(a, sizeof a, tape[i].result);
        g_text_fit(&u->c, F_TITLE, R(r.x + 8, r.y + 23, r.w - 16, 22), a, T.text, 1);
        if (ui_click(u, r) && !strchr(tape[i].result, '^')) add(tape[i].result);
    }
    if (!ntape) g_text_fit(&u->c, F_UI, R(h.x, h.y + h.h / 2 - 20, h.w, 24), "No calculations yet", T.faint, 0);
    u->c.clip = old;
}
int main(void) {
    static struct app a = {.title = "Calculator", .icon = "calculator", .h = 466, .min_w = BASIC, .flags = WIN_FIXED, .frame = frame};
    char v[8];
    if (config_get("calculator", v, sizeof v) && strlen(v) == 3) { sci = v[0] == '1'; show_tape = v[1] == '1'; deg = v[2] == '1'; }
    a.w = BASIC + (sci ? SCI : 0) + (show_tape ? TAPE : 0);
    return app_run(&a);
}
