/* tail: Last lines of a file (-n N). */
#include <nova.h>

int main(int argc, char **argv) {
    int n = 10, a = 1;
    if (argc > 2 && !strcmp(argv[1], "-n")) { n = atoi(argv[2]); a = 3; }
    static struct reader r;
    if (a < argc && (r.fd = open(argv[a], O_RDONLY)) < 0) die("tail: %s: %s", argv[a], strerror(r.fd));
    static char l[4096];
    if (n <= 0) return 0;
    char **q = calloc((size_t)n, sizeof *q);
    int k = 0;
    while (read_line(&r, l, sizeof l)) { free(q[k % n]); q[k++ % n] = strdup(l); }
    for (int i = MAX(0, k - n); i < k; i++) printf("%s\n", q[i % n]);
    return 0;
}
