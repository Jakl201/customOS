/* ping: Send ICMP echo requests. ping [-c COUNT] HOST */
#include <xev.h>

int main(int argc, char **argv) {
    int count = 4, a = 1;
    if (argc > 2 && !strcmp(argv[1], "-c")) { count = atoi(argv[2]); a = 3; }
    if (a >= argc) die("usage: ping [-c COUNT] HOST");
    struct sockaddr to = {0}, from;
    char s[16];
    int e = net_resolve(argv[a], &to.ip), got = 0;
    if (e) die("ping: %s: %s", argv[a], strerror(e));
    ip_str(s, to.ip);
    printf("PING %s (%s)\n", argv[a], s);
    int fd = (int)SC(socket, SOCK_ICMP);
    for (int i = 1; i <= count; i++) {
        char d[56] = "Xevyron OS ping", r[1500];
        to.port = (u16)i;
        u64 t = clock_ns();
        ssize_t n = sendto(fd, d, sizeof d, &to);
        if (n >= 0) do n = recvfrom(fd, r, sizeof r, &from, 1000); while (n >= 0 && from.port != i);
        t = clock_ns() - t;
        if (n < 0) printf("seq=%d %s\n", i, strerror((int)n));
        else { got++; ip_str(s, from.ip); printf("%ld bytes from %s: seq=%d time=%lu.%03lu ms\n", n + 8, s, i, t / 1000000, t / 1000 % 1000); }
        if (i < count) sleep_ms(300);
    }
    printf("%d sent, %d received\n", count, got);
    return got == 0;
}
