/* touch: Create empty files, or set the time of existing ones to now or, with -d, to another one. */
#include <xev.h>

static u64 when(const char *s) { /* "2024-02-29 13:05:00", the time may be missing: as the clocks of this place say; or @ and the seconds since 1970 */
    int n[6] = {0}, i = 0;
    static const int days[] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    char *e;
    bool summer;
    if (*s == '@') { long v = strtol(s + 1, &e, 10); if (!s[1] || *e || v < 0) die("touch: '%s' is not a time", s); return (u64)v; }
    for (const char *p = s; *p && i < 6; i++) { if (!isdigit(*p)) break; n[i] = (int)strtol(p, &e, 10); p = *e ? e + 1 : e; }
    if (i < 3 || i == 4 || n[0] < 1970 || n[1] < 1 || n[1] > 12 || n[2] < 1 || n[2] > 31 || n[3] > 23 || n[4] > 59 || n[5] > 59) die("touch: '%s' is not a time like \"2024-02-29 13:05\"", s);
    long y = n[0] - (n[1] <= 2), d = (n[0] - 1970) * 365l + (y / 4 - y / 100 + y / 400) - 477 + days[n[1] - 1] + n[2] - 1;
    i64 local = d * 86400 + n[3] * 3600 + n[4] * 60 + n[5], t = local - timezone_offset_at(local, &summer);
    return (u64)MAX(local - timezone_offset_at(t, &summer), 0);
}
int main(int argc, char **argv) {
    int r = 0, i = 1;
    u64 t = UTIME_NOW_;
    if (argc > 3 && !strcmp(argv[1], "-d")) { t = when(argv[2]); i = 3; }
    if (argc < 2) die("usage: touch [-d \"2024-02-29 13:05\"] FILE...");
    for (; i < argc; i++) {
        i64 e = SC(utime, argv[i], t);
        if (e == -ENOENT) { e = open(argv[i], O_WRONLY | O_CREAT); if (e >= 0) { close((int)e); e = t == UTIME_NOW_ ? 0 : SC(utime, argv[i], t); } }
        if (e) { fdprintf(2, "touch: %s: %s\n", argv[i], strerror((int)e)); r = 1; }
    }
    return r;
}
