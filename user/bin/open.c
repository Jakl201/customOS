/* open: Open files, folders, applications and web addresses on the desktop. open . shows the current directory in the Finder. */
#include <gui.h>

static struct appinfo app[MAX_APPS];
static int find(const char *name, int n) { for (int i = 0; i < n; i++) if (!strcasecmp(app[i].name, name) || !strcasecmp(path_base(app[i].exec), name) || !strcmp(app[i].exec, name) || (*app[i].id && !strcmp(app[i].id, name))) return i; return -1; }
static void absolute(const char *p, char *out, size_t cap) {
    char cwd[PATH_MAX];
    getcwd(cwd, sizeof cwd);
    if (*p == '/') strlcpy(out, p, cap); else if (!strcmp(p, ".")) strlcpy(out, cwd, cap); else path_join(out, cap, cwd, p);
}
int main(int argc, char **argv) {
    int r = 0, n = apps_load(app, MAX_APPS), k;
    char full[PATH_MAX];
    struct stat st;
    if (argc < 2) die("usage: open PATH...  or  open APPLICATION [FILE]");
    if (port_find("desktop") <= 0) die("open: the desktop is not running");
    if (argc == 3 && (k = find(argv[1], n)) >= 0) { /* a file with a certain application */
        absolute(argv[2], full, sizeof full);
        int e = app_open(app[k].exec, stat(full, &st) ? argv[2] : full);
        if (e < 0) die("open: %s: %s", argv[1], strerror(e));
        return 0;
    }
    for (int i = 1; i < argc; i++) {
        if (!strncmp(argv[i], "http://", 7) || !strncmp(argv[i], "file://", 7)) { spawn_simple("/apps/browser", argv[i]); continue; }
        absolute(argv[i], full, sizeof full);
        int e = stat(full, &st);
        k = find(argv[i], n);
        if (!e) open_path(full);
        else if (k >= 0) app_open(app[k].exec, NULL);
        else { fdprintf(2, "open: %s: %s\n", argv[i], strerror(e)); r = 1; }
    }
    return r;
}
