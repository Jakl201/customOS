/* Recursive file operations shared by the commands and the file manager. */
#include <xev.h>

int copy_tree(const char *a, const char *b) {
    struct stat st, sb;
    int e = stat(a, &st);
    if (e) return e;
    if (!stat(b, &sb) && sb.ino == st.ino && sb.dev == st.dev) return -EEXIST;
    if (st.type == FT_DIR) {
        size_t l = strlen(a);
        if (!strncmp(a, b, l) && b[l] == '/') return -EINVAL; /* a directory cannot contain itself */
        if ((e = mkdir(b)) && e != -EEXIST) return e;
        int fd = open(a, O_RDONLY);
        if (fd < 0) return fd;
        struct dirent d;
        char p[PATH_MAX], q[PATH_MAX];
        e = 0;
        while (!e && readdir(fd, &d) == 1) { path_join(p, sizeof p, a, d.name); path_join(q, sizeof q, b, d.name); e = copy_tree(p, q); }
        close(fd);
        return e;
    }
    int in = open(a, O_RDONLY);
    if (in < 0) return in;
    int out = open(b, O_WRONLY | O_CREAT | O_TRUNC);
    if (out < 0) { close(in); return out; }
    char *buf = malloc(65536);
    ssize_t n = buf ? 0 : -ENOMEM;
    while (buf && (n = read(in, buf, 65536)) > 0) if ((e = write_all(out, buf, (size_t)n))) { n = e; break; }
    free(buf);
    close(in);
    close(out);
    if (st.type == FT_FILE && n >= 0) chmod(b, st.mode & 0777); /* a copy of a program is a program; who may use it stays the same */
    return (int)n;
}
int remove_tree(const char *p) {
    struct stat st;
    int e = stat(p, &st);
    if (e) return e;
    if (st.type != FT_DIR) return unlink(p);
    struct dirent d;
    char q[PATH_MAX];
    for (;;) { /* reopen after every deletion so directory positions stay valid */
        int fd = open(p, O_RDONLY);
        if (fd < 0) return fd;
        int n = readdir(fd, &d);
        close(fd);
        if (n < 0) return n;
        if (!n) break;
        path_join(q, sizeof q, p, d.name);
        if ((e = remove_tree(q))) return e;
    }
    return rmdir(p);
}
int move_tree(const char *from, const char *to) {
    int e = rename(from, to);
    if (e != -EXDEV) return e;
    if ((e = copy_tree(from, to))) { remove_tree(to); return e; }
    return remove_tree(from);
}
void unique_path(char *out, size_t cap, const char *dir, const char *name) {
    struct stat st;
    char stem[NAME_MAX + 1], t[NAME_MAX + 1];
    strlcpy(stem, name, sizeof stem);
    char *dot = strrchr(stem, '.');
    const char *ext = dot && dot != stem ? strrchr(name, '.') : "";
    if (*ext) *dot = 0;
    path_join(out, cap, dir, name);
    for (int i = 2; i < 10000 && !stat(out, &st); i++) { snprintf(t, sizeof t, "%s %d%s", stem, i, ext); path_join(out, cap, dir, t); }
}

/* ---- trash: the files themselves in TRASH, for each a note in TRASH/.from with its old path ---- */
char trash_name[NAME_MAX + 1];
static void note(char *out, size_t cap, const char *name) { snprintf(out, cap, TRASH "/.from/%s", name); }
int trash_put(const char *p) {
    char to[PATH_MAX], n[PATH_MAX];
    struct stat st;
    int e = stat(p, &st);
    if (e) return e;
    size_t l = strlen(p);
    if (!strcmp(p, "/") || (!strncmp(TRASH, p, l) && (TRASH[l] == '/' || !TRASH[l]))) return -EPERM; /* neither the trash nor what contains it */
    if ((l = volume_part(p))) return p[l] ? -EXDEV : -EPERM; /* the trash is on another disk: moving there would mean to copy it */
    mkdir(TRASH);
    mkdir(TRASH "/.from");
    unique_path(to, sizeof to, TRASH, path_base(p));
    note(n, sizeof n, path_base(to));
    if ((e = write_file(n, p, strlen(p)))) return e;
    if ((e = move_tree(p, to))) unlink(n); else strlcpy(trash_name, path_base(to), sizeof trash_name);
    return e;
}
void trash_origin(const char *name, char *out, size_t cap) {
    char n[PATH_MAX];
    note(n, sizeof n, name);
    char *s = (char *)read_file(n, NULL);
    strlcpy(out, s ? s : "", cap);
    free(s);
}
int trash_restore(const char *name, char *to, size_t cap) {
    char from[PATH_MAX], n[PATH_MAX], dir[PATH_MAX];
    trash_origin(name, dir, sizeof dir);
    char *slash = strrchr(dir, '/');
    char base[NAME_MAX + 1];
    strlcpy(base, slash && slash[1] ? slash + 1 : name, sizeof base);
    if (slash) slash[slash == dir] = 0;
    struct stat st;
    if (dir[0] != '/' || stat(dir, &st) || st.type != FT_DIR) strlcpy(dir, "/home", sizeof dir); /* its folder is gone */
    unique_path(to, cap, dir, base);
    path_join(from, sizeof from, TRASH, name);
    int e = move_tree(from, to);
    if (!e) { note(n, sizeof n, name); unlink(n); }
    return e;
}
int trash_count(void) {
    int fd = open(TRASH, O_RDONLY | O_DIRECTORY), n = 0;
    struct dirent d;
    if (fd < 0) return 0;
    while (readdir(fd, &d) == 1) n += d.name[0] != '.';
    close(fd);
    return n;
}
int trash_empty(void) {
    struct stat st;
    return stat(TRASH, &st) ? 0 : remove_tree(TRASH);
}
