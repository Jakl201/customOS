/* xdb: The debugger. Runs a program that xcc has compiled line by line and shows its variables. */
#include <debug.h>

static struct dbg *d;
static struct dbg_frame fr[64];
static int nfr, cur;
static char *lines[1 << 14], shown_file[PATH_MAX];
static int nlines;

static const char *source(const char *file, int line) {
    if (strcmp(file, shown_file)) {
        strlcpy(shown_file, file, sizeof shown_file);
        nlines = 0;
        for (char *s = (char *)read_file(file, NULL), *e; s && *s && nlines < (int)ARRAY_LEN(lines); s = e) { if ((e = strchr(s, '\n'))) *e++ = 0; lines[nlines++] = s; if (!e) break; }
    }
    return line > 0 && line <= nlines ? lines[line - 1] : NULL;
}
static void where(int i) {
    const struct dbg_frame *f = &fr[i];
    if (f->line) printf("#%d  %s  %s:%d\n", i, f->func, path_base(f->file), f->line); else printf("#%d  %s  (system library)\n", i, f->func);
}
static void show_line(void) {
    if (!nfr) return;
    const struct dbg_frame *f = &fr[cur];
    const char *s = f->line ? source(f->file, f->line) : NULL;
    if (f->line) printf("%s  %s:%d\n", f->func, path_base(f->file), f->line); else printf("%s  (system library)\n", f->func);
    if (s) printf("\033[1m%5d\033[0m  %s\n", f->line, s);
}
static void wait_stop(void) {
    dbg_poll(d, FOREVER);
    printf("%s\n", dbg_text(d));
    nfr = dbg_frames(d, fr, ARRAY_LEN(fr));
    cur = 0;
    if (dbg_reason(d) == DW_CRASH) while (cur < nfr - 1 && !fr[cur].own) cur++; /* what matters is who has called the library this way */
    show_line();
}
static void after(int e) { if (e < 0) printf("%s\n", e == -EBUSY ? "The program is not stopped. 'run' starts it." : strerror(e)); else wait_stop(); }
static void set_break(char *a) {
    char *c = strrchr(a, ':');
    int l = isdigit(*a) && nfr ? dbg_break(d, fr[cur].file, atoi(a)) : c && isdigit(c[1]) ? (*c = 0, dbg_break(d, a, atoi(c + 1))) : dbg_break_function(d, a);
    if (l >= 0) printf("Breakpoint in line %d\n", l); else printf("%s\n", l == -ENOENT ? "There is no code there. Give a function, FILE:LINE, or a line of the present file." : strerror(l));
}
static void help(void) {
    printf("run [ARGUMENTS]   start the program                    break WHERE    stop there: FUNCTION, FILE:LINE or LINE\n"
           "continue          on to the next breakpoint            delete LINE    remove a breakpoint (or FILE:LINE)\n"
           "next              the next line                        breaks         list the breakpoints\n"
           "step              the same, but into functions         print WHAT     a variable: a, a.b, a->b, a[i], *a, &a\n"
           "out               until the function returns           set WHAT = N   change a variable\n"
           "stack             who has called whom                  locals         all variables of this function\n"
           "up, down          look at the caller, or back          list           the source around this line\n"
           "memory ADDRESS    64 bytes there                       registers      the registers of the processor\n"
           "quit              end the program and the debugger     An empty line repeats next, step and continue.\n");
}
int main(int argc, char **argv) {
    char why[200], line[512], last[16] = "";
    int i = 1, pid = 0;
    if (argc > 2 && !strcmp(argv[1], "-p")) { pid = atoi(argv[2]); i = 3; }
    if (i >= argc) die("usage: xdb [-p PID] PROGRAM [ARGUMENTS]");
    if (!(d = dbg_open(argv[i], why, sizeof why))) die("xdb: %s", why);
    char **args = argv + i;
    if (pid) { int e = dbg_attach(d, pid); if (e) die("xdb: %s", strerror(e)); nfr = dbg_frames(d, fr, ARRAY_LEN(fr)); show_line(); }
    else printf("%s is ready. 'run' starts it, 'break' sets breakpoints, 'help' shows the rest.\n", path_base(args[0]));
    struct reader in = {0};
    for (;;) {
        printf("(xdb) ");
        flush();
        if (!read_line(&in, line, sizeof line)) break;
        char *a = line;
        while (*a == ' ') a++;
        if (!*a) strlcpy(line, last, sizeof line), a = line;
        char *c = a;
        while (*a && *a != ' ') a++;
        if (*a) *a++ = 0;
        while (*a == ' ') a++;
        size_t n = strlen(c);
        *last = 0;
        #define IS(w, least) (n >= (least) && !strncmp(c, w, n) && n <= sizeof w - 1)
        if (!n) continue;
        if (IS("quit", 1) || IS("exit", 2)) break;
        if (IS("help", 1)) help();
        else if (IS("run", 1)) {
            static char keep[512];
            static char *av[32];
            int k = 0;
            dbg_end(d); /* once more from the beginning */
            if (*a) { strlcpy(keep, a, sizeof keep); av[k++] = args[0]; for (char *w = keep; *w && k < 31;) { av[k++] = w; while (*w && *w != ' ') w++; while (*w == ' ') *w++ = 0; } av[k] = NULL; args = av; }
            struct spawn_opts o = {.fds = {0, 1, 2}, .envp = environ};
            flush();
            int e = dbg_start(d, args, &o);
            if (e < 0) { printf("%s: %s\n", args[0], strerror(e)); continue; }
            if (dbg_reason(d) == DW_START && dbg_breaks(d, 0, line, sizeof line)) { dbg_continue(d); wait_stop(); continue; } /* there is a better place to stop */
            printf("%s\n", dbg_text(d));
            nfr = dbg_frames(d, fr, ARRAY_LEN(fr)); cur = 0; show_line();
        }
        else if (IS("continue", 1)) { strlcpy(last, "c", sizeof last); flush(); after(dbg_continue(d)); }
        else if (IS("next", 1)) { strlcpy(last, "n", sizeof last); flush(); after(dbg_over(d)); }
        else if (IS("step", 1)) { strlcpy(last, "s", sizeof last); flush(); after(dbg_into(d)); }
        else if (IS("out", 1)) { flush(); after(dbg_out(d)); }
        else if (IS("breaks", 6)) { char f[PATH_MAX]; int k = 0, l; for (; (l = dbg_breaks(d, k, f, sizeof f)); k++) printf("%s:%d\n", path_base(f), l); if (!k) printf("There are none.\n"); }
        else if (IS("break", 1)) { if (*a) set_break(a); else printf("Where? A function, FILE:LINE or LINE.\n"); }
        else if (IS("delete", 1)) { char *k = strrchr(a, ':'); if (k) *k = 0; printf(dbg_unbreak(d, k ? a : nfr ? fr[cur].file : "", atoi(k ? k + 1 : a)) ? "Removed\n" : "There is no breakpoint.\n"); }
        else if (dbg_state(d) != DS_STOPPED) printf("%s\n", IS("print", 1) || IS("locals", 2) || IS("stack", 2) || IS("list", 1) || IS("up", 1) || IS("down", 2) || IS("memory", 1) || IS("registers", 3) || IS("set", 3) ? "The program is not running. 'run' starts it." : "Unknown command. 'help' shows them all.");
        else if (IS("print", 1)) { struct dbg_value v; if (dbg_eval(d, &fr[cur], a, &v)) printf("%s = %s\n", a, v.text); else printf("%s\n", v.text); }
        else if (IS("set", 3)) {
            struct dbg_value v;
            char *e = strchr(a, '='), *x = e;
            if (!e) { printf("set WHAT = VALUE\n"); continue; }
            while (x > a && x[-1] == ' ') x--;
            *x = 0; e++;
            while (*e == ' ') e++;
            if (!dbg_eval(d, &fr[cur], a, &v)) printf("%s\n", v.text); else if (!dbg_assign(d, &v, e)) printf("This value does not fit.\n"); else { dbg_eval(d, &fr[cur], a, &v); printf("%s = %s\n", a, v.text); }
        }
        else if (IS("locals", 2)) { static struct dbg_value v[128]; int k = dbg_locals(d, &fr[cur], v, 128); for (int j = 0; j < k; j++) printf("%-16s %-16s %s\n", v[j].name, v[j].type, v[j].text); if (!k) printf("There are none here.\n"); }
        else if (IS("stack", 2)) for (int k = 0; k < nfr; k++) where(k);
        else if (IS("up", 1)) { if (cur < nfr - 1) cur++; show_line(); }
        else if (IS("down", 2)) { if (cur) cur--; show_line(); }
        else if (IS("list", 1)) { for (int k = MAX(fr[cur].line - 5, 1); k <= fr[cur].line + 5; k++) { const char *s = source(fr[cur].file, k); if (s) printf("%s%5d  %s\n", k == fr[cur].line ? ">" : " ", k, s); } }
        else if (IS("memory", 1)) {
            u8 b[64];
            u64 at = (u64)strtol(a, NULL, 16);
            i64 k = dbg_memory(d, at, b, sizeof b);
            if (k <= 0) printf("There is no memory.\n");
            for (i64 j = 0; j < k; j++) { if (!(j % 16)) printf("%lx ", at + (u64)j); printf(" %02x", b[j]); if (j % 16 == 15) printf("\n"); }
        }
        else if (IS("registers", 3)) {
            struct dbgregs r;
            dbg_registers(d, &r);
            printf("rax %016lx  rbx %016lx  rcx %016lx  rdx %016lx\nrsi %016lx  rdi %016lx  rbp %016lx  rsp %016lx\n", r.rax, r.rbx, r.rcx, r.rdx, r.rsi, r.rdi, r.rbp, r.rsp);
            printf("r8  %016lx  r9  %016lx  r10 %016lx  r11 %016lx\nr12 %016lx  r13 %016lx  r14 %016lx  r15 %016lx\nrip %016lx  flags %lx\n", r.r8, r.r9, r.r10, r.r11, r.r12, r.r13, r.r14, r.r15, r.rip, r.rflags);
        }
        else printf("Unknown command. 'help' shows them all.\n");
    }
    dbg_close(d);
    return 0;
}
