/* Declarations, statements and expressions become trees. The file is read once from the beginning to the end. */
#include "xcc.h"

struct obj *globals, *function;
static struct sym *scopes[128];         /* what each open scope has declared, linked through also */
static int level;
static struct obj **last_global = &globals;
static struct node *cur_switch;
static int l_break, l_next;
static int want_align;                  /* _Alignas(n) or __attribute__((aligned(n))) in the present declaration */
static struct ref **refs;               /* where the things go that the present function or value uses */
struct spec { bool type_def, ext, stat, inl, noret; };

/* ---- names ---- */
static void enter(void) { if (++level == (int)ARRAY_LEN(scopes)) fail_at(t, "too many blocks inside each other"); scopes[level] = NULL; }
static void leave(void) {
    for (struct sym *s = scopes[level]; s; s = s->also) {
        if (s->kind == S_TAG) s->name->tag = s->outer; else s->name->sym = s->outer;
        if (s->obj && s->obj->local) s->obj->scope_to = t->line;
    }
    level--;
}
static struct sym *declare(struct name *n, int kind, struct type *ty) {
    struct sym *s = zalloc(sizeof *s);
    *s = (struct sym){kind == S_TAG ? n->tag : n->sym, scopes[level], kind, level, n, ty, NULL, 0};
    if (kind == S_TAG) n->tag = s; else n->sym = s;
    return scopes[level] = s;
}
static struct sym *here_(struct name *n, bool tag) { struct sym *s = tag ? n->tag : n->sym; return s && s->depth == level ? s : NULL; }
void refer(struct obj *o) {
    if (!refs) { o->live = true; return; }
    struct ref *r = zalloc(sizeof *r);
    r->to = o; r->next = *refs;
    *refs = r;
}
struct obj *new_local(struct name *n, struct type *ty) {
    if (!function) fail_at(t, "this is only possible inside a function");
    struct obj *o = zalloc(sizeof *o);
    o->name = n; o->ty = ty; o->local = true; o->at = t; o->scope_from = t->line; o->scope_to = 1 << 30;
    o->next = function->locals;
    return function->locals = o;
}
struct obj *new_global(struct name *n, struct type *ty) {
    struct obj *o = zalloc(sizeof *o);
    o->name = n; o->ty = ty; o->at = t;
    *last_global = o;
    last_global = &o->next;
    return o;
}
struct obj *string_object(const char *s, size_t len) {
    struct obj *o = new_global(NULL, array_of(&t_char, (int)len));
    o->defined = o->is_static = o->is_const = true;
    o->data = zalloc(len + 1);
    memcpy(o->data, s, len);
    return o;
}

/* ---- types ---- */
static struct type *declarator(struct type *ty, struct name **name);
static struct node *statement(void);
static int kw(const struct token *k) { return k->kind == T_ID ? k->id->kw : 0; }
static bool take_kw(int w) { if (kw(t) != w) return false; t = t->next; return true; }
bool type_starts(const struct token *k) {
    if (k->kind != T_ID) return false;
    if (k->id->kw) return k->id->kw < K_LASTDECL;
    return k->id->sym && k->id->sym->kind == S_TYPE;
}
static void alignment(void) { /* behind the '(' */
    struct token *at = t;
    i64 v = type_starts(t) ? type_name()->align : constant();
    if (v < 0 || v > 16 || (v & (v - 1))) fail_at(at, "only alignments up to 16 are possible");
    want_align = MAX(want_align, (int)v);
    need(')');
}
static void attributes(bool *packed, bool *noret) {
    for (;;) {
        if (take_kw(K_ATTRIBUTE)) {
            need('('); need('(');
            int depth_ = 0;
            while (depth_ || !is(')')) {
                if (t->kind == T_EOF) fail_at(t, "this attribute has no end");
                if (t->kind == T_ID && !depth_) {
                    const char *s = t->id->s;
                    if (packed && (!strcmp(s, "packed") || !strcmp(s, "__packed__"))) *packed = true;
                    if (noret && (!strcmp(s, "noreturn") || !strcmp(s, "__noreturn__"))) *noret = true;
                    if ((!strcmp(s, "aligned") || !strcmp(s, "__aligned__")) && t->next->kind == T_PUNCT && t->next->punct == '(') { t = t->next->next; alignment(); continue; }
                }
                if (is('(')) depth_++;
                if (is(')')) depth_--;
                t = t->next;
            }
            need(')'); need(')');
        } else if (kw(t) == K_ASM && function == NULL) { t = t->next; need('('); while (!take(')')) t = t->next; }
        else return;
    }
}
static void lay_out(struct type *y, bool packed) {
    i64 bits = 0;
    int size = 0;
    y->align = 1;
    for (struct member *m = y->members; m; m = m->next) {
        int al = packed ? 1 : m->ty->align, sz = m->ty->size;
        if (sz < 0) { if (m->ty->kind == Y_ARRAY && !m->next && y->kind == Y_STRUCT) { m->ty = array_of(m->ty->base, 0); y->flexible = true; sz = 0; } else fail_at(m->at, "nothing is known about the size of this"); }
        if (y->kind == Y_UNION) { size = MAX(size, sz); if (m->bits) m->bit = 0; }
        else if (m->bits) {
            int unit = sz * 8;
            if (!m->width) { bits = (bits + unit - 1) / unit * unit; continue; }
            if (bits / unit != (bits + m->width - 1) / unit) bits = (bits + unit - 1) / unit * unit;
            m->off = (int)(bits / unit) * sz;
            m->bit = (int)(bits % unit);
            bits += m->width;
        } else {
            bits = (bits + 7) / 8;
            bits = (bits + al - 1) / al * al;
            if (bits + sz > 0x7FFFFFFF) fail_at(m->at, "this structure is too large");
            m->off = (int)bits;
            bits = (bits + sz) * 8;
        }
        y->align = MAX(y->align, al);
    }
    if (y->kind == Y_STRUCT) size = (int)((bits + 7) / 8);
    y->size = (size + y->align - 1) / y->align * y->align;
}
static struct type *specifiers(struct spec *sp);
static struct type *record(int kind) {
    bool packed = false;
    struct name *tag = NULL;
    struct type *y = NULL;
    attributes(&packed, NULL);
    struct token *at = t;
    if (t->kind == T_ID && !t->id->kw) { tag = t->id; t = t->next; }
    if (tag) {
        struct sym *s = is('{') || is(';') ? here_(tag, true) : tag->tag;
        if (s && s->ty->kind != kind) fail_at(at, "'%s' has been declared as something else", tag->s);
        if (s) y = s->ty;
    }
    if (!y) {
        y = zalloc(sizeof *y);
        y->kind = kind; y->size = -1; y->align = 1; y->name = tag;
        if (tag) declare(tag, S_TAG, y);
    }
    if (!is('{')) { if (!tag) fail_at(t, "a name or '{' is expected"); return y; }
    if (y->size >= 0) fail_at(at, "'%s' is defined twice", tag ? tag->s : "this");
    need('{');
    struct member **l = &y->members;
    while (!take('}')) {
        struct spec sp = {0};
        struct token *from = t;
        want_align = 0;
        struct type *b = specifiers(&sp);
        if (sp.type_def || sp.ext || sp.stat || want_align) fail_at(from, "this has no place inside a structure");
        if (take(';')) { /* a structure without a name: its members belong to the outer one */
            if (is_record(b) && !b->name) { struct member *m = zalloc(sizeof *m); m->ty = b; m->at = from; *l = m; l = &m->next; } else warn_at(from, "this declares nothing");
            continue;
        }
        do {
            struct member *m = zalloc(sizeof *m);
            m->at = t;
            m->ty = is(':') ? b : declarator(b, &m->name);
            if (m->ty->kind == Y_FUNC) fail_at(m->at, "a function cannot be a member; a pointer to it can");
            if (m->name) for (struct member *o = y->members; o; o = o->next) if (o->name == m->name) fail_at(m->at, "there are two members '%s'", m->name->s);
            if (take(':')) {
                i64 w = constant();
                if (!is_int(m->ty) || w < 0 || w > m->ty->size * 8 || (!w && m->name)) fail_at(m->at, "this width is not possible");
                m->bits = true; m->width = m->ty->kind == Y_BOOL ? (int)MIN(w, 1) : (int)w;
            }
            attributes(NULL, NULL);
            *l = m; l = &m->next;
        } while (take(','));
        need(';');
    }
    attributes(&packed, NULL);
    lay_out(y, packed);
    return y;
}
static struct type *enumeration(void) {
    struct name *tag = NULL;
    struct token *at = t;
    if (t->kind == T_ID && !t->id->kw) { tag = t->id; t = t->next; }
    if (!is('{')) { if (!tag || !tag->tag) fail_at(at, "this enum is not known"); return tag->tag->ty; }
    need('{');
    i64 v = 0;
    while (!take('}')) {
        if (t->kind != T_ID || t->id->kw) fail_at(t, "a name is expected");
        struct name *n = t->id;
        if (here_(n, false)) fail_at(t, "'%s' exists already", n->s);
        t = t->next;
        if (take('=')) v = constant();
        declare(n, S_ENUM, v == (i32)v ? &t_int : &t_long)->val = v;
        v++;
        if (!is('}')) need(',');
    }
    attributes(NULL, NULL);
    if (tag) declare(tag, S_TAG, &t_int);
    return &t_int;
}
static struct type *specifiers(struct spec *sp) {
    enum { VOID = 1, BOOL = 4, CHAR = 16, SHORT = 64, INT = 256, LONG = 1024, FLOAT = 8192, DOUBLE = 32768, OTHER = 1 << 17, SIGNED = 1 << 18, UNSIGNED = 1 << 19 };
    struct type *y = &t_int;
    struct token *first = t;
    int n = 0;
    while (type_starts(t)) {
        int k = t->id->kw;
        struct token *at = t;
        if (!k) { if (n) break; y = t->id->sym->ty; n = OTHER; t = t->next; continue; }
        t = t->next;
        switch (k) {
        case K_TYPEDEF: sp->type_def = true; continue;
        case K_STATIC: sp->stat = true; continue;
        case K_EXTERN: sp->ext = true; continue;
        case K_INLINE: sp->inl = true; continue;
        case K_NORETURN: sp->noret = true; continue;
        case K_CONST: case K_VOLATILE: case K_RESTRICT: case K_REGISTER: case K_AUTO: continue;
        case K_ATTRIBUTE: t = at; attributes(NULL, &sp->noret); continue;
        case K_ALIGNAS: need('('); alignment(); continue;
        case K_STRUCT: case K_UNION: if (n) fail_at(at, "two types at once"); y = record(k == K_STRUCT ? Y_STRUCT : Y_UNION); n = OTHER; continue;
        case K_ENUM: if (n) fail_at(at, "two types at once"); y = enumeration(); n = OTHER; continue;
        case K_TYPEOF:
            if (n) fail_at(at, "two types at once");
            need('(');
            if (type_starts(t)) y = type_name(); else { struct node *e = expr(); typed(e); y = e->ty; }
            need(')');
            n = OTHER;
            continue;
        case K_VOID: n += VOID; break;
        case K_BOOL: n += BOOL; break;
        case K_CHAR: n += CHAR; break;
        case K_SHORT: n += SHORT; break;
        case K_INT: n += INT; break;
        case K_LONG: n += LONG; break;
        case K_FLOAT: n += FLOAT; break;
        case K_DOUBLE: n += DOUBLE; break;
        case K_SIGNED: n |= SIGNED; break;
        case K_UNSIGNED: n |= UNSIGNED; break;
        }
        switch (n) {
        case VOID: y = &t_void; break;
        case BOOL: y = &t_bool; break;
        case CHAR: case SIGNED + CHAR: y = &t_char; break;
        case UNSIGNED + CHAR: y = &t_uchar; break;
        case SHORT: case SHORT + INT: case SIGNED + SHORT: case SIGNED + SHORT + INT: y = &t_short; break;
        case UNSIGNED + SHORT: case UNSIGNED + SHORT + INT: y = &t_ushort; break;
        case INT: case SIGNED: case SIGNED + INT: y = &t_int; break;
        case UNSIGNED: case UNSIGNED + INT: y = &t_uint; break;
        case LONG: case LONG + INT: case LONG + LONG: case LONG + LONG + INT: case SIGNED + LONG: case SIGNED + LONG + INT: case SIGNED + LONG + LONG: case SIGNED + LONG + LONG + INT: y = &t_long; break;
        case UNSIGNED + LONG: case UNSIGNED + LONG + INT: case UNSIGNED + LONG + LONG: case UNSIGNED + LONG + LONG + INT: y = &t_ulong; break;
        case FLOAT: y = &t_float; break;
        case DOUBLE: case LONG + DOUBLE: y = &t_double; break; /* long double has no more digits here */
        default: fail_at(at, "these words do not make a type");
        }
    }
    if (!n) fail_at(first, first->kind == T_ID && !first->id->kw ? "'%.*s' is not known" : "a type is expected here, not '%.*s'", MIN(first->len, 40), first->loc);
    return y;
}
static struct type *array_or_function(struct type *ty) {
    if (take('(')) {
        struct type *f = func_of(NULL), **l = &f->params;
        if (take(')')) f->old = true;
        else if (kw(t) == K_VOID && t->next->kind == T_PUNCT && t->next->punct == ')') t = t->next->next;
        else {
            enter(); /* a structure named here belongs to the declaration */
            do {
                if (take(P3('.', '.', '.'))) { f->variadic = true; break; }
                struct spec sp = {0};
                struct name *n = NULL;
                struct type *p = declarator(specifiers(&sp), &n);
                attributes(NULL, NULL);
                if (p->kind == Y_ARRAY) p = pointer_to(p->base); else if (p->kind == Y_FUNC) p = pointer_to(p); else if (p->kind == Y_VOID) fail_at(t, "a parameter cannot be void");
                struct type *c = zalloc(sizeof *c);
                *c = *p;
                c->next = NULL; c->name = is_record(p) ? p->name : n;
                struct param_name *pn = zalloc(sizeof *pn);
                *pn = (struct param_name){n, p};
                c->who = pn;
                *l = c; l = &c->next;
            } while (take(','));
            leave();
            need(')');
        }
        f->base = array_or_function(ty);
        if (f->base->kind == Y_FUNC || f->base->kind == Y_ARRAY) fail_at(t, "a function cannot return this");
        return f;
    }
    if (take('[')) {
        int n = -1;
        while (kw(t) == K_STATIC || kw(t) == K_CONST || kw(t) == K_RESTRICT) t = t->next;
        struct token *at = t;
        if (!is(']')) {
            struct node *e = assign();
            typed(e);
            if (!is_constant(e)) fail_at(at, "the length of an array has to be known when it is compiled; use malloc() for others");
            i64 v = eval(e, NULL);
            if (v < 0 || v > 0x7FFFFFFF) fail_at(at, "an array cannot have this length");
            n = (int)v;
        }
        need(']');
        ty = array_or_function(ty);
        if (ty->size < 0 || ty->kind == Y_FUNC) fail_at(at, "there is no array of this");
        if (n > 0 && (i64)n * ty->size > 0x7FFFFFFF) fail_at(at, "this array is too large");
        return array_of(ty, n);
    }
    return ty;
}
static struct type *declarator(struct type *ty, struct name **name) {
    for (;;) {
        if (take('*')) ty = pointer_to(ty);
        else if (kw(t) == K_CONST || kw(t) == K_VOLATILE || kw(t) == K_RESTRICT) t = t->next;
        else if (kw(t) == K_ATTRIBUTE) attributes(NULL, NULL);
        else break;
    }
    if (is('(') && !type_starts(t->next) && !(t->next->kind == T_PUNCT && t->next->punct == ')')) { /* what stands in the brackets comes last */
        struct token *inner = t = t->next, *after;
        struct name *skip = NULL;
        struct obj *f = function;
        struct type dummy = t_int;
        declarator(&dummy, &skip);
        need(')');
        ty = array_or_function(ty);
        after = t;
        t = inner;
        ty = declarator(ty, name);
        t = after;
        function = f;
        return ty;
    }
    if (t->kind == T_ID && !t->id->kw) { if (!name) fail_at(t, "there is no name expected here"); *name = t->id; t = t->next; }
    ty = array_or_function(ty);
    if (kw(t) == K_ASM && !function) attributes(NULL, NULL);
    return ty;
}
struct type *type_name(void) { struct spec sp = {0}; struct type *y = specifiers(&sp); return declarator(y, NULL); }

/* ---- values that are known already ---- */
bool is_constant(struct node *n) {
    typed(n);
    switch (n->kind) {
    case N_NUM: case N_FNUM: return true;
    case N_ADD: case N_SUB: case N_MUL: case N_DIV: case N_MOD: case N_AND: case N_OR: case N_XOR: case N_SHL: case N_SHR: case N_EQ: case N_NE: case N_LT: case N_LE: case N_LOGAND: case N_LOGOR: return is_constant(n->a) && is_constant(n->b);
    case N_COND: return is_constant(n->a) && is_constant(n->b) && is_constant(n->c);
    case N_NEG: case N_NOT: case N_BITNOT: case N_CAST: return is_constant(n->a);
    case N_ADDR: { const struct node *m = n->a; while (m->kind == N_MEMBER) m = m->a; return m->kind == N_DEREF && is_constant(m->a); } /* offsetof */
    }
    return false;
}
double eval_float(struct node *n) {
    typed(n);
    if (is_int(n->ty) || n->ty->kind == Y_PTR) return n->ty->uns ? (double)(u64)eval(n, NULL) : (double)eval(n, NULL);
    double v;
    switch (n->kind) {
    case N_FNUM: v = n->fval; break;
    case N_ADD: v = eval_float(n->a) + eval_float(n->b); break;
    case N_SUB: v = eval_float(n->a) - eval_float(n->b); break;
    case N_MUL: v = eval_float(n->a) * eval_float(n->b); break;
    case N_DIV: v = eval_float(n->a) / eval_float(n->b); break;
    case N_NEG: v = -eval_float(n->a); break;
    case N_COND: v = eval(n->a, NULL) ? eval_float(n->b) : eval_float(n->c); break;
    case N_COMMA: v = eval_float(n->b); break;
    case N_CAST: v = eval_float(n->a); break;
    default: fail_at(n->at, "this value has to be known when it is compiled");
    }
    return n->ty->kind == Y_FLOAT ? (float)v : v;
}
static i64 fit(i64 v, const struct type *y) {
    switch (y->kind == Y_BOOL ? 0 : y->size) {
    case 0: return v != 0;
    case 1: return y->uns ? (i64)(u8)v : (i64)(i8)v;
    case 2: return y->uns ? (i64)(u16)v : (i64)(i16)v;
    case 4: return y->uns ? (i64)(u32)v : (i64)(i32)v;
    }
    return v;
}
static i64 place(struct node *n, struct obj **base) { /* the address of something */
    if (n->kind == N_VAR && base && !n->var->local) { *base = n->var; return 0; }
    if (n->kind == N_MEMBER) return place(n->a, base) + n->mem->off;
    if (n->kind == N_DEREF) return eval(n->a, base);
    if (n->kind == N_COMMA && n->a->kind == N_NOP) return place(n->b, base);
    fail_at(n->at, "this address is not known when it is compiled");
}
i64 eval(struct node *n, struct obj **base) { /* base: the value may be the address of something that lies somewhere */
    typed(n);
    bool u = n->a && n->a->ty && n->a->ty->uns;
    i64 a, b;
    if (n->a && n->a->ty && is_float(n->a->ty)) {
        double x, y;
        switch (n->kind) {
        case N_CAST: x = eval_float(n->a); return n->ty->kind == Y_BOOL ? x != 0 : fit(n->ty->uns && n->ty->size == 8 ? (i64)(u64)x : (i64)x, n->ty);
        case N_NOT: return !eval_float(n->a);
        case N_EQ: case N_NE: case N_LT: case N_LE: x = eval_float(n->a); y = eval_float(n->b); return n->kind == N_EQ ? x == y : n->kind == N_NE ? x != y : n->kind == N_LT ? x < y : x <= y;
        case N_LOGAND: case N_LOGOR: break;
        default: fail_at(n->at, "a whole number is expected");
        }
    }
    switch (n->kind) {
    case N_NUM: return (i64)n->val;
    case N_ADD: a = eval(n->a, base); return fit(a + eval(n->b, n->a->ty->kind == Y_PTR ? NULL : base), n->ty);
    case N_SUB: a = eval(n->a, base); return fit(a - eval(n->b, NULL), n->ty);
    case N_MUL: return fit(eval(n->a, NULL) * eval(n->b, NULL), n->ty);
    case N_DIV: case N_MOD:
        a = eval(n->a, NULL); b = eval(n->b, NULL);
        if (!b) fail_at(n->at, "a division by zero");
        if (b == -1 && !u) return fit(n->kind == N_DIV ? (i64)(0 - (u64)a) : 0, n->ty);
        if (n->kind == N_DIV) return fit(u ? (i64)((u64)a / (u64)b) : a / b, n->ty);
        return fit(u ? (i64)((u64)a % (u64)b) : a % b, n->ty);
    case N_AND: return eval(n->a, NULL) & eval(n->b, NULL);
    case N_OR: return eval(n->a, NULL) | eval(n->b, NULL);
    case N_XOR: return eval(n->a, NULL) ^ eval(n->b, NULL);
    case N_SHL: a = eval(n->a, NULL); return fit((i64)((u64)a << (eval(n->b, NULL) & 63)), n->ty);
    case N_SHR: a = eval(n->a, NULL); b = eval(n->b, NULL) & 63; return u ? (i64)((u64)a >> b) : a >> b;
    case N_EQ: return eval(n->a, NULL) == eval(n->b, NULL);
    case N_NE: return eval(n->a, NULL) != eval(n->b, NULL);
    case N_LT: a = eval(n->a, NULL); b = eval(n->b, NULL); return u ? (u64)a < (u64)b : a < b;
    case N_LE: a = eval(n->a, NULL); b = eval(n->b, NULL); return u ? (u64)a <= (u64)b : a <= b;
    case N_LOGAND: return (is_float(n->a->ty) ? eval_float(n->a) != 0 : eval(n->a, NULL) != 0) && (is_float(n->b->ty) ? eval_float(n->b) != 0 : eval(n->b, NULL) != 0);
    case N_LOGOR: return (is_float(n->a->ty) ? eval_float(n->a) != 0 : eval(n->a, NULL) != 0) || (is_float(n->b->ty) ? eval_float(n->b) != 0 : eval(n->b, NULL) != 0);
    case N_COND: return eval(n->a, NULL) ? eval(n->b, base) : eval(n->c, base);
    case N_COMMA: if (n->a->kind != N_NOP) break; return eval(n->b, base);
    case N_NEG: return fit((i64)(0 - (u64)eval(n->a, NULL)), n->ty);
    case N_NOT: return !eval(n->a, NULL);
    case N_BITNOT: return fit(~eval(n->a, NULL), n->ty);
    case N_CAST:
        a = eval(n->a, n->ty->size == 8 ? base : NULL);
        return n->ty->kind == Y_PTR ? a : fit(a, n->ty);
    case N_ADDR: return place(n->a, base);
    case N_VAR: if (n->ty->kind == Y_ARRAY || n->ty->kind == Y_FUNC) return place(n, base); break;
    case N_MEMBER: if (n->ty->kind == Y_ARRAY) return place(n, base); break;
    }
    fail_at(n->at, "this value has to be known when it is compiled");
}
static struct node *conditional(void);
i64 constant(void) {
    struct node *n = conditional();
    typed(n);
    if (!is_int(n->ty)) fail_at(n->at, "a whole number is expected");
    return eval(n, NULL);
}

/* ---- expressions ---- */
static struct node *unary(void);
static bool lasting(const struct node *n) { return n->kind == N_VAR || (n->kind == N_MEMBER && lasting(n->a)) || (n->kind == N_DEREF && n->a->kind == N_VAR && n->a->var->local); } /* can be named twice */
static struct node *twice(struct node *a, struct node **first) { /* makes a place that can be named twice; *first has to be done before */
    typed(a);
    *first = NULL;
    if (lasting(a)) return a;
    struct node *in = a;
    while (in->kind == N_MEMBER) in = in->a;
    if (in->kind == N_COMMA || in->kind == N_CALL) fail_at(a->at, "this is not a place where something can be stored");
    struct node *addr = mk(N_ADDR, a->at, in, NULL);
    typed(addr);
    struct obj *p = new_local(NULL, addr->ty);
    *first = mk_assign(mk_var(p, a->at), addr, a->at);
    struct node *d = mk(N_DEREF, a->at, mk_var(p, a->at), NULL);
    typed(d);
    if (in == a) return d;
    struct node *chain[32];
    int k = 0;
    for (struct node *m = a; m != in; m = m->a) { if (k == 32) fail_at(a->at, "too many structures inside each other"); chain[k++] = m; }
    while (k--) d = mk_member(d, chain[k]->mem, chain[k]->at);
    return d;
}
static struct node *after(struct node *first, struct node *n) { if (!first) return n; struct node *c = mk(N_COMMA, n->at, first, n); typed(c); return c; }
static struct node *change(int kind, struct node *a, struct node *b, struct token *at) { /* a = a op b */
    struct node *first, *p = twice(a, &first), *op = kind == N_ADD ? mk_add(p, b, at) : mk(kind, at, p, b);
    typed(op);
    return after(first, mk_assign(p, op->ty->kind == Y_PTR || p->ty->kind == Y_PTR ? op : mk_cast(op, p->ty), at));
}
static struct node *step(struct node *a, int by, bool post, struct token *at) {
    struct node *one = mk_num(1, &t_int, at);
    typed(a);
    if (!is_scalar(a->ty)) fail_at(at, "this cannot be counted up or down");
    if (!post) return change(by > 0 ? N_ADD : N_SUB, a, one, at);
    struct node *first, *p = twice(a, &first);
    struct obj *old = new_local(NULL, p->ty);
    struct node *keep = mk_assign(mk_var(old, at), p, at), *n = mk(N_COMMA, at, change(by > 0 ? N_ADD : N_SUB, p, one, at), mk_var(old, at));
    typed(n);
    n = after(first, after(keep, n));
    n->d = change(by > 0 ? N_ADD : N_SUB, a, one, at); /* when nobody asks for the old value */
    return n;
}
static struct member *find_member(struct type *y, struct name *n, struct member **outer) { /* outer: the nameless one it is in */
    for (struct member *m = y->members; m; m = m->next) {
        if (m->name == n) { *outer = NULL; return m; }
        if (!m->name && is_record(m->ty) && !m->bits) { struct member *o, *r = find_member(m->ty, n, &o); if (r) { *outer = m; return r; } }
    }
    return NULL;
}
static struct node *member_of(struct node *n, struct token *at) {
    typed(n);
    if (t->kind != T_ID) fail_at(t, "the name of a member is expected");
    if (!is_record(n->ty)) fail_at(at, n->ty->kind == Y_PTR ? "this is a pointer: '->' is needed" : "this is no structure");
    if (n->ty->size < 0) fail_at(at, "nothing is known about 'struct %s' but its name", n->ty->name ? n->ty->name->s : "");
    struct name *want = t->id;
    for (;;) {
        struct member *outer, *m = find_member(n->ty, want, &outer);
        if (!m) { char s[80]; type_text(n->ty, s, sizeof s); fail_at(t, "'%s' has no member '%s'", s, want->s); }
        if (!outer) { t = t->next; return mk_member(n, m, at); }
        n = mk_member(n, outer, at);
    }
}
static struct node *call(struct node *f, struct token *at) { /* behind the '(' */
    if (f->kind == N_DEREF) { typed(f); if (f->ty->kind == Y_FUNC) f = f->a; }
    typed(f);
    struct type *y = f->ty->kind == Y_PTR ? f->ty->base : f->ty;
    if (y->kind != Y_FUNC) fail_at(at, "this is not a function");
    struct node *n = mk(N_CALL, at, f, NULL), **l = &n->args;
    const struct type *p = y->params;
    n->ty = y->base;
    if (n->ty->size < 0) fail_at(at, "nothing is known about what this returns");
    while (!is(')')) {
        struct node *a = assign();
        typed(a);
        if (p) {
            struct node *as = mk_assign(mk_var(&(struct obj){.local = true, .ty = p->who->ty}, a->at), a, a->at); /* the same rules as for = */
            a = as->b;
            p = p->next;
        } else {
            if (!y->variadic && !y->old) fail_at(a->at, "too many arguments");
            if (a->ty->kind == Y_ARRAY || a->ty->kind == Y_FUNC) { struct node *q = mk(N_ADDR, a->at, a, NULL); q->ty = pointer_to(a->ty->kind == Y_ARRAY ? a->ty->base : a->ty); a = q; }
            else if (a->ty->kind == Y_FLOAT) a = mk_cast(a, &t_double);
            else if (is_int(a->ty) && a->ty->size < 4) a = mk_cast(a, &t_int);
            else if (a->ty->kind == Y_VOID) fail_at(a->at, "this has no value");
        }
        *l = a; l = &a->next;
        if (a->next) { /* the tree is used somewhere else too: hang a copy into this list */
            struct node *c = zalloc(sizeof *c); *c = *a; c->next = NULL; *l = NULL; fail_at(at, "xcc: internal error: an argument twice");
        }
        if (!is(')')) need(',');
    }
    if (p) fail_at(t, "an argument is missing");
    need(')');
    if (is_record(n->ty)) n->room = new_local(NULL, n->ty);
    return n;
}
static struct node *block(void);
static struct node *generic(struct token *at) {
    need('(');
    struct node *c = assign(), *hit = NULL, *other = NULL;
    typed(c);
    struct type *y = c->ty->kind == Y_ARRAY ? pointer_to(c->ty->base) : c->ty->kind == Y_FUNC ? pointer_to(c->ty) : c->ty;
    while (take(',')) {
        struct type *w = NULL;
        if (!take_kw(K_DEFAULT)) w = type_name();
        need(':');
        struct node *v = assign();
        if (!w) other = v; else if (!hit && same_type(y, w)) hit = v;
    }
    need(')');
    if (!hit && !other) fail_at(at, "none of the choices fits");
    return hit ? hit : other;
}
static struct node *primary(void) {
    struct token *at = t;
    struct node *n;
    if (take('(')) {
        if (is('{')) { /* a block with a value */
            if (!function) fail_at(at, "this is only possible inside a function");
            n = mk(N_STMTS, at, block()->a, NULL);
            need(')');
            struct node *l = n->a;
            while (l && l->next) l = l->next;
            n->ty = &t_void;
            if (l && l->kind == N_EXPR) { typed(l->a); n->ty = l->a->ty; }
            return n;
        }
        n = expr();
        need(')');
        return n;
    }
    switch (t->kind) {
    case T_NUM:
        t = t->next;
        if (!is_float(at->ty)) return mk_num((i64)at->ival, at->ty, at);
        n = mk(N_FNUM, at, NULL, NULL); n->fval = at->fval; n->ty = at->ty;
        return n;
    case T_CHAR: t = t->next; return mk_num((i64)at->ival, &t_int, at);
    case T_STR: {
        size_t len = 1;
        for (struct token *k = t; k->kind == T_STR; k = k->next) len += k->slen - 1;
        char *s = zalloc(len + 1);
        len = 0;
        for (; t->kind == T_STR; t = t->next) { memcpy(s + len, t->str, t->slen - 1); len += t->slen - 1; }
        return mk_var(string_object(s, len + 1), at);
    }
    case T_ID: break;
    default: fail_at(t, t->kind == T_EOF ? "the file ends in the middle of this" : "something with a value is expected here, not '%.*s'", MIN(t->len, 40), t->loc);
    }
    switch (t->id->kw) {
    case K_SIZEOF:
        t = t->next;
        if (is('(') && type_starts(t->next)) {
            struct token *open = t;
            t = t->next;
            struct type *y = type_name();
            need(')');
            if (is('{')) { t = open; n = unary(); typed(n); y = n->ty; }
            if (y->size < 0) fail_at(at, "nothing is known about the size of this");
            return mk_num(y->size, &t_ulong, at);
        }
        n = unary();
        typed(n);
        if (n->ty->size < 0) fail_at(at, "nothing is known about the size of this");
        return mk_num(n->ty->size, &t_ulong, at);
    case K_OFFSETOF: {
        t = t->next; need('(');
        struct type *y = type_name();
        need(',');
        n = mk(N_DEREF, at, mk_cast(mk_num(0, &t_long, at), pointer_to(y)), NULL);
        n = member_of(n, at);
        while (!is(')')) if (take('.')) n = member_of(n, at); else { need('['); n = mk(N_DEREF, at, mk_add(n, expr(), at), NULL); typed(n); need(']'); }
        need(')');
        n = mk_cast(mk(N_ADDR, at, n, NULL), &t_ulong);
        return n;
    }
    case K_ALIGNOF: { t = t->next; need('('); struct type *y = type_name(); need(')'); return mk_num(y->align, &t_ulong, at); }
    case K_GENERIC: t = t->next; return generic(at);
    case K_VA_START:
        t = t->next; need('(');
        n = mk(N_VA_START, at, assign(), NULL);
        if (take(',')) assign();
        need(')');
        if (!function || !function->va_area) fail_at(at, "this function has no '...'");
        typed(n->a);
        if (n->a->ty->kind == Y_ARRAY) { struct node *p = mk(N_ADDR, at, n->a, NULL); p->ty = pointer_to(n->a->ty->base); n->a = p; }
        n->ty = &t_void;
        return n;
    case K_VA_CLASS: { /* 0: general registers, 1: xmm, 2: memory */
        t = t->next; need('(');
        struct type *y = type_name();
        need(')');
        int g, f;
        if (y->size < 0) fail_at(at, "nothing is known about the size of this");
        if (is_record(y) && y->size <= 16) { arg_classes(y, &g, &f); if (f) fail_at(at, "xcc cannot take a structure with fractions from '...'"); return mk_num(0, &t_int, at); }
        return mk_num(is_record(y) ? 2 : is_float(y), &t_int, at);
    }
    }
    if (t->id->kw) fail_at(t, "'%s' cannot stand here", t->id->s);
    struct sym *s = t->id->sym;
    if (!s) {
        if (!strcmp(t->id->s, "__func__") && function) { t = t->next; return mk_var(string_object(function->name->s, (size_t)function->name->len + 1), at); }
        fail_at(t, t->next->kind == T_PUNCT && t->next->punct == '(' ? "there is no function '%s'; is an #include missing?" : "'%s' is not known", t->id->s);
    }
    t = t->next;
    if (s->kind == S_ENUM) return mk_num(s->val, s->ty, at);
    if (s->kind != S_VAR) fail_at(at, "a type cannot stand here");
    return mk_var(s->obj, at);
}
static struct node *compound(struct type *y, struct token *at) { /* (type){...} */
    if (!function) { struct obj *o = new_global(NULL, y); o->is_static = o->defined = true; init_global(o); return mk_var(o, at); }
    struct obj *v = new_local(NULL, y);
    struct node *i = init_local(v, at), *n = mk(N_COMMA, at, i, mk_var(v, at));
    n->ty = v->ty;
    return n;
}
static struct node *postfix(void) {
    struct node *n;
    struct token *at = t;
    if (is('(') && type_starts(t->next)) { t = t->next; struct type *y = type_name(); need(')'); n = compound(y, at); } else n = primary();
    for (;;) {
        at = t;
        if (take('(')) n = call(n, at);
        else if (take('[')) { struct node *i = expr(); need(']'); n = mk(N_DEREF, at, mk_add(n, i, at), NULL); if (n->a->ty == NULL) typed(n->a); typed(n); }
        else if (take('.')) n = member_of(n, at);
        else if (take(P2('-', '>'))) { n = mk(N_DEREF, at, n, NULL); typed(n); n = member_of(n, at); }
        else if (take(P2('+', '+'))) n = step(n, 1, true, at);
        else if (take(P2('-', '-'))) n = step(n, -1, true, at);
        else return n;
    }
}
static struct node *cast_(void) {
    struct token *at = t;
    if (!is('(') || !type_starts(t->next)) return unary();
    t = t->next;
    struct type *y = type_name();
    need(')');
    if (is('{')) { t = at; return unary(); }
    struct node *n = cast_();
    typed(n);
    if (n->ty->kind == Y_ARRAY || n->ty->kind == Y_FUNC) { struct node *p = mk(N_ADDR, at, n, NULL); p->ty = pointer_to(n->ty->kind == Y_ARRAY ? n->ty->base : n->ty); n = p; }
    if (y->kind != Y_VOID && (!is_scalar(y) || !is_scalar(n->ty) || (is_float(y) && n->ty->kind == Y_PTR) || (is_float(n->ty) && y->kind == Y_PTR))) { if (is_record(y) && same_type(y, n->ty)) return n; fail_at(at, "this cast is not possible"); }
    struct node *c = mk_cast(n, y);
    c->at = at;
    return c;
}
static struct node *unary(void) {
    struct token *at = t;
    struct node *n;
    if (take('+')) { n = mk(N_NEG, at, mk(N_NEG, at, cast_(), NULL), NULL); return n; }
    if (take('-')) {
        n = cast_();
        typed(n);
        if (n->kind == N_FNUM) { n->fval = -n->fval; return n; }
        if (n->kind == N_NUM && n->ty->size >= 4) return mk_num(fit((i64)(0 - n->val), n->ty), n->ty, at);
        return mk(N_NEG, at, n, NULL);
    }
    if (take('!')) return mk(N_NOT, at, cast_(), NULL);
    if (take('~')) return mk(N_BITNOT, at, cast_(), NULL);
    if (take('*')) { n = cast_(); typed(n); if (n->ty->kind == Y_FUNC) return n; n = mk(N_DEREF, at, n, NULL); typed(n); return n; }
    if (take('&')) { n = cast_(); typed(n); if (n->kind == N_DEREF && n->a->ty->kind == Y_PTR && n->ty->kind != Y_ARRAY) return n->a; return mk(N_ADDR, at, n, NULL); }
    if (take(P2('+', '+'))) return step(unary(), 1, false, at);
    if (take(P2('-', '-'))) return step(unary(), -1, false, at);
    return postfix();
}
static const struct { int punct, rank, kind; bool swap; } ops[] = {
    {'*', 10, N_MUL}, {'/', 10, N_DIV}, {'%', 10, N_MOD}, {'+', 9, N_ADD}, {'-', 9, N_SUB}, {P2('<', '<'), 8, N_SHL}, {P2('>', '>'), 8, N_SHR}, {'<', 7, N_LT}, {'>', 7, N_LT, true},
    {P2('<', '='), 7, N_LE}, {P2('>', '='), 7, N_LE, true}, {P2('=', '='), 6, N_EQ}, {P2('!', '='), 6, N_NE}, {'&', 5, N_AND}, {'^', 4, N_XOR}, {'|', 3, N_OR}, {P2('&', '&'), 2, N_LOGAND}, {P2('|', '|'), 1, N_LOGOR},
};
static struct node *binary(int rank) {
    struct node *a = cast_();
    for (;;) {
        int i = 0;
        if (t->kind != T_PUNCT) return a;
        while (i < (int)ARRAY_LEN(ops) && ops[i].punct != t->punct) i++;
        if (i == (int)ARRAY_LEN(ops) || ops[i].rank < rank) return a;
        struct token *at = t;
        t = t->next;
        struct node *b = binary(ops[i].rank + 1);
        a = ops[i].kind == N_ADD ? mk_add(a, b, at) : ops[i].swap ? mk(ops[i].kind, at, b, a) : mk(ops[i].kind, at, a, b);
        typed(a);
    }
}
static struct node *conditional(void) {
    struct node *c = binary(1);
    struct token *at = t;
    if (!take('?')) return c;
    struct node *n = mk(N_COND, at, c, NULL);
    if (is(':')) { /* a ?: b */
        typed(c);
        struct obj *v = new_local(NULL, c->ty->kind == Y_ARRAY ? pointer_to(c->ty->base) : c->ty);
        n->a = mk_assign(mk_var(v, at), c, at);
        n->b = mk_var(v, at);
    } else n->b = expr();
    need(':');
    n->c = conditional();
    typed(n);
    return n;
}
struct node *assign(void) {
    struct node *a = conditional();
    struct token *at = t;
    if (t->kind != T_PUNCT) return a;
    if (is('=')) {
        t = t->next;
        typed(a);
        if (!is_lvalue(a)) fail_at(at, "this is not a place where something can be stored");
        return mk_assign(a, assign(), at);
    }
    static const struct { int punct, kind; } two[] = {{P2('+', '='), N_ADD}, {P2('-', '='), N_SUB}, {P2('*', '='), N_MUL}, {P2('/', '='), N_DIV}, {P2('%', '='), N_MOD}, {P2('&', '='), N_AND}, {P2('|', '='), N_OR}, {P2('^', '='), N_XOR}, {P3('<', '<', '='), N_SHL}, {P3('>', '>', '='), N_SHR}};
    for (int i = 0; i < (int)ARRAY_LEN(two); i++) if (is(two[i].punct)) {
        t = t->next;
        typed(a);
        if (!is_lvalue(a)) fail_at(at, "this is not a place where something can be stored");
        return change(two[i].kind, a, assign(), at);
    }
    return a;
}
struct node *expr(void) {
    struct node *a = assign();
    while (is(',')) { struct token *at = t; t = t->next; a = mk(N_COMMA, at, a, assign()); typed(a); }
    typed(a);
    return a;
}

/* ---- statements ---- */
static struct node *truth_of(void) { need('('); struct node *n = expr(); need(')'); struct node *k = mk(N_NOT, n->at, n, NULL); typed(k); return n; } /* the check is that of ! */
static struct node *effect(struct node *n) { return n->d && n->kind == N_COMMA ? n->d : n; } /* x++ without anybody who wants the old value */
static struct node *local_declaration(void);
static struct node *body(void) { return statement(); }
static struct node *jump_to(int l, struct token *at) { struct node *n = mk(N_GOTO, at, NULL, NULL); n->l_here = l; return n; }
static struct node *statement(void) {
    struct token *at = t;
    struct node *n;
    if (is('{')) return block();
    if (take(';')) return mk(N_NOP, at, NULL, NULL);
    if (t->kind == T_ID && !t->id->kw && t->next->kind == T_PUNCT && t->next->punct == ':') {
        n = mk(N_LABEL, at, NULL, NULL);
        n->label = t->id;
        t = t->next->next;
        n->a = is('}') ? mk(N_NOP, at, NULL, NULL) : statement();
        return n;
    }
    switch (kw(t)) {
    case K_RETURN: {
        t = t->next;
        struct type *y = function->ty->base;
        n = mk(N_RETURN, at, NULL, NULL);
        if (take(';')) { if (y->kind != Y_VOID) warn_at(at, "this function has to return a value"); return n; }
        struct node *v = expr();
        need(';');
        if (y->kind == Y_VOID) { if (v->ty->kind != Y_VOID) fail_at(at, "this function returns nothing"); n->a = NULL; struct node *e = mk(N_EXPR, at, v, NULL), *b = mk(N_BLOCK, at, e, NULL); e->next = n; return b; }
        n->a = mk_assign(mk_var(&(struct obj){.local = true, .ty = y}, at), v, at)->b;
        return n;
    }
    case K_IF: t = t->next; n = mk(N_IF, at, NULL, NULL); n->a = truth_of(); n->b = body(); if (take_kw(K_ELSE)) n->c = body(); return n;
    case K_WHILE: case K_FOR: case K_DO: {
        int kind = kw(t), b = l_break, c = l_next;
        t = t->next;
        n = mk(kind == K_DO ? N_DO : N_LOOP, at, NULL, NULL);
        n->l_break = l_break = new_label(); n->l_next = l_next = new_label();
        if (kind == K_WHILE) { n->a = truth_of(); n->c = body(); }
        else if (kind == K_DO) { n->c = body(); if (!take_kw(K_WHILE)) fail_at(t, "'while' is expected"); n->a = truth_of(); need(';'); }
        else {
            need('(');
            enter();
            if (type_starts(t)) n->d = local_declaration(); else if (!take(';')) { struct node *e = expr(); n->d = mk(N_EXPR, e->at, effect(e), NULL); need(';'); }
            if (!is(';')) { n->a = expr(); if (!is_scalar(n->a->ty)) fail_at(n->a->at, "this is neither true nor false"); }
            need(';');
            if (!is(')')) n->b = effect(expr());
            need(')');
            n->c = body();
            leave();
        }
        l_break = b; l_next = c;
        return n;
    }
    case K_SWITCH: {
        struct node *outer = cur_switch;
        int b = l_break;
        t = t->next;
        n = mk(N_SWITCH, at, NULL, NULL);
        need('('); n->a = expr(); need(')');
        if (!is_int(n->a->ty)) fail_at(at, "'switch' needs a whole number");
        n->a = mk_cast(n->a, common(n->a->ty, &t_int));
        n->l_break = l_break = new_label();
        cur_switch = n;
        n->b = body();
        cur_switch = outer; l_break = b;
        return n;
    }
    case K_CASE: case K_DEFAULT:
        if (!cur_switch) fail_at(at, "there is no 'switch' around this");
        n = mk(N_CASE, at, NULL, NULL);
        n->is_default = kw(t) == K_DEFAULT;
        t = t->next;
        if (!n->is_default) {
            n->from = n->to = fit(constant(), cur_switch->a->ty);
            if (take(P3('.', '.', '.'))) n->to = fit(constant(), cur_switch->a->ty);
            if (n->to < n->from) fail_at(at, "this range is empty");
        }
        for (struct node *c = cur_switch->cases; c; c = c->cases) if (c->is_default ? n->is_default : !n->is_default && c->from <= n->to && n->from <= c->to) fail_at(at, "there is another 'case' for this value");
        need(':');
        n->cases = cur_switch->cases;
        cur_switch->cases = n;
        n->a = is('}') ? mk(N_NOP, at, NULL, NULL) : statement();
        return n;
    case K_BREAK: if (!l_break) fail_at(at, "there is nothing to leave here"); t = t->next; need(';'); return jump_to(l_break, at);
    case K_CONTINUE: if (!l_next) fail_at(at, "there is no loop around this"); t = t->next; need(';'); return jump_to(l_next, at);
    case K_GOTO: t = t->next; if (t->kind != T_ID) fail_at(t, "the name of a label is expected"); n = mk(N_GOTO, at, NULL, NULL); n->label = t->id; t = t->next; need(';'); return n;
    case K_ASM: fail_at(at, "xcc does not support assembly in C");
    }
    n = expr();
    need(';');
    bool result = is('}') && t->next->kind == T_PUNCT && t->next->punct == ')'; /* the value of ({ ... }) */
    if (!result && ((n->kind >= N_ADD && n->kind <= N_LE) || (n->kind == N_VAR && !type_starts(at)))) warn_at(at, "this calculates something that nobody uses");
    return mk(N_EXPR, at, effect(n), NULL);
}
static struct node *block(void) {
    struct node *n = mk(N_BLOCK, t, NULL, NULL), **l = &n->a;
    need('{');
    enter();
    while (!is('}')) {
        if (t->kind == T_EOF) fail_at(n->at, "the '}' for this is missing");
        struct node *s = type_starts(t) && !(t->next->kind == T_PUNCT && t->next->punct == ':') ? local_declaration() : kw(t) == K_ASSERT ? local_declaration() : statement();
        *l = s;
        while (*l) l = &(*l)->next;
    }
    leave();
    t = t->next;
    return n;
}

/* ---- declarations ---- */
static void static_assert_(void) {
    struct token *at = t;
    t = t->next;
    need('(');
    i64 v = constant();
    const char *text = "this is not true";
    if (take(',')) { if (t->kind != T_STR) fail_at(t, "a text is expected"); text = t->str; t = t->next; }
    need(')'); need(';');
    if (!v) fail_at(at, "%s", text);
}
static struct obj *variable(struct name *n, struct type *ty, const struct spec *sp, struct token *at) { /* outside of functions, or extern */
    struct sym *s = here_(n, false);
    struct obj *o = s && s->kind == S_VAR ? s->obj : NULL;
    if (s && !o) fail_at(at, "'%s' is something else already", n->s);
    if (!o && !sp->stat && n->ext) { o = n->ext; declare(n, S_VAR, o->ty)->obj = o; }
    if (o) {
        if (!same_type(o->ty, ty)) { fail_at(at, "'%s' has been declared differently", n->s); }
        if (ty->kind == Y_ARRAY && ty->len >= 0) o->ty = ty;
        if (ty->kind == Y_FUNC && (o->ty->old || !o->defined)) o->ty = ty;
        return o;
    }
    o = new_global(n, ty);
    o->at = at;
    o->func = ty->kind == Y_FUNC;
    o->is_static = sp->stat;
    if (!sp->stat) n->ext = o;
    declare(n, S_VAR, ty)->obj = o;
    return o;
}
static struct node *local_declaration(void) {
    struct node *n = mk(N_BLOCK, t, NULL, NULL), **l = &n->a;
    if (kw(t) == K_ASSERT) { static_assert_(); return n; }
    struct spec sp = {0};
    want_align = 0;
    struct type *b = specifiers(&sp);
    if (take(';')) return n;
    do {
        struct name *name = NULL;
        struct token *at = t;
        struct type *y = declarator(b, &name);
        attributes(NULL, NULL);
        if (!name) fail_at(at, "a name is expected");
        if (sp.type_def) { declare(name, S_TYPE, y); continue; }
        if (y->kind == Y_FUNC || sp.ext) { variable(name, y, &sp, at); continue; }
        if (y->kind == Y_VOID) fail_at(at, "a variable cannot be void");
        if (here_(name, false)) fail_at(at, "'%s' exists already in this block", name->s);
        if (sp.stat) {
            struct obj *o = new_global(name, y);
            o->is_static = o->defined = true;
            o->at = at; o->align = want_align;
            declare(name, S_VAR, y)->obj = o;
            if (take('=')) init_global(o);
            if (o->ty->size < 0) fail_at(at, "nothing is known about the size of '%s'", name->s);
            continue;
        }
        struct obj *v = new_local(name, y);
        v->at = at; v->align = want_align;
        v->scope_from = at->line;
        declare(name, S_VAR, y)->obj = v;
        if (take('=')) { struct node *e = mk(N_EXPR, at, init_local(v, at), NULL); *l = e; l = &e->next; }
        if (v->ty->size < 0) fail_at(at, "nothing is known about the size of '%s'", name->s);
        if (v->ty->size > 700 * 1024) fail_at(at, "'%s' is too large for the stack; make it static", name->s);
    } while (take(','));
    need(';');
    return n;
}
static void function_body(struct obj *f, struct type *y) {
    if (f->defined) fail_at(f->at, "'%s' is defined twice", f->name->s);
    f->defined = true;
    f->ty = y;
    function = f;
    refs = &f->refs;
    enter();
    struct obj **last = &f->params;
    if (is_record(y->base) && y->base->size > 16) f->ret_area = new_local(NULL, pointer_to(y->base));
    for (struct type *p = y->params; p; p = p->next) {
        if (!p->who->name) fail_at(f->at, "a parameter of '%s' has no name", f->name->s);
        if (p->who->ty->size < 0) fail_at(f->at, "nothing is known about the size of the parameter '%s'", p->who->name->s);
        struct obj *v = zalloc(sizeof *v);
        *v = (struct obj){.name = p->who->name, .ty = p->who->ty, .at = f->at, .local = true, .scope_from = 0, .scope_to = 1 << 30};
        declare(v->name, S_VAR, v->ty)->obj = v;
        *last = v; last = &v->next;
    }
    if (y->variadic) f->va_area = new_local(NULL, array_of(&t_char, 176));
    l_break = l_next = 0;
    cur_switch = NULL;
    f->body = block();
    leave();
    for (struct obj *p = f->params; p; p = p->next) p->scope_to = 1 << 30;
    function = NULL;
    refs = NULL;
}
static void keywords(void) {
    static const struct { const char *s; int k; } w[] = {{"void", K_VOID}, {"char", K_CHAR}, {"short", K_SHORT}, {"int", K_INT}, {"long", K_LONG}, {"float", K_FLOAT}, {"double", K_DOUBLE}, {"signed", K_SIGNED}, {"unsigned", K_UNSIGNED}, {"_Bool", K_BOOL},
        {"struct", K_STRUCT}, {"union", K_UNION}, {"enum", K_ENUM}, {"typedef", K_TYPEDEF}, {"static", K_STATIC}, {"extern", K_EXTERN}, {"inline", K_INLINE}, {"__inline", K_INLINE}, {"__inline__", K_INLINE}, {"const", K_CONST}, {"volatile", K_VOLATILE},
        {"restrict", K_RESTRICT}, {"__restrict", K_RESTRICT}, {"register", K_REGISTER}, {"auto", K_AUTO}, {"_Noreturn", K_NORETURN}, {"typeof", K_TYPEOF}, {"__typeof__", K_TYPEOF}, {"__attribute__", K_ATTRIBUTE}, {"_Alignas", K_ALIGNAS},
        {"if", K_IF}, {"else", K_ELSE}, {"for", K_FOR}, {"while", K_WHILE}, {"do", K_DO}, {"switch", K_SWITCH}, {"case", K_CASE}, {"default", K_DEFAULT}, {"break", K_BREAK}, {"continue", K_CONTINUE}, {"goto", K_GOTO}, {"return", K_RETURN},
        {"sizeof", K_SIZEOF}, {"_Alignof", K_ALIGNOF}, {"_Static_assert", K_ASSERT}, {"__builtin_offsetof", K_OFFSETOF}, {"__va_start", K_VA_START}, {"__va_class", K_VA_CLASS}, {"_Generic", K_GENERIC}, {"asm", K_ASM}, {"__asm__", K_ASM}, {"__volatile__", K_VOLATILE}};
    for (int i = 0; i < (int)ARRAY_LEN(w); i++) name_of(w[i].s, (int)strlen(w[i].s))->kw = w[i].k;
}
void parse(struct token *tokens) { /* one file */
    static struct obj system_call;
    if (!system_call.name) {
        keywords();
        system_call = (struct obj){.name = name_of("__syscall", 9), .func = true, .defined = true, .ty = func_of(&t_long)};
        system_call.ty->old = true;
    }
    t = tokens;
    level = 0;
    scopes[0] = NULL;
    declare(system_call.name, S_VAR, system_call.ty)->obj = &system_call;
    while (t->kind != T_EOF) {
        if (kw(t) == K_ASSERT) { static_assert_(); continue; }
        if (take(';')) continue;
        struct spec sp = {0};
        want_align = 0;
        struct type *b = specifiers(&sp);
        if (take(';')) continue;
        for (bool first = true;; first = false) {
            struct name *name = NULL;
            struct token *at = t;
            struct type *y = declarator(b, &name);
            attributes(NULL, &sp.noret);
            if (!name) fail_at(at, "a name is expected");
            if (sp.type_def) { struct sym *old = here_(name, false); if (old && (old->kind != S_TYPE || !same_type(old->ty, y))) fail_at(at, "'%s' is something else already", name->s); if (!old) declare(name, S_TYPE, y); }
            else {
                if (y->kind == Y_VOID) fail_at(at, "a variable cannot be void");
                struct obj *o = variable(name, y, &sp, at);
                o->align = MAX(o->align, want_align);
                if (y->kind == Y_FUNC) { if (sp.inl && !sp.stat) o->is_static = true; if (first && is('{')) { o->at = at; function_body(o, y); break; } }
                else if (take('=')) { if (o->defined && !o->tentative) fail_at(at, "'%s' is defined twice", name->s); o->defined = true; o->tentative = false; refs = &o->refs; init_global(o); refs = NULL; }
                else if (!sp.ext && !o->defined) o->defined = o->tentative = true;
            }
            if (take(',')) continue;
            need(';');
            break;
        }
    }
    leave();
}
