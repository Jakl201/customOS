/* nc: TCP client and server. nc HOST PORT | nc -l PORT */
#include <nova.h>

int main(int argc, char **argv) {
    if (argc < 3) die("usage: nc HOST PORT | nc -l PORT");
    int fd;
    if (!strcmp(argv[1], "-l")) {
        struct sockaddr a = {0, (u16)atoi(argv[2]), 0};
        int l = (int)SC(socket, SOCK_STREAM), e = (int)SC(bind, l, &a);
        if (e || (e = (int)SC(listen, l, 1))) die("nc: %s", strerror(e));
        fd = (int)SC(accept, l, NULL);
        close(l);
    } else fd = tcp_connect(argv[1], (u16)atoi(argv[2]));
    if (fd < 0) die("nc: %s", strerror(fd));
    struct pollfd p[2] = {{fd, POLLIN, 0}, {0, POLLIN, 0}};
    char b[4096];
    for (int n = 2;;) {
        if (poll(p, n, -1) < 0) return 1;
        if (p[0].revents) { ssize_t r = read(fd, b, sizeof b); if (r <= 0) return r < 0; write_all(1, b, (size_t)r); }
        if (n == 2 && p[1].revents) { ssize_t r = read(0, b, sizeof b); if (r <= 0) { SC(shutdown, fd); n = 1; } else if (write_all(fd, b, (size_t)r)) return 1; }
    }
}
