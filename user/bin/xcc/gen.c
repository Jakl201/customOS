/* Machine code. An expression leaves its value in rax or xmm0, a structure its address in rax; what has to wait lies on the stack. */
#include "xcc.h"

u8 *code; int ncode;
struct linemark *marks; int nmarks;
static int room, mroom, depth;
static struct { int at; struct obj *to; int label; i64 add; } *fix; static int nfix, fixroom;
static int *where, nlabels = 1, labelroom;
static int l_return;

static void byte(int b) { if (ncode + 16 > room) { room = room ? room * 2 : 65536; code = realloc(code, (size_t)room); if (!code) die("xcc: not enough memory"); } code[ncode++] = (u8)b; }
static void raw(const char *s, int n) { for (int i = 0; i < n; i++) byte((u8)s[i]); }
#define E(s) raw(s, (int)sizeof(s) - 1)
static void imm(i64 v) { for (int i = 0; i < 4; i++) byte((int)(v >> i * 8 & 255)); }
static void imm64(u64 v) { for (int i = 0; i < 8; i++) byte((int)(v >> i * 8 & 255)); }
static void later(struct obj *o, int label, i64 add) { /* four bytes that tell the distance to something */
    if (nfix == fixroom) { fixroom = fixroom ? fixroom * 2 : 4096; fix = realloc(fix, (size_t)fixroom * sizeof *fix); if (!fix) die("xcc: not enough memory"); }
    fix[nfix].at = ncode; fix[nfix].to = o; fix[nfix].label = label; fix[nfix++].add = add;
    imm(0);
}
int new_label(void) {
    if (nlabels + 1 >= labelroom) { labelroom = labelroom ? labelroom * 2 : 4096; where = realloc(where, (size_t)labelroom * sizeof *where); if (!where) die("xcc: not enough memory"); }
    where[nlabels] = -1;
    return nlabels++;
}
static void here(int l) { where[l] = ncode; }
static void jump(int l) { byte(0xE9); later(NULL, l, 0); }
static void jump_if(int cc, int l) { byte(0x0F); byte(0x80 | cc); later(NULL, l, 0); }
enum { CC_B = 2, CC_AE, CC_E, CC_NE, CC_BE, CC_A, CC_L = 12, CC_GE, CC_LE, CC_G };
void code_fix(void) {
    for (int i = 0; i < nfix; i++) {
        i64 to = fix[i].to ? (i64)fix[i].to->addr + fix[i].add : 0x400000 + 4096 + where[fix[i].label], d = to - (0x400000 + 4096 + fix[i].at + 4);
        if (d != (i32)d) die("xcc: the program is too large");
        for (int k = 0; k < 4; k++) code[fix[i].at + k] = (u8)(d >> k * 8);
    }
}

static void push(void) { byte(0x50); depth++; }
static void pop_rdi(void) { byte(0x5F); depth--; }
static void pushf(void) { E("\x48\x83\xEC\x08\xF2\x0F\x11\x04\x24"); depth++; }
static void popf(int r) { E("\xF2"); if (r > 7) byte(0x44); E("\x0F\x10"); byte(0x04 | (r & 7) << 3); byte(0x24); E("\x48\x83\xC4\x08"); depth--; }
static void number_to_rax(u64 v) {
    if (!v) E("\x31\xC0");
    else if (v <= 0xFFFFFFFFu) { byte(0xB8); imm((i64)v); }
    else if ((i64)v == (i32)v) { E("\x48\xC7\xC0"); imm((i64)v); }
    else { E("\x48\xB8"); imm64(v); }
}
static void lea_local(int off) { E("\x48\x8D\x85"); imm(off); }
static void address(struct obj *o) { if (o->local) lea_local(o->off); else { E("\x48\x8D\x05"); later(o, 0, 0); } }

static void gen(struct node *n);
static void gen_stmt(struct node *n);
static void gen_addr(struct node *n) {
    switch (n->kind) {
    case N_VAR: address(n->var); return;
    case N_DEREF: gen(n->a); return;
    case N_COMMA: gen(n->a); gen_addr(n->b); return;
    case N_MEMBER: gen_addr(n->a); if (n->mem->off) { E("\x48\x05"); imm(n->mem->off); } return;
    default: if (n->ty && is_record(n->ty)) { gen(n); return; } /* it leaves an address anyway */
    }
    fail_at(n->at, "this is not a place where something can be stored");
}
static void load(const struct type *y) {
    switch (y->kind) {
    case Y_ARRAY: case Y_FUNC: case Y_STRUCT: case Y_UNION: case Y_VOID: return;
    case Y_FLOAT: E("\xF3\x0F\x10\x00"); return;
    case Y_DOUBLE: E("\xF2\x0F\x10\x00"); return;
    }
    if (y->size == 1) { if (y->uns) E("\x0F\xB6\x00"); else E("\x0F\xBE\x00"); }
    else if (y->size == 2) { if (y->uns) E("\x0F\xB7\x00"); else E("\x0F\xBF\x00"); }
    else if (y->size == 4) { if (y->uns) E("\x8B\x00"); else E("\x48\x63\x00"); }
    else E("\x48\x8B\x00");
}
static void copy_record(int size) { /* from rax to rdi, rax = rdi afterwards */
    if (size <= 32) { /* a few moves */
        int o = 0;
        for (; size - o >= 8; o += 8) { E("\x48\x8B\x50"); byte(o); E("\x48\x89\x57"); byte(o); }
        for (; size - o >= 4; o += 4) { E("\x8B\x50"); byte(o); E("\x89\x57"); byte(o); }
        for (; size - o >= 1; o++) { E("\x8A\x50"); byte(o); E("\x88\x57"); byte(o); }
        E("\x48\x89\xF8");
        return;
    }
    E("\x48\x89\xC6\x48\x89\xFA\xB9"); imm(size); E("\xF3\xA4\x48\x89\xD0"); /* rep movsb */
}
static void store(const struct type *y) { /* the address is on the stack */
    pop_rdi();
    if (is_record(y)) { copy_record(y->size); return; }
    if (y->kind == Y_FLOAT) E("\xF3\x0F\x11\x07"); else if (y->kind == Y_DOUBLE) E("\xF2\x0F\x11\x07");
    else if (y->size == 1) E("\x88\x07"); else if (y->size == 2) E("\x66\x89\x07"); else if (y->size == 4) E("\x89\x07"); else E("\x48\x89\x07");
}
static void bits_load(const struct member *m) { /* the whole unit is in rax */
    E("\x48\xC1\xE0"); byte(64 - m->width - m->bit);
    if (m->ty->uns) E("\x48\xC1\xE8"); else E("\x48\xC1\xF8");
    byte(64 - m->width);
}
static void truth(const struct type *y) { /* sets the zero flag for 0 */
    if (y->kind == Y_FLOAT) E("\x0F\x57\xC9\x0F\x2E\xC1\x0F\x95\xC0\x0F\x9A\xC2\x08\xD0\x84\xC0");
    else if (y->kind == Y_DOUBLE) E("\x0F\x57\xC9\x66\x0F\x2E\xC1\x0F\x95\xC0\x0F\x9A\xC2\x08\xD0\x84\xC0");
    else if (y->size == 8) E("\x48\x85\xC0"); else E("\x85\xC0");
}
static void cast(const struct type *f, const struct type *to) {
    if (to->kind == Y_VOID || is_record(to) || to->kind == Y_ARRAY || to->kind == Y_FUNC) return;
    if (to->kind == Y_BOOL) { truth(f); if (!is_float(f)) E("\x0F\x95\xC0"); E("\x0F\xB6\xC0"); return; }
    if (is_float(f)) {
        if (is_float(to)) { if (f->kind != to->kind) { if (to->kind == Y_DOUBLE) E("\xF3\x0F\x5A\xC0"); else E("\xF2\x0F\x5A\xC0"); } return; }
        if (f->kind == Y_FLOAT) E("\xF3\x0F\x5A\xC0");
        if (to->size == 8 && to->uns) E("\x48\xB8\0\0\0\0\0\0\xE0\x43\x66\x48\x0F\x6E\xC8\x66\x0F\x2E\xC1\x73\x07\xF2\x48\x0F\x2C\xC0\xEB\x16\xF2\x0F\x5C\xC1\xF2\x48\x0F\x2C\xC0\x48\xB9\0\0\0\0\0\0\0\x80\x48\x31\xC8");
        else E("\xF2\x48\x0F\x2C\xC0");
    }
    if (is_float(to)) {
        if (f->size == 8 && f->uns) { /* above half the range the sign would be wrong: halve, convert, double */
            E("\x48\x85\xC0\x78\x07\xF2\x48\x0F\x2A\xC0\xEB\x15\x48\x89\xC2\x48\xD1\xE8\x83\xE2\x01\x48\x09\xD0\xF2\x48\x0F\x2A\xC0\xF2\x0F\x58\xC0");
        } else { if (f->size == 4 && f->uns) E("\x89\xC0"); else if (f->size == 4) E("\x48\x63\xC0"); E("\xF2\x48\x0F\x2A\xC0"); }
        if (to->kind == Y_FLOAT) E("\xF2\x0F\x5A\xC0");
        return;
    }
    if (to->size == 1) { if (to->uns) E("\x0F\xB6\xC0"); else E("\x0F\xBE\xC0"); }
    else if (to->size == 2) { if (to->uns) E("\x0F\xB7\xC0"); else E("\x0F\xBF\xC0"); }
    else if (to->size == 8 && f->size == 4) { if (f->uns) E("\x89\xC0"); else E("\x48\x63\xC0"); }
    else if (to->size == 8 && f->size < 4 && !f->uns) E("\x48\x63\xC0");
}

/* ---- calls, as the System V ABI wants them ---- */
static bool eight_float(const struct type *y, int lo, int hi, int off) { /* is there nothing but fractions between these bytes? */
    if (is_record(y)) { for (const struct member *m = y->members; m; m = m->next) if (!eight_float(m->ty, lo, hi, off + m->off)) return false; return true; }
    if (y->kind == Y_ARRAY) { for (int i = 0; i < y->len; i++) if (!eight_float(y->base, lo, hi, off + y->base->size * i)) return false; return true; }
    return off < lo || off >= hi || is_float(y);
}
static bool in_memory(const struct type *y) { return is_record(y) && y->size > 16; }
static void classes(const struct type *y, int *gp, int *fp) { /* how many registers of each kind */
    *gp = *fp = 0;
    if (is_record(y)) { for (int o = 0; o < y->size; o += 8) if (eight_float(y, o, o + 8, 0)) ++*fp; else ++*gp; }
    else if (is_float(y)) *fp = 1; else *gp = 1;
}
void arg_classes(const struct type *y, int *gp, int *fp) { if (in_memory(y)) *gp = *fp = 0; else classes(y, gp, fp); }
static void push_record(const struct type *y) { /* its address is in rax */
    int sz = (int)ALIGN_UP((unsigned)y->size, 8u);
    E("\x48\x81\xEC"); imm(sz);
    E("\x48\x89\xE7");
    copy_record(y->size);
    depth += sz / 8;
}
static void gen_call(struct node *n) {
    struct { struct node *n; bool stack; } a[64];
    int na = 0, gp = 0, fp = 0, onstack = 0;
    struct type *ret = n->ty;
    bool hidden = in_memory(ret);
    if (n->a->kind == N_VAR && !strcmp(n->a->var->name->s, "__syscall")) { /* number and up to six arguments */
        static const char *const pops[] = {"\x58", "\x5F", "\x5E", "\x5A", "\x41\x5A", "\x41\x58", "\x41\x59"};
        for (struct node *p = n->args; p; p = p->next) a[na++].n = p;
        for (int i = na - 1; i >= 0; i--) { gen(a[i].n); push(); }
        for (int i = 0; i < na && i < 7; i++) { raw(pops[i], (int)strlen(pops[i])); depth--; }
        E("\x0F\x05");
        return;
    }
    if (hidden) gp = 1;
    for (struct node *p = n->args; p; p = p->next) {
        int g, f;
        if (na == 64) fail_at(n->at, "too many arguments");
        classes(p->ty, &g, &f);
        a[na].n = p;
        a[na].stack = in_memory(p->ty) || (is_record(p->ty) ? gp + g > 6 || fp + f > 8 : g ? gp >= 6 : fp >= 8);
        if (a[na].stack) onstack += is_record(p->ty) ? (p->ty->size + 7) / 8 : 1; else { gp += g; fp += f; }
        na++;
    }
    bool odd = (depth + onstack) & 1;
    if (odd) { E("\x48\x83\xEC\x08"); depth++; }
    for (int pass = 0; pass < 2; pass++) for (int i = na - 1; i >= 0; i--) if (a[i].stack == !pass) {
        gen(a[i].n);
        if (is_record(a[i].n->ty)) push_record(a[i].n->ty); else if (is_float(a[i].n->ty)) pushf(); else push();
    }
    if (hidden) { lea_local(n->room->off); push(); }
    bool direct = n->a->kind == N_VAR && n->a->var->func;
    if (!direct) gen(n->a);
    static const char *const pops[] = {"\x5F", "\x5E", "\x5A", "\x59", "\x41\x58", "\x41\x59"};
    int g = 0, f = 0;
    #define POP_GP() do { raw(pops[g], (int)strlen(pops[g])); g++; depth--; } while (0)
    if (hidden) POP_GP();
    for (int i = 0; i < na; i++) {
        if (a[i].stack) continue;
        const struct type *y = a[i].n->ty;
        if (is_record(y)) { for (int o = 0; o < y->size; o += 8) if (eight_float(y, o, o + 8, 0)) popf(f++); else POP_GP(); }
        else if (is_float(y)) popf(f++); else POP_GP();
    }
    if (direct) { byte(0xB8); imm(f); byte(0xE8); later(n->a->var, 0, 0); }
    else { E("\x49\x89\xC2\xB8"); imm(f); E("\x41\xFF\xD2"); }
    int clean = onstack + odd;
    if (clean) { E("\x48\x81\xC4"); imm(clean * 8); depth -= clean; }
    if (is_record(ret) && !hidden) { /* it came in registers */
        int gi = 0, fi = 0;
        for (int o = 0; o < ret->size; o += 8) {
            int off = n->room->off + o;
            if (eight_float(ret, o, o + 8, 0)) { E("\xF2\x0F\x11"); byte(fi++ ? 0x8D : 0x85); } else { byte(0x48); byte(0x89); byte(gi++ ? 0x95 : 0x85); }
            imm(off);
        }
        lea_local(n->room->off);
    } else if (ret->kind == Y_BOOL) E("\x0F\xB6\xC0"); /* other compilers leave anything in the upper bits */
    else if (is_int(ret) && ret->size < 4) cast(&t_int, ret);
    else if (ret->kind == Y_INT && !ret->uns) E("\x48\x63\xC0");
}

/* ---- expressions ---- */
static bool simple(const struct node *n) { return n->kind == N_NUM && (i64)n->val == (i32)n->val; }
static void operands(struct node *a, struct node *b) { /* a in rax, b in rdi */
    if (simple(b)) { gen(a); E("\x48\xC7\xC7"); imm((i64)b->val); return; }
    if (b->kind == N_VAR && b->var->local && (b->ty->size == 8 || b->ty->size == 4) && is_scalar(b->ty) && !is_float(b->ty)) {
        gen(a);
        if (b->ty->size == 8) E("\x48\x8B\xBD"); else if (b->ty->uns) E("\x8B\xBD"); else E("\x48\x63\xBD");
        imm(b->var->off);
        return;
    }
    gen(b); push(); gen(a); pop_rdi();
}
static void set(int cc) { byte(0x0F); byte(0x90 | cc); E("\xC0\x0F\xB6\xC0"); }
static void gen_float_op(struct node *n) {
    const struct type *y = n->a->ty;
    gen(n->b); pushf(); gen(n->a); popf(1);
    int p = y->kind == Y_FLOAT ? 0xF3 : 0xF2;
    switch (n->kind) {
    case N_ADD: byte(p); E("\x0F\x58\xC1"); return;
    case N_SUB: byte(p); E("\x0F\x5C\xC1"); return;
    case N_MUL: byte(p); E("\x0F\x59\xC1"); return;
    case N_DIV: byte(p); E("\x0F\x5E\xC1"); return;
    }
    if (y->kind == Y_DOUBLE) byte(0x66);
    E("\x0F\x2E\xC8");
    if (n->kind == N_EQ) E("\x0F\x94\xC0\x0F\x9B\xC2\x20\xD0\x0F\xB6\xC0");
    else if (n->kind == N_NE) E("\x0F\x95\xC0\x0F\x9A\xC2\x08\xD0\x0F\xB6\xC0");
    else set(n->kind == N_LT ? CC_A : CC_AE);
}
static int compare(struct node *n) { /* whole numbers; -> the condition that is true */
    bool u = n->a->ty->uns;
    operands(n->a, n->b);
    if (n->a->ty->size == 8) byte(0x48);
    E("\x39\xF8");
    return n->kind == N_EQ ? CC_E : n->kind == N_NE ? CC_NE : n->kind == N_LT ? u ? CC_B : CC_L : u ? CC_BE : CC_LE;
}
static void branch(struct node *n, int l_false) { /* goes on when n is true */
    if (n->kind >= N_EQ && n->kind <= N_LE && !is_float(n->a->ty)) { jump_if(compare(n) ^ 1, l_false); return; }
    if (n->kind == N_LOGAND) { branch(n->a, l_false); branch(n->b, l_false); return; }
    if (n->kind == N_NOT) { int l = new_label(); branch(n->a, l); jump(l_false); here(l); return; }
    gen(n);
    truth(n->ty);
    jump_if(CC_E, l_false);
}
static void gen(struct node *n) {
    int l1, l2;
    switch (n->kind) {
    case N_NOP: return;
    case N_NUM: number_to_rax(n->val); return;
    case N_FNUM:
        if (n->ty->kind == Y_FLOAT) { union { float f; u32 u; } v = {.f = (float)n->fval}; byte(0xB8); imm(v.u); E("\x66\x0F\x6E\xC0"); }
        else { union { double f; u64 u; } v = {.f = n->fval}; E("\x48\xB8"); imm64(v.u); E("\x66\x48\x0F\x6E\xC0"); }
        return;
    case N_VAR:
        if (n->var->local && is_scalar(n->ty) && !is_float(n->ty) && n->ty->size >= 4) { if (n->ty->size == 8) E("\x48\x8B\x85"); else if (n->ty->uns) E("\x8B\x85"); else E("\x48\x63\x85"); imm(n->var->off); return; }
        gen_addr(n); load(n->ty); return;
    case N_MEMBER: gen_addr(n); load(n->ty); if (n->mem->bits) bits_load(n->mem); return;
    case N_DEREF: gen(n->a); load(n->ty); return;
    case N_ADDR: gen_addr(n->a); return;
    case N_ASSIGN:
        if (n->a->kind == N_VAR && n->a->var->local && !is_record(n->ty)) { /* straight to its place */
            gen(n->b);
            const struct type *y = n->ty;
            if (y->kind == Y_FLOAT) E("\xF3\x0F\x11\x85"); else if (y->kind == Y_DOUBLE) E("\xF2\x0F\x11\x85");
            else if (y->size == 1) E("\x88\x85"); else if (y->size == 2) E("\x66\x89\x85"); else if (y->size == 4) E("\x89\x85"); else E("\x48\x89\x85");
            imm(n->a->var->off);
            return;
        }
        gen_addr(n->a); push(); gen(n->b);
        if (n->a->kind == N_MEMBER && n->a->mem->bits) {
            const struct member *m = n->a->mem;
            u64 mask = (m->width == 64 ? ~0ull : (1ull << m->width) - 1) << m->bit;
            E("\x49\x89\xC0"); /* the value goes on */
            E("\x48\xC1\xE0"); byte(m->bit);
            E("\x48\xB9"); imm64(mask); E("\x48\x21\xC8\x48\xF7\xD1");
            E("\x48\x89\xC2\x48\x8B\x04\x24"); load(m->ty); E("\x48\x21\xC8\x48\x09\xD0");
            store(m->ty);
            E("\x4C\x89\xC0");
            return;
        }
        store(n->ty);
        return;
    case N_COMMA: gen(n->a); gen(n->b); return;
    case N_STMTS: for (struct node *s = n->a; s; s = s->next) gen_stmt(s); return;
    case N_CAST: gen(n->a); cast(n->a->ty, n->ty); return;
    case N_ZERO: { /* a variable with nothing in it */
        int sz = n->var->ty->size;
        if (sz <= 64) { E("\x31\xC0"); int o = 0; for (; sz - o >= 8; o += 8) { E("\x48\x89\x85"); imm(n->var->off + o); } for (; o < sz; o++) { E("\x88\x85"); imm(n->var->off + o); } return; }
        E("\x48\x8D\xBD"); imm(n->var->off); byte(0xB9); imm(sz); E("\x31\xC0\xF3\xAA");
        return;
    }
    case N_COND: l1 = new_label(); l2 = new_label(); branch(n->a, l1); gen(n->b); jump(l2); here(l1); gen(n->c); here(l2); return;
    case N_NOT: gen(n->a); truth(n->a->ty); set(CC_E); return;
    case N_LOGAND: l1 = new_label(); l2 = new_label(); branch(n->a, l1); branch(n->b, l1); number_to_rax(1); jump(l2); here(l1); number_to_rax(0); here(l2); return;
    case N_LOGOR: {
        int l3 = new_label();
        l1 = new_label(); l2 = new_label();
        branch(n->a, l1); jump(l3); here(l1); branch(n->b, l2); here(l3); number_to_rax(1); l3 = new_label(); jump(l3); here(l2); number_to_rax(0); here(l3);
        return;
    }
    case N_NEG:
        gen(n->a);
        if (n->ty->kind == Y_FLOAT) E("\xB8\0\0\0\x80\x66\x0F\x6E\xC8\x0F\x57\xC1"); else if (n->ty->kind == Y_DOUBLE) E("\x48\xB8\0\0\0\0\0\0\0\x80\x66\x48\x0F\x6E\xC8\x0F\x57\xC1");
        else if (n->ty->size == 8) E("\x48\xF7\xD8"); else E("\xF7\xD8");
        if (n->ty->kind == Y_INT && !n->ty->uns) E("\x48\x63\xC0");
        return;
    case N_BITNOT: gen(n->a); E("\x48\xF7\xD0"); if (n->ty->size == 4 && n->ty->uns) E("\x89\xC0"); return;
    case N_CALL: gen_call(n); return;
    case N_VA_START: { /* a: the list; the registers have been saved at the beginning of the function */
        int gp = 0, fp = 0, g, f;
        i64 over = 16;
        if (in_memory(function->ty->base)) gp = 1;
        for (struct obj *p = function->params; p; p = p->next) {
            classes(p->ty, &g, &f);
            if (in_memory(p->ty) || gp + g > 6 || fp + f > 8) over += ALIGN_UP((i64)p->ty->size, 8); else { gp += g; fp += f; }
        }
        gen(n->a);
        E("\xC7\x00"); imm(gp * 8); E("\xC7\x40\x04"); imm(48 + fp * 16);
        E("\x48\x8D\x95"); imm(over); E("\x48\x89\x50\x08\x48\x8D\x95"); imm(function->va_area->off); E("\x48\x89\x50\x10");
        return;
    }
    }
    if (n->kind < N_ADD || n->kind > N_LE) fail_at(n->at, "xcc does not know how to calculate this");
    if (is_float(n->a->ty)) { gen_float_op(n); return; }
    if (n->kind >= N_EQ) { set(compare(n)); return; }
    bool q = n->a->ty->size == 8, u = n->a->ty->uns;
    operands(n->a, n->b);
    #define W() do { if (q) byte(0x48); } while (0)
    switch (n->kind) {
    case N_ADD: W(); E("\x01\xF8"); break;
    case N_SUB: W(); E("\x29\xF8"); break;
    case N_MUL: W(); E("\x0F\xAF\xC7"); break;
    case N_AND: W(); E("\x21\xF8"); break;
    case N_OR: W(); E("\x09\xF8"); break;
    case N_XOR: W(); E("\x31\xF8"); break;
    case N_DIV: case N_MOD: if (u) { E("\x31\xD2"); W(); E("\xF7\xF7"); } else { W(); byte(0x99); W(); E("\xF7\xFF"); } if (n->kind == N_MOD) { W(); E("\x89\xD0"); } break;
    case N_SHL: E("\x89\xF9"); W(); E("\xD3\xE0"); break;
    case N_SHR: E("\x89\xF9"); W(); if (u) E("\xD3\xE8"); else E("\xD3\xF8"); break;
    }
    if (n->ty->kind == Y_INT && !n->ty->uns) E("\x48\x63\xC0"); /* an int in rax always has its sign in the upper half too */
}

/* ---- statements ---- */
static void mark(const struct token *at) {
    if (!at || !at->src || (nmarks && marks[nmarks - 1].line == at->line && marks[nmarks - 1].src == at->src)) return;
    if (nmarks == mroom) { mroom = mroom ? mroom * 2 : 2048; marks = realloc(marks, (size_t)mroom * sizeof *marks); if (!marks) die("xcc: not enough memory"); }
    marks[nmarks++] = (struct linemark){ncode, at->line, at->src};
}
static struct { struct name *name; int l; struct token *at; bool defined; } gotos[128];
static int ngotos;
static int goto_label(struct name *n, struct token *at, bool def) {
    int i = 0;
    while (i < ngotos && gotos[i].name != n) i++;
    if (i == ngotos) { if (i == (int)ARRAY_LEN(gotos)) fail_at(at, "too many labels in one function"); gotos[ngotos].name = n; gotos[ngotos].l = new_label(); gotos[ngotos].at = at; gotos[ngotos++].defined = false; }
    if (def) { if (gotos[i].defined) fail_at(at, "there are two labels '%s'", n->s); gotos[i].defined = true; }
    return gotos[i].l;
}
static void gen_stmt(struct node *n) {
    if (n->kind != N_BLOCK && n->kind != N_CASE && n->kind != N_LABEL && n->kind != N_NOP) mark(n->at);
    switch (n->kind) {
    case N_NOP: return;
    case N_BLOCK: for (struct node *s = n->a; s; s = s->next) gen_stmt(s); return;
    case N_EXPR: gen(n->a); return;
    case N_IF: {
        int l1 = new_label(), l2 = n->c ? new_label() : l1;
        branch(n->a, l1); gen_stmt(n->b);
        if (n->c) { jump(l2); here(l1); gen_stmt(n->c); }
        here(l2);
        return;
    }
    case N_LOOP: { /* a condition, b step, c body, d beginning */
        int l = new_label();
        if (n->d) gen_stmt(n->d);
        here(l);
        if (n->a) { mark(n->a->at); branch(n->a, n->l_break); }
        gen_stmt(n->c);
        here(n->l_next);
        if (n->b) { mark(n->b->at); gen(n->b); }
        jump(l);
        here(n->l_break);
        return;
    }
    case N_DO: { int l = new_label(); here(l); gen_stmt(n->c); here(n->l_next); mark(n->a->at); branch(n->a, n->l_break); jump(l); here(n->l_break); return; }
    case N_SWITCH: {
        gen(n->a);
        bool q = n->a->ty->size == 8;
        struct node *def = NULL;
        for (struct node *c = n->cases; c; c = c->cases) {
            c->l_here = new_label();
            if (c->is_default) { def = c; continue; }
            if (c->from == c->to && c->from == (i32)c->from) { W(); byte(0x3D); imm(c->from); jump_if(CC_E, c->l_here); }
            else { /* a range */
                E("\x48\x89\xC7\x48\xB9"); imm64((u64)c->from); E("\x48\x29\xCF\x48\xB9"); imm64((u64)c->to - (u64)c->from); E("\x48\x39\xCF"); jump_if(CC_BE, c->l_here);
            }
        }
        jump(def ? def->l_here : n->l_break);
        gen_stmt(n->b);
        here(n->l_break);
        return;
    }
    case N_CASE: here(n->l_here); gen_stmt(n->a); return;
    case N_LABEL: here(goto_label(n->label, n->at, true)); gen_stmt(n->a); return;
    case N_GOTO: jump(n->label ? goto_label(n->label, n->at, false) : n->l_here); return;
    case N_RETURN:
        if (n->a) {
            const struct type *y = n->a->ty;
            gen(n->a);
            if (in_memory(y)) { E("\x48\x8B\xBD"); imm(function->ret_area->off); copy_record(y->size); }
            else if (is_record(y)) { /* in registers; its address is in rax */
                int g = 0, f = 0;
                E("\x48\x89\xC7");
                for (int o = 0; o < y->size; o += 8) if (eight_float(y, o, o + 8, 0)) { E("\xF2\x0F\x10"); byte(f++ ? 0x4F : 0x47); byte(o); } else { E("\x48\x8B"); byte(g++ ? 0x57 : 0x47); byte(o); }
            }
        }
        jump(l_return);
        return;
    }
    fail_at(n->at, "xcc does not know this statement");
}
void gen_start(struct obj *m) { byte(0xE9); later(m, 0, 0); while (ncode % 16) byte(0xCC); }
void gen_function(struct obj *f) {
    int frame = 0, gp = 0, fp = 0, over = 16, start = ncode;
    function = f;
    f->addr = 0x400000 + 4096 + (u64)ncode;
    for (int pass = 0; pass < 2; pass++) for (struct obj *v = pass ? f->locals : f->params; v; v = v->next) {
        int al = v->align ? MAX(v->align, v->ty->align) : v->ty->kind == Y_ARRAY && v->ty->size >= 16 ? MAX(v->ty->align, 16) : MAX(v->ty->align, 1);
        frame = (int)ALIGN_UP((unsigned)(frame + MAX(v->ty->size, 1)), (unsigned)al);
        v->off = -frame;
    }
    frame = (int)ALIGN_UP((unsigned)frame, 16u);
    l_return = new_label();
    ngotos = depth = 0;
    if (nmarks && marks[nmarks - 1].line == f->at->line && marks[nmarks - 1].src == f->at->src) nmarks--;
    mark(f->at);
    E("\x55\x48\x89\xE5\x48\x81\xEC"); imm(frame);
    for (int o = 4096; o < frame; o += 4096) { E("\x48\x83\x8C\x24"); imm(frame - o); byte(0); } /* touch every page: the stack grows downwards step by step */
    static const char gprs[6] = {(char)0xBD, (char)0xB5, (char)0x95, (char)0x8D, (char)0x85, (char)0x8D};
    #define SAVE_GP(i, off, sz) do { int i_ = (i); if ((sz) == 2) byte(0x66); byte((sz) == 8 ? (i_ > 3 ? 0x4C : 0x48) : (i_ > 3 ? 0x44 : 0x40)); byte((sz) == 1 ? 0x88 : 0x89); byte((u8)gprs[i_]); imm(off); } while (0)
    if (f->va_area) {
        for (int i = 0; i < 6; i++) SAVE_GP(i, f->va_area->off + i * 8, 8);
        for (int i = 0; i < 8; i++) { E("\xF2\x0F\x11"); byte(0x85 | i << 3); imm(f->va_area->off + 48 + i * 16); }
    }
    if (in_memory(f->ty->base)) { SAVE_GP(0, f->ret_area->off, 8); gp = 1; }
    for (struct obj *p = f->params; p; p = p->next) {
        int g, x;
        classes(p->ty, &g, &x);
        if (in_memory(p->ty) || gp + g > 6 || fp + x > 8) { /* the caller has put it on the stack: copy it to its place */
            E("\x48\x8D\x85"); imm(over); E("\x48\x8D\xBD"); imm(p->off);
            copy_record(p->ty->size);
            over += (int)ALIGN_UP((unsigned)p->ty->size, 8u);
            continue;
        }
        for (int o = 0; o < p->ty->size; o += 8) {
            int left = p->ty->size - o;
            bool fl = is_record(p->ty) ? eight_float(p->ty, o, o + 8, 0) : is_float(p->ty);
            if (fl) { byte(left < 8 ? 0xF3 : 0xF2); E("\x0F\x11"); byte(0x85 | fp++ << 3); imm(p->off + o); }
            else if (left >= 8 || left == 4 || left == 2 || left == 1) { SAVE_GP(gp, p->off + o, MIN(left, 8)); gp++; }
            else { /* 3, 5, 6 or 7 bytes: one after the other */
                static const char movs[6][4] = {"\x48\x89\xF8", "\x48\x89\xF0", "\x48\x89\xD0", "\x48\x89\xC8", "\x4C\x89\xC0", "\x4C\x89\xC8"};
                raw(movs[gp++], 3);
                for (int k = 0; k < left; k++) { E("\x88\x85"); imm(p->off + o + k); E("\x48\xC1\xE8\x08"); }
            }
        }
    }
    gen_stmt(f->body);
    if (!strcmp(f->name->s, "main")) E("\x31\xC0");
    here(l_return);
    E("\xC9\xC3");
    for (int i = 0; i < ngotos; i++) if (!gotos[i].defined) fail_at(gotos[i].at, "there is no label '%s'", gotos[i].name->s);
    if (depth) die("xcc: internal error in %s: %d left on the stack", f->name->s, depth);
    while (ncode % 16) byte(0xCC);
    f->size = ncode - start;
}
