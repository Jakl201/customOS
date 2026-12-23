/* login: Asks who is there and starts a shell for this user. -f NAME: without asking, only for the system itself. */
#include <xev.h>

static NORETURN void session(const struct account *a) {
    char *argv[] = {(char *)a->shell, NULL};
    struct spawn_opts o = {.fds = {0, 1, 2}, .flags = SPAWN_FOREGROUND};
    int st = 0;
    if (isatty(0)) chown("/dev/console", a->uid, a->gid);
    if (chdir(a->home)) chdir("/");
    chdir("/home"); /* the shell shows this name; it means the same folder */
    o.flags |= SPAWN_CRED;
    int pid = account_spawn(a, 0, argv, &o);
    if (pid < 0) die("login: %s: %s", a->shell, strerror(pid));
    waitpid(pid, &st, 0);
    ttyctl(0, TTY_SETFG, 0);
    exit(0);
}
int main(int argc, char **argv) {
    struct account a;
    struct cred c;
    struct stat st;
    cred_get(&c);
    if (c.uid) die("login: only the system starts a login; use \"sudo -u NAME sh\"");
    if (argc == 3 && !strcmp(argv[1], "-f") && account_find(argv[2], 0, &a)) session(&a);
    for (int wrong = 0; wrong < 5; wrong++) {
        char name[64], pw[128];
        static struct reader r;
        struct sysinfo si;
        sysinfo(&si);
        if (stat("/etc/passwd", &st)) printf("\n%s\nThere is no account yet. The first one is made on the screen of the computer.\n", si.version);
        printf("\n%s\n\nlogin: ", si.version);
        flush();
        if (!read_line(&r, name, sizeof name)) return 0;
        if (!*name) { wrong--; continue; }
        bool known = account_find(name, 0, &a) && a.uid;
        if (known && account_open(name)) { if (!r.len || r.pos == r.len) session(&a); }
        if (!read_password("Password: ", pw, sizeof pw)) return 0;
        if (!account_check(name, pw) && known) { sys_log("%s has logged in on the serial line", name); session(&a); }
        sleep_ms(1500);
        sys_log("failed login on the serial line");
        printf("This name and password do not belong together.\n");
    }
    return 0;
}
