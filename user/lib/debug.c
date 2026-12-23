/* The debugger without a face: reads what xcc has written about a program (docs/DEBUG_FORMAT.md) and controls it with SYS_debug. */
#include "debug.h"
#include <xevyron/elf.h>

struct section { u32 name, type; u64 flags, addr, offset, size; u32 link, info; u64 align, entsize; } PACKED;
struct symbol { u32 name; u8 info, other; u16 index; u64 value, size; } PACKED;
struct ty { char kind; int size, base, first, count; const char *name; };   /* first, count: its members */
struct part { const char *name; int type, off, bit, width; };
struct row { u64 at; int file, line; };
struct var { const char *name; int type, off, from, to; bool arg; u64 at; };
struct fn { u64 at, end; const char *name; int ret, first, count; };
struct brk { u64 at; int file, line; u8 old; };
enum { RUN, STEP, FINISH };
struct dbg {
    char path[PATH_MAX];
    char *info; u8 *image;
    const char *files[512]; int nfiles;
    struct ty *types; struct part *parts; struct row *rows; struct var *vars, *globals; struct fn *fns;
    int ntypes, nparts, nrows, nvars, nglobals, nfns;
    const struct symbol *syms; const char *names; int nsyms;
    struct brk b[64]; int nb;
    struct brk once; u64 once_sp;           /* a breakpoint of our own, and how high the stack must be there */
    int pid, state, reason, code, mode, over, line, file; u32 tid; bool attached;
    u64 from_fn, step_from, step_bp;
    struct dbgregs r;
    char text[160];
};
#define D(op, a, buf, n) SC(debug, op, d->pid, a, buf, n)

/* ---- reading ---- */
static long num(char **s, int base) { while (**s == ' ') ++*s; return strtol(*s, s, base); }
static const char *rest(char **s) { while (**s == ' ') ++*s; return *s; }
static void *grown(void *p, int n, size_t size) { if (n & (n - 1) || (n && n < 64)) return p; void *q = realloc(p, size * (size_t)(n ? n * 2 : 64)); if (!q) die("not enough memory"); return q; }
#define ADD(list, n) (list = grown(list, n, sizeof *list), &list[n++])
static bool read_info(struct dbg *d) {
    char *s = d->info, *e;
    int last = 0; /* members follow their structure at once */
    if (strncmp(s, "XDEBUG 1\n", 9)) return false;
    for (; *s; s = e) {
        if ((e = strchr(s, '\n'))) *e++ = 0; else e = s + strlen(s);
        char k = *s++;
        switch (k) {
        case 'F': { int i = (int)num(&s, 10); if (i == d->nfiles && i < (int)ARRAY_LEN(d->files)) d->files[d->nfiles++] = rest(&s); break; }
        case 'L': { struct row *r = ADD(d->rows, d->nrows); r->at = (u64)num(&s, 16); r->file = (int)num(&s, 10); r->line = (int)num(&s, 10); if (r->file < 0 || r->file >= d->nfiles) return false; break; }
        case 'T': {
            int i = (int)num(&s, 10);
            if (i < 1 || i > 100000) return false;
            while (d->ntypes <= i) { struct ty *t = ADD(d->types, d->ntypes); memset(t, 0, sizeof *t); t->kind = 'v'; t->name = "?"; }
            struct ty *t = &d->types[last = i];
            while (*s == ' ') s++;
            t->kind = *s++; t->size = (int)num(&s, 10); t->base = (int)num(&s, 10); t->first = d->nparts; t->count = 0; t->name = rest(&s);
            break;
        }
        case 'M': { struct part *p = ADD(d->parts, d->nparts); p->type = (int)num(&s, 10); p->off = (int)num(&s, 10); p->bit = (int)num(&s, 10); p->width = (int)num(&s, 10); p->name = rest(&s); if (last) d->types[last].count++; break; }
        case 'G': { struct var *v = ADD(d->globals, d->nglobals); memset(v, 0, sizeof *v); v->at = (u64)num(&s, 16); v->type = (int)num(&s, 10); v->name = rest(&s); break; }
        case 'P': { struct fn *f = ADD(d->fns, d->nfns); f->at = (u64)num(&s, 16); f->end = f->at + (u64)num(&s, 16); f->ret = (int)num(&s, 10); f->name = rest(&s); f->first = d->nvars; f->count = 0; break; }
        case 'A': case 'V': {
            if (!d->nfns) return false;
            struct var *v = ADD(d->vars, d->nvars);
            v->type = (int)num(&s, 10); v->off = (int)num(&s, 10); v->from = (int)num(&s, 10); v->to = (int)num(&s, 10); v->name = rest(&s); v->arg = k == 'A'; v->at = 0;
            d->fns[d->nfns - 1].count++;
            break;
        }
        }
    }
    for (int i = 0; i < d->ntypes; i++) if (d->types[i].base < 0 || d->types[i].base >= d->ntypes) return false;
    for (int i = 0; i < d->nparts; i++) if (d->parts[i].type < 0 || d->parts[i].type >= d->ntypes) return false;
    for (int i = 0; i < d->nvars; i++) if (d->vars[i].type < 0 || d->vars[i].type >= d->ntypes) return false;
    for (int i = 0; i < d->nglobals; i++) if (d->globals[i].type < 0 || d->globals[i].type >= d->ntypes) return false;
    return d->nfns > 0;
}
struct dbg *dbg_open(const char *path, char *why, size_t cap) {
    size_t n;
    struct dbg *d = calloc(1, sizeof *d);
    u8 *f = read_file(path, &n);
    const struct elf64_ehdr *h = (const void *)f;
    if (!d) die("not enough memory");
    d->image = f;
    strlcpy(d->path, path, sizeof d->path);
    if (!f) { snprintf(why, cap, "%s cannot be read.", path_base(path)); free(d); return NULL; }
    if (n > sizeof *h && *(const u32 *)(const void *)f == ELF_MAGIC && h->shnum && h->shoff < n && (u64)h->shnum * sizeof(struct section) <= n - h->shoff && h->shstrndx < h->shnum) {
        const struct section *s = (const void *)(f + h->shoff), *names = &s[h->shstrndx];
        for (int i = 1; i < h->shnum; i++) {
            if (s[i].offset > n || s[i].size > n - s[i].offset || names->offset + s[i].name >= n) continue;
            if (s[i].type == 2 && s[i].link < h->shnum) { d->syms = (const void *)(f + s[i].offset); d->nsyms = (int)(s[i].size / sizeof(struct symbol)); d->names = (const char *)f + s[s[i].link].offset; }
            if (!strcmp((const char *)f + names->offset + s[i].name, ".xdebug") && (d->info = malloc(s[i].size + 1))) { memcpy(d->info, f + s[i].offset, s[i].size); d->info[s[i].size] = 0; }
        }
    }
    if (!d->info || !read_info(d)) { snprintf(why, cap, "%s says nothing about its source. Compile it with xcc, without the option -s.", path_base(path)); dbg_close(d); return NULL; }
    return d;
}
void dbg_end(struct dbg *d) {
    if (d->pid && d->state != DS_ENDED && d->state != DS_NONE) {
        if (d->attached) { dbg_pause(d); for (int i = 0; i < 20 && d->state == DS_RUNNING; i++) dbg_poll(d, 50); while (d->nb) { char f[PATH_MAX]; int l = dbg_breaks(d, 0, f, sizeof f); dbg_unbreak(d, f, l); } D(DBG_DETACH, 0, 0, 0); }
        else { int st; SC(kill, d->pid); SC(waitpid, d->pid, &st, 0); }
    }
    d->state = DS_NONE; d->pid = 0; d->once.at = 0;
}
void dbg_close(struct dbg *d) {
    dbg_end(d);
    free(d->info); free(d->image); free(d->types); free(d->parts); free(d->rows); free(d->vars); free(d->globals); free(d->fns); free(d);
}

/* ---- places in the code ---- */
static const struct fn *fn_at(const struct dbg *d, u64 a) { for (int i = 0; i < d->nfns; i++) if (a >= d->fns[i].at && a < d->fns[i].end) return &d->fns[i]; return NULL; }
static const struct row *row_at(const struct dbg *d, u64 a) { /* the last one that begins there or before */
    int lo = 0, hi = d->nrows;
    if (!fn_at(d, a)) return NULL;
    while (lo < hi) { int m = (lo + hi) / 2; if (d->rows[m].at <= a) lo = m + 1; else hi = m; }
    return lo ? &d->rows[lo - 1] : NULL;
}
static u64 body_of(const struct dbg *d, const struct fn *f) { /* where the parameters are in their places */
    for (int i = 0, k = 0; i < d->nrows; i++) if (d->rows[i].at >= f->at && d->rows[i].at < f->end && k++) return d->rows[i].at;
    return f->at;
}
const char *dbg_symbol(const struct dbg *d, u64 addr, u64 *offset) {
    const struct symbol *best = NULL;
    for (int i = 1; i < d->nsyms; i++) if ((d->syms[i].info & 15) == 2 && d->syms[i].value <= addr && addr < d->syms[i].value + MAX(d->syms[i].size, 1)) best = &d->syms[i];
    if (best && offset) *offset = addr - best->value;
    return best ? d->names + best->name : NULL;
}
i64 dbg_memory(struct dbg *d, u64 a, void *out, size_t n) {
    i64 r = D(DBG_READ, a, out, n);
    for (int i = 0; i <= d->nb; i++) { /* show the program as it is without us */
        const struct brk *b = i < d->nb ? &d->b[i] : &d->once;
        if (r > 0 && b->at && b->at >= a && b->at < a + (u64)r) ((u8 *)out)[b->at - a] = b->old;
    }
    return r;
}
static bool peek(struct dbg *d, u64 a, u64 *v) { return dbg_memory(d, a, v, 8) == 8; }

/* ---- breakpoints ---- */
static const struct brk *brk_at(const struct dbg *d, u64 a) { for (int i = 0; i < d->nb; i++) if (d->b[i].at == a) return &d->b[i]; return NULL; }
static bool plant(struct dbg *d, struct brk *b) { u8 trap = 0xCC; return dbg_memory(d, b->at, &b->old, 1) == 1 && D(DBG_WRITE, b->at, &trap, 1) == 1; }
static void pull(struct dbg *d, struct brk *b) { if (b->at) D(DBG_WRITE, b->at, &b->old, 1); }
static bool halted(struct dbg *d) { return d->state == DS_STOPPED; }
static int add_break(struct dbg *d, u64 at, int file, int line) {
    if (brk_at(d, at)) return line;
    if (d->nb == (int)ARRAY_LEN(d->b)) return -ENOSPC;
    struct brk b = {at, file, line, 0};
    if (d->state == DS_RUNNING) return -EBUSY;
    if (halted(d) && !plant(d, &b)) return -EFAULT;
    d->b[d->nb++] = b;
    return line;
}
static bool same_file(const char *full, const char *name) { if (*name == '/') return !strcmp(full, name); size_t a = strlen(full), b = strlen(name); return a >= b && !strcmp(full + a - b, name) && (a == b || full[a - b - 1] == '/'); }
int dbg_break(struct dbg *d, const char *file, int line) {
    const struct row *best = NULL;
    for (int i = 0; i < d->nrows; i++) { /* the first line from there on that has code */
        const struct row *r = &d->rows[i];
        if (r->line >= line && same_file(d->files[r->file], file) && (!best || r->line < best->line)) best = r;
    }
    if (!best) return -ENOENT;
    const struct fn *f = fn_at(d, best->at);
    return add_break(d, f && f->at == best->at ? body_of(d, f) : best->at, best->file, best->line);
}
int dbg_break_function(struct dbg *d, const char *name) {
    for (int i = 0; i < d->nfns; i++) if (!strcmp(d->fns[i].name, name)) { u64 a = body_of(d, &d->fns[i]); const struct row *r = row_at(d, a); return add_break(d, a, r ? r->file : 0, r ? r->line : 0); }
    return -ENOENT;
}
bool dbg_unbreak(struct dbg *d, const char *file, int line) {
    if (d->state == DS_RUNNING) return false;
    for (int i = 0; i < d->nb; i++) if (d->b[i].line == line && same_file(d->files[d->b[i].file], file)) { if (halted(d)) pull(d, &d->b[i]); d->b[i] = d->b[--d->nb]; return true; }
    return false;
}
int dbg_breaks(const struct dbg *d, int i, char *file, size_t cap) { if (i < 0 || i >= d->nb) return 0; strlcpy(file, d->files[d->b[i].file], cap); return d->b[i].line; }

/* ---- running ---- */
static int resume(struct dbg *d, int op) { d->state = DS_RUNNING; return (int)D(op, 0, 0, d->tid); }
static void no_once(struct dbg *d);
static void set_once(struct dbg *d, u64 at, u64 sp) { no_once(d); d->once = (struct brk){.at = at}; d->once_sp = sp; if (!plant(d, &d->once)) d->once.at = 0; }
static void no_once(struct dbg *d) { if (!brk_at(d, d->once.at)) pull(d, &d->once); d->once.at = 0; }
static bool one(struct dbg *d) { /* a single instruction, also from a breakpoint: that is taken out meanwhile. false: something else has happened */
    struct brk *b = d->once.at == d->r.rip ? &d->once : (struct brk *)brk_at(d, d->r.rip);
    struct dbgevent ev;
    if (b) pull(d, b);
    if (resume(d, DBG_STEP) < 0 || D(DBG_WAIT, 1000, &ev, 0) < 0) { if (b) plant(d, b); return false; }
    if (ev.kind == DBG_STEPPED) { d->r = ev.r; d->state = DS_STOPPED; if (b) plant(d, b); return true; }
    d->state = DS_STOPPED;
    if (b && ev.kind != DBG_EXITED) plant(d, b);
    extern bool dbg_event_(struct dbg *d, struct dbgevent *ev);
    dbg_event_(d, &ev);
    return false;
}
static int go(struct dbg *d) { /* on, past a breakpoint in this place */
    if ((brk_at(d, d->r.rip) || d->once.at == d->r.rip) && !one(d)) return d->state == DS_ENDED ? 0 : -EBUSY;
    return resume(d, DBG_CONTINUE);
}
static void stopped(struct dbg *d, int reason, const char *text) { no_once(d); d->mode = RUN; d->state = DS_STOPPED; d->reason = reason; strlcpy(d->text, text, sizeof d->text); }
static int is_call(struct dbg *d, u64 at, u64 *behind) { u8 c[3] = {0}; dbg_memory(d, at, c, 3); int n = c[0] == 0xE8 ? 5 : c[0] == 0x41 && c[1] == 0xFF && c[2] == 0xD2 ? 3 : 0; *behind = at + (u64)n; return n; }
static bool advance(struct dbg *d) { /* the step goes on until it reaches another line. true: it has */
    u64 end = clock_ms() + 15;
    while (d->mode == STEP) {
        u64 behind, back, sp = d->r.rsp;
        if (clock_ms() > end) { d->state = DS_RUNNING; return false; } /* go on at the next poll */
        if (is_call(d, d->r.rip, &behind)) {
            if (!one(d)) return true;
            const struct fn *f = fn_at(d, d->r.rip);
            if (!d->over && f) { set_once(d, body_of(d, f), 0); d->from_fn = 0; }
            else set_once(d, behind, sp);
            go(d);
            return false;
        }
        if (!one(d)) return true;
        const struct fn *f = fn_at(d, d->r.rip);
        if (!f) { /* returned to the library: run until somebody of us is called again, or the function that waits for it goes on */
            struct dbg_frame fr[32];
            int n = dbg_frames(d, fr, 32), i = 0;
            while (i < n && !fr[i].own) i++;
            d->mode = RUN;
            if (i < n) { d->mode = STEP; set_once(d, fr[i].rip, 0); }
            (void)back;
            go(d);
            return false;
        }
        const struct row *r = row_at(d, d->r.rip);
        if (r && r->at == d->r.rip && r->at != f->at && (r->line != d->line || r->file != d->file || f->at != d->from_fn || d->r.rip <= d->step_from)) { stopped(d, DW_STEP, "A step"); return true; }
    }
    return true;
}
static const char *const faults[32] = {[0] = "Division by zero", [4] = "Overflow", [6] = "Not an instruction", [13] = "Not allowed, or an address that cannot exist", [14] = "No memory at this address", [16] = "Error in a calculation", [17] = "An address that is not aligned", [19] = "Error in a calculation"};
bool dbg_event_(struct dbg *d, struct dbgevent *ev);
bool dbg_event_(struct dbg *d, struct dbgevent *ev) { /* true: stopped or ended */
    if (ev->kind == DBG_EXITED) {
        int st;
        d->state = DS_ENDED; d->reason = DW_END; d->code = ev->code; d->once.at = 0; d->mode = RUN;
        if (!d->attached) SC(waitpid, d->pid, &st, 0);
        snprintf(d->text, sizeof d->text, ev->code ? "The program has ended with %d" : "The program has ended", ev->code);
        return true;
    }
    d->r = ev->r; d->tid = ev->tid; d->state = DS_STOPPED;
    switch (ev->kind) {
    case DBG_STARTED:
        stopped(d, DW_START, "The program has started");
        return true;
    case DBG_BREAKPOINT: {
        u64 at = ev->r.rip - 1;
        bool ours = d->once.at == at;
        if (!ours && !brk_at(d, at)) { stopped(d, DW_BREAK, "A breakpoint in the program itself"); return true; }
        d->r.rip = at;
        D(DBG_SETREGS, 0, &d->r, d->tid);
        if (ours && (!d->once_sp || d->r.rsp >= d->once_sp)) {
            no_once(d);
            if (d->mode == FINISH || (d->mode == STEP && !d->from_fn)) { stopped(d, DW_STEP, d->mode == FINISH ? "The function has returned" : "A step"); return true; }
            if (brk_at(d, at) && !(row_at(d, at) && row_at(d, at)->at != at)) { stopped(d, DW_BREAK, "A breakpoint"); return true; }
            return advance(d);
        }
        if (ours) { go(d); return false; } /* the same function, called once more from inside */
        stopped(d, DW_BREAK, "A breakpoint");
        return true;
    }
    case DBG_STEPPED: return d->mode == STEP ? advance(d) : (stopped(d, DW_STEP, "A step"), true);
    case DBG_FAULT: {
        char s[160];
        const char *f = ev->vec >= 0 && ev->vec < 32 && faults[ev->vec] ? faults[ev->vec] : "A fault";
        if (ev->vec == 14) snprintf(s, sizeof s, "Crash: %s (0x%lx)", f, ev->addr); else snprintf(s, sizeof s, "Crash: %s", f);
        stopped(d, DW_CRASH, s);
        return true;
    }
    }
    stopped(d, DW_PAUSE, "Paused");
    return true;
}
bool dbg_poll(struct dbg *d, u64 ms) {
    u64 end = ms == FOREVER ? FOREVER : clock_ms() + ms;
    while (d->state == DS_RUNNING) {
        struct dbgevent ev;
        u64 now = clock_ms(), left = end == FOREVER ? 1000 : end > now ? MIN(end - now, 1000) : 0;
        bool stepping = d->mode == STEP && !d->once.at;
        i64 e = D(DBG_WAIT, stepping ? 0 : left, &ev, 0);
        if (!e) { if (dbg_event_(d, &ev)) return true; }
        else if (e == -ENOENT) { ev = (struct dbgevent){.kind = DBG_EXITED}; d->attached = true; return dbg_event_(d, &ev); }
        else if (stepping) { d->state = DS_STOPPED; if (advance(d)) return true; }
        if (clock_ms() >= end) break;
    }
    return false;
}
int dbg_start(struct dbg *d, char *const argv[], struct spawn_opts *o) {
    struct spawn_opts own = {.fds = {0, 1, 2}};
    if (!o) o = &own;
    o->flags |= SPAWN_TRACE;
    d->attached = false; d->mode = RUN; d->once.at = 0; d->tid = 0;
    int pid = spawn_with(d->path, argv, o);
    if (pid < 0) return pid;
    d->pid = pid; d->state = DS_RUNNING;
    dbg_poll(d, 5000);
    if (d->state != DS_STOPPED) return -EIO;
    for (int i = 0; i < d->nb; i++) plant(d, &d->b[i]);
    for (int i = 0; i < d->nfns; i++) if (!strcmp(d->fns[i].name, "main")) { /* from the first instruction to the first line */
        u64 at = body_of(d, &d->fns[i]);
        if (brk_at(d, at)) break;
        set_once(d, at, 0);
        d->mode = FINISH;
        go(d);
        dbg_poll(d, 5000);
        if (d->state == DS_STOPPED && d->reason == DW_STEP) stopped(d, DW_START, "The program has started");
        return pid;
    }
    go(d);
    dbg_poll(d, 5000);
    return pid;
}
int dbg_attach(struct dbg *d, int pid) {
    d->pid = pid;
    int e = (int)D(DBG_ATTACH, 0, 0, 0);
    if (e) { d->pid = 0; return e; }
    d->attached = true; d->state = DS_RUNNING; d->mode = RUN;
    dbg_poll(d, 3000);
    if (d->state != DS_STOPPED) return -EIO;
    for (int i = 0; i < d->nb; i++) plant(d, &d->b[i]);
    return 0;
}
int dbg_state(const struct dbg *d) { return d->state; }
int dbg_reason(const struct dbg *d) { return d->reason; }
int dbg_exit_code(const struct dbg *d) { return d->code; }
int dbg_pid(const struct dbg *d) { return d->pid; }
const char *dbg_text(const struct dbg *d) { return d->text; }
int dbg_continue(struct dbg *d) { if (!halted(d)) return -EBUSY; d->mode = RUN; return go(d); }
static int step(struct dbg *d, int over) {
    if (!halted(d)) return -EBUSY;
    const struct fn *f = fn_at(d, d->r.rip);
    if (!f) return dbg_out(d);
    const struct row *r = row_at(d, d->r.rip);
    d->mode = STEP; d->over = over; d->line = r ? r->line : 0; d->file = r ? r->file : 0; d->from_fn = f->at; d->step_from = d->r.rip;
    d->state = DS_RUNNING;
    return 0; /* dbg_poll does it */
}
int dbg_into(struct dbg *d) { return step(d, 0); }
int dbg_over(struct dbg *d) { return step(d, 1); }
int dbg_out(struct dbg *d) {
    if (!halted(d)) return -EBUSY;
    struct dbg_frame f[32];
    int n = dbg_frames(d, f, 32);
    for (int i = 1; i < n; i++) if (f[i].own) { set_once(d, f[i].rip, f[i - 1].own ? f[i - 1].rbp : 0); d->mode = FINISH; return go(d); }
    d->mode = RUN; /* nobody of us is waiting */
    return go(d);
}
int dbg_pause(struct dbg *d) { if (d->state != DS_RUNNING) return -EBUSY; if (d->mode == STEP && !d->once.at) { stopped(d, DW_PAUSE, "Paused"); return 0; } return (int)D(DBG_STOP, 0, 0, 0); }
bool dbg_registers(struct dbg *d, struct dbgregs *r) { if (!halted(d)) return false; *r = d->r; return true; }

/* ---- who has called whom ---- */
static bool behind_call(struct dbg *d, u64 a) { u8 c[5]; return dbg_memory(d, a - 5, c, 5) == 5 && (c[0] == 0xE8 || (c[2] == 0x41 && c[3] == 0xFF && c[4] == 0xD2)); }
static int frame_size(struct dbg *d, const struct fn *f) { u8 c[11]; i32 n = 0; if (dbg_memory(d, f->at, c, 11) == 11) memcpy(&n, c + 7, 4); return n; } /* push rbp; mov rbp, rsp; sub rsp, n */
static void fill(struct dbg *d, struct dbg_frame *f, u64 rip, u64 rbp, bool caller) {
    const struct fn *n = fn_at(d, rip);
    const struct row *r = row_at(d, caller ? rip - 1 : rip);
    const char *s = n ? n->name : dbg_symbol(d, rip, NULL);
    memset(f, 0, sizeof *f);
    f->rip = rip; f->rbp = rbp; f->own = n != NULL;
    strlcpy(f->func, s ? s : "?", sizeof f->func);
    if (r) { f->line = r->line; strlcpy(f->file, d->files[r->file], sizeof f->file); }
}
int dbg_frames(struct dbg *d, struct dbg_frame *out, int max) {
    static u64 w[2048];
    int n = 0;
    u64 rip = d->r.rip, rbp = d->r.rbp, sp = d->r.rsp;
    if (!halted(d) || max < 1) return 0;
    for (bool caller = false; n < max; caller = true) {
        const struct fn *f = fn_at(d, rip);
        fill(d, &out[n++], rip, rbp, caller);
        if (f) {
            u64 save, ret, in = rip - f->at;
            if (!caller && in == 0) { save = rbp; if (!peek(d, sp, &ret)) break; sp += 8; }          /* in front of push rbp */
            else if (!caller && in == 1) { if (!peek(d, sp, &save) || !peek(d, sp + 8, &ret)) break; sp += 16; }
            else {
                u8 c = 0;
                dbg_memory(d, rip, &c, 1);
                if (!caller && c == 0xC3) { save = rbp; if (!peek(d, sp, &ret)) break; sp += 8; }   /* in front of ret: rbp belongs to the caller again */
                else { if (!peek(d, rbp, &save) || !peek(d, rbp + 8, &ret)) break; sp = rbp + 16; }
            }
            rip = ret; rbp = save;
            if (!strcmp(f->name, "main") || !rip) break;
            if (fn_at(d, rip)) continue;
            if (n < max) fill(d, &out[n++], rip, rbp, true);
        }
        /* The library keeps no chain. What lies on the stack and points behind a call in one of our functions is where that goes on. */
        i64 have = dbg_memory(d, sp & ~7ull, w, sizeof w) / 8;
        bool found = false;
        for (int i = 0; i < have && !found; i++) {
            const struct fn *g = fn_at(d, w[i]);
            if (!g || w[i] == g->at || !behind_call(d, w[i])) continue;
            u64 at = (sp & ~7ull) + (u64)i * 8;
            int size = frame_size(d, g);
            for (int k = -1; k < i; k++) { /* its rbp was saved by somebody in between, or nobody has touched it */
                u64 b = k < 0 ? rbp : w[i - 1 - k], ret;
                if (b & 7 || b < at + 8 + (u64)size || b > at + 8 + (u64)size + 2048 || !peek(d, b + 8, &ret) || (strcmp(g->name, "main") && !dbg_symbol(d, ret, NULL))) continue;
                rip = w[i]; rbp = b; sp = at + 8; found = true;
                break;
            }
        }
        if (!found) break;
    }
    return n;
}

/* ---- values ---- */
static i64 number_at(struct dbg *d, const struct ty *t, u64 addr, int bit, int width, bool *ok) {
    u64 v = 0;
    int size = t->kind == '*' ? 8 : t->size;
    if (size > 8 || dbg_memory(d, addr, &v, (size_t)size) != size) { *ok = false; return 0; }
    bool sign = t->kind == 'i' || t->kind == 'c';
    int bits = width ? width : size * 8;
    v >>= bit;
    if (bits < 64) { v &= (1ull << bits) - 1; if (sign && v >> (bits - 1)) v |= ~0ull << bits; }
    return (i64)v;
}
static void character(char *s, size_t cap, int c) {
    const char *n = c == '\n' ? "\\n" : c == '\t' ? "\\t" : c == 0 ? "\\0" : c == '\'' ? "\\'" : c == '\\' ? "\\\\" : c == 27 ? "\\e" : c == '\r' ? "\\r" : NULL;
    if (n) snprintf(s, cap, "'%s'", n); else if (c >= 32 && c < 127) snprintf(s, cap, "'%c'", c); else *s = 0;
}
static void quote(char *s, size_t cap, const char *t, i64 n) {
    size_t k = 0;
    if (cap < 12) { *s = 0; return; }
    s[k++] = '"';
    i64 i = 0;
    for (; i < n && t[i] && k < cap - 8; i++) { if (t[i] == '\n') { s[k++] = '\\'; s[k++] = 'n'; } else if (t[i] == '"') { s[k++] = '\\'; s[k++] = '"'; } else if ((u8)t[i] >= 32) s[k++] = t[i]; else k += (size_t)snprintf(s + k, cap - k, "\\%o", t[i]); }
    while (k > 1 && i < n && t[i] && (s[k - 1] & 0xC0) == 0x80) k--; /* no half characters */
    s[k++] = '"';
    if (i < n && t[i]) { strlcpy(s + k, "...", cap - k); k += 3; }
    s[MIN(k, cap - 1)] = 0;
}
static void show(struct dbg *d, int type, u64 addr, int bit, int width, char *s, size_t cap, int depth) {
    const struct ty *t = &d->types[type];
    bool ok = true;
    char tmp[200];
    if (cap < 8) { *s = 0; return; }
    switch (t->kind) {
    case 'v': strlcpy(s, "nothing", cap); return;
    case 'f': { u64 o = 0; const char *n = dbg_symbol(d, addr, &o); strlcpy(s, n ? n : "?", cap); return; }
    case 'd': {
        double v = 0;
        float f = 0;
        if (t->size == 4) { ok = dbg_memory(d, addr, &f, 4) == 4; v = (double)f; } else ok = dbg_memory(d, addr, &v, 8) == 8;
        if (ok) snprintf(s, cap, "%g", v);
        break;
    }
    case 'b': { i64 v = number_at(d, t, addr, bit, width, &ok); if (ok) strlcpy(s, v ? "true" : "false", cap); break; }
    case 'c': case 'C': { i64 v = number_at(d, t, addr, bit, width, &ok); if (ok) { character(tmp, 16, (int)v); snprintf(s, cap, *tmp ? "%d %s" : "%d", (int)v, tmp); } break; }
    case 'i': { i64 v = number_at(d, t, addr, bit, width, &ok); if (ok) snprintf(s, cap, "%ld", v); break; }
    case 'n': { i64 v = number_at(d, t, addr, bit, width, &ok); if (ok) snprintf(s, cap, (u64)v > 0xFFFFFF ? "%lu (0x%lx)" : "%lu", v, v); break; }
    case '*': {
        u64 v = (u64)number_at(d, t, addr, 0, 0, &ok);
        const struct ty *b = &d->types[t->base];
        if (!ok) break;
        if (!v) { strlcpy(s, "NULL", cap); return; }
        if (b->kind == 'c') { i64 n = dbg_memory(d, v, tmp, sizeof tmp - 1); if (n > 0) { tmp[n] = 0; quote(s, cap, tmp, n); return; } }
        if (b->kind == 'f') { const char *n = dbg_symbol(d, v, NULL); if (n) { strlcpy(s, n, cap); return; } }
        u8 x;
        snprintf(s, cap, dbg_memory(d, v, &x, 1) == 1 ? "0x%lx" : "0x%lx (not in memory)", v);
        return;
    }
    case '[': {
        const struct ty *b = &d->types[t->base];
        if (b->kind == 'c') { i64 n = dbg_memory(d, addr, tmp, (size_t)MIN(MAX(t->size, 0), (int)sizeof tmp - 1)); if (n > 0) quote(s, cap, tmp, n); else ok = n == 0; break; }
        int each = b->kind == '*' ? 8 : b->size;
        size_t k = (size_t)snprintf(s, cap, "{");
        for (const struct ty *q = b; q->kind == '['; q = &d->types[q->base]) each = 0;
        if (!each) { snprintf(s, cap, "%d x %s", t->size, b->name); return; }
        for (int i = 0; i < t->size && k + 24 < cap; i++) {
            if (i == 8 || depth) { k += (size_t)snprintf(s + k, cap - k, "%s...", i ? ", " : ""); break; }
            show(d, t->base, addr + (u64)(i * each), 0, 0, tmp, sizeof tmp, depth + 1);
            k += (size_t)snprintf(s + k, cap - k, "%s%s", i ? ", " : "", tmp);
        }
        if (k + 2 < cap) strlcpy(s + k, "}", cap - k);
        return;
    }
    case 's': case 'u': {
        size_t k = (size_t)snprintf(s, cap, "{");
        for (int i = 0; i < t->count && k + 24 < cap; i++) {
            const struct part *p = &d->parts[t->first + i];
            if (depth) { k += (size_t)snprintf(s + k, cap - k, "..."); break; }
            show(d, p->type, addr + (u64)p->off, p->bit, p->width, tmp, 60, depth + 1);
            k += (size_t)snprintf(s + k, cap - k, "%s%s = %s", i ? ", " : "", p->name, tmp);
        }
        if (k + 2 < cap) strlcpy(s + k, "}", cap - k);
        return;
    }
    }
    if (!ok) strlcpy(s, "not in memory", cap);
}
static void value(struct dbg *d, struct dbg_value *v, const char *name, int type, u64 addr) {
    const struct ty *t = &d->types[type];
    memset(v, 0, sizeof *v);
    strlcpy(v->name, name, sizeof v->name); strlcpy(v->type, t->name, sizeof v->type);
    v->addr = addr; v->type_no = type;
    v->parts = t->kind == '[' ? t->size : t->kind == 's' || t->kind == 'u' ? t->count : 0;
    if (t->kind == '*') { u64 p; const struct ty *b = &d->types[t->base]; if (b->kind != 'v' && b->kind != 'c' && b->kind != 'f' && peek(d, addr, &p) && p) v->parts = b->kind == 's' || b->kind == 'u' ? b->count : 1; }
    show(d, type, addr, 0, 0, v->text, sizeof v->text, 0);
}
static int size_of(const struct dbg *d, int type) { const struct ty *t = &d->types[type]; return t->kind == '*' ? 8 : t->kind == '[' ? t->size * size_of(d, t->base) : t->size; }
int dbg_parts(struct dbg *d, const struct dbg_value *of, struct dbg_value *out, int from, int max) {
    int type = of->type_no, n = 0;
    u64 addr = of->addr;
    char s[24];
    if (!halted(d)) return 0;
    if (d->types[type].kind == '*') {
        if (!peek(d, addr, &addr)) return 0;
        type = d->types[type].base;
        if (d->types[type].kind != 's' && d->types[type].kind != 'u') { if (!from && max) { value(d, out, "*", type, addr); n = 1; } return n; }
    }
    const struct ty *t = &d->types[type];
    if (t->kind == '[') for (int i = from; i < t->size && n < max; i++) { snprintf(s, sizeof s, "[%d]", i); value(d, &out[n++], s, t->base, addr + (u64)i * (u64)size_of(d, t->base)); }
    else for (int i = from; i < t->count && n < max; i++) {
        const struct part *p = &d->parts[t->first + i];
        value(d, &out[n], p->name, p->type, addr + (u64)p->off);
        if (p->width) { show(d, p->type, addr + (u64)p->off, p->bit, p->width, out[n].text, sizeof out[n].text, 0); out[n].addr = 0; }
        n++;
    }
    return n;
}
int dbg_locals(struct dbg *d, const struct dbg_frame *f, struct dbg_value *out, int max) {
    const struct fn *g = fn_at(d, f->rip);
    int n = 0;
    if (!g || !halted(d)) return 0;
    for (int pass = 0; pass < 2; pass++) for (int i = g->first + (pass ? g->count - 1 : 0); i >= g->first && i < g->first + g->count && n < max; i += pass ? -1 : 1) { /* the list has the newest first */
        const struct var *v = &d->vars[i];
        if (v->arg != !pass || f->line < v->from || f->line > v->to) continue;
        value(d, &out[n++], v->name, v->type, f->rbp + (u64)(i64)v->off);
    }
    return n;
}
static bool wrong(struct dbg_value *v, const char *fmt, const char *s) { memset(v, 0, sizeof *v); snprintf(v->text, sizeof v->text, fmt, s); return false; }
static const char *word(const char *s, char *out, size_t cap) { size_t n = 0; while (*s == ' ') s++; while ((isalnum(*s) || *s == '_') && n < cap - 1) out[n++] = *s++; out[n] = 0; while (*s == ' ') s++; return s; }
bool dbg_eval(struct dbg *d, const struct dbg_frame *f, const char *e, struct dbg_value *out) {
    char w[64];
    const char *s = e;
    int stars = 0, type = -1, bit = 0, width = 0;
    bool amp = false;
    u64 addr = 0;
    if (!halted(d)) return wrong(out, "The program is not stopped.%s", "");
    while (*s == ' ' || *s == '*' || *s == '&') { if (*s == '*') stars++; if (*s == '&') amp = true; s++; }
    s = word(s, w, sizeof w);
    const struct fn *g = fn_at(d, f->rip);
    int best = -1;
    if (g) for (int i = g->first; i < g->first + g->count; i++) { const struct var *v = &d->vars[i]; if (!strcmp(v->name, w) && f->line >= v->from && f->line <= v->to && (best < 0 || v->from >= d->vars[best].from)) best = i; }
    if (best >= 0) { type = d->vars[best].type; addr = f->rbp + (u64)(i64)d->vars[best].off; }
    else for (int i = 0; i < d->nglobals; i++) if (!strcmp(d->globals[i].name, w)) { type = d->globals[i].type; addr = d->globals[i].at; }
    if (type < 0) return wrong(out, *w ? "'%s' is not known here." : "The name of a variable is expected.%s", w);
    while (*s) {
        const struct ty *t = &d->types[type];
        if (*s == '[') {
            struct dbg_value in;
            const char *p = ++s;
            char inner[64];
            size_t n = 0;
            i64 i;
            for (int depth = 0; *p && (depth || *p != ']') && n < sizeof inner - 1; p++) { depth += *p == '[' ? 1 : *p == ']' ? -1 : 0; inner[n++] = *p; }
            inner[n] = 0;
            if (*p != ']') return wrong(out, "A ']' is missing.%s", "");
            s = p + 1;
            char *end;
            i = strtol(inner, &end, 0);
            if (end == inner || *end) { bool ok = true; if (!dbg_eval(d, f, inner, &in)) { *out = in; return false; } i = number_at(d, &d->types[in.type_no], in.addr, 0, 0, &ok); if (!ok) return wrong(out, "'%s' is not a number.", inner); }
            if (t->kind == '*') { if (!peek(d, addr, &addr)) return wrong(out, "This pointer is not in memory.%s", ""); }
            else if (t->kind != '[') return wrong(out, "'%s' is neither an array nor a pointer.", w);
            type = t->base;
            addr += (u64)i * (u64)size_of(d, type);
        } else if (*s == '.' || (s[0] == '-' && s[1] == '>')) {
            if (t->kind == '*') { if (!peek(d, addr, &addr)) return wrong(out, "This pointer is not in memory.%s", ""); type = t->base; t = &d->types[type]; }
            s = word(s + (*s == '.' ? 1 : 2), w, sizeof w);
            if (t->kind != 's' && t->kind != 'u') return wrong(out, "There is no member '%s': this is no structure.", w);
            bool hit = false;
            for (int depth = 0; depth < 8 && !hit; depth++) { /* structures without a name are looked through as well */
                int in = -1;
                for (int i = 0; i < t->count && !hit; i++) { const struct part *p = &d->parts[t->first + i]; if (!strcmp(p->name, w)) { type = p->type; addr += (u64)p->off; bit = p->bit; width = p->width; hit = true; } else if (*p->name == '-') { const struct ty *q = &d->types[p->type]; for (int k = 0; k < q->count; k++) if (!strcmp(d->parts[q->first + k].name, w)) in = t->first + i; } }
                if (!hit) { if (in < 0) break; addr += (u64)d->parts[in].off; t = &d->types[d->parts[in].type]; }
            }
            if (!hit) return wrong(out, "There is no member '%s'.", w);
        } else return wrong(out, "This is not understood: %s", s);
    }
    for (; stars; stars--) { if (d->types[type].kind != '*') return wrong(out, "This is not a pointer.%s", ""); if (!peek(d, addr, &addr)) return wrong(out, "This pointer is not in memory.%s", ""); type = d->types[type].base; }
    value(d, out, e, type, addr);
    if (width) { show(d, type, addr, bit, width, out->text, sizeof out->text, 0); out->addr = 0; }
    if (amp) snprintf(out->text, sizeof out->text, "0x%lx", addr);
    return true;
}
bool dbg_assign(struct dbg *d, const struct dbg_value *v, const char *s) {
    const struct ty *t = &d->types[v->type_no];
    char *end;
    if (!v->addr || !halted(d)) return false;
    if (t->kind == 'd') { double x = strtod(s, &end); float y = (float)x; return end != s && D(DBG_WRITE, v->addr, t->size == 4 ? (void *)&y : (void *)&x, t->size) == t->size; }
    if (t->kind == '[' || t->kind == 's' || t->kind == 'u' || t->kind == 'f' || t->kind == 'v') return false;
    i64 x = strtol(s, &end, 0);
    if (*s == '\'' && s[1] && s[2] == '\'') { x = s[1]; end = (char *)s + 3; }
    else if (!strcmp(s, "true") || !strcmp(s, "false")) { x = *s == 't'; end = (char *)s + 1; }
    else if (!strcmp(s, "NULL")) { x = 0; end = (char *)s + 1; }
    if (t->kind == 'b') x = x != 0;
    int size = t->kind == '*' ? 8 : t->size;
    return end != s && D(DBG_WRITE, v->addr, &x, size) == size;
}
