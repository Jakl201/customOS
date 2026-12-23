/* chown: Gives files to another user. -R: with everything in a folder. */
#include <xev.h>

static int apply(const char *p, const struct account *a, bool deep) {
    struct stat st;
    int e = stat(p, &st);
    if (!e) e = chown(p, a->uid, a->gid);
    if (e) { fdprintf(2, "chown: %s: %s\n", p, strerror(e)); return 1; }
    int r = 0, fd = deep && st.type == FT_DIR ? open(p, O_RDONLY) : -1;
    struct dirent d;
    while (fd >= 0 && readdir(fd, &d) == 1) { char q[PATH_MAX]; path_join(q, sizeof q, p, d.name); r |= apply(q, a, true); }
    if (fd >= 0) close(fd);
    return r;
}
int main(int argc, char **argv) {
    int i = 1 + (argc > 1 && !strcmp(argv[1], "-R")), r = 0;
    struct account a;
    if (argc - i < 2) die("usage: chown [-R] USER FILE...");
    if (!account_find(argv[i], 0, &a)) die("chown: there is no user %s", argv[i]);
    for (int k = i + 1; k < argc; k++) r |= apply(argv[k], &a, i > 1);
    return r;
}
