/* Characters become tokens. Texts of sources stay in memory, tokens point into them. */
#include "xcc.h"

int warnings;
struct token *t;
static struct name *table[4096];
static struct source *sources;

void *zalloc(size_t n) { void *p = calloc(1, n); if (!p) die("xcc: not enough memory"); return p; }
struct name *name_of(const char *s, int len) {
    u32 h = 2166136261u;
    for (int i = 0; i < len; i++) h = (h ^ (u8)s[i]) * 16777619u;
    struct name **b = &table[h % ARRAY_LEN(table)];
    for (struct name *n = *b; n; n = n->next) if (n->len == len && !memcmp(n->s, s, (size_t)len)) return n;
    struct name *n = zalloc(sizeof *n);
    n->s = zalloc((size_t)len + 1);
    memcpy(n->s, s, (size_t)len);
    n->len = len;
    n->next = *b;
    return *b = n;
}
char *text_of(const struct token *k) { char *s = zalloc((size_t)k->len + 1); memcpy(s, k->loc, (size_t)k->len); return s; }

/* ---- messages: PATH:LINE:COLUMN: error: TEXT, then the line itself ---- */
static void say(const struct token *at, const char *what, const char *fmt, va_list ap) {
    char b[300];
    vsnprintf(b, sizeof b, fmt, ap);
    flush();
    if (!at || !at->src) { fdprintf(2, "%s: %s\n", what, b); return; }
    const char *l = at->loc, *text = at->src->text;
    bool inside = l >= text && l <= text + strlen(text);
    while (inside && l > text && l[-1] != '\n') l--;
    fdprintf(2, "%s:%d:%d: %s: %s\n", at->src->path, at->line, inside ? (int)(at->loc - l) + 1 : 1, what, b);
    if (!inside) return;
    int n = 0;
    while (l[n] && l[n] != '\n' && n < 200) n++;
    char mark[204];
    int k = 0;
    for (; l + k < at->loc && k < 200; k++) mark[k] = l[k] == '\t' ? '\t' : ' ';
    mark[k++] = '^'; mark[k] = 0;
    fdprintf(2, "    %.*s\n    %s\n", n, l, mark);
}
void fail_at(const struct token *at, const char *fmt, ...) { va_list ap; va_start(ap, fmt); say(at, "error", fmt, ap); va_end(ap); exit(1); }
void warn_at(const struct token *at, const char *fmt, ...) { va_list ap; va_start(ap, fmt); say(at, "warning", fmt, ap); va_end(ap); warnings++; }

/* ---- files ---- */
struct source *source_open(const char *path) {
    static int count;
    size_t n;
    for (struct source *s = sources; s; s = (struct source *)(void *)s->once) if (!strcmp(s->path, path)) return s;
    char *f = (char *)read_file(path, &n);
    if (!f) return NULL;
    struct source *s = zalloc(sizeof *s);
    s->path = strdup(path);
    s->no = count++;
    char *o = zalloc(n + 2);
    size_t k = 0, joined = 0;
    for (size_t i = 0; i < n; i++) { /* \r\n becomes \n; a line that ends with \ goes on, the lines are counted all the same */
        if (f[i] == '\r' && f[i + 1] == '\n') continue;
        if (f[i] == '\\' && (f[i + 1] == '\n' || (f[i + 1] == '\r' && f[i + 2] == '\n'))) { i += f[i + 1] == '\r' ? 2 : 1; joined++; continue; }
        o[k++] = f[i];
        if (f[i] == '\n') for (; joined; joined--) o[k++] = '\n';
        if (k + joined + 2 > n + 2) break;
    }
    if (!k || o[k - 1] != '\n') o[k++] = '\n';
    free(f);
    s->text = o;
    s->once = (struct name *)(void *)sources; /* the list of all sources */
    sources = s;
    return s;
}

/* ---- literals ---- */
static bool word1(char c) { return isalpha(c) || c == '_' || (u8)c >= 0x80 || c == '$'; }
static int hexval(char c) { return isdigit(c) ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }
static u32 escaped(const char **pp, const struct token *at) {
    const char *p = *pp;
    u32 v = 0;
    char c = *p++;
    if (c >= '0' && c <= '7') { v = (u32)(c - '0'); for (int i = 0; i < 2 && *p >= '0' && *p <= '7'; i++) v = v * 8 + (u32)(*p++ - '0'); }
    else if (c == 'x' || c == 'u' || c == 'U') {
        int max = c == 'x' ? 8 : c == 'u' ? 4 : 8, k = 0;
        for (; k < max && hexval(*p) >= 0; k++) v = v * 16 + (u32)hexval(*p++);
        if (!k) fail_at(at, "digits are missing after \\%c", c);
    } else {
        static const char from[] = "abtnvfre\\'\"?", to[] = "\a\b\t\n\v\f\r\033\\'\"?";
        const char *q = strchr(from, c);
        if (!c || !q) fail_at(at, "\\%c means nothing", c);
        v = (u8)to[q - from];
    }
    *pp = p;
    return v;
}
static const char *literal(struct token *k, const char *p, char quote) { /* p behind the opening quote; returns behind the closing one */
    const char *e = p;
    while (*e != quote) { if (*e == '\n' || !*e) fail_at(k, quote == '"' ? "this text has no end" : "this character has no end"); if (*e == '\\' && e[1]) e++; e++; }
    k->str = zalloc((size_t)(e - p) + 1);
    while (p < e) {
        if (*p != '\\') { k->str[k->slen++] = *p++; continue; }
        p++;
        bool wide = *p == 'u' || *p == 'U' || k->unit > 1;
        u32 v = escaped(&p, k);
        if (wide && v > 0x10FFFF) fail_at(k, "this is larger than every character");
        if (wide) k->slen += (size_t)utf8_put(k->str + k->slen, v); else k->str[k->slen++] = (char)v;
    }
    k->str[k->slen++] = 0;
    return e + 1;
}
void number(struct token *k) {
    char *s = text_of(k), *e;
    k->kind = T_NUM;
    bool hex_ = s[0] == '0' && (s[1] | 32) == 'x', bin = s[0] == '0' && (s[1] | 32) == 'b';
    if (!bin && (strchr(s, '.') || (!hex_ && strpbrk(s, "eE")))) {
        if (hex_) fail_at(k, "hexadecimal fractions are not supported");
        k->fval = strtod(s, &e);
        k->ty = &t_double;
        if ((*e | 32) == 'f') { k->ty = &t_float; e++; } else if ((*e | 32) == 'l') e++;
        if (*e) fail_at(k, "this is not a number");
        free(s);
        return;
    }
    u64 v = 0, base = hex_ ? 16 : bin ? 2 : *s == '0' ? 8 : 10;
    for (e = s + (hex_ || bin ? 2 : 0); hexval(*e) >= 0 && (u64)hexval(*e) < base; e++) v = v * base + (u64)hexval(*e);
    int l = 0, u = 0;
    for (; *e; e++) if ((*e | 32) == 'l') l++; else if ((*e | 32) == 'u') u++; else fail_at(k, "this is not a number");
    if (l > 2 || u > 1) fail_at(k, "this is not a number");
    k->ival = v;
    bool dec = base == 10;
    k->ty = u ? l || v >> 32 ? &t_ulong : &t_uint : l ? v >> 63 && !dec ? &t_ulong : &t_long : v < 0x80000000ull ? &t_int : !dec && !(v >> 32) ? &t_uint : v >> 63 ? &t_ulong : &t_long;
    free(s);
}

char *joined(int *unit, int *n) {
    size_t len = 0, k = 0;
    int u = 1, out = 0;
    for (struct token *q = t; q->kind == T_STR; q = q->next) { len += q->slen - 1; u = MAX(u, q->unit); }
    char *s = zalloc(len + 16);
    for (; t->kind == T_STR; t = t->next) { memcpy(s + k, t->str, t->slen - 1); k += t->slen - 1; }
    *unit = u;
    *n = (int)len;
    if (u == 1) return s;
    char *w = zalloc((len + 4) * (size_t)u); /* never more characters than bytes */
    for (const char *p = s; p < s + len;) {
        u32 c = utf8_next(&p);
        if (u == 4) { memcpy(w + 4 * out++, &c, 4); continue; }
        u16 pair[2] = {(u16)(0xD800 + ((c - 0x10000) >> 10)), (u16)(0xDC00 + (c & 0x3FF))}, one = (u16)c;
        if (c < 0x10000) memcpy(w + 2 * out++, &one, 2); else { memcpy(w + 2 * out, pair, 4); out += 2; }
    }
    *n = out;
    free(s);
    return w;
}

/* ---- the scanner ---- */
static int prefix(const char *p) { int n = *p == 'L' || *p == 'U' ? 1 : *p == 'u' ? p[1] == '8' ? 2 : 1 : 0; return n && (p[n] == '"' || p[n] == '\'') ? n : 0; } /* of a text or character */
struct token *scan(struct source *s) {
    struct token head = {0}, *last = &head;
    const char *p = s->text;
    int line = 1;
    bool bol = true, space = false;
    for (;;) {
        if (*p == '\n') { line++; p++; bol = true; space = false; continue; }
        if (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\f' || *p == '\v') { p++; space = true; continue; }
        if (p[0] == '/' && p[1] == '/') { while (*p && *p != '\n') p++; space = true; continue; }
        struct token *k = zalloc(sizeof *k);
        k->loc = p; k->src = s; k->line = line; k->bol = bol; k->space = space;
        if (p[0] == '/' && p[1] == '*') {
            const char *e = strstr(p + 2, "*/");
            if (!e) fail_at(k, "this comment has no end");
            for (; p < e + 2; p++) if (*p == '\n') line++;
            free(k);
            space = true;
            continue;
        }
        last = last->next = k;
        bol = space = false;
        if (!*p) { k->kind = T_EOF; k->bol = true; return head.next; }
        int pre = prefix(p);
        if (pre) { k->unit = pre == 2 ? 1 : *p == 'u' ? 2 : 4; p += pre; }
        if (word1(*p)) {
            while (word1(*p) || isdigit(*p)) p++;
            k->kind = T_ID;
            k->id = name_of(k->loc, (int)(p - k->loc));
        } else if (isdigit(*p) || (*p == '.' && isdigit(p[1]))) {
            for (p++; isalnum(*p) || *p == '.' || *p == '_' || ((*p == '+' || *p == '-') && (p[-1] | 32) == 'e' && (k->loc[1] | 32) != 'x'); p++) {}
            k->kind = T_NUM;
        } else if (*p == '"') { k->kind = T_STR; p = literal(k, p + 1, '"'); }
        else if (*p == '\'') {
            k->kind = T_CHAR;
            p = literal(k, p + 1, '\'');
            const char *q = k->str;
            if (k->slen < 2) fail_at(k, "there is no character between the quotes");
            k->ival = k->slen == 2 && *k->loc == '\'' ? (u64)(i64)(signed char)k->str[0] : utf8_next(&q); /* 'ä' is its number in Unicode */
            k->ty = &t_int;
        } else {
            static const char *const many[] = {"<<=", ">>=", "...", "==", "!=", "<=", ">=", "->", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "&&", "||", "++", "--", "<<", ">>", "##"};
            k->kind = T_PUNCT;
            k->punct = (u8)*p;
            int n = 1;
            for (int i = 0; i < (int)ARRAY_LEN(many); i++) {
                int l = (int)strlen(many[i]);
                if (!strncmp(p, many[i], (size_t)l)) { n = l; k->punct = l == 3 ? P3(p[0], p[1], p[2]) : P2(p[0], p[1]); break; }
            }
            if (!strchr("+-*/%&|^~!<>=?:;,.()[]{}#", *p)) k->kind = T_JUNK;
            p += n;
        }
        k->len = (int)(p - k->loc);
    }
}

bool is(int punct) { return t->kind == T_PUNCT && t->punct == punct; }
bool take(int punct) { if (!is(punct)) return false; t = t->next; return true; }
void need(int punct) {
    if (take(punct)) return;
    char s[4] = {(char)punct, (char)(punct >> 8), (char)(punct >> 16), 0};
    if (t->kind == T_EOF) fail_at(t, "'%s' is missing at the end of the file", s);
    fail_at(t, "'%s' is expected here, not '%.*s'", s, MIN(t->len, 40), t->loc);
}
