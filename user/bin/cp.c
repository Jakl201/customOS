/* cp: Copy files. -r: directories. */
#include <nova.h>

int main(int argc, char **argv) {
    bool rec = argc > 1 && !strcmp(argv[1], "-r");
    int f = 1 + rec, r = 0;
    if (argc - f < 2) die("usage: cp [-r] SOURCE... DEST");
    for (int i = f; i < argc - 1; i++) {
        struct stat st;
        char p[PATH_MAX];
        const char *to = argv[argc - 1];
        if (!stat(to, &st) && st.type == FT_DIR) { path_join(p, sizeof p, to, path_base(argv[i])); to = p; }
        if (!rec && !stat(argv[i], &st) && st.type == FT_DIR) { fdprintf(2, "cp: %s is a directory (use -r)\n", argv[i]); r = 1; continue; }
        int e = copy_tree(argv[i], to);
        if (e) { fdprintf(2, "cp: %s: %s\n", argv[i], strerror(e)); r = 1; }
    }
    return r;
}
