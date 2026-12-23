/* Everything that is used gets an address; then the program is written: its own parts, the system library as it is, and what a debugger needs. */
#include "xcc.h"
#include <xevyron/elf.h>
#include <string.h>

#define PAGE 4096ull
struct section { u32 name, type; u64 flags, addr, offset, size; u32 link, info; u64 align, entsize; } PACKED;
struct symbol { u32 name; u8 info, other; u16 index; u64 value, size; } PACKED;

/* ---- libraries: each is linked to a place of its own already and copied as a whole. Number 0 is the system, the others are in libs.list ---- */
struct library { char name[24], needs[96]; u8 *p; size_t size; bool used; };
static struct library libs[16];
static int nlibs;
static const struct section *sections(const struct library *l) { return (const void *)(l->p + ((const struct elf64_ehdr *)(const void *)l->p)->shoff); }
static void load(int number, const char *path) {
    struct library *l = &libs[number];
    l->p = read_file(path, &l->size);
    if (!l->p) die("xcc: the library %s is missing", path);
    const struct elf64_ehdr *h = (const void *)l->p;
    if (l->size < sizeof *h || *(const u32 *)(const void *)l->p != ELF_MAGIC) die("xcc: %s is not a library", path);
    const struct section *s = sections(l);
    for (int i = 0; i < h->shnum; i++) {
        if (s[i].type != 2) continue; /* the table of names */
        const struct symbol *y = (const void *)(l->p + s[i].offset);
        const char *names = (const char *)l->p + s[s[i].link].offset;
        for (u64 k = 1; k < s[i].size / sizeof *y; k++) {
            if (y[k].info >> 4 != 1 || !y[k].index || y[k].index >= 0xFF00 || y[k].other & 3 || !*(names + y[k].name)) continue; /* only the public ones, and none that belong to another library */
            struct name *n = name_of(names + y[k].name, (int)strlen(names + y[k].name));
            if (n->lib) continue;
            struct obj *o = zalloc(sizeof *o);
            o->name = n;
            o->in_lib = o->defined = true;
            o->func = (y[k].info & 15) == 2;
            o->addr = y[k].value; o->size = (int)y[k].size; o->from = number;
            n->lib = o;
        }
    }
}
void library_open(const char *path) { nlibs = 1; libs[0].used = true; load(0, path); }
static void link_with(int i) { /* with everything it needs */
    char w[24];
    if (libs[i].used) return;
    libs[i].used = true;
    for (const char *p = libs[i].needs; *p;) {
        p += strspn(p, " ");
        size_t n = strcspn(p, " ");
        strlcpy(w, p, MIN(n + 1, sizeof w));
        p += n;
        for (int k = 1; k < nlibs; k++) if (!strcmp(libs[k].name, w)) link_with(k);
    }
}
static void more_libraries(void) { /* only when the system does not have a name; reading them takes time */
    char line[128], path[PATH_MAX];
    struct reader r = {.fd = open(LIBRARIES "/libs.list", O_RDONLY)};
    if (r.fd < 0) return;
    while (read_line(&r, line, sizeof line) && nlibs < (int)ARRAY_LEN(libs)) {
        if (*line == '#' || !*line) continue;
        struct library *l = &libs[nlibs];
        size_t n = strcspn(line, " ");
        strlcpy(l->name, line, MIN(n + 1, sizeof l->name));
        strlcpy(l->needs, line + n, sizeof l->needs);
        snprintf(path, sizeof path, LIBRARIES "/%s.lib", l->name);
        load(nlibs++, path);
    }
    close(r.fd);
}

/* ---- what is used ---- */
static struct obj *todo[1 << 14];
static int ntodo;
static void use(struct obj *o) { if (o->live && o->size == -1) return; o->live = true; o->size = -1; if (ntodo == (int)ARRAY_LEN(todo)) die("xcc: the program is too large"); todo[ntodo++] = o; }
static void find_used(struct obj *first) {
    use(first);
    while (ntodo) {
        struct obj *o = todo[--ntodo];
        for (struct ref *r = o->refs; r; r = r->next) use(r->to);
        for (struct reloc *r = o->rel; r; r = r->next) use(r->to);
    }
}

/* ---- the file ---- */
struct buffer { u8 *p; size_t n, room; };
static void grow(struct buffer *b, size_t more) { if (b->n + more > b->room) { b->room = (b->n + more) * 3 / 2 + 4096; b->p = realloc(b->p, b->room); if (!b->p) die("xcc: not enough memory"); } }
static void add(struct buffer *b, const void *d, size_t n) { grow(b, n); if (d) memcpy(b->p + b->n, d, n); else memset(b->p + b->n, 0, n); b->n += n; }
static void line(struct buffer *b, const char *fmt, ...) PRINTF(2, 3);
static void line(struct buffer *b, const char *fmt, ...) { char s[600]; va_list ap; va_start(ap, fmt); int n = vsnprintf(s, sizeof s, fmt, ap); va_end(ap); add(b, s, (size_t)MIN(n, (int)sizeof s - 1)); }
static u32 label(struct buffer *b, const char *s) { u32 at = (u32)b->n; add(b, s, strlen(s) + 1); return at; }

/* The part for the debugger is text, one thing in each line; numbers of addresses in hexadecimal. See docs/DEBUG_FORMAT.md. */
static struct buffer info;
static int ntypes;
static int type_no(struct type *y);
static int describe(struct type *y) {
    char s[80];
    type_text(y, s, sizeof s);
    if (y->kind == Y_PTR || y->kind == Y_ARRAY) { int b = type_no(y->base); line(&info, "T %d %c %d %d %s\n", y->id, y->kind == Y_PTR ? '*' : '[', y->kind == Y_PTR ? 8 : y->len, b, s); }
    else if (is_record(y)) {
        for (struct member *m = y->members; m; m = m->next) type_no(m->ty);
        line(&info, "T %d %c %d 0 %s\n", y->id, y->kind == Y_STRUCT ? 's' : 'u', y->size, s);
        for (struct member *m = y->members; m; m = m->next) line(&info, "M %d %d %d %d %s\n", type_no(m->ty), m->off, m->bits ? m->bit : 0, m->bits ? m->width : 0, m->name ? m->name->s : "-");
    } else line(&info, "T %d %c %d 0 %s\n", y->id, y->kind == Y_FUNC ? 'f' : y->kind == Y_VOID ? 'v' : y->kind == Y_BOOL ? 'b' : is_float(y) ? 'd' : y->kind == Y_CHAR ? y->uns ? 'C' : 'c' : y->uns ? 'n' : 'i', y->size, s);
    return y->id;
}
static int type_no(struct type *y) { if (y->id) return y->id; y->id = ++ntypes; return describe(y); }
static void variable(char kind, const struct obj *v) { line(&info, "%c %d %d %d %d %s\n", kind, type_no(v->ty), v->off, v->scope_from, v->scope_to, v->name->s); }

int link_program(const char *out, bool debug) {
    struct name *mn = name_of("main", 4);
    if (!mn->ext || !mn->ext->defined || !mn->ext->func) die("error: there is no function 'main'");
    find_used(mn->ext);
    bool missing = false;
    for (struct obj *o = globals; o; o = o->next) if (o->live && !o->defined) {
        if (o->name && !o->name->lib && nlibs == 1) more_libraries();
        if (o->name && o->name->lib) { o->addr = o->name->lib->addr; link_with(o->name->lib->from); continue; }
        warn_at(o->at, "'%s' is used, but nobody defines it", o->name ? o->name->s : "?");
        missing = true;
    }
    if (missing) die("error: the program is not complete");
    gen_start(mn->ext);
    for (struct obj *o = globals; o; o = o->next) if (o->live && o->func && o->defined) gen_function(o);

    /* places: code, constants, variables with a value, variables without one */
    struct buffer part[2] = {{0}, {0}};
    u64 at[3];
    at[0] = BASE + PAGE + ALIGN_UP((u64)MAX(ncode, 1), PAGE);
    for (int k = 0; k < 3; k++) {
        u64 a = at[k];
        for (struct obj *o = globals; o; o = o->next) {
            if (!o->live || o->func || !o->defined || (k == 0) != (o->is_const && !o->rel) || (k == 2) != (!o->data && !o->is_const)) continue;
            u64 al = o->ty->size >= 16 ? 16 : (u64)MAX(o->align, MAX(o->ty->align, 1));
            a = ALIGN_UP(a, al);
            o->addr = a; o->size = o->ty->size;
            if (k < 2) { if (a - at[k] > part[k].n) add(&part[k], NULL, a - at[k] - part[k].n); add(&part[k], o->data, (size_t)o->ty->size); }
            a += (u64)MAX(o->ty->size, 1);
        }
        if (k < 2) { if (k == 0) a = ALIGN_UP(a, PAGE); at[k + 1] = k == 0 ? MAX(a, at[0]) : ALIGN_UP(at[1] + part[1].n, 16ull); } else at[2] = a;
    }
    u64 bss_end = at[2];
    for (struct obj *o = globals; o; o = o->next) if (o->live && o->defined && !o->func) for (struct reloc *r = o->rel; r; r = r->next) {
        u64 v = r->to->addr + (u64)r->add;
        memcpy(part[1].p + (o->addr - at[1]) + r->at, &v, 8);
    }
    code_fix();

    struct buffer f = {0}, syms = {0}, names = {0};
    const struct elf64_ehdr *lh = (const void *)libs[0].p;
    struct elf64_phdr ph[40];
    int n = 0;
    add(&f, NULL, PAGE);
    #define SEGMENT(fl, va, data, size, mem) do { if ((mem) > 0) { \
            while (f.n % PAGE != (va) % PAGE) add(&f, NULL, 1); \
            ph[n++] = (struct elf64_phdr){PT_LOAD, fl, f.n, va, va, size, mem, PAGE}; add(&f, data, size); } } while (0)
    SEGMENT(PF_R | PF_X, BASE + PAGE, code, (size_t)ncode, (u64)ncode);
    SEGMENT(PF_R, at[0], part[0].p, part[0].n, part[0].n);
    SEGMENT(PF_R | PF_W, at[1], part[1].p, part[1].n, bss_end - at[1]);
    for (int k = 0; k < nlibs; k++) {
        const struct elf64_phdr *lp = (const void *)(libs[k].p + ((const struct elf64_ehdr *)(const void *)libs[k].p)->phoff);
        for (int i = 0; libs[k].used && i < ((const struct elf64_ehdr *)(const void *)libs[k].p)->phnum && n < (int)ARRAY_LEN(ph); i++)
            if (lp[i].type == PT_LOAD) SEGMENT(lp[i].flags, lp[i].vaddr, libs[k].p + lp[i].offset, lp[i].filesz, lp[i].memsz);
    }

    if (debug) {
        static struct source *files[512];
        int nf = 0;
        line(&info, "XDEBUG 1\n");
        for (int i = 0; i < nmarks; i++) {
            int k = 0;
            while (k < nf && files[k] != marks[i].src) k++;
            if (k == nf && nf < (int)ARRAY_LEN(files)) { char full[PATH_MAX], cwd[PATH_MAX]; files[nf++] = marks[i].src; if (*files[k]->path == '/') strlcpy(full, files[k]->path, sizeof full); else { getcwd(cwd, sizeof cwd); path_join(full, sizeof full, cwd, files[k]->path); } line(&info, "F %d %s\n", k, full); }
            line(&info, "L %lx %d %d\n", (unsigned long)(BASE + PAGE + (u64)marks[i].at), k, marks[i].line);
        }
        for (struct obj *o = globals; o; o = o->next) {
            if (!o->live || !o->defined || !o->name) continue;
            if (!o->func) { int y = type_no(o->ty); line(&info, "G %lx %d %s\n", (unsigned long)o->addr, y, o->name->s); continue; }
            for (int pass = 0; pass < 2; pass++) for (struct obj *v = pass ? o->locals : o->params; v; v = v->next) if (v->name) type_no(v->ty);
            int y = type_no(o->ty->base);
            line(&info, "P %lx %x %d %s\n", (unsigned long)o->addr, o->size, y, o->name->s);
            for (struct obj *v = o->params; v; v = v->next) variable('A', v);
            for (struct obj *v = o->locals; v; v = v->next) if (v->name) variable('V', v);
        }
        struct symbol none = {0};
        add(&names, "", 1);
        add(&syms, &none, sizeof none);
        for (struct obj *o = globals; o; o = o->next) if (o->live && o->defined && o->name) {
            struct symbol y = {label(&names, o->name->s), (u8)(16 | (o->func ? 2 : 1)), 0, 0xFFF1, o->addr, (u64)o->size};
            add(&syms, &y, sizeof y);
        }
        for (int m = 0; m < nlibs; m++) if (libs[m].used) { /* the functions of the libraries: for lists of calls */
            const struct section *ls = sections(&libs[m]);
            int count = ((const struct elf64_ehdr *)(const void *)libs[m].p)->shnum;
            for (int i = 0; i < count; i++) if (ls[i].type == 2) for (u64 k = 1; k < ls[i].size / sizeof(struct symbol); k++) {
                struct symbol y = ((const struct symbol *)(const void *)(libs[m].p + ls[i].offset))[k];
                if ((y.info & 15) != 2 || y.index >= 0xFF00) continue;
                y.name = label(&names, (const char *)libs[m].p + ls[ls[i].link].offset + y.name);
                y.index = 0xFFF1; y.info = 16 | 2;
                add(&syms, &y, sizeof y);
            }
        }
        struct buffer sn = {0};
        struct section s[5] = {{0}};
        add(&sn, "", 1);
        s[1] = (struct section){label(&sn, ".symtab"), 2, 0, 0, 0, syms.n, 2, 1, 8, sizeof(struct symbol)};
        s[2] = (struct section){label(&sn, ".strtab"), 3, 0, 0, 0, names.n, 0, 0, 1, 0};
        s[3] = (struct section){label(&sn, ".xdebug"), 1, 0, 0, 0, info.n, 0, 0, 1, 0};
        s[4] = (struct section){label(&sn, ".shstrtab"), 3, 0, 0, 0, 0, 0, 0, 1, 0};
        s[4].size = sn.n;
        const struct buffer *what[5] = {NULL, &syms, &names, &info, &sn};
        for (int i = 1; i < 5; i++) { while (f.n % 8) add(&f, NULL, 1); s[i].offset = f.n; add(&f, what[i]->p, what[i]->n); }
        while (f.n % 8) add(&f, NULL, 1);
        u64 where_ = f.n;
        add(&f, s, sizeof s);
        ((struct elf64_ehdr *)(void *)f.p)->shoff = where_;
    }
    struct elf64_ehdr *h = (void *)f.p;
    u64 shoff = h->shoff;
    *h = *lh;
    h->phoff = sizeof *h; h->phnum = (u16)n; h->phentsize = sizeof *ph;
    h->shoff = shoff; h->shnum = debug ? 5 : 0; h->shentsize = sizeof(struct section); h->shstrndx = debug ? 4 : 0;
    memcpy(f.p + sizeof *h, ph, sizeof *ph * (size_t)n);
    unlink(out); /* the old one may be running */
    int e = write_file(out, f.p, f.n);
    if (!e) e = chmod(out, 0755);
    if (e) die("xcc: %s: %s", out, strerror(e));
    return (int)f.n;
}
