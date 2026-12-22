/* df: Filesystem usage. */
#include <nova.h>

int main(void) {
    static const char *const m[] = {"/", "/tmp", "/dev"};
    printf("%-8s %-8s %10s %10s %10s\n", "MOUNT", "TYPE", "SIZE", "USED", "FREE");
    for (u32 i = 0; i < ARRAY_LEN(m); i++) {
        struct statfs s;
        char a[16] = "-", b[16] = "-", c[16] = "-";
        if (SC(statfs, m[i], &s)) continue;
        if (s.blocks) { format_size(a, 16, s.blocks * s.block_size); format_size(b, 16, (s.blocks - s.free_blocks) * s.block_size); format_size(c, 16, s.free_blocks * s.block_size); }
        printf("%-8s %-8s %10s %10s %10s\n", m[i], s.type, a, b, c);
    }
    return 0;
}
