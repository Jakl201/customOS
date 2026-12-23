/* httpd: Small web server for a directory. httpd [PORT] [DIR] */
#include <xev.h>

static void serve(int fd, const char *root) {
    char q[2048], path[PATH_MAX], h[256];
    ssize_t n = 0, r;
    while (n < (ssize_t)sizeof q - 1 && (r = read(fd, q + n, sizeof q - 1 - (size_t)n)) > 0) { n += r; q[n] = 0; if (strstr(q, "\r\n\r\n")) break; }
    q[MAX(n, 0)] = 0;
    char *u = strchr(q, ' '), *e = u ? strchr(u + 1, ' ') : NULL;
    struct stat st;
    if (!e || strncmp(q, "GET ", 4)) return;
    *e = 0;
    u++;
    printf("httpd: %s\n", u);
    if (strstr(u, "..")) u = "/";
    snprintf(path, sizeof path, "%s%s", root, u);
    int er = stat(path, &st);
    if (!er && st.type == FT_DIR) {
        const char *ok = "HTTP/1.0 200 OK\r\nContent-Type: text/html; charset=utf-8\r\n\r\n";
        write_all(fd, ok, strlen(ok));
        fdprintf(fd, "<!doctype html><title>Xevyron OS</title><h1>Xevyron OS: %s</h1><ul>", u);
        int d = open(path, O_RDONLY);
        struct dirent de;
        while (readdir(d, &de) == 1) fdprintf(fd, "<li><a href=\"%s%s%s\">%s</a> (%lu bytes)", u, u[strlen(u) - 1] == '/' ? "" : "/", de.name, de.name, de.size);
        close(d);
        fdprintf(fd, "</ul>");
        return;
    }
    int f = er ? er : open(path, O_RDONLY);
    if (f < 0) { fdprintf(fd, "HTTP/1.0 404 Not Found\r\n\r\n%s\n", strerror(f)); return; }
    snprintf(h, sizeof h, "HTTP/1.0 200 OK\r\nContent-Length: %lu\r\n\r\n", st.size);
    write_all(fd, h, strlen(h));
    static char b[32768];
    while ((r = read(f, b, sizeof b)) > 0) if (write_all(fd, b, (size_t)r)) break;
    close(f);
}
int main(int argc, char **argv) {
    struct sockaddr a = {0, (u16)(argc > 1 ? atoi(argv[1]) : 80), 0};
    int l = (int)SC(socket, SOCK_STREAM), e = (int)SC(bind, l, &a);
    if (e || (e = (int)SC(listen, l, 16))) die("httpd: port %u: %s", a.port, strerror(e));
    printf("httpd: serving %s on port %u\n", argc > 2 ? argv[2] : "/home", a.port);
    for (;;) {
        int c = (int)SC(accept, l, NULL);
        if (c < 0) return 1;
        serve(c, argc > 2 ? argv[2] : "/home");
        close(c);
    }
}
