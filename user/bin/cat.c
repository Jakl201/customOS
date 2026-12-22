/* cat: Concatenate files or standard input. */
#include <nova.h>

static int copy(int fd, const char *name) {
    char b[8192];
    ssize_t n;
    while ((n = read(fd, b, sizeof b)) > 0) puts_n(b, (size_t)n);
    if (n < 0) fdprintf(2, "cat: %s: %s\n", name, strerror((int)n));
    return n < 0;
}
int main(int argc, char **argv) {
    int r = 0;
    if (argc < 2) return copy(0, "stdin");
    for (int i = 1; i < argc; i++) {
        int fd = open(argv[i], O_RDONLY);
        if (fd < 0) { fdprintf(2, "cat: %s: %s\n", argv[i], strerror(fd)); r = 1; continue; }
        r |= copy(fd, argv[i]);
        close(fd);
    }
    return r;
}
