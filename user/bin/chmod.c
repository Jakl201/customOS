/* chmod: Changes who may do what with a file. MODE: octal, or letters such as u+x, go-r, a=r. -R: with everything in a folder. */
#include <xev.h>

static bool change(const char *m, u32 *mode) {
    if (isdigit(*m)) { u32 v = 0; for (; *m >= '0' && *m <= '7'; m++) v = v * 8 + (u32)(*m - '0'); *mode = v; return !*m && v <= 07777; }
    while (*m) {
        u32 who = 0, what = 0;
        for (; *m && strchr("ugoa", *m); m++) who |= *m == 'u' ? 0700 : *m == 'g' ? 070 : *m == 'o' ? 07 : 0777;
        if (!who) who = 0777;
        char op = *m++;
        if (op != '+' && op != '-' && op != '=') return false;
        bool s = false;
        for (; *m && *m != ','; m++) { if (*m == 'r') what |= 0444; else if (*m == 'w') what |= 0222; else if (*m == 'x') what |= 0111; else if (*m == 's') s = true; else return false; }
        if (*m == ',') m++;
        what &= who;
        *mode = op == '+' ? *mode | what : op == '-' ? *mode & ~what : (*mode & ~who) | what;
        if (s) *mode = op == '-' ? *mode & ~(u32)S_SETUID : *mode | S_SETUID;
    }
    return true;
}
static int apply(const char *p, const char *m, bool deep) {
    struct stat st;
    int e = stat(p, &st);
    u32 mode = st.mode;
    if (!e && !change(m, &mode)) die("chmod: %s is no mode; examples: 644, u+x, go-r", m);
    if (!e) e = chmod(p, mode);
    if (e) { fdprintf(2, "chmod: %s: %s\n", p, strerror(e)); return 1; }
    int r = 0, fd = deep && st.type == FT_DIR ? open(p, O_RDONLY) : -1;
    struct dirent d;
    while (fd >= 0 && readdir(fd, &d) == 1) { char q[PATH_MAX]; path_join(q, sizeof q, p, d.name); r |= apply(q, m, true); }
    if (fd >= 0) close(fd);
    return r;
}
int main(int argc, char **argv) {
    int i = 1 + (argc > 1 && !strcmp(argv[1], "-R")), r = 0;
    if (argc - i < 2) die("usage: chmod [-R] MODE FILE...");
    for (int k = i + 1; k < argc; k++) r |= apply(argv[k], argv[i], i > 1);
    return r;
}
