/* A small HTTP client, plain and encrypted. */
#include <xev.h>
#include "tls.h"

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
/* A connection, encrypted or not */
struct line { int fd; struct tls *t; };
static int say(struct line *l, const void *b, size_t n) { return l->t ? tls_write(l->t, b, n) : write_all(l->fd, b, n); }
static ssize_t hear(struct line *l, void *b, size_t n) {
    struct pollfd p = {l->fd, POLLIN, 0};
    return l->t ? tls_read(l->t, b, n) : poll(&p, 1, 15000) <= 0 ? -ETIMEDOUT : read(l->fd, b, n);
}
static void hang_up(struct line *l) { tls_close(l->t); close(l->fd); }

int http_get(char *cur, size_t cap_url, u8 **body, size_t *len) {
    char host[256], path[1024], req[1500];
    int redirects = 0;
again:;
    const char *u = cur;
    bool secret = !strncasecmp(u, "https://", 8);
    if (secret || !strncasecmp(u, "http://", 7)) u += secret ? 8 : 7;
    const char *scheme = secret ? "https" : "http";
    u16 usual = secret ? 443 : 80, port = usual;
    size_t hl = strcspn(u, "/?#");
    if (!hl || hl >= sizeof host) return -EINVAL;
    memcpy(host, u, hl);
    host[hl] = 0;
    snprintf(path, sizeof path, "%s%.*s", u[hl] == '/' ? "" : "/", (int)strcspn(u + hl, "#"), u + hl);
    int n = snprintf(req, sizeof req, "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: WebViewer/1.0\r\nAccept-Encoding: identity\r\n\r\n", path, host);
    char *c = strchr(host, ':');
    if (c) { *c = 0; port = (u16)atoi(c + 1); }
    struct line line = {tcp_connect(host, port), NULL};
    if (line.fd < 0) return line.fd;
    int e = secret ? tls_open(&line.t, line.fd, host) : 0;
    if (!e) e = say(&line, req, (size_t)n);
    if (e) { hang_up(&line); return e; }
    /* Keep-alive on purpose: the client decides when the body is complete and closes first. */
    size_t cap = 65536, got = 0, off = 0, body_len = 0;
    long length = -1;
    bool chunk = false, complete = false;
    u8 *b = malloc(cap + 1);
    ssize_t r = b ? 0 : -ENOMEM;
    while (b && !complete) {
        if ((r = hear(&line, b + got, cap - got)) <= 0) break;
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
    hang_up(&line);
    if (!complete && off && !chunk && length < 0 && r == 0) { complete = true; body_len = got - off; } /* delimited by close */
    if (!complete || strncmp((char *)b, "HTTP/1.", 7)) { free(b); return r < 0 ? (int)r : -EIO; }
    int status = atoi((char *)b + 9);
    const char *loc = status >= 301 && status <= 308 && redirects++ < 5 ? header((char *)b, "location") : NULL;
    if (loc) {
        size_t l = 0;
        while (loc[l] && loc[l] != '\r') l++;
        const char *full = strstr(loc, "://");
        char at[270], *q = strchr(path, '?');
        snprintf(at, sizeof at, port == usual ? "%s" : "%s:%u", host, port);
        if (q) *q = 0;
        if (full && full < loc + MIN(l, 8u)) snprintf(cur, cap_url, "%.*s", (int)l, loc);
        else if (l > 1 && loc[0] == '/' && loc[1] == '/') snprintf(cur, cap_url, "%s:%.*s", scheme, (int)l, loc);
        else if (*loc == '/') snprintf(cur, cap_url, "%s://%s%.*s", scheme, at, (int)l, loc);
        else snprintf(cur, cap_url, "%s://%s%.*s%.*s", scheme, at, (int)(strrchr(path, '/') - path) + 1, path, (int)l, loc);
        free(b);
        goto again;
    }
    if (chunk) chunked(b + off, got - off, b, &body_len); else memmove(b, b + off, body_len);
    b[body_len] = 0;
    *body = b;
    *len = body_len;
    return status;
}
