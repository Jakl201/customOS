/* secret HOST: speaks with a web server over an encrypted connection, as docs/API.md shows it */
#include <xev.h>
#include <tls.h>

int main(int argc, char **argv) {
    char b[2000];
    int fd = argc > 1 ? tcp_connect(argv[1], 443) : -EINVAL;
    if (fd < 0) die("secret: %s", strerror(fd));
    struct tls *t;
    int e = tls_open(&t, fd, argv[1]);
    if (e) { close(fd); die("refused: %s (%s)", strerror(e), tls_signer()); }
    int n = snprintf(b, sizeof b, "GET /x HTTP/1.1\r\nHost: %s\r\n\r\n", argv[1]);
    long r = tls_write(t, b, (size_t)n), all = 0;
    while (!r || all) { r = tls_read(t, b + all, sizeof b - 1 - (size_t)all); if (r <= 0) break; all += r; }
    b[all] = 0;
    printf("%s, %ld: %s\n", tls_version(t), r, strstr(b, "\r\n\r\n") ? strstr(b, "\r\n\r\n") + 4 : b);
    tls_close(t);
    close(fd);
    return 0;
}
