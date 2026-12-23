/* Types, and what type an expression has. */
#include "xcc.h"

struct type t_void = {Y_VOID, 1, 1}, t_bool = {Y_BOOL, 1, 1, true}, t_char = {Y_CHAR, 1, 1}, t_uchar = {Y_CHAR, 1, 1, true}, t_short = {Y_SHORT, 2, 2}, t_ushort = {Y_SHORT, 2, 2, true}, t_int = {Y_INT, 4, 4}, t_uint = {Y_INT, 4, 4, true},
    t_long = {Y_LONG, 8, 8}, t_ulong = {Y_LONG, 8, 8, true}, t_float = {Y_FLOAT, 4, 4}, t_double = {Y_DOUBLE, 8, 8};

struct type *pointer_to(struct type *b) { struct type *y = zalloc(sizeof *y); y->kind = Y_PTR; y->size = y->align = 8; y->uns = true; y->base = b; return y; }
struct type *array_of(struct type *b, int len) { struct type *y = zalloc(sizeof *y); y->kind = Y_ARRAY; y->size = len < 0 ? -1 : len * b->size; y->align = b->align; y->base = b; y->len = len; return y; }
struct type *func_of(struct type *r) { struct type *y = zalloc(sizeof *y); y->kind = Y_FUNC; y->size = y->align = 1; y->base = r; return y; }
bool is_int(const struct type *y) { return y->kind >= Y_BOOL && y->kind <= Y_LONG; }
bool is_float(const struct type *y) { return y->kind == Y_FLOAT || y->kind == Y_DOUBLE; }
bool is_num(const struct type *y) { return is_int(y) || is_float(y); }
bool is_scalar(const struct type *y) { return is_num(y) || y->kind == Y_PTR; }
bool is_record(const struct type *y) { return y->kind == Y_STRUCT || y->kind == Y_UNION; }
bool same_type(const struct type *a, const struct type *b) {
    if (a == b) return true;
    if (a->kind != b->kind) return false;
    if (is_record(a)) { /* the same declaration read again for another file */
        if (a->name != b->name) return false;
        if (a->size < 0 || b->size < 0) return a->name != NULL;
        const struct member *m = a->members, *n = b->members;
        for (; m && n; m = m->next, n = n->next) if (m->name != n->name || m->off != n->off || m->bit != n->bit || m->ty->kind != n->ty->kind || m->ty->size != n->ty->size) return false;
        return !m && !n && a->size == b->size;
    }
    if (a->kind == Y_PTR) return same_type(a->base, b->base);
    if (a->kind == Y_ARRAY) return same_type(a->base, b->base) && (a->len == b->len || a->len < 0 || b->len < 0);
    if (a->kind == Y_FUNC) {
        if (!same_type(a->base, b->base)) return false;
        if (a->old || b->old) return true;
        const struct type *p = a->params, *q = b->params;
        for (; p && q; p = p->next, q = q->next) if (!same_type(p, q)) return false;
        return !p && !q && a->variadic == b->variadic;
    }
    return a->uns == b->uns || a->kind == Y_BOOL;
}
struct type *common(struct type *a, struct type *b) { /* the usual arithmetic conversions */
    if (a->kind == Y_DOUBLE || b->kind == Y_DOUBLE) return &t_double;
    if (a->kind == Y_FLOAT || b->kind == Y_FLOAT) return &t_float;
    if (a->size < 4) a = &t_int;
    if (b->size < 4) b = &t_int;
    if (a->size != b->size) return a->size > b->size ? a : b;
    return b->uns ? b : a;
}
void type_text(const struct type *y, char *o, size_t cap) {
    static const char *const n[] = {"void", "bool", "char", "short", "int", "long", "float", "double"};
    if (y->kind <= Y_DOUBLE) snprintf(o, cap, "%s%s", y->uns && y->kind != Y_BOOL ? "unsigned " : "", n[y->kind]);
    else if (is_record(y)) snprintf(o, cap, "%s %s", y->kind == Y_UNION ? "union" : "struct", y->name ? y->name->s : "{...}");
    else if (y->kind == Y_FUNC) { type_text(y->base, o, cap); strlcat(o, " ()", cap); }
    else if (y->kind == Y_PTR) { type_text(y->base, o, cap); strlcat(o, o[strlen(o) - 1] == '*' ? "*" : " *", cap); }
    else { char s[16]; const struct type *b = y; while (b->kind == Y_ARRAY) b = b->base; type_text(b, o, cap); for (; y->kind == Y_ARRAY; y = y->base) { snprintf(s, sizeof s, y->len < 0 ? "[]" : "[%d]", y->len); strlcat(o, s, cap); } }
}

struct node *mk(int kind, struct token *at, struct node *a, struct node *b) { struct node *n = zalloc(sizeof *n); n->kind = kind; n->at = at; n->a = a; n->b = b; return n; }
struct node *mk_num(i64 v, struct type *ty, struct token *at) { struct node *n = mk(N_NUM, at, NULL, NULL); n->val = (u64)v; n->ty = ty; return n; }
struct node *mk_var(struct obj *v, struct token *at) { struct node *n = mk(N_VAR, at, NULL, NULL); n->var = v; n->ty = v->ty; if (!v->local) refer(v); return n; }
static bool null_const(const struct node *n) { while (n->kind == N_CAST && (n->ty->kind == Y_PTR || is_int(n->ty))) n = n->a; return n->kind == N_NUM && !n->val; }
struct node *mk_cast(struct node *n, struct type *ty) {
    typed(n);
    if (n->ty == ty) return n;
    if (n->kind == N_NUM && is_int(ty)) { /* at once */
        u64 v = n->val;
        if (ty->kind == Y_BOOL) v = v != 0;
        else if (ty->size == 1) v = ty->uns ? (u8)v : (u64)(i64)(i8)v;
        else if (ty->size == 2) v = ty->uns ? (u16)v : (u64)(i64)(i16)v;
        else if (ty->size == 4) v = ty->uns ? (u32)v : (u64)(i64)(i32)v;
        return mk_num((i64)v, ty, n->at);
    }
    struct node *c = mk(N_CAST, n->at, n, NULL);
    c->ty = ty;
    return c;
}
struct node *mk_member(struct node *n, struct member *m, struct token *at) { struct node *k = mk(N_MEMBER, at, n, NULL); k->mem = m; k->ty = m->ty; return k; }
static void check(struct type *to, struct node *from, const char *what) { /* may this value go there? */
    struct type *f = from->ty;
    char a[80], b[80];
    if (to->kind == Y_VOID) return;
    type_text(to, a, sizeof a); type_text(f, b, sizeof b);
    if (is_record(to) || is_record(f)) { if (!same_type(to, f)) fail_at(from->at, "%s: a value of type '%s' is needed, not '%s'", what, a, b); return; }
    if (f->kind == Y_VOID) fail_at(from->at, "%s: this has no value", what);
    if (to->kind == Y_PTR && is_float(f)) fail_at(from->at, "%s: '%s' cannot become '%s'", what, b, a);
    if (is_float(to) && f->kind == Y_PTR) fail_at(from->at, "%s: '%s' cannot become '%s'", what, b, a);
    if (to->kind == Y_PTR && is_int(f) && !null_const(from)) warn_at(from->at, "%s: '%s' becomes '%s' without a cast", what, b, a);
    else if (is_int(to) && to->kind != Y_BOOL && f->kind == Y_PTR) warn_at(from->at, "%s: '%s' becomes '%s' without a cast", what, b, a);
    else if (to->kind == Y_PTR && f->kind == Y_PTR && to->base->kind != Y_VOID && f->base->kind != Y_VOID && !same_type(to->base, f->base) && !(is_int(to->base) && is_int(f->base) && to->base->size == f->base->size && to->base->size == 1))
        warn_at(from->at, "%s: '%s' and '%s' are different pointers", what, a, b);
}
static struct node *value(struct node *n) { /* arrays and functions become pointers */
    typed(n);
    if (n->ty->kind == Y_ARRAY) { struct node *p = mk(N_ADDR, n->at, n, NULL); p->ty = pointer_to(n->ty->base); return p; }
    if (n->ty->kind == Y_FUNC) { struct node *p = mk(N_ADDR, n->at, n, NULL); p->ty = pointer_to(n->ty); return p; }
    return n;
}
struct node *mk_assign(struct node *a, struct node *b, struct token *at) {
    typed(a);
    b = value(b);
    if (a->ty->kind == Y_ARRAY || a->ty->kind == Y_FUNC) fail_at(at, "an array cannot be assigned as a whole");
    check(a->ty, b, "assignment");
    if (!is_record(a->ty)) b = mk_cast(b, a->ty);
    struct node *n = mk(N_ASSIGN, at, a, b);
    n->ty = a->ty;
    return n;
}
struct node *mk_add(struct node *a, struct node *b, struct token *at) {
    a = value(a); b = value(b);
    if (is_int(a->ty) && b->ty->kind == Y_PTR) { struct node *x = a; a = b; b = x; }
    if (a->ty->kind == Y_PTR && is_int(b->ty)) {
        if (a->ty->base->size < 0) fail_at(at, "nothing is known about the size of what this points to");
        struct node *n = mk(N_ADD, at, a, mk(N_MUL, at, mk_cast(b, &t_long), mk_num(MAX(a->ty->base->size, 1), &t_long, at)));
        if (b->kind == N_NUM) n->b = mk_num((i64)b->val * MAX(a->ty->base->size, 1), &t_long, at);
        typed(n->b);
        n->ty = a->ty;
        return n;
    }
    return mk(N_ADD, at, a, b);
}
static struct node *mk_sub(struct node *n) {
    struct node *a = n->a, *b = n->b;
    if (a->ty->kind == Y_PTR && is_int(b->ty)) { struct node *neg = mk(N_NEG, n->at, mk_cast(b, &t_long), NULL); if (b->kind == N_NUM) neg = mk_num(-(i64)mk_cast(b, &t_long)->val, &t_long, n->at); typed(neg); return mk_add(a, neg, n->at); }
    struct node *d = mk(N_SUB, n->at, a, b); /* the distance of two pointers */
    d->ty = &t_long;
    struct node *q = mk(N_DIV, n->at, d, mk_num(MAX(a->ty->base->size, 1), &t_long, n->at));
    q->ty = &t_long;
    return q;
}
bool is_lvalue(const struct node *n) { return n->kind == N_VAR || n->kind == N_DEREF || (n->kind == N_MEMBER) || (n->kind == N_COMMA && is_lvalue(n->b)); }

void typed(struct node *n) {
    if (!n || n->ty) return;
    static const char *const no = "this cannot be calculated with";
    switch (n->kind) {
    case N_ADDR:
        typed(n->a);
        if (n->a->kind == N_MEMBER && n->a->mem->bits) fail_at(n->at, "a bit field has no address");
        if (!is_lvalue(n->a) && !is_record(n->a->ty)) fail_at(n->at, "this has no address");
        n->ty = pointer_to(n->a->ty);
        return;
    case N_DEREF:
        n->a = value(n->a);
        if (n->a->ty->kind != Y_PTR) fail_at(n->at, "this is not a pointer");
        if (n->a->ty->base->kind == Y_VOID) fail_at(n->at, "a pointer to void has to be cast first");
        n->ty = n->a->ty->base;
        if (n->ty->size < 0 && n->ty->kind != Y_ARRAY) fail_at(n->at, "nothing is known about what this points to");
        return;
    case N_ADD: case N_SUB: case N_MUL: case N_DIV: case N_MOD: case N_AND: case N_OR: case N_XOR: {
        n->a = value(n->a); n->b = value(n->b);
        if (n->kind == N_ADD && (n->a->ty->kind == Y_PTR) != (n->b->ty->kind == Y_PTR) && (is_int(n->a->ty) || is_int(n->b->ty))) { struct node *r = mk_add(n->a, n->b, n->at); n->a = r->a; n->b = r->b; n->ty = r->ty; return; }
        if (n->kind == N_SUB && n->a->ty->kind == Y_PTR && (is_int(n->b->ty) || n->b->ty->kind == Y_PTR)) { struct node *r = mk_sub(n), *nx = n->next; *n = *r; n->next = nx; return; }
        if (!is_num(n->a->ty) || !is_num(n->b->ty)) fail_at(n->at, "%s", no);
        n->ty = common(n->a->ty, n->b->ty);
        if (n->kind >= N_MOD && is_float(n->ty)) fail_at(n->at, "this works with whole numbers only");
        n->a = mk_cast(n->a, n->ty); n->b = mk_cast(n->b, n->ty);
        return;
    }
    case N_SHL: case N_SHR:
        n->a = value(n->a); n->b = value(n->b);
        if (!is_int(n->a->ty) || !is_int(n->b->ty)) fail_at(n->at, "this works with whole numbers only");
        n->ty = common(n->a->ty, &t_int);
        n->a = mk_cast(n->a, n->ty); n->b = mk_cast(n->b, &t_int);
        return;
    case N_EQ: case N_NE: case N_LT: case N_LE: {
        n->a = value(n->a); n->b = value(n->b);
        struct type *a = n->a->ty, *b = n->b->ty, *c;
        if (!is_scalar(a) || !is_scalar(b)) fail_at(n->at, "these two cannot be compared");
        if (a->kind == Y_PTR || b->kind == Y_PTR) {
            if (is_float(a) || is_float(b)) fail_at(n->at, "these two cannot be compared");
            if ((is_int(a) && !null_const(n->a)) || (is_int(b) && !null_const(n->b))) warn_at(n->at, "a pointer is compared with a number");
            c = &t_ulong;
        } else c = common(a, b);
        n->a = mk_cast(n->a, c); n->b = mk_cast(n->b, c);
        n->ty = &t_int;
        return;
    }
    case N_NEG: case N_BITNOT:
        n->a = value(n->a);
        if (!is_num(n->a->ty) || (n->kind == N_BITNOT && !is_int(n->a->ty))) fail_at(n->at, "%s", no);
        n->ty = is_float(n->a->ty) ? n->a->ty : common(n->a->ty, &t_int);
        n->a = mk_cast(n->a, n->ty);
        return;
    case N_NOT: case N_LOGAND: case N_LOGOR:
        n->a = value(n->a);
        if (n->b) n->b = value(n->b);
        if (!is_scalar(n->a->ty) || (n->b && !is_scalar(n->b->ty))) fail_at(n->at, "this is neither true nor false");
        n->ty = &t_int;
        return;
    case N_COND: {
        n->a = value(n->a); n->b = value(n->b); n->c = value(n->c);
        struct type *a = n->b->ty, *b = n->c->ty;
        if (!is_scalar(n->a->ty)) fail_at(n->at, "this is neither true nor false");
        if (a->kind == Y_VOID || b->kind == Y_VOID) n->ty = &t_void;
        else if (is_num(a) && is_num(b)) { n->ty = common(a, b); n->b = mk_cast(n->b, n->ty); n->c = mk_cast(n->c, n->ty); }
        else if (is_record(a) || is_record(b)) { if (!same_type(a, b)) fail_at(n->at, "the two values have different types"); n->ty = a; }
        else { n->ty = a->kind != Y_PTR || (null_const(n->b) && b->kind == Y_PTR) ? b : b->kind == Y_PTR && a->base->kind == Y_VOID && !null_const(n->c) ? a : a; if (is_float(a) || is_float(b)) fail_at(n->at, "the two values have different types"); n->b = mk_cast(n->b, n->ty); n->c = mk_cast(n->c, n->ty); }
        return;
    }
    case N_COMMA: typed(n->a); n->b = value(n->b); n->ty = n->b->ty; return;
    default: n->ty = &t_void;
    }
}
