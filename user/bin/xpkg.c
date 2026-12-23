/* xpkg: Applications as packages: builds, checks, installs and removes them. */
#include <gui.h>

static void about(const struct appinfo *a) {
    const char *t;
    u32 d, any = 0;
    printf("%s %s (%s)\n", a->name, a->version, a->id);
    if (*a->author) printf("  by       %s\n", a->author);
    if (*a->desc) printf("  about    %s\n", a->desc);
    if (*a->types) printf("  opens    %s\n", a->types);
    if (*a->command) printf("  command  %s\n", a->command);
    for (int i = 0; (t = app_permission_text(i, &d)); i++) if (!(a->deny & d)) printf("  %s %s\n", any++ ? "       " : "may    ", t);
    if (!any) printf("  may      only use its own files\n");
}
static struct appinfo *one(const char *id) {
    static struct appinfo all[MAX_APPS];
    int n = apps_load(all, MAX_APPS);
    for (int i = 0; i < n; i++) if (*all[i].id && !strcmp(all[i].id, id)) return &all[i];
    die("xpkg: %s is not installed", id);
}
int main(int argc, char **argv) {
    const char *op = argc > 1 ? argv[1] : "", *arg = NULL, *to = NULL, *bad;
    bool everybody = false, data = false;
    struct xapp x;
    int e = 0;
    if (!strcmp(op, "run") && argc > 2) { /* straight from its folder, or an installed one: with its permissions, and with its messages here */
        static struct appinfo a;
        int st = 0, pid;
        if (strchr(argv[2], '/') || !strcmp(argv[2], ".")) {
            char dir[PATH_MAX];
            if (*argv[2] == '/') strlcpy(dir, argv[2], sizeof dir); else { char cwd[PATH_MAX]; getcwd(cwd, sizeof cwd); if (!strcmp(argv[2], ".")) strlcpy(dir, cwd, sizeof dir); else path_join(dir, sizeof dir, cwd, argv[2]); }
            if ((bad = app_read(dir, &a))) die("xpkg: %s: %s", dir, bad);
        } else a = *one(argv[2]);
        if ((pid = app_spawn(&a, argv + 3)) < 0) die("xpkg: %s: %s", a.exec, strerror(pid));
        waitpid(pid, &st, 0);
        return st;
    }
    for (int i = 2; i < argc; i++) { if (!strcmp(argv[i], "-s")) everybody = true; else if (!strcmp(argv[i], "-d")) data = true; else if (!arg) arg = argv[i]; else to = argv[i]; }
    if (!strcmp(op, "list")) {
        static struct appinfo all[MAX_APPS];
        int n = apps_load(all, MAX_APPS), k = 0;
        for (int i = 0; i < n; i++) if (*all[i].id) { printf("%-24s %-8s %-24s %s\n", all[i].id, all[i].version, all[i].name, strncmp(all[i].dir, "/apps", 5) ? "this user" : "all users"); k++; }
        if (!k) printf("No applications have been added.\n");
        return 0;
    }
    if (!arg) die("usage: xpkg build FOLDER [FILE.xvapp]   make a package from the folder of an application\n"
                  "       xpkg check FILE.xvapp            is it in order, what is in it, what may it do\n"
                  "       xpkg install [-s] FILE.xvapp     -s: for all users, needs sudo\n"
                  "       xpkg remove [-d] ID             -d: with its data\n"
                  "       xpkg run FOLDER|ID [ARGUMENT...] start it with its permissions, FOLDER with a / in it\n"
                  "       xpkg info ID\n       xpkg list");
    if (!strcmp(op, "build")) {
        char out[PATH_MAX];
        struct appinfo a;
        if ((bad = app_read(arg, &a))) die("xpkg: %s: %s", arg, bad);
        if (to) strlcpy(out, to, sizeof out); else snprintf(out, sizeof out, "%s-%s.xvapp", a.id, a.version);
        e = xapp_build(arg, out, &bad);
        if (e) die("xpkg: %s: %s", arg, bad ? bad : strerror(e));
        struct stat st = {0};
        stat(out, &st);
        printf("%s, %lu bytes\n", out, st.size);
        return 0;
    }
    if (!strcmp(op, "check") || !strcmp(op, "install")) {
        if ((bad = xapp_open(arg, &x))) die("xpkg: %s: %s", arg, bad);
        if (*op == 'c') { about(&x.app); printf("  contains %u files, %lu bytes. The checksum is right.\n", x.files, x.size); return 0; }
        e = xapp_install(&x, everybody);
        if (e) die("xpkg: %s: %s", x.app.id, e == -EACCES || e == -EPERM ? "only an administrator can install for all users: sudo xpkg install -s ..." : e == -EEXIST ? "a program of the system has this name" : strerror(e));
        printf("%s %s is installed for %s.\n", x.app.name, x.app.version, everybody ? "all users" : "this user");
        return 0;
    }
    if (!strcmp(op, "info")) { about(one(arg)); printf("  in       %s\n", one(arg)->dir); return 0; }
    if (!strcmp(op, "remove")) {
        const struct appinfo *a = one(arg);
        if ((e = app_remove(a, data))) die("xpkg: %s: %s", arg, e == -EACCES || e == -EPERM ? "only an administrator can remove what is there for all users: sudo xpkg remove ..." : strerror(e));
        printf("%s has been removed.\n", arg);
        return 0;
    }
    die("xpkg: unknown: %s", op);
}
