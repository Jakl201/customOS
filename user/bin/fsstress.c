/* fsstress: Test program. Random file operations in /home/stress until killed; every "synced N" line
 * is a promise that mark-N and everything before it is on disk. fsstress [SEED] */
#include <nova.h>

static u32 s;
static u32 rnd(u32 n) { s = s * 1664525 + 1013904223; return (s >> 8) % n; }
int main(int argc, char **argv) {
    static u8 buf[70000];
    char p[64], q[64];
    s = argc > 1 ? (u32)atoi(argv[1]) : 1;
    mkdir("/home/stress");
    for (u32 k = 0;; k++) {
        for (int i = 0; i < 25; i++) {
            u32 f = rnd(40), n = rnd(sizeof buf);
            snprintf(p, sizeof p, "/home/stress/f%u", f);
            switch (rnd(6)) {
            case 0: unlink(p); break;
            case 1: snprintf(q, sizeof q, "/home/stress/f%u", rnd(40)); rename(p, q); break;
            case 2: snprintf(q, sizeof q, "/home/stress/d%u", rnd(6)); if (mkdir(q)) rmdir(q); break;
            case 3: { int fd = open(p, O_WRONLY | O_CREAT | O_APPEND); if (fd >= 0) { write(fd, buf, rnd(9000)); close(fd); } break; }
            default: { for (u32 j = 0; j < n; j++) buf[j] = (u8)(f + j); int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC); if (fd >= 0) { write(fd, buf, n); close(fd); } }
            }
        }
        snprintf(p, sizeof p, "/home/stress/mark-%u", k);
        snprintf(q, sizeof q, "mark %u seed %s", k, argc > 1 ? argv[1] : "1");
        write_file(p, q, strlen(q));
        if (k >= 20) { snprintf(p, sizeof p, "/home/stress/mark-%u", k - 20); unlink(p); }
        sync();
        printf("synced %u\n", k);
        flush();
    }
}
