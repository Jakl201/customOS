/* Name resolution, TCP convenience functions and a small HTTP client. */
#include <nova.h>

void ip_str(char *o, u32 ip) { snprintf(o, 16, "%u.%u.%u.%u", ip >> 24, ip >> 16 & 255, ip >> 8 & 255, ip & 255); }
bool ip_parse(const char *s, u32 *ip) {
    u32 v = 0;
    for (int i = 0; i < 4; i++) {
        char *e;
        if (!isdigit(*s)) return false;
        long n = strtol(s, &e, 10);
        if (n > 255 || *e != (i < 3 ? '.' : 0)) return false;
        v = v << 8 | (u32)n;
        s = e + 1;
    }
    *ip = v;
    return true;
}
int net_resolve(const char *host, u32 *ip) {
    if (ip_parse(host, ip)) return 0;
    if (!strcmp(host, "localhost")) { *ip = IP4(127, 0, 0, 1); return 0; }
    struct netinfo ni;
    int e = (int)SC(netinfo, &ni);
    if (e) return e;
    if (!ni.dns) return -ENETUNREACH;
    u8 q[300] = {0}, r[1500];
    u16 id;
    SC(random, &id, 2);
    q[0] = (u8)(id >> 8); q[1] = (u8)id; q[2] = 1; q[5] = 1;
    size_t n = 12;
    if (strlen(host) > 250) return -ENAMETOOLONG;
    for (const char *p = host; *p;) {
        size_t l = 0;
        while (p[l] && p[l] != '.') l++;
        if (!l || l > 63) return -EINVAL;
        q[n++] = (u8)l;
        memcpy(q + n, p, l);
        n += l;
        p += l + (p[l] == '.');
    }
    q[n++] = 0; q[n++] = 0; q[n++] = 1; q[n++] = 0; q[n++] = 1; /* type A, class IN */
    int fd = (int)SC(socket, SOCK_DGRAM);
    if (fd < 0) return fd;
    struct sockaddr a = {ni.dns, 53, 0}, from;
    e = -ETIMEDOUT;
    SC(connect, fd, &a);
    for (int tries = 0; tries < 4 && e == -ETIMEDOUT; tries++) {
        ssize_t sent = sendto(fd, q, n, &a);
        if (sent < 0 && sent != -EAGAIN) { e = (int)sent; break; }
        ssize_t len = recvfrom(fd, r, sizeof r, &from, 1500);
        if (len < 12 || r[0] != q[0] || r[1] != q[1]) { if (len < 0 && len != -ETIMEDOUT) e = (int)len; continue; }
        e = -ENOENT;
        int answers = r[6] << 8 | r[7];
        size_t o = n;
        while (answers-- > 0 && o + 12 <= (size_t)len) {
            while (o < (size_t)len && r[o] && (r[o] & 0xC0) != 0xC0) o += r[o] + 1u;
            o += o < (size_t)len && r[o] ? 2 : 1;
            if (o + 10 > (size_t)len) break;
            u16 type = (u16)(r[o] << 8 | r[o + 1]), dl = (u16)(r[o + 8] << 8 | r[o + 9]);
            o += 10;
            if (type == 1 && dl == 4 && o + 4 <= (size_t)len) { *ip = IP4(r[o], r[o + 1], r[o + 2], r[o + 3]); e = 0; break; }
            o += dl;
        }
    }
    close(fd);
    return e;
}
int tcp_connect(const char *host, u16 port) {
    struct sockaddr a = {0, port, 0};
    int e = net_resolve(host, &a.ip);
    if (e) return e;
    int fd = (int)SC(socket, SOCK_STREAM);
    if (fd < 0) return fd;
    if ((e = (int)SC(connect, fd, &a))) { close(fd); return e; }
    return fd;
}
/* Case-insensitive header lookup in a NUL-terminated header block. */
static const char *header(const char *h, const char *name) {
    for (const char *l = h; (l = strstr(l, "\r\n"));) {
        l += 2;
        int i = 0;
        while (name[i] && tolower(l[i]) == name[i]) i++;
        if (name[i] || l[i] != ':') continue;
        for (l += i + 1; *l == ' '; l++) {}
        return l;
    }
    return NULL;
}
/* Decode a chunked body in place. Returns true once the terminating chunk is present. */
static bool chunked(const u8 *in, size_t n, u8 *out, size_t *outn) {
    size_t i = 0, o = 0;
    for (;;) {
        size_t e = i;
        while (e < n && in[e] != '\n') e++;
        if (e >= n) return false;
        size_t c = (size_t)strtol((const char *)in + i, NULL, 16);
        if (!c) { *outn = o; return true; }
        if (c > n || e + 1 + c + 2 > n) return false;
        if (out) memmove(out + o, in + e + 1, c);
        o += c;
        i = e + 1 + c + 2;
    }
}
int http_get(char *cur, size_t cap_url, u8 **body, size_t *len) {
    char host[256], path[1024], req[1500];
    int redirects = 0;
again:;
    const char *u = cur;
    if (!strncmp(u, "https://", 8)) return -ENOSYS; /* no TLS */
    if (!strncmp(u, "http://", 7)) u += 7;
    size_t hl = 0;
    while (u[hl] && u[hl] != '/') hl++;
    if (!hl || hl >= sizeof host) return -EINVAL;
    memcpy(host, u, hl);
    host[hl] = 0;
    strlcpy(path, u[hl] ? u + hl : "/", sizeof path);
    int n = snprintf(req, sizeof req, "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: WebViewer/1.0\r\nAccept-Encoding: identity\r\n\r\n", path, host);
    u16 port = 80;
    char *c = strchr(host, ':');
    if (c) { *c = 0; port = (u16)atoi(c + 1); }
    int fd = tcp_connect(host, port);
    if (fd < 0) return fd;
    int e = write_all(fd, req, (size_t)n);
    if (e) { close(fd); return e; }
    /* Keep-alive on purpose: the client decides when the body is complete and closes first. */
    size_t cap = 65536, got = 0, off = 0, body_len = 0;
    long length = -1;
    bool chunk = false, complete = false;
    u8 *b = malloc(cap + 1);
    ssize_t r = b ? 0 : -ENOMEM;
    while (b && !complete) {
        struct pollfd pf = {fd, POLLIN, 0};
        if (poll(&pf, 1, 15000) <= 0) { r = -ETIMEDOUT; break; }
        if ((r = read(fd, b + got, cap - got)) <= 0) break;
        got += (size_t)r;
        b[got] = 0;
        char *end = off ? NULL : strstr((char *)b, "\r\n\r\n");
        if (end) {
            off = (size_t)(end - (char *)b) + 4;
            end[2] = 0;
            const char *v = header((char *)b, "content-length");
            if (v) length = strtol(v, NULL, 10);
            v = header((char *)b, "transfer-encoding");
            chunk = v && !strncmp(v, "chunked", 7);
        }
        if (off && chunk) complete = chunked(b + off, got - off, NULL, &body_len);
        else if (off && length >= 0) { complete = got - off >= (size_t)length; body_len = (size_t)length; }
        if (got == cap) { u8 *nb = realloc(b, cap * 2 + 1); if (!nb) { r = -ENOMEM; break; } b = nb; cap *= 2; }
    }
    close(fd);
    if (!complete && off && !chunk && length < 0 && r == 0) { complete = true; body_len = got - off; } /* delimited by close */
    if (!complete || strncmp((char *)b, "HTTP/1.", 7)) { free(b); return r < 0 ? (int)r : -EIO; }
    int status = atoi((char *)b + 9);
    const char *loc = status >= 301 && status <= 308 && redirects++ < 5 ? header((char *)b, "location") : NULL;
    if (loc) {
        size_t l = 0;
        while (loc[l] && loc[l] != '\r') l++;
        const char *scheme = strstr(loc, "://");
        char at[270], *q = strchr(path, '?');
        snprintf(at, sizeof at, port == 80 ? "%s" : "%s:%u", host, port);
        if (q) *q = 0;
        if (scheme && scheme < loc + MIN(l, 8u)) snprintf(cur, cap_url, "%.*s", (int)l, loc);
        else if (l > 1 && loc[0] == '/' && loc[1] == '/') snprintf(cur, cap_url, "http:%.*s", (int)l, loc);
        else if (*loc == '/') snprintf(cur, cap_url, "http://%s%.*s", at, (int)l, loc);
        else snprintf(cur, cap_url, "http://%s%.*s%.*s", at, (int)(strrchr(path, '/') - path) + 1, path, (int)l, loc);
        free(b);
        goto again;
    }
    if (chunk) chunked(b + off, got - off, b, &body_len); else memmove(b, b + off, body_len);
    b[body_len] = 0;
    *body = b;
    *len = body_len;
    return status;
}
