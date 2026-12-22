/* find: Find files whose path contains a text. */
#include <nova.h>

static void walk(const char *p, const char *pat) {
    int fd = open(p, O_RDONLY | O_DIRECTORY);
    struct dirent d;
    while (fd >= 0 && readdir(fd, &d) == 1) {
        char q[PATH_MAX];
        path_join(q, sizeof q, p, d.name);
        if (!pat || strstr(d.name, pat)) printf("%s\n", q);
        if (d.type == FT_DIR) walk(q, pat);
    }
    if (fd >= 0) close(fd);
}
int main(int argc, char **argv) { walk(argc > 1 ? argv[1] : ".", argc > 2 ? argv[2] : NULL); return 0; }
