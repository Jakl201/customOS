/* mv: Move or rename. */
#include <nova.h>

int main(int argc, char **argv) {
    if (argc < 3) die("usage: mv SOURCE... DEST");
    int r = 0;
    for (int i = 1; i < argc - 1; i++) {
        struct stat st;
        char p[PATH_MAX];
        const char *to = argv[argc - 1];
        if (!stat(to, &st) && st.type == FT_DIR) { path_join(p, sizeof p, to, path_base(argv[i])); to = p; }
        int e = rename(argv[i], to);
        if (e == -EXDEV) { /* other filesystem: copy, then delete */
            char *cp[] = {"cp", "-r", argv[i], (char *)to, NULL}, *rm[] = {"rm", "-r", argv[i], NULL};
            int s = 1, pid = spawn("/bin/cp", cp, NULL, 0);
            if (pid > 0) waitpid(pid, &s, 0);
            if (!s && (pid = spawn("/bin/rm", rm, NULL, 0)) > 0) waitpid(pid, &s, 0);
            r |= s;
        } else if (e) { fdprintf(2, "mv: %s: %s\n", argv[i], strerror(e)); r = 1; }
    }
    return r;
}
