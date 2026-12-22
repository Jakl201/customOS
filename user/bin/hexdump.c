/* hexdump: Hexadecimal view of a file. */
#include <nova.h>

int main(int argc, char **argv) {
    int fd = argc > 1 ? open(argv[1], O_RDONLY) : 0;
    if (fd < 0) die("hexdump: %s: %s", argv[1], strerror(fd));
    u8 b[16];
    for (u64 off = 0;;) {
        int n = 0;
        while (n < 16) { ssize_t r = read(fd, b + n, (size_t)(16 - n)); if (r <= 0) break; n += (int)r; }
        if (!n) return 0;
        printf("%08lx  ", off);
        for (int i = 0; i < 16; i++) if (i < n) printf("%02x ", b[i]); else printf("   ");
        printf(" ");
        for (int i = 0; i < n; i++) putch(isprint(b[i]) ? (char)b[i] : '.');
        putch('\n');
        off += 16;
    }
}
