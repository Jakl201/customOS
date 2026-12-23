/* <picture.h> in use: pictures IN OUT converts a picture; pictures -all FOLDER reads everything in it and says how much was a picture. */
#include <gui.h>
#include <picture.h>

int main(int argc, char **argv) {
    struct canvas c;
    if (argc == 3 && !strcmp(argv[1], "-all")) {
        struct dirent d;
        char p[PATH_MAX];
        int fd = open(argv[2], O_RDONLY | O_DIRECTORY), good = 0, bad = 0;
        while (fd >= 0 && readdir(fd, &d) == 1) {
            if (d.type != FT_FILE) continue;
            path_join(p, sizeof p, argv[2], d.name);
            for (int fit = 0; fit <= 100; fit += 100) if (picture_small(p, fit, &c)) { good++; canvas_free(&c); } else if (c.px) { printf("%s: not empty after a failure\n", p); return 1; } else bad++;
        }
        printf("%d pictures, %d refused\n", good, bad);
        return 0;
    }
    if (argc < 3 || !(argc > 3 ? picture_small(argv[1], atoi(argv[3]), &c) : picture_load(argv[1], &c))) { printf("%s: no picture\n", argc > 1 ? argv[1] : "?"); return 1; }
    int e = picture_save(argv[2], &c);
    printf("%d x %d %s\n", c.w, c.h, e ? strerror(e) : "saved");
    return e != 0;
}
