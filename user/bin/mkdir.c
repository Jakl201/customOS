/* mkdir: Create directories. -p: also the ones above, and no error when it exists. */
#include <nova.h>

int main(int argc, char **argv) {
    int r = 0, first = 1;
    bool all = argc > 1 && !strcmp(argv[1], "-p");
    if (all) first++;
    if (argc <= first) die("usage: mkdir [-p] DIR...");
    for (int i = first; i < argc; i++) {
        char p[PATH_MAX];
        strlcpy(p, argv[i], sizeof p);
        for (char *s = p + 1; all && *p && (s = strchr(s, '/')); *s++ = '/') { *s = 0; mkdir(p); }
        int e = mkdir(p);
        struct stat st;
        if (all && e == -EEXIST && !stat(p, &st) && st.type == FT_DIR) e = 0;
        if (e) { fdprintf(2, "mkdir: %s: %s\n", argv[i], strerror(e)); r = 1; }
    }
    return r;
}
