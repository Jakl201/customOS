/* service: Shows and controls the programs that work in the background, see /etc/services. */
#include <xev.h>
#include <xevyron/init.h>

static int tell(u32 type, const char *name) {
    struct msg m = {.type = type};
    strlcpy(m.s, name, sizeof m.s);
    int id = port_find(INIT_PORT);
    return id < 0 ? id : port_send(id, &m);
}
int main(int argc, char **argv) {
    const char *op = argc > 1 ? argv[1] : "list", *name = argc > 2 ? argv[2] : "";
    char p[PATH_MAX], v[128];
    struct cred c;
    cred_get(&c);
    if (!strcmp(op, "list")) {
        int fd = open("/etc/services", O_RDONLY | O_DIRECTORY);
        struct dirent d;
        printf("%-12s %-10s %6s  %-4s  %s\n", "SERVICE", "STATE", "PID", "BOOT", "DESCRIPTION");
        while (fd >= 0 && readdir(fd, &d) == 1) {
            size_t l = strlen(d.name);
            if (l < 6 || strcmp(d.name + l - 5, ".conf")) continue;
            char n[64], *s;
            strlcpy(n, d.name, MIN(sizeof n, l - 4));
            snprintf(p, sizeof p, "/run/services/%s", n);
            s = (char *)read_file(p, NULL);
            char *pid = s ? strchr(s, ' ') : NULL;
            if (pid) *pid++ = 0;
            snprintf(p, sizeof p, "/etc/services/%s", d.name);
            bool on = !conf_get(p, "enabled", v, sizeof v) || strcmp(v, "no");
            if (!conf_get(p, "description", v, sizeof v)) v[0] = 0;
            printf("%-12s %-10s %6s  %-4s  %s\n", n, s ? s : "unknown", pid && atoi(pid) > 0 ? (snprintf(p, sizeof p, "%d", atoi(pid)), p) : "-", on ? "yes" : "no", v);
            free(s);
        }
        return 0;
    }
    if (!*name) die("usage: service [list] | start NAME | stop NAME | restart NAME | enable NAME | disable NAME");
    struct stat st;
    snprintf(p, sizeof p, "/etc/services/%s.conf", name);
    if (strchr(name, '/') || stat(p, &st)) die("service: there is no service %s", name);
    if (c.uid) die("service: only an administrator can do this: sudo service %s %s", op, name);
    u32 type = !strcmp(op, "start") ? INIT_START : !strcmp(op, "stop") ? INIT_STOP : !strcmp(op, "restart") ? INIT_RESTART : 0;
    int e = 0;
    if (type) e = tell(type, name);
    else if (!strcmp(op, "enable") || !strcmp(op, "disable")) { e = conf_set(p, "enabled", *op == 'e' ? "yes" : "no"); if (!e) e = tell(INIT_RELOAD, ""); }
    else die("service: unknown: %s", op);
    if (e) die("service: %s", strerror(e));
    return 0;
}
