/* xdev: Applications from their sources: creates projects, builds, starts, tests, debugs and packs them. */
#include <project.h>

static struct project p;
static void need(const char *dir) { const char *bad = project_open(dir, &p); if (bad) die("xdev: %s: %s", dir, bad); }
static int wait_for(int pid) { int st = 1; if (pid < 0) die("xdev: %s", strerror(pid)); waitpid(pid, &st, 0); return st; }
static void build(void) {
    struct stat st = {0};
    u64 t0 = clock_ms();
    if (wait_for(project_compile(&p, NULL, 2))) die("xdev: %s has not been built", p.app.name);
    stat(p.app.exec, &st);
    printf("%s %s: %lu bytes in %lu ms\n", p.app.name, p.app.version, st.size, (unsigned long)(clock_ms() - t0));
    flush();
}
int main(int argc, char **argv) {
    const char *op = argc > 1 ? argv[1] : "", *dir = argc > 2 ? argv[2] : ".";
    if (!strcmp(op, "new")) {
        struct template t[16];
        int n = project_templates(t, 16);
        char out[PATH_MAX], folder[PATH_MAX];
        if (argc < 4) { printf("usage: xdev new TEMPLATE NAME\n"); for (int i = 0; i < n; i++) printf("  %-10s %s\n", t[i].id, t[i].desc); return argc > 2; }
        getcwd(folder, sizeof folder);
        const char *bad = project_new(argv[2], folder, argv[3], out, sizeof out);
        if (bad) die("xdev: %s", bad);
        printf("%s is ready. Next:  cd \"%s\"; xdev run\n", argv[3], argv[3]);
        return 0;
    }
    if (!strcmp(op, "build")) { need(dir); build(); return 0; }
    if (!strcmp(op, "run")) { need(dir); build(); return wait_for(app_spawn(&p.app, argc > 3 ? argv + 3 : NULL)); }
    if (!strcmp(op, "debug")) { need(dir); build(); char *av[] = {"xdb", p.app.exec, NULL}; const int fds[3] = {0, 1, 2}; return wait_for(spawn("/bin/xdb", av, fds, SPAWN_FOREGROUND)); }
    if (!strcmp(op, "test")) {
        static char l[64][96];
        need(dir);
        int n = project_sources(&p, "test", l, 64), bad = 0;
        if (!n) die("xdev: there are no programs in the folder test");
        for (int i = 0; i < n; i++) {
            char out[PATH_MAX];
            const int fds[3] = {-1, 1, 2};
            project_test_program(&p, l[i], out, sizeof out);
            int st = wait_for(project_compile(&p, l[i], 2));
            char *av[] = {out, NULL};
            if (!st) st = wait_for(spawn(out, av, fds, 0));
            unlink(out);
            printf("%-32s %s\n", l[i], st ? "FAILED" : "ok");
            flush();
            bad += st != 0;
        }
        printf("%d of %d passed\n", n - bad, n);
        return bad != 0;
    }
    if (!strcmp(op, "package")) {
        char out[PATH_MAX], name[96];
        const char *why = NULL;
        struct stat st = {0};
        need(dir); build();
        snprintf(name, sizeof name, "%s-%s.xvapp", p.app.id, p.app.version);
        path_join(out, sizeof out, argc > 3 ? argv[3] : "..", name);
        int e = xapp_build(p.dir, out, &why);
        if (e) die("xdev: %s", why ? why : strerror(e));
        stat(out, &st);
        printf("%s, %lu bytes. Install it with:  xpkg install \"%s\"\n", out, st.size, out);
        return 0;
    }
    die("usage: xdev new TEMPLATE NAME     start an application; without a name: which templates there are\n"
        "       xdev build [FOLDER]        compile it\n"
        "       xdev run [FOLDER] [ARG...] compile and start it with its permissions\n"
        "       xdev test [FOLDER]         compile and run the programs in its folder test\n"
        "       xdev debug [FOLDER]        compile it and look at it with xdb\n"
        "       xdev package [FOLDER] [TO] make a file .xvapp that others can install");
}
