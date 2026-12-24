/* xcc, the C compiler of Xevyron OS: one pass over each source file builds trees, then machine code for x86-64, then a program.
 *   lex.c   characters -> tokens          pre.c   the preprocessor
 *   type.c  types and what they become    parse.c declarations, statements, expressions -> trees
 *   init.c  initial values                gen.c   trees -> machine code
 *   link.c  code + the system library -> an ELF file with information for the debugger */
#pragma once
#include <xev.h>

/* ---- names: every identifier exists once, with everything it stands for ---- */
struct macro; struct sym; struct type; struct node; struct obj;
struct name { struct name *next; char *s; int len, kw; struct macro *mac; struct sym *sym, *tag; struct obj *lib, *ext; bool painted; }; /* lib: in the system library, ext: in one of the sources */
struct name *name_of(const char *s, int len);

/* ---- tokens ---- */
struct source { char *path, *text; int no; struct name *once; };
enum { T_EOF, T_ID, T_PUNCT, T_NUM, T_STR, T_CHAR, T_JUNK };
struct token {
    int kind, len, line, punct;             /* punct: up to three characters as a number */
    bool bol, space, fixed;                 /* first of its line; after a space; fixed: is not replaced by a macro any more */
    const char *loc;
    struct source *src;
    struct name *id;
    struct token *next;
    char *str; size_t slen;                 /* text of a literal, with its closing 0, in UTF-8 */
    int unit;                               /* bytes of one of its characters: 1, 2 for u"", 4 for L"" and U"" */
    u64 ival; double fval; struct type *ty; /* numbers */
};
#define P2(a, b) ((a) | (b) << 8)
#define P3(a, b, c) ((a) | (b) << 8 | (c) << 16)
extern struct token *t;                     /* the token that is looked at next */
struct source *source_open(const char *path);
struct token *scan(struct source *s);
char *joined(int *unit, int *n);            /* all texts that stand here one after the other, as they lie in memory; n: how many characters, without the closing 0 */
void number(struct token *k);               /* turns the text of a T_NUM into a value */
void preprocess_begin(void);                /* another file: only the macros of the command line stay */
struct token *preprocess(struct token *in);
void include_dir(const char *dir);
void define(const char *text);              /* NAME or NAME=VALUE */
NORETURN void fail_at(const struct token *at, const char *fmt, ...) PRINTF(2, 3);
void warn_at(const struct token *at, const char *fmt, ...) PRINTF(2, 3);
void *zalloc(size_t n);
char *text_of(const struct token *k);
bool is(int punct);
bool take(int punct);
void need(int punct);
extern int warnings;

enum { K_NONE, K_VOID, K_CHAR, K_SHORT, K_INT, K_LONG, K_FLOAT, K_DOUBLE, K_SIGNED, K_UNSIGNED, K_BOOL, K_STRUCT, K_UNION, K_ENUM, K_TYPEDEF, K_STATIC, K_EXTERN, K_INLINE, K_CONST,
    K_VOLATILE, K_RESTRICT, K_REGISTER, K_AUTO, K_NORETURN, K_TYPEOF, K_ATTRIBUTE, K_ALIGNAS, K_LASTDECL, K_IF, K_ELSE, K_FOR, K_WHILE, K_DO, K_SWITCH, K_CASE, K_DEFAULT, K_BREAK, K_CONTINUE, K_GOTO,
    K_RETURN, K_SIZEOF, K_ALIGNOF, K_ASSERT, K_OFFSETOF, K_VA_START, K_VA_CLASS, K_GENERIC, K_ASM };

/* ---- types ---- */
enum { Y_VOID, Y_BOOL, Y_CHAR, Y_SHORT, Y_INT, Y_LONG, Y_FLOAT, Y_DOUBLE, Y_PTR, Y_ARRAY, Y_FUNC, Y_STRUCT, Y_UNION };
struct member { struct member *next; struct name *name; struct type *ty; int off, bit, width; bool bits; struct token *at; };
struct type {
    int kind, size, align;                  /* size < 0: not known yet */
    bool uns, variadic, old, flexible;      /* uns: unsigned; old: () without a list of parameters */
    struct type *base;                      /* of a pointer or an array; what a function returns */
    int len;
    struct member *members;
    struct type *params, *next;
    struct name *name;                      /* the tag of a structure */
    struct param_name *who;                 /* a type in a list of parameters */
    int id;                                 /* for the debugger */
};
struct param_name { struct name *name; struct type *ty; }; /* ty: the type itself; the one in the list is a copy */
extern struct type t_void, t_bool, t_char, t_uchar, t_short, t_ushort, t_int, t_uint, t_long, t_ulong, t_float, t_double;
struct type *pointer_to(struct type *b);
struct type *array_of(struct type *b, int len);
struct type *func_of(struct type *ret);
bool is_int(const struct type *y), is_float(const struct type *y), is_num(const struct type *y), is_scalar(const struct type *y), is_record(const struct type *y);
bool same_type(const struct type *a, const struct type *b);
struct type *common(struct type *a, struct type *b);
void type_text(const struct type *y, char *out, size_t cap);

/* ---- what is defined ---- */
struct reloc { struct reloc *next; int at; struct obj *to; i64 add; };
struct ref { struct ref *next; struct obj *to; };
struct obj { /* a variable or a function */
    int from;                               /* number of the library it is in */
    struct obj *next;
    struct name *name;
    struct type *ty;
    struct token *at;
    bool local, func, defined, tentative, is_static, live, in_lib, is_const;
    int off, align;                         /* local: distance from rbp */
    u8 *data; struct reloc *rel;            /* initial value; NULL: zeros */
    struct node *body;
    struct obj *params, *locals, *va_area, *ret_area;
    struct ref *refs;
    int frame, scope_from, scope_to;        /* local: where in the code it is known */
    u64 addr; int size;
};
enum { S_VAR, S_TYPE, S_ENUM, S_TAG };
struct sym { struct sym *outer, *also; int kind, depth; struct name *name; struct type *ty; struct obj *obj; i64 val; };
extern struct obj *globals, *function;

/* ---- trees ---- */
enum { N_NUM, N_FNUM, N_VAR, N_ADDR, N_DEREF, N_MEMBER, N_ASSIGN, N_ADD, N_SUB, N_MUL, N_DIV, N_MOD, N_AND, N_OR, N_XOR, N_SHL, N_SHR, N_EQ, N_NE, N_LT, N_LE, N_NEG, N_NOT, N_BITNOT,
    N_LOGAND, N_LOGOR, N_COND, N_COMMA, N_CAST, N_CALL, N_STMTS, N_ZERO, N_VA_START, N_NOP,
    N_RETURN, N_IF, N_LOOP, N_DO, N_SWITCH, N_CASE, N_BLOCK, N_GOTO, N_LABEL, N_EXPR };
struct node {
    int kind;
    struct token *at;
    struct type *ty;
    struct node *next, *a, *b, *c, *d;      /* operands; a loop: condition, step, body, beginning */
    u64 val; double fval;
    struct obj *var;
    struct member *mem;
    struct node *args, *cases;
    struct obj *room;                       /* for a structure that a call returns */
    struct name *label;
    int l_break, l_next, l_here;            /* numbers of labels */
    i64 from, to;                           /* of a case */
    bool is_default;
};
struct node *mk(int kind, struct token *at, struct node *a, struct node *b);
struct node *mk_num(i64 v, struct type *ty, struct token *at);
struct node *mk_var(struct obj *v, struct token *at);
struct node *mk_cast(struct node *n, struct type *ty);
struct node *mk_member(struct node *n, struct member *m, struct token *at);
struct node *mk_add(struct node *a, struct node *b, struct token *at);
struct node *mk_assign(struct node *a, struct node *b, struct token *at);
bool is_lvalue(const struct node *n);
void arg_classes(const struct type *y, int *gp, int *fp); /* how many registers of each kind a value of this type travels in */
void typed(struct node *n);                 /* finds out what type an expression has */
struct node *assign(void), *expr(void);     /* read an expression */
i64 constant(void);
i64 eval(struct node *n, struct obj **base);
double eval_float(struct node *n);
bool is_constant(struct node *n);
struct type *type_name(void);
bool type_starts(const struct token *k);
struct obj *new_local(struct name *name, struct type *ty);
struct obj *new_global(struct name *name, struct type *ty);
struct obj *string_object(const char *s, size_t len);
int  new_label(void);
void refer(struct obj *o);
void parse(struct token *tokens);

/* ---- initial values ---- */
struct node *init_local(struct obj *v, struct token *at);   /* after the = */
void init_global(struct obj *v);

/* ---- output ---- */
extern u8 *code; extern int ncode;
void gen_start(struct obj *main_);          /* the first instruction of the program */
void gen_function(struct obj *f);
#define BASE 0x400000ull                    /* the program lies here, its code one page behind; the library has its own place, see sdk/xev.ld */
void code_fix(void);                        /* once everything has an address */
struct linemark { int at, line; struct source *src; };
extern struct linemark *marks; extern int nmarks;
#define LIBRARIES "/sys/sdk/lib"
void library_open(const char *path);        /* all names it offers become known */
int  link_program(const char *out, bool debug); /* -> size of the file */
