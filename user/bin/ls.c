/* ls: List directories. -l: details, -a: hidden files. */
#include <xev.h>

static bool lng, all;
static int cmp(const void *a, const void *b) {
    const struct dirent *x = a, *y = b;
    if ((x->type == FT_DIR) != (y->type == FT_DIR)) return x->type == FT_DIR ? -1 : 1;
    return strcasecmp(x->name, y->name);
}
static void rights(const char *path, const struct dirent *d) { /* drwxr-xr-x owner */
    struct stat st = {0};
    struct account a;
    char m[11] = "-rwxrwxrwx", who[32];
    stat(path, &st);
    m[0] = d->type == FT_DIR ? 'd' : d->type == FT_CHAR ? 'c' : '-';
    for (int i = 0; i < 9; i++) if (!(st.mode >> (8 - i) & 1)) m[i + 1] = '-';
    if (st.mode & S_SETUID) m[3] = 's';
    if (st.mode & S_STICKY) m[9] = 't';
    if (account_find(NULL, st.uid, &a)) strlcpy(who, a.name, sizeof who); else snprintf(who, sizeof who, "%u", st.uid);
    printf("%s %-8s", m, who);
}
static void show(const char *dir, const struct dirent *d, bool color, int width) {
    const char *c = d->type == FT_DIR ? "\033[1;34m" : d->type == FT_CHAR ? "\033[1;33m" : "";
    if (lng) {
        struct date t;
        char p[PATH_MAX];
        if (dir) path_join(p, sizeof p, dir, d->name); else strlcpy(p, d->name, sizeof p);
        time_split(d->mtime + timezone_offset(), &t);
        rights(p, d);
        printf(" %10lu  %04d-%02d-%02d %02d:%02d  ", d->size, t.year, t.mon, t.day, t.hour, t.min);
    }
    printf("%s%s%s", color ? c : "", d->name, color && *c ? "\033[0m" : "");
    if (width) printf("%*s", width - (int)strlen(d->name), "");
}
static int list(const char *p) {
    struct stat st;
    int e = stat(p, &st);
    if (e) { fdprintf(2, "ls: %s: %s\n", p, strerror(e)); return 1; }
    bool color = isatty(1);
    if (st.type != FT_DIR) {
        struct dirent d = {.size = st.size, .mtime = st.mtime, .type = st.type};
        strlcpy(d.name, p, sizeof d.name);
        show(NULL, &d, color, 0);
        putch('\n');
        return 0;
    }
    int fd = open(p, O_RDONLY), n = 0, cap = 0, w = 0;
    if (fd < 0) { fdprintf(2, "ls: %s: %s\n", p, strerror(fd)); return 1; }
    struct dirent *v = NULL, d;
    while (readdir(fd, &d) == 1) {
        if (d.name[0] == '.' && !all) continue;
        if (n == cap) v = realloc(v, (size_t)(cap = cap ? cap * 2 : 32) * sizeof d);
        w = MAX(w, (int)strlen(d.name));
        v[n++] = d;
    }
    close(fd);
    sort(v, (size_t)n, sizeof d, cmp);
    int cols = color && !lng ? MAX(1, (ttyctl(1, TTY_GETSIZE, 0) >> 16) / (w + 2)) : 1;
    for (int i = 0; i < n; i++) {
        bool last = i % cols == cols - 1 || i == n - 1;
        show(p, &v[i], color, last ? 0 : w + 2);
        if (last) putch('\n');
    }
    free(v);
    return 0;
}
int main(int argc, char **argv) {
    int r = 0, n = 0;
    for (int i = 1; i < argc; i++)
        if (argv[i][0] == '-') { lng |= strchr(argv[i], 'l') != NULL; all |= strchr(argv[i], 'a') != NULL; } else n++;
    if (!n) return list(".");
    for (int i = 1; i < argc; i++) if (argv[i][0] != '-') { if (n > 1) printf("%s:\n", argv[i]); r |= list(argv[i]); }
    return r;
}
