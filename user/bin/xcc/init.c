/* Initial values: { ... } with everything C allows in it becomes a list of single values and where they go. */
#include "xcc.h"

struct entry { struct entry *next; struct member m; struct node *val; };
static struct entry *head, **tail;
static struct node *pending;            /* a value that has been read before it was clear where it belongs */

static void put(struct type *y, int off, const struct member *bits, struct node *v) {
    struct entry *e = zalloc(sizeof *e);
    e->m = bits ? *bits : (struct member){0};
    e->m.ty = y; e->m.off = off; e->m.at = v->at; e->m.next = NULL;
    e->val = v;
    *tail = e; tail = &e->next;
}
static struct node *next_value(void) { struct node *n = pending ? pending : assign(); pending = NULL; typed(n); return n; }
static bool for_text(const struct type *y, const struct token *k) { /* an array that takes the text at k */
    int unit = 1;
    if (y->kind != Y_ARRAY || k->kind != T_STR) return false;
    for (; k->kind == T_STR; k = k->next) unit = MAX(unit, k->unit);
    return y->base->kind == (unit == 1 ? Y_CHAR : unit == 2 ? Y_SHORT : Y_INT);
}
static int value(struct type *y, int off, const struct member *bits);
static int text(struct type *y, int off) { /* "..." for an array of characters, L"..." for one of wide ones; -> length of the array */
    struct token *at = t;
    int unit, len;
    char *s = joined(&unit, &len);
    int n = y->len < 0 ? len + 1 : y->len, use = MIN(n, len) * unit;
    if (y->len >= 0 && len > y->len) fail_at(at, "this text is longer than the array");
    int o = 0;
    for (; o + 8 <= use; o += 8) { u64 v; memcpy(&v, s + o, 8); put(&t_long, off + o, NULL, mk_num((i64)v, &t_long, at)); }
    for (; o < use; o++) put(&t_char, off + o, NULL, mk_num(s[o], &t_char, at));
    return n;
}
static struct member *named(struct member *m) { while (m && !m->name && !(is_record(m->ty) && !m->bits)) m = m->next; return m; } /* bit fields without a name take no value */
static bool more(void) { /* a comma, and another value for the same structure behind it */
    if (!is(',')) return false;
    const struct token *k = t->next;
    if (k->kind == T_PUNCT && (k->punct == '}' || k->punct == '.' || k->punct == '[')) return false;
    t = t->next;
    return true;
}
static void without_braces(struct type *y, int off) { /* inner braces may be left out */
    if (y->kind == Y_ARRAY) { if (y->len < 0) fail_at(t, "'{' is needed here"); for (int i = 0; i < y->len; i++) { if (i && !more()) return; value(y->base, off + i * y->base->size, NULL); } return; }
    bool first = true;
    for (struct member *m = named(y->members); m; m = named(m->next)) {
        if (!first && !more()) return;
        first = false;
        value(m->ty, off + m->off, m->bits ? m : NULL);
        if (y->kind == Y_UNION) return;
    }
}
static struct member *look(struct type *y, struct name *n, int *off) { /* also inside of nameless ones */
    for (struct member *m = y->members; m; m = m->next) {
        if (m->name == n) { *off += m->off; return m; }
        if (!m->name && is_record(m->ty) && !m->bits) { int o = *off + m->off; struct member *r = look(m->ty, n, &o); if (r) { *off = o; return r; } }
    }
    return NULL;
}
static void designated(struct type *y, int off, const struct member *bits) { /* further .a or [1] parts, then = and the value */
    for (;;) {
        struct token *at = t;
        if (take('.')) {
            if (!is_record(y) || t->kind != T_ID) fail_at(at, "there is no such member here");
            struct member *m = look(y, t->id, &off);
            if (!m) fail_at(t, "there is no member '%s'", t->id->s);
            t = t->next;
            y = m->ty; bits = m->bits ? m : NULL;
        } else if (take('[')) {
            if (y->kind != Y_ARRAY) fail_at(at, "this is not an array");
            i64 i = constant();
            need(']');
            if (i < 0 || (y->len >= 0 && i >= y->len)) fail_at(at, "this is outside of the array");
            off += (int)i * y->base->size;
            y = y->base; bits = NULL;
        } else break;
    }
    need('=');
    value(y, off, bits);
}
static int with_braces(struct type *y, int off) { /* behind the '{'; -> length of an array */
    int n = 0, i = 0;
    struct member *m = is_record(y) ? named(y->members) : NULL;
    while (!take('}')) {
        struct token *at = t;
        if (y->kind == Y_ARRAY) {
            i64 last;
            if (take('[')) {
                i64 from = last = constant();
                if (take(P3('.', '.', '.'))) last = constant();
                need(']');
                if (from < 0 || last < from || (y->len >= 0 && last >= y->len)) fail_at(at, "this is outside of the array");
                struct token *rest = t;
                for (i64 k = from; k <= last; k++) { t = rest; designated(y->base, off + (int)k * y->base->size, NULL); }
            } else {
                last = i;
                if (y->len >= 0 && i >= y->len) fail_at(at, "there are more values than places in the array");
                value(y->base, off + i * y->base->size, NULL);
            }
            i = (int)last + 1;
            n = MAX(n, i);
        } else {
            if (is('.')) {
                struct token *k = t->next;
                int o = 0;
                struct member *f = k->kind == T_ID ? look(y, k->id, &o) : NULL;
                designated(y, off, NULL);
                m = y->members; /* go on behind this one */
                while (m && f && m != f && !(!m->name && is_record(m->ty) && m->off <= o && o < m->off + MAX(m->ty->size, 1))) m = m->next;
                m = m && y->kind == Y_STRUCT ? named(m->next) : NULL;
            } else {
                if (!m) fail_at(at, "there are more values than members");
                value(m->ty, off + m->off, m->bits ? m : NULL);
                m = y->kind == Y_STRUCT ? named(m->next) : NULL;
            }
        }
        if (!is('}')) need(',');
    }
    return n;
}
static int value(struct type *y, int off, const struct member *bits) { /* -> length of an array whose length is not known yet */
    if (y->size < 0 && y->kind != Y_ARRAY) fail_at(t, "nothing is known about the size of this");
    if (!pending && y->kind == Y_ARRAY) {
        if (for_text(y, t)) return text(y, off);
        const struct token *k = t->next;
        while (is('{') && k->kind == T_STR) k = k->next;
        if (is('{') && for_text(y, t->next) && k != t->next && k->kind == T_PUNCT && (k->punct == '}' || k->punct == ',')) { t = t->next; int n = text(y, off); take(','); need('}'); return n; }
    }
    if (!pending && take('{')) {
        if (is_scalar(y)) { if (take('}')) return 0; value(y, off, bits); take(','); need('}'); return 0; }
        return with_braces(y, off);
    }
    if (is_record(y)) {
        if (pending || t->kind != T_STR) {
            struct node *v = next_value();
            if (is_record(v->ty) && same_type(v->ty, y)) { put(y, off, NULL, v); return 0; }
            pending = v;
        }
        without_braces(y, off);
        return 0;
    }
    if (y->kind == Y_ARRAY) { without_braces(y, off); return 0; }
    put(y, off, bits, next_value());
    return 0;
}
static struct entry *all_of(struct obj *v) { /* reads what stands behind the = and settles the length of the array */
    struct entry *keep = head, **keep_tail = tail, *r;
    struct node *was = pending;
    head = NULL; tail = &head; pending = NULL;
    if (v->ty->kind == Y_ARRAY && !is('{') && !for_text(v->ty, t)) fail_at(t, "an array begins with '{'");
    int n = value(v->ty, 0, NULL);
    if (v->ty->kind == Y_ARRAY && v->ty->len < 0) v->ty = array_of(v->ty->base, n);
    r = head;
    head = keep; tail = keep_tail; pending = was;
    return r;
}

struct node *init_local(struct obj *v, struct token *at) {
    if (is_scalar(v->ty)) { struct entry *e = all_of(v); return e ? mk_assign(mk_var(v, at), e->val, at) : mk_assign(mk_var(v, at), mk_num(0, &t_int, at), at); }
    struct token *from = t;
    if (is_record(v->ty) && !is('{')) { struct node *x = assign(); typed(x); (void)from; return mk_assign(mk_var(v, at), x, at); }
    struct entry *e = all_of(v);
    struct node *r = mk(N_ZERO, at, NULL, NULL);
    r->var = v; r->ty = &t_void;
    for (; e; e = e->next) {
        struct member *m = zalloc(sizeof *m);
        *m = e->m;
        struct node *n = mk(N_COMMA, at, r, mk_assign(mk_member(mk_var(v, at), m, at), e->val, e->val->at));
        n->ty = n->b->ty;
        r = n;
    }
    return r;
}
void init_global(struct obj *v) {
    struct entry *e = all_of(v);
    if (v->ty->size < 0) fail_at(v->at, "nothing is known about the size of this");
    v->data = zalloc((size_t)v->ty->size + 1);
    for (; e; e = e->next) {
        struct type *y = e->m.ty;
        u8 *to = v->data + e->m.off;
        if (is_record(y)) { /* another one that is known already */
            struct node *n = e->val;
            while (n->kind == N_COMMA) n = n->b;
            if (n->kind != N_VAR || n->var->local || !n->var->defined) fail_at(e->val->at, "this value has to be known when it is compiled");
            if (n->var->data) memcpy(to, n->var->data, (size_t)y->size);
            for (struct reloc *r = n->var->rel; r; r = r->next) { struct reloc *c = zalloc(sizeof *c); *c = *r; c->at += e->m.off; c->next = v->rel; v->rel = c; }
            continue;
        }
        struct node *n = mk_assign(mk_var(&(struct obj){.local = true, .ty = y}, e->val->at), e->val, e->val->at)->b; /* converted, and checked */
        if (y->kind == Y_FLOAT) { float f = (float)eval_float(n); memcpy(to, &f, 4); continue; }
        if (y->kind == Y_DOUBLE) { double d = eval_float(n); memcpy(to, &d, 8); continue; }
        struct obj *base = NULL;
        i64 x = eval(n, &base);
        if (base) {
            if (y->size != 8) fail_at(e->val->at, "an address does not fit in here");
            struct reloc *r = zalloc(sizeof *r);
            *r = (struct reloc){v->rel, e->m.off, base, x};
            v->rel = r;
            x = 0;
        }
        if (e->m.bits) {
            u64 old = 0, mask = (e->m.width == 64 ? ~0ull : (1ull << e->m.width) - 1);
            memcpy(&old, to, (size_t)y->size);
            old = (old & ~(mask << e->m.bit)) | ((u64)x & mask) << e->m.bit;
            memcpy(to, &old, (size_t)y->size);
        } else memcpy(to, &x, (size_t)y->size);
    }
}
