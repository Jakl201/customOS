/* mount: Shows what is on sticks and cards, or makes one of them available under /volumes. */
#include <gui.h>

int main(int argc, char **argv) {
    static struct volumeinfo v[16];
    if (argc > 2) die("usage: mount [NAME]");
    if (argc == 2) {
        int e = volume_find(argv[1], v);
        if (!e) e = (int)SC(volume, VOLUME_MOUNT, v->name, timezone_offset());
        if (!e) e = volume_find(v->name, v);
        if (e) die("mount: %s: %s", argv[1], e == -ENODEV ? "there is no such volume" : e == -ENOTSUP ? "this format cannot be read" : strerror(e));
        printf("%s\n", v->path);
        return 0;
    }
    int n = volumes_get(v, (int)ARRAY_LEN(v));
    if (n < 0) die("mount: %s", strerror(n));
    if (!n) printf("There are no sticks or cards.\n");
    for (int i = 0; i < n; i++) {
        char size[24];
        format_size(size, sizeof size, v[i].bytes);
        printf("%-8s %-9s %9s  %-16s %s%s\n", v[i].name, *v[i].kind ? v[i].kind : "unknown", size, *v[i].label ? v[i].label : "-", *v[i].path ? v[i].path : v[i].flags & VOLUME_FAILED ? "damaged" : v[i].flags & VOLUME_READABLE ? "not mounted" : "cannot be read here", v[i].flags & VOLUME_READONLY ? ", read-only" : "");
    }
    return 0;
}
