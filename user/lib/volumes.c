/* Sticks, cards and drives that can be pulled out. */
#include <xev.h>

int volumes_get(struct volumeinfo *out, int max) { return (int)SC(volume, VOLUME_LIST, out, max); }
int volume_find(const char *what, struct volumeinfo *out) {
    static struct volumeinfo v[16];
    int n = volumes_get(v, (int)ARRAY_LEN(v)), found = -1;
    if (n < 0) return n;
    size_t l = strlen(what);
    while (l > 1 && what[l - 1] == '/') l--;
    for (int i = 0; i < n && found < 0; i++) {
        size_t p = strlen(v[i].path);
        if (!strcmp(v[i].name, what) || (p && l >= p && !strncmp(v[i].path, what, p) && (l == p || what[p] == '/'))) found = i;
    }
    for (int k = 0; k < 2 && found < 0; k++) /* the whole disk, or a label, if there is only one like this */
        for (int i = 0, c = 0; i < n; i++) if (!strcmp(k ? v[i].label : v[i].disk, what)) found = c++ && k ? -1 : i;
    if (found < 0) return -ENODEV;
    *out = v[found];
    return 0;
}
int volumes_mine(struct volumeinfo *out, int max) {
    int n = volumes_get(out, max), k = 0;
    for (int i = 0; i < n; i++) if ((out[i].flags & (VOLUME_MOUNTED | VOLUME_MINE | VOLUME_HIDDEN)) == (VOLUME_MOUNTED | VOLUME_MINE)) out[k++] = out[i];
    return k;
}
size_t volume_part(const char *p) {
    if (strncmp(p, "/volumes/", 9) || !p[9] || p[9] == '/') return 0;
    return 9 + strcspn(p + 9, "/\n");
}
int volume_eject(const char *what, bool force) {
    struct volumeinfo v;
    int e = volume_find(what, &v);
    return e ? e : (int)SC(volume, VOLUME_EJECT, v.disk, force);
}
