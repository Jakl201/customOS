/* sort: Sort lines. -r reverse, -n numeric, -u unique. */
#include <nova.h>

static bool rev, num;
static int cmp(const void *a, const void *b) {
    const char *x = *(char *const *)a, *y = *(char *const *)b;
    double d = num ? strtod(x, NULL) - strtod(y, NULL) : 0;
    int c = d < 0 ? -1 : d > 0 ? 1 : strcmp(x, y);
    return rev ? -c : c;
}
int main(int argc, char **argv) {
    int a = 1;
    bool uniq = false;
    for (; a < argc && argv[a][0] == '-'; a++) { rev |= !!strchr(argv[a], 'r'); num |= !!strchr(argv[a], 'n'); uniq |= !!strchr(argv[a], 'u'); }
    static struct reader r;
    if (a < argc && (r.fd = open(argv[a], O_RDONLY)) < 0) die("sort: %s: %s", argv[a], strerror(r.fd));
    static char l[4096];
    char **v = NULL;
    size_t n = 0, cap = 0;
    while (read_line(&r, l, sizeof l)) { if (n == cap) v = realloc(v, (cap = cap ? cap * 2 : 256) * sizeof *v); v[n++] = strdup(l); }
    sort(v, n, sizeof *v, cmp);
    for (size_t i = 0; i < n; i++) if (!uniq || !i || strcmp(v[i], v[i - 1])) printf("%s\n", v[i]);
    return 0;
}
