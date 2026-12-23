/* stat: File details. */
#include <xev.h>

int main(int argc, char **argv) {
    static const char *const ty[] = {"none", "file", "directory", "device", "pipe", "socket", "port"};
    for (int i = 1; i < argc; i++) {
        struct stat s;
        struct date t;
        int e = stat(argv[i], &s);
        if (e) die("stat: %s: %s", argv[i], strerror(e));
        time_split(s.mtime + timezone_offset(), &t);
        printf("%s: %s, %lu bytes, inode %lu on device %u, modified %04d-%02d-%02d %02d:%02d:%02d\n", argv[i], ty[s.type % 7], s.size, s.ino, s.dev, t.year, t.mon, t.day, t.hour, t.min, t.sec);
    }
    return 0;
}
