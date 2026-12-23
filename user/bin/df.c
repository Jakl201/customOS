/* df: Filesystem usage. */
#include <xev.h>

int main(void) {
    static struct volumeinfo v[16];
    const char *m[20] = {"/", "/tmp", "/dev"};
    u32 n = 3;
    for (int i = 0, k = volumes_get(v, (int)ARRAY_LEN(v)); i < k; i++) if (*v[i].path) m[n++] = v[i].path;
    printf("%-8s %-8s %10s %10s %10s\n", "MOUNT", "TYPE", "SIZE", "USED", "FREE");
    for (u32 i = 0; i < n; i++) {
        struct statfs s;
        char a[16] = "-", b[16] = "-", c[16] = "-";
        if (SC(statfs, m[i], &s)) continue;
        if (s.blocks) { format_size(a, 16, s.blocks * s.block_size); format_size(b, 16, (s.blocks - s.free_blocks) * s.block_size); format_size(c, 16, s.free_blocks * s.block_size); }
        printf("%-8s %-8s %10s %10s %10s\n", m[i], s.type, a, b, c);
    }
    return 0;
}
