/* sysconf: Shows and changes the settings of the computer, which are the same for all users. */
#include <xev.h>

int main(int argc, char **argv) {
    char v[128];
    if (argc == 1) { char *f = (char *)read_file(CONFIG_SYSTEM, NULL); printf("%s", f ? f : ""); return 0; }
    if (argc == 2) { if (!conf_get(CONFIG_SYSTEM, argv[1], v, sizeof v)) return 1; printf("%s\n", v); return 0; }
    for (const char *p = argv[1]; *p; p++) if (!isdigit(*p) && !(*p >= 'a' && *p <= 'z')) die("sysconf: %s is no name of a setting", argv[1]);
    if (strchr(argv[2], '\n')) die("sysconf: a value is one line");
    int e = conf_set(CONFIG_SYSTEM, argv[1], *argv[2] ? argv[2] : NULL);
    if (e) die("sysconf: %s", e == -EACCES || e == -EPERM ? "only an administrator can do this: sudo sysconf ..." : strerror(e));
    if (!strcmp(argv[1], "clock") || !strcmp(argv[1], "timezone")) clock_apply();
    sys_log("setting %s = %s", argv[1], argv[2]);
    return 0;
}
