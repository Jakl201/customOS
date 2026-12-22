/* wc: Count lines, words and bytes. wc [-l] [-w] [-c] [FILE...] */
#include <nova.h>

static u32 show;
static void count(int fd, const char *name) {
    static char b[8192];
    u64 v[3] = {0};
    bool in = false;
    ssize_t n;
    while ((n = read(fd, b, sizeof b)) > 0) for (ssize_t i = 0; i < n; i++) { v[2]++; v[0] += b[i] == '\n'; bool sp = isspace((u8)b[i]); v[1] += !sp && !in; in = !sp; }
    for (int i = 0; i < 3; i++) if (show >> i & 1) printf(show & (show - 1) ? "%7lu " : "%lu ", v[i]);
    printf("%s\n", name);
}
int main(int argc, char **argv) {
    int a = 1, r = 0;
    for (; a < argc && argv[a][0] == '-' && argv[a][1]; a++)
        for (char *o = argv[a] + 1; *o; o++) { static const char opts[] = "lwc"; const char *p = strchr(opts, *o); if (!p) die("usage: wc [-l] [-w] [-c] [FILE...]"); show |= 1u << (p - opts); }
    if (!show) show = 7;
    if (a == argc) count(0, "");
    for (; a < argc; a++) {
        int fd = open(argv[a], O_RDONLY);
        if (fd < 0) { fdprintf(2, "wc: %s: %s\n", argv[a], strerror(fd)); r = 1; continue; }
        count(fd, argv[a]);
        close(fd);
    }
    return r;
}
