/* eject: Finishes everything on a stick or card, so that it can be pulled out. */
#include <xev.h>

int main(int argc, char **argv) {
    struct volumeinfo v;
    bool force = argc > 1 && !strcmp(argv[1], "-f");
    if (argc != 2 + force) die("usage: eject [-f] NAME");
    char *what = argv[1 + force];
    int e = volume_find(what, &v);
    if (!e) e = volume_eject(v.name, force);
    if (e) die("eject: %s: %s", what, e == -ENODEV ? "there is no such volume" : e == -EBUSY ? "files on it are open; -f closes them" : strerror(e));
    printf("%s can be pulled out now.\n", *v.model ? v.model : "The drive");
    return 0;
}
