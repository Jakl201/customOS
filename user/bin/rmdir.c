/* rmdir: Remove empty directories. */
#include <nova.h>

int main(int argc, char **argv) {
    int r = 0;
    if (argc < 2) die("usage: rmdir DIR...");
    for (int i = 1; i < argc; i++) { int e = rmdir(argv[i]); if (e) { fdprintf(2, "rmdir: %s: %s\n", argv[i], strerror(e)); r = 1; } }
    return r;
}
