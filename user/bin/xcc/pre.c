/* The preprocessor: works on tokens, so that a macro never sees half a word. */
#include "xcc.h"

struct param { struct param *next; struct name *name; struct token *arg, *full; }; /* full: the argument with its macros replaced */
struct macro { bool func, rest; struct param *params; struct token *body; int builtin; };
struct cond { struct cond *outer; bool taken, was_else; struct token *at; };
static struct cond *conds;
static const char *dirs[16];
static int ndirs;
static struct name *once_[512];
static int nonce;
static struct token *expand_line(struct token *k);

void include_dir(const char *d) { if (ndirs < (int)ARRAY_LEN(dirs)) dirs[ndirs++] = strdup(d); }
struct saved { struct saved *next; struct name *name; struct macro *mac; };
static struct saved *given;             /* those of the command line */
static struct saved *touched;           /* names with a macro from a source */
static bool in_source;
void preprocess_begin(void) {
    for (; touched; touched = touched->next) touched->name->mac = NULL;
    for (struct saved *s = given; s; s = s->next) s->name->mac = s->mac;
    in_source = true;
    nonce = 0;
}
static struct token *copy(const struct token *k) { struct token *n = zalloc(sizeof *n); *n = *k; n->next = NULL; return n; }
static struct token *eof_after(const struct token *k) { struct token *n = copy(k); n->kind = T_EOF; n->len = 0; n->bol = true; return n; }
static bool punct(const struct token *k, int p) { return k->kind == T_PUNCT && k->punct == p; }
static struct token *rest_of_line(struct token *k, struct token **after) { /* a copy that ends with T_EOF */
    struct token head = {0}, *l = &head, *first = k;
    for (; !k->bol; k = k->next) l = l->next = copy(k);
    l->next = eof_after(first);
    *after = k;
    return head.next;
}
static struct token *skip_line(struct token *k) { if (!k->bol) warn_at(k, "the rest of this line is ignored"); while (!k->bol) k = k->next; return k; }

static struct token *from_text(const char *text, const struct token *at) {
    struct source *s = zalloc(sizeof *s);
    s->path = at ? at->src->path : (char *)"<command line>";
    s->text = zalloc(strlen(text) + 2);
    snprintf(s->text, strlen(text) + 2, "%s\n", text);
    struct token *k = scan(s);
    for (struct token *q = k; q && at; q = q->next) q->line = at->line;
    return k;
}
static struct token *quoted(const struct token *arg, const struct token *at) { /* #x */
    size_t n = 1;
    for (const struct token *k = arg; k->kind != T_EOF; k = k->next) n += (size_t)k->len * 2 + 1;
    char *b = zalloc(n + 3), *p = b;
    *p++ = '"';
    for (const struct token *k = arg; k->kind != T_EOF; k = k->next) {
        if (k != arg && (k->space || k->bol)) *p++ = ' ';
        for (int i = 0; i < k->len; i++) { if ((k->kind == T_STR || k->kind == T_CHAR) && (k->loc[i] == '"' || k->loc[i] == '\\')) *p++ = '\\'; *p++ = k->loc[i]; }
    }
    *p++ = '"';
    struct token *r = from_text(b, at);
    r->next = NULL;
    r->bol = false;
    return r;
}
static struct token *paste(const struct token *a, const struct token *b) {
    char *s = zalloc((size_t)(a->len + b->len) + 1);
    memcpy(s, a->loc, (size_t)a->len); memcpy(s + a->len, b->loc, (size_t)b->len);
    struct token *k = from_text(s, a);
    if (k->next->kind != T_EOF) fail_at(a, "'%s' is not one token", s);
    k->next = NULL;
    k->bol = a->bol; k->space = a->space;
    return k;
}

/* ---- macros ---- */
static void define_line(struct token *k) { /* behind #define; ends with T_EOF */
    if (k->kind != T_ID) fail_at(k, "the name of the macro is missing");
    struct macro *m = zalloc(sizeof *m);
    struct name *n = k->id;
    k = k->next;
    if (punct(k, '(') && !k->space) {
        struct param **l = &m->params;
        m->func = true;
        k = k->next;
        while (!punct(k, ')')) {
            if (m->params) { if (!punct(k, ',')) fail_at(k, "',' or ')' is expected"); k = k->next; }
            struct param *p = zalloc(sizeof *p);
            if (punct(k, P3('.', '.', '.'))) { p->name = name_of("__VA_ARGS__", 11); m->rest = true; }
            else if (k->kind == T_ID) { p->name = k->id; if (punct(k->next, P3('.', '.', '.'))) { m->rest = true; k = k->next; } }
            else fail_at(k, "the name of a parameter is expected");
            k = k->next;
            *l = p; l = &p->next;
            if (m->rest && !punct(k, ')')) fail_at(k, "'...' has to be the last parameter");
        }
        k = k->next;
    }
    m->body = k;
    n->mac = m;
    struct saved *s = zalloc(sizeof *s);
    *s = (struct saved){in_source ? touched : given, n, m};
    if (in_source) touched = s; else given = s;
}
void define(const char *text) {
    char *b = strdup(text), *eq = strchr(b, '=');
    if (eq) *eq = ' ';
    char *full = zalloc(strlen(b) + 4);
    snprintf(full, strlen(b) + 4, "%s%s", b, eq ? "" : " 1");
    struct token *k = from_text(full, NULL), *after;
    k->bol = false;
    define_line(rest_of_line(k, &after));
}
static struct param *param_of(const struct macro *m, const struct token *k) { if (k->kind == T_ID) for (struct param *p = m->params; p; p = p->next) if (p->name == k->id) return p; return NULL; }
static struct token *arguments(struct macro *m, struct token *k, const struct token *at) { /* k: behind '('; returns the ')' */
    for (struct param *p = m->params; p; p = p->next) {
        struct token head = {0}, *l = &head;
        int depth = 0;
        bool rest = m->rest && !p->next;
        while (depth || !(punct(k, ')') || (punct(k, ',') && !rest))) {
            if (k->kind == T_EOF) fail_at(at, "the ')' of this macro is missing");
            if (punct(k, '(')) depth++;
            if (punct(k, ')')) depth--;
            l = l->next = copy(k);
            k = k->next;
        }
        l->next = eof_after(k);
        p->arg = head.next;
        p->full = NULL;
        if (p->next) {
            if (punct(k, ',')) k = k->next;
            else if (!(m->rest && !p->next->next)) fail_at(at, "this macro needs more arguments");
        }
    }
    if (!punct(k, ')')) fail_at(at, "this macro takes fewer arguments");
    return k;
}
static int index_of(const struct macro *m, const struct param *p) { int i = 0; for (const struct param *q = m->params; q != p; q = q->next) i++; return i; }
static struct token *substitute(struct macro *m, const struct token *at) { /* the body with its parameters filled in, ends with NULL */
    struct token head = {0}, *l = &head;
    struct { struct token *arg, *full; } keep[32];
    int n = 0;
    for (struct param *p = m->params; p; p = p->next) { if (n == 32) fail_at(at, "too many parameters"); keep[n].arg = p->arg; keep[n++].full = NULL; }
    for (struct token *k = m->body; k->kind != T_EOF; k = k->next) {
        struct param *p;
        if (m->func && punct(k, '#') && (p = param_of(m, k->next))) { l = l->next = quoted(keep[index_of(m, p)].arg, at); l->space = k->space; k = k->next; continue; }
        if (punct(k, ',') && punct(k->next, P2('#', '#')) && (p = param_of(m, k->next->next)) && m->rest && !p->next) { /* , ## __VA_ARGS__ */
            struct token *a = keep[index_of(m, p)].arg;
            if (a->kind != T_EOF) { l = l->next = copy(k); for (a = expand_line(a); a->kind != T_EOF; a = a->next) l = l->next = copy(a); }
            k = k->next->next;
            continue;
        }
        if (punct(k, P2('#', '#')) && l != &head && k->next->kind != T_EOF) {
            k = k->next;
            p = param_of(m, k);
            const struct token *b = p ? keep[index_of(m, p)].arg : k;
            if (b->kind == T_EOF) continue;
            *l = *paste(l, b);
            if (p) for (b = b->next; b->kind != T_EOF; b = b->next) l = l->next = copy(b);
            continue;
        }
        if ((p = param_of(m, k))) {
            int i = index_of(m, p);
            struct token *a = keep[i].arg;
            if (!punct(k->next, P2('#', '#'))) { if (!keep[i].full) keep[i].full = expand_line(a); a = keep[i].full; }
            else if (a->kind == T_EOF) { /* nothing ## x */
                k = k->next->next;
                if ((p = param_of(m, k))) { for (a = keep[index_of(m, p)].arg; a->kind != T_EOF; a = a->next) l = l->next = copy(a); } else l = l->next = copy(k);
                continue;
            }
            bool first = true;
            for (; a->kind != T_EOF; a = a->next) { l = l->next = copy(a); if (first) l->space = k->space; first = false; }
            continue;
        }
        l = l->next = copy(k);
    }
    return head.next;
}
/* A name is not replaced again inside its own replacement. Every name of the result that is just being replaced is marked for good. */
struct frame { struct name *name; struct token *end; };
static struct frame stack[256];
static int nstack;
static bool expand(struct token **pk) { /* looks at the first token; true: it has been replaced, look again */
    struct token *k = *pk;
    while (nstack && stack[nstack - 1].end == k) stack[--nstack].name->painted = false;
    if (k->kind != T_ID || !k->id->mac || k->fixed) return false;
    if (k->id->painted) { k->fixed = true; return false; }
    struct macro *m = k->id->mac;
    if (m->builtin) {
        char b[24];
        struct token *r, *at = k;
        if (m->builtin == 1) snprintf(b, sizeof b, "%d", k->line);
        if (m->builtin == 2) { r = copy(k); r->kind = T_STR; r->str = k->src->path; r->slen = strlen(r->str) + 1; }
        else r = from_text(b, at);
        r->next = k->next; r->bol = k->bol; r->space = k->space;
        *pk = r;
        return true;
    }
    struct token *after = k->next;
    if (m->func) {
        if (!punct(after, '(')) return false;
        struct token *end = arguments(m, after->next, k);
        for (struct token *q = after; q != end->next; q = q->next) while (nstack && stack[nstack - 1].end == q) stack[--nstack].name->painted = false;
        after = end->next;
    }
    struct name *n = k->id;
    struct token *body = substitute(m, k), *l = body;
    if (!body) { if (k->bol) after->bol = true; *pk = after; return true; }
    body->bol = k->bol; body->space = k->space;
    for (struct token *q = body; q; q = q->next) { q->line = k->line; if (q != body) q->bol = false; l = q; }
    l->next = after;
    if (nstack == (int)ARRAY_LEN(stack)) fail_at(k, "macros are nested too deeply");
    n->painted = true;
    stack[nstack++] = (struct frame){n, after};
    *pk = body;
    return true;
}
static struct token *expand_line(struct token *k) { /* a list that ends with T_EOF, on its own */
    struct token head = {0}, *l = &head;
    int base = nstack;
    while (k->kind != T_EOF) { if (expand(&k)) continue; if (k->kind == T_EOF) break; l = l->next = copy(k); if (k->fixed) l->fixed = true; k = k->next; }
    while (nstack > base) stack[--nstack].name->painted = false;
    l->next = eof_after(k);
    return head.next;
}

/* ---- directives ---- */
static i64 condition(struct token *k, struct token **after) {
    struct token *line = rest_of_line(k, after), head = {0}, *l = &head;
    if (line->kind == T_EOF) fail_at(k, "a condition is missing");
    for (struct token *q = line; q->kind != T_EOF; q = q->next) { /* defined X comes before the macros */
        if (q->kind == T_ID && !strcmp(q->id->s, "defined")) {
            bool b = punct(q->next, '(');
            struct token *n = b ? q->next->next : q->next;
            if (n->kind != T_ID || (b && !punct(n->next, ')'))) fail_at(q, "a name is expected after 'defined'");
            struct token *v = copy(q);
            v->kind = T_NUM; v->ival = n->id->mac != NULL; v->ty = &t_int; v->str = (char *)"";
            l = l->next = v;
            q = b ? n->next : n;
        } else l = l->next = copy(q);
    }
    l->next = eof_after(line);
    struct token *e = expand_line(head.next);
    for (struct token *q = e; q->kind != T_EOF; q = q->next) {
        if (q->kind == T_ID) { q->kind = T_NUM; q->ival = !strcmp(q->id->s, "true"); q->ty = &t_long; q->str = (char *)""; }
        else if (q->kind == T_NUM && !q->str) number(q);
    }
    struct token *was = t;
    t = e;
    i64 v = constant();
    if (t->kind != T_EOF) fail_at(t, "this does not belong to the condition");
    t = was;
    return v;
}
static struct token *skip_block(struct token *k) { /* to the #elif, #else or #endif that belongs to it */
    int depth = 0;
    for (; k->kind != T_EOF; k = k->next) {
        if (!punct(k, '#') || !k->bol || k->next->kind != T_ID || k->next->bol) continue;
        const char *w = k->next->id->s;
        if (!strcmp(w, "if") || !strcmp(w, "ifdef") || !strcmp(w, "ifndef")) depth++;
        else if (!strcmp(w, "endif")) { if (!depth--) return k; }
        else if (!depth && (!strcmp(w, "else") || !strcmp(w, "elif"))) return k;
    }
    return k;
}
static struct token *include(struct token *k, struct token **after) {
    char name[PATH_MAX] = "", path[PATH_MAX];
    struct token *line = rest_of_line(k, after), *at = k;
    bool here = true;
    if (line->kind == T_ID) line = expand_line(line);
    if (line->kind == T_STR) strlcpy(name, line->str, sizeof name);
    else if (punct(line, '<')) {
        here = false;
        for (line = line->next; !punct(line, '>'); line = line->next) {
            if (line->kind == T_EOF) fail_at(at, "the '>' is missing");
            snprintf(name + strlen(name), sizeof name - strlen(name), "%.*s", line->len, line->loc);
        }
    } else fail_at(at, "the name of a file is expected");
    struct source *s = NULL;
    if (*name == '/') s = source_open(name);
    if (!s && here) {
        strlcpy(path, at->src->path, sizeof path);
        char *slash = strrchr(path, '/');
        if (slash) strlcpy(slash + 1, name, sizeof path - (size_t)(slash + 1 - path)); else strlcpy(path, name, sizeof path);
        s = source_open(path);
    }
    for (int i = 0; i < ndirs && !s; i++) { path_join(path, sizeof path, dirs[i], name); s = source_open(path); }
    if (!s) fail_at(at, "there is no file '%s'", name);
    struct name *id = name_of(s->path, (int)strlen(s->path));
    for (int i = 0; i < nonce; i++) if (once_[i] == id) return *after;
    static int depth;
    if (++depth > 4000) fail_at(at, "files include each other without an end");
    struct token *first = scan(s), *l = first;
    if (first->kind == T_EOF) return *after;
    while (l->next->kind != T_EOF) l = l->next;
    l->next = *after;
    return first;
}
struct token *preprocess(struct token *k) {
    struct token head = {0}, *l = &head, *after;
    if (!name_of("__LINE__", 8)->mac) {
        static struct macro line = {.builtin = 1}, file = {.builtin = 2};
        name_of("__LINE__", 8)->mac = &line; name_of("__FILE__", 8)->mac = &file;
    }
    while (k->kind != T_EOF) {
        if (expand(&k)) continue;
        if (!(punct(k, '#') && k->bol)) {
            if (k->kind == T_EOF) break;
            if (k->kind == T_NUM && !k->str) number(k);
            l = l->next = k;
            k = k->next;
            continue;
        }
        struct token *at = k;
        k = k->next;
        if (k->bol) continue; /* a # alone */
        if (k->kind != T_ID) fail_at(k, "there is no such directive");
        const char *w = k->id->s;
        if (!strcmp(w, "define")) { struct token *line = rest_of_line(k->next, &after); define_line(line); k = after; }
        else if (!strcmp(w, "undef")) { if (k->next->kind != T_ID) fail_at(k->next, "a name is expected"); k->next->id->mac = NULL; k = skip_line(k->next->next); }
        else if (!strcmp(w, "include")) k = include(k->next, &after);
        else if (!strcmp(w, "if") || !strcmp(w, "ifdef") || !strcmp(w, "ifndef")) {
            bool v;
            if (w[2]) { if (k->next->kind != T_ID || k->next->bol) fail_at(k, "a name is expected after #%s", w); v = (k->next->id->mac != NULL) == !strcmp(w, "ifdef"); k = skip_line(k->next->next); }
            else { v = condition(k->next, &after) != 0; k = after; }
            struct cond *c = zalloc(sizeof *c);
            *c = (struct cond){conds, v, false, at};
            conds = c;
            if (!v) k = skip_block(k);
        } else if (!strcmp(w, "elif") || !strcmp(w, "else")) {
            if (!conds || conds->was_else) fail_at(at, "there is no #if for this #%s", w);
            bool v = !conds->taken;
            if (w[2] == 's') { conds->was_else = true; k = skip_line(k->next); }
            else if (v) { v = condition(k->next, &after) != 0; k = after; }
            else { rest_of_line(k->next, &after); k = after; }
            if (v) conds->taken = true; else k = skip_block(k);
        } else if (!strcmp(w, "endif")) { if (!conds) fail_at(at, "there is no #if for this #endif"); conds = conds->outer; k = skip_line(k->next); }
        else if (!strcmp(w, "error") || !strcmp(w, "warning")) {
            const char *e = k->loc + k->len;
            while (*e && *e != '\n') e++;
            const char *b = k->loc + k->len;
            while (b < e && *b == ' ') b++;
            if (*w == 'e') fail_at(k, "%.*s", (int)(e - b), b);
            warn_at(k, "%.*s", (int)(e - b), b);
            rest_of_line(k, &after);
            k = after;
        } else if (!strcmp(w, "pragma")) {
            if (k->next->kind == T_ID && !strcmp(k->next->id->s, "once") && nonce < (int)ARRAY_LEN(once_)) once_[nonce++] = name_of(k->src->path, (int)strlen(k->src->path));
            rest_of_line(k, &after);
            k = after;
        } else fail_at(k, "there is no directive #%s", w);
    }
    if (conds) fail_at(conds->at, "the #endif for this is missing");
    while (nstack) stack[--nstack].name->painted = false;
    l->next = k;
    return head.next ? head.next : k;
}
