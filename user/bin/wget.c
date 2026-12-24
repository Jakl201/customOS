/* wget: Download over HTTP, plain or encrypted. wget URL [FILE] (- = standard output) */
#include <xev.h>
#include <tls.h>

int main(int argc, char **argv) {
    u8 *b;
    size_t n;
    if (argc < 2) die("usage: wget URL [FILE]");
    u64 t = clock_ms();
    char url[1024];
    strlcpy(url, argv[1], sizeof url);
    int s = http_get(url, sizeof url, &b, &n);
    if (s == -ECERTISSUER && *tls_signer()) die("wget: %s: %s. It says: “%s”", argv[1], strerror(s), tls_signer());
    if (s < 0) die("wget: %s: %s", argv[1], s == -ENOENT ? "the server was not found" : s == -ENODEV ? "there is no network connection" : strerror(s));
    if (s != 200) die("wget: server answered %d", s);
    const char *f = argc > 2 ? argv[2] : path_base(argv[1]);
    if (!*f || !strstr(argv[1], f)) f = argc > 2 ? argv[2] : "index.html";
    if (!strcmp(f, "-")) { puts_n((char *)b, n); return 0; }
    int e = write_file(f, b, n);
    if (e) die("wget: %s: %s", f, strerror(e));
    printf("%s: %lu bytes in %lu ms\n", f, n, clock_ms() - t);
    return 0;
}
