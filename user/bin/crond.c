/* crond: Service. Starts commands at fixed times. /etc/crontab: as the system; .config/crontab in the home folder of a user: as this user.
 * One line each: MINUTE HOUR DAY MONTH WEEKDAY COMMAND, with numbers, *, lists (1,15), ranges (1-5) and steps (every 5th: "*" "/5"). */
#include <xev.h>

static bool in(const char **p, int v, int first) { /* the next field: is v in it? */
    bool hit = false;
    const char *s = *p;
    while (*s == ' ' || *s == '\t') s++;
    while (*s && *s != ' ' && *s != '\t') {
        int a = first, b = 99, step = 1;
        if (*s == '*') s++;
        else { a = b = atoi(s); while (isdigit(*s)) s++; if (*s == '-') { b = atoi(++s); while (isdigit(*s)) s++; } }
        if (*s == '/') { step = MAX(atoi(++s), 1); while (isdigit(*s)) s++; }
        hit |= v >= a && v <= b && (v - a) % step == 0;
        if (*s == ',') s++; else if (*s && *s != ' ' && *s != '\t') { s++; hit = false; }
    }
    *p = s;
    return hit;
}
static void run(const char *file, const struct account *a, const struct date *t) {
    int fd = open(file, O_RDONLY);
    static struct reader r;
    char line[512];
    if (fd < 0) return;
    r = (struct reader){.fd = fd};
    while (read_line(&r, line, sizeof line)) {
        const char *p = line;
        while (*p == ' ') p++;
        if (!*p || *p == '#') continue;
        bool m = in(&p, t->min, 0), h = in(&p, t->hour, 0), d = in(&p, t->day, 1), mo = in(&p, t->mon, 1), w = in(&p, t->wday, 0);
        while (*p == ' ' || *p == '\t') p++;
        if (!(m && h && d && mo && w) || !*p) continue;
        char *argv[] = {"/bin/sh", "-c", (char *)p, NULL};
        struct spawn_opts o = {.fds = {-1, -1, -1}, .flags = SPAWN_DETACH};
        int pid = account_spawn(a, 0, argv, &o);
        sys_log("%s: %s%s%s", a->name, p, pid < 0 ? ": " : "", pid < 0 ? strerror(pid) : "");
    }
    close(fd);
}
int main(void) {
    static struct account all[64];
    for (;;) {
        i64 now = time_now() + timezone_offset();
        sleep_ms((u64)(60 - now % 60) * 1000);
        struct date t;
        time_split(time_now() + timezone_offset(), &t);
        struct account root;
        account_find("root", 0, &root);
        chdir("/");
        run("/etc/crontab", &root, &t);
        int n = accounts(all, 64);
        for (int i = 0; i < n; i++) { char p[160]; snprintf(p, sizeof p, "%s/.config/crontab", all[i].home); chdir(all[i].home); run(p, &all[i], &t); }
        chdir("/");
        sleep_ms(1500);
    }
}
