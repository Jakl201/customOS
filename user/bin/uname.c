/* uname: System name. -a: everything, -s: system, -n: host name, -r: version, -m: machine. */
#include <xev.h>

int main(int argc, char **argv) {
    struct sysinfo s;
    char host[32];
    sysinfo(&s);
    const char *sp = strrchr(s.version, ' '), *part[4] = {"Xevyron OS", conf_get(CONFIG_SYSTEM, "hostname", host, sizeof host) && *host ? host : "xevyron", sp ? sp + 1 : s.version, "x86_64"};
    static const char opts[] = "snrm";
    int want = 0;
    for (int i = 1; i < argc; i++) for (const char *p = argv[i] + 1; argv[i][0] == '-' && *p; p++) {
        const char *q = strchr(opts, *p);
        if (*p == 'a') want = 15; else if (q) want |= 1 << (q - opts); else die("usage: uname [-asnrm]");
    }
    if (!want) want = 1;
    for (int i = 0, n = 0; i < 4; i++) if (want >> i & 1) printf("%s%s", n++ ? " " : "", part[i]);
    printf("\n");
    return 0;
}
