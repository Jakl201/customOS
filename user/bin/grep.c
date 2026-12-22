/* grep: Print lines containing a text. -i ignore case, -v invert, -n numbers, -c count. */
#include <nova.h>

static bool ic, inv, num, cnt;
static bool has(const char *l, const char *p) {
    if (!ic) return strstr(l, p) != NULL;
    for (; *l; l++) { size_t i = 0; while (p[i] && tolower(l[i]) == tolower(p[i])) i++; if (!p[i]) return true; }
    return !*p;
}
int main(int argc, char **argv) {
    int a = 1, found = 0;
    for (; a < argc && argv[a][0] == '-'; a++) { ic |= !!strchr(argv[a], 'i'); inv |= !!strchr(argv[a], 'v'); num |= !!strchr(argv[a], 'n'); cnt |= !!strchr(argv[a], 'c'); }
    if (a >= argc) die("usage: grep [-ivnc] TEXT [FILE...]");
    const char *pat = argv[a++];
    static char line[4096];
    for (int i = a; i < argc || i == a; i++) {
        static struct reader r;
        r.pos = r.len = 0;
        r.fd = i < argc ? open(argv[i], O_RDONLY) : 0;
        if (r.fd < 0) { fdprintf(2, "grep: %s: %s\n", argv[i], strerror(r.fd)); continue; }
        int hits = 0;
        for (int n = 1; read_line(&r, line, sizeof line); n++) {
            if (has(line, pat) == inv) continue;
            hits++;
            if (cnt) continue;
            if (argc - a > 1) printf("%s:", argv[i]);
            if (num) printf("%d:", n);
            printf("%s\n", line);
        }
        if (cnt) printf("%d\n", hits);
        found += hits;
        if (r.fd) close(r.fd);
        if (i >= argc) break;
    }
    return !found;
}
