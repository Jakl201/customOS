/* nslookup: Resolve a host name. */
#include <nova.h>

int main(int argc, char **argv) {
    u32 ip;
    char s[16];
    if (argc < 2) die("usage: nslookup HOST");
    int e = net_resolve(argv[1], &ip);
    if (e) die("nslookup: %s: %s", argv[1], strerror(e));
    ip_str(s, ip);
    printf("%s has address %s\n", argv[1], s);
    return 0;
}
