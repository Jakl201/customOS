/* tee: Copy standard input to a file and standard output. */
#include <nova.h>

int main(int argc, char **argv) {
    static char b[8192];
    ssize_t n;
    int fd = argc > 1 ? open(argv[1], O_WRONLY | O_CREAT | O_TRUNC) : -1;
    if (argc > 1 && fd < 0) die("tee: %s: %s", argv[1], strerror(fd));
    while ((n = read(0, b, sizeof b)) > 0) { if (fd >= 0) write_all(fd, b, (size_t)n); puts_n(b, (size_t)n); }
    return 0;
}
