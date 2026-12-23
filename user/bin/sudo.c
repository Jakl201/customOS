/* sudo: Runs a command as the system (or, with -u, as another user) after an administrator has entered their password.
 * The file belongs to uid 0 and has S_SETUID; everything here has to expect that the caller means harm. */
#include <xev.h>

#define KEEP_NS 300000000000ull   /* for five minutes the same shell does not have to ask again */

static void ticket(char *p, size_t cap, u32 uid) { /* bound to the program that has started us */
    static struct procinfo pr[256];
    int n = (int)SC(proclist, pr, 256), up = 0;
    u64 start = 0;
    for (int i = 0; i < n; i++) if (pr[i].pid == getpid()) up = pr[i].ppid;
    for (int i = 0; i < n; i++) if (pr[i].pid == up) start = pr[i].start_ns;
    snprintf(p, cap, "/run/sudo/%u-%d-%lu", uid, up, start);
}
int main(int argc, char **argv) {
    struct cred c;
    struct account me, as;
    char v[32], pw[128], tick[96], path[PATH_MAX];
    bool pipe = false, only = false, listed = false;
    const char *who = "root", *by_ = NULL;
    int i = 1;
    for (; i < argc && argv[i][0] == '-'; i++) {
        if (!strcmp(argv[i], "-S")) pipe = true;        /* the password comes from the standard input, for windows */
        else if (!strcmp(argv[i], "-v")) only = true;   /* just check it */
        else if (!strcmp(argv[i], "-l")) listed = true; /* tell whether a password is needed */
        else if (!strcmp(argv[i], "-a") && i + 1 < argc) by_ = argv[++i]; /* another person allows it, with their password */
        else if (!strcmp(argv[i], "-u") && i + 1 < argc) who = argv[++i];
        else die("usage: sudo [-u NAME] [-a ADMINISTRATOR] COMMAND [ARGUMENT...]");
    }
    if (i == argc && !only && !listed) die("usage: sudo [-u NAME] COMMAND [ARGUMENT...]");
    if (cred_get(&c) || c.uid) die("sudo: this copy is not allowed to do anything (it has to belong to the system)");
    if (!account_find(NULL, c.ruid, &me)) die("sudo: you have no account");
    if (!account_find(who, 0, &as)) die("sudo: there is no user %s", who);
    bool free_ = conf_get(CONFIG_SYSTEM, "sudo", v, sizeof v) && !strcmp(v, "nopassword");
    char *cmd = (char *)read_file("/dev/cmdline", NULL);
    if (cmd && strstr(cmd, "sudo=nopassword")) free_ = true; /* who can write this into the start of the computer owns it anyway */
    if (by_) {
        if (!account_find(by_, 0, &me) || !me.uid || !me.admin) die("sudo: %s is not an administrator", by_);
        free_ = false;
        if (account_open(me.name)) die("sudo: %s has no password, so this cannot be checked", by_);
    } else if (c.ruid && (!me.admin || !(c.caps & CAP_ADMIN))) {
        sys_log("%s is no administrator and tried: %s", me.name, i < argc ? argv[i] : "-v");
        fdprintf(2, "sudo: %s is not an administrator. This has been recorded.\n", me.name);
        return 3;
    }
    if (listed) { printf("%s\n", !c.ruid || free_ ? "free" : account_open(me.name) ? "confirm" : "password"); return 0; }
    if (c.ruid && !free_ && !account_open(me.name)) {
        struct stat st;
        u64 *t = NULL;
        size_t n = 0;
        char ask[64];
        ticket(tick, sizeof tick, c.ruid);
        bool known = !pipe && !by_ && !stat(tick, &st) && (t = (u64 *)read_file(tick, &n)) && n == 8 && clock_ns() - *t < KEEP_NS;
        for (int wrong = 0; !known; wrong++) {
            if (wrong == (pipe ? 1 : 3)) return 2;
            snprintf(ask, sizeof ask, "Password of %s: ", by_ ? by_ : "this account");
            if (!read_password(ask, pw, sizeof pw)) return 2;
            known = !account_check(me.name, pw);
            memset(pw, 0, sizeof pw);
            if (known) break;
            sleep_ms(1000);
            sys_log("wrong password of %s", me.name);
            fdprintf(2, "sudo: the password is not correct\n");
        }
        u64 now = clock_ns();
        if (!pipe && !by_) write_file(tick, &now, 8);
    }
    if (only) return 0;
    if (strchr(argv[i], '/')) strlcpy(path, argv[i], sizeof path); else snprintf(path, sizeof path, "/bin/%s", argv[i]);
    sys_log("%s runs as %s: %s%s%s", me.name, as.name, path, i + 1 < argc ? " " : "", i + 1 < argc ? argv[i + 1] : "");
    char user[48], by[48], *env[] = {"HOME=/home", "SHELL=/bin/sh", user, by, NULL}; /* nothing of the environment of the caller */
    snprintf(user, sizeof user, "USER=%s", as.name);
    snprintf(by, sizeof by, "SUDO_USER=%s", me.name);
    struct spawn_opts o = {.fds = {0, 1, 2}, .flags = SPAWN_CRED | (isatty(0) ? SPAWN_FOREGROUND : 0), .uid = as.uid, .gid = as.gid, .caps = as.admin ? CAP_ADMIN : 0, .home = as.uid ? as.home : c.home, .envp = env};
    int st = 127, pid = spawn_with(path, argv + i, &o);
    if (pid < 0) die("sudo: %s: %s", argv[i], pid == -ENOENT ? "command not found" : strerror(pid));
    waitpid(pid, &st, 0);
    return st;
}
