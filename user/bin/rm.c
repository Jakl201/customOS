/* rm: Remove files. -r: directories. */
#include <nova.h>

int main(int argc, char **argv) {
    bool rec = argc > 1 && argv[1][0] == '-' && strchr(argv[1], 'r');
    if (argc < 2 + rec) die("usage: rm [-r] FILE...");
    int r = 0;
    for (int i = 1 + rec; i < argc; i++) {
        int e = rec ? remove_tree(argv[i]) : unlink(argv[i]);
        if (e) { fdprintf(2, "rm: %s: %s\n", argv[i], strerror(e)); r = 1; }
    }
    return r;
}
