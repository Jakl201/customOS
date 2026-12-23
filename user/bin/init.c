/* First process: prepares the computer, keeps the services running, and looks after the logins on the screen and on the serial line. */
#include <xev.h>
#include <xevyron/init.h>

/* ---- services: /etc/services/NAME.conf ---- */
struct service { char name[32], exec[128], user[32]; int restart, pid, fails; bool on, wanted; u64 since, again; }; /* restart: 0 never, 1 after a failure, 2 always */
static struct service sv[24];
static int nsv;
static struct port P;

static void status_write(const struct service *s, const char *what) {
    char p[80], t[160];
    snprintf(p, sizeof p, "/run/services/%s", s->name);
    write_file(p, t, (size_t)snprintf(t, sizeof t, "%s %d %lu\n", what, s->pid, s->since / 1000000000));
}
static void service_start(struct service *s) {
    char *argv[16], line[128];
    struct account a;
    int n = 0;
    if (s->pid > 0) return;
    strlcpy(line, s->exec, sizeof line);
    for (char *p = line; p && *p && n < 15;) { argv[n++] = p; if ((p = strchr(p, ' '))) *p++ = 0; }
    argv[n] = NULL;
    s->wanted = true;
    s->again = 0;
    s->since = clock_ns();
    struct spawn_opts o = {.fds = {-1, -1, -1}};
    if (!n || !account_find(*s->user ? s->user : "root", 0, &a)) s->pid = -ENOENT;
    else s->pid = account_spawn(&a, 0, argv, &o);
    if (s->pid < 0) sys_log("service %s cannot be started: %s", s->name, strerror(s->pid));
    status_write(s, s->pid > 0 ? "running" : "failed");
}
static void service_stop(struct service *s) { s->wanted = false; s->again = 0; if (s->pid > 0) kill(s->pid); else status_write(s, "stopped"); }
static void services_load(void) {
    struct dirent d;
    int fd = open("/etc/services", O_RDONLY | O_DIRECTORY);
    if (fd < 0) return;
    while (readdir(fd, &d) == 1) {
        char p[PATH_MAX], v[128], name[32];
        size_t l = strlen(d.name);
        if (l < 6 || l - 5 >= sizeof name || strcmp(d.name + l - 5, ".conf")) continue;
        strlcpy(name, d.name, l - 4);
        snprintf(p, sizeof p, "/etc/services/%s", d.name);
        struct service *s = NULL;
        for (int i = 0; i < nsv; i++) if (!strcmp(sv[i].name, name)) s = &sv[i];
        if (!s) { if (nsv == (int)ARRAY_LEN(sv)) break; s = &sv[nsv++]; *s = (struct service){.pid = -1}; strlcpy(s->name, name, sizeof s->name); }
        if (!conf_get(p, "exec", s->exec, sizeof s->exec)) s->exec[0] = 0;
        if (!conf_get(p, "user", s->user, sizeof s->user)) s->user[0] = 0;
        s->restart = !conf_get(p, "restart", v, sizeof v) || !strcmp(v, "always") ? 2 : !strcmp(v, "failure");
        s->on = !conf_get(p, "enabled", v, sizeof v) || strcmp(v, "no");
        if (s->pid <= 0 && !s->wanted) status_write(s, "stopped");
    }
    close(fd);
}
static void service_ended(struct service *s, int status) {
    bool failed = status != 0;
    s->pid = -1;
    if (clock_ns() - s->since > 30000000000ull) s->fails = 0;
    if (s->wanted && (s->restart == 2 || (s->restart == 1 && failed)) && ++s->fails <= 6) { /* a little longer every time */
        if (failed) sys_log("service %s ended with status %d, it is started again", s->name, status);
        s->again = clock_ms() + (200ull << s->fails);
        status_write(s, "restarting");
    } else {
        if (s->wanted && failed) sys_log("service %s ended with status %d and stays off", s->name, status);
        status_write(s, s->wanted && failed ? "failed" : "stopped");
        s->wanted = false;
    }
}
static bool from_system(int pid) {
    static struct procinfo p[256];
    int n = (int)SC(proclist, p, 256);
    for (int i = 0; i < n; i++) if (p[i].pid == pid) return !p[i].uid;
    return false;
}
static void requests(void) {
    struct msg m;
    while (!port_recv(P.fd, &m, 0)) {
        m.s[sizeof m.s - 1] = 0;
        if (!from_system(m.pid)) continue;
        if (m.type == INIT_RELOAD) services_load();
        for (int i = 0; i < nsv; i++) if (!strcmp(sv[i].name, m.s)) {
            if (m.type == INIT_START || m.type == INIT_RESTART) sv[i].fails = 0;
            if (m.type == INIT_START) service_start(&sv[i]);
            if (m.type == INIT_STOP) service_stop(&sv[i]);
            if (m.type == INIT_RESTART) { if (sv[i].pid > 0) { sv[i].wanted = true; sv[i].again = 1; kill(sv[i].pid); } else service_start(&sv[i]); }
        }
    }
}

/* ---- the first start of a version with accounts ---- */
static void folder(const char *p, u32 mode) { struct stat st; if (stat(p, &st)) mkdir(p); if (!stat(p, &st) && st.mode != mode) chmod(p, mode); }
static void prepare(void) {
    struct stat st;
    struct dirent d;
    folder("/users", 0755); folder("/root", 0700); folder("/var", 0755); folder("/var/log", 0755); folder("/var/crash", 0711);
    folder("/etc/services", 0755); folder("/run/services", 0755); folder("/run/sudo", 0700); folder("/apps", 0755);
    if (!stat("/etc/passwd", &st) || stat("/etc/nova.conf", &st)) return;
    /* An older system: one user without a name, files in /home, all settings in one file. */
    char *old = (char *)read_file("/etc/nova.conf", NULL), name[32] = "", full[64] = "";
    conf_get("/etc/nova.conf", "username", full, sizeof full);
    account_name_from(full, name, sizeof name);
    if (account_problem(name)) strlcpy(name, "user", sizeof name);
    struct account a = {.admin = true};
    strlcpy(a.name, name, sizeof a.name);
    strlcpy(a.full, *full ? full : "User", sizeof a.full);
    char home[64];
    snprintf(home, sizeof home, "/users/%s", name);
    if (stat(home, &st)) rename("/home", home); /* the account takes over what is in there */
    int fd = open("/home", O_RDONLY | O_DIRECTORY);
    if (fd < 0) mkdir("/home"); else { while (readdir(fd, &d) == 1) {} close(fd); }
    char path[96];
    snprintf(path, sizeof path, "%s/.config", home);
    mkdir(path);
    strlcat(path, "/xevyron.conf", sizeof path);
    if (old) write_file(path, old, strlen(old));
    static const char *const sys[] = {"timezone", "clock"};
    for (int i = 0; i < 2; i++) { char v[64]; if (conf_get("/etc/nova.conf", sys[i], v, sizeof v)) conf_set(CONFIG_SYSTEM, sys[i], v); }
    conf_set(CONFIG_SYSTEM, "setup", "account"); /* the first start asks for a password */
    if (!account_save(&a) && !account_password(name, "")) { rename("/etc/nova.conf", "/etc/nova.conf.old"); sys_log("the files of an older version belong to %s now", name); }
    free(old);
    sync();
}

/* ---- logins ---- */
static u32 desk_uid;
static int desk = -1, serial = -1, crashes;
static bool gui;
static bool automatic(struct account *a) {
    char v[32], *cmd = (char *)read_file("/dev/cmdline", NULL), *w = cmd ? strstr(cmd, "autologin=") : NULL;
    if (w) { strlcpy(v, w + 10, sizeof v); v[strcspn(v, " ")] = 0; }
    bool ok = w && account_find(v, 0, a) && a->uid;
    free(cmd);
    return ok || ( conf_get(CONFIG_SYSTEM, "autologin", v, sizeof v) && account_find(v, 0, a) && a->uid);
}
static void serial_start(void) {
    struct account a;
    char *argv[] = {"/bin/login", NULL, NULL, NULL};
    if (automatic(&a)) { argv[1] = "-f"; argv[2] = a.name; }
    serial = spawn(argv[0], argv, NULL, SPAWN_FOREGROUND);
    if (serial < 0) printf("init: cannot start %s: %s\n", argv[0], strerror(serial));
}
static void desk_start(u32 uid) { /* 0: ask who it is */
    struct account a;
    char *argv[] = {"/apps/desktop", uid ? NULL : "--login", NULL};
    struct spawn_opts o = {.fds = {0, 1, 2}};
    if (!account_find(NULL, uid, &a)) { uid = 0; argv[1] = "--login"; account_find(NULL, 0, &a); }
    desk_uid = uid;
    desk = account_spawn(&a, CAP_CONSOLE, argv, &o);
    if (desk < 0) printf("init: cannot start %s: %s\n", argv[0], strerror(desk));
}
/* Ends everything the user has started on the screen, but nothing that belongs to the login on the serial line. */
static void clean_up(u32 uid) {
    static struct procinfo p[256];
    int n = (int)SC(proclist, p, 256), left = 0;
    for (int i = 0; i < n; i++) if (p[i].uid == uid) {
        int up = p[i].pid;
        for (int k = 0; k < n && up != serial; k++) for (int j = 0; j < n; j++) if (p[j].pid == up && p[j].ppid) { up = p[j].ppid; break; }
        if (up == serial) left++; else kill(p[i].pid);
    }
    struct dirent d;
    struct stat st;
    for (int again = 1; again && !left;) { /* what it has left in the folder for temporary things */
        int fd = open("/tmp", O_RDONLY | O_DIRECTORY);
        again = 0;
        while (fd >= 0 && readdir(fd, &d) == 1) {
            char q[PATH_MAX];
            path_join(q, sizeof q, "/tmp", d.name);
            if (!stat(q, &st) && st.uid == uid && !remove_tree(q)) { again = 1; break; }
        }
        if (fd >= 0) close(fd);
    }
}
static void desk_ended(int status) {
    u32 uid = desk_uid;
    if (status >= SESSION_USER) { crashes = 0; desk_start((u32)(status - SESSION_USER)); return; }
    if (status != SESSION_LOGOUT) {
        printf("init: desktop exited with status %d\n", status);
        flush();
        if (++crashes >= 5) { desk = -1; return; }
        sleep_ms(300);
        desk_start(uid);
        return;
    }
    clean_up(uid);
    desk_start(0);
}

int main(void) {
    int fd = open("/dev/console", O_RDWR);
    dup2(fd, 0); dup2(fd, 1); dup2(fd, 2);
    if (fd > 2) close(fd);
    char v[32], *cmd = (char *)read_file("/dev/cmdline", NULL);
    struct stat st;
    struct account a;
    prepare();
    if (conf_get(CONFIG_SYSTEM, "keymap", v, sizeof v)) SC(keymap, !strcmp(v, "de") ? KEYMAP_DE : KEYMAP_US);
    clock_apply();
    chdir("/home");
    if (port_open(&P, INIT_PORT, PORT_EXITS)) printf("init: there is another one\n");
    services_load();
    gui = !(cmd && strstr(cmd, "nogui")) && !stat("/apps/desktop", &st);
    serial_start();
    if (gui) desk_start(automatic(&a) ? a.uid : 0);
    for (int i = 0; i < nsv; i++) if (sv[i].on) service_start(&sv[i]);
    for (;;) {
        struct msg m;
        struct pollfd pf = {P.fd, POLLIN, 0};
        int wait = 60000, status, pid;
        for (int i = 0; i < nsv; i++) if (sv[i].again && sv[i].pid <= 0) { u64 t = clock_ms(); if (t >= sv[i].again) service_start(&sv[i]); else wait = MIN(wait, (int)(sv[i].again - t)); }
        while ((pid = waitpid(-1, &status, WAIT_NOHANG)) > 0) {
            if (pid == serial) { if (gui || status != 127) serial_start(); }
            else if (pid == desk) desk_ended(status);
            else for (int i = 0; i < nsv; i++) if (sv[i].pid == pid) service_ended(&sv[i], status);
            wait = 0;
        }
        if (wait) poll(&pf, 1, wait);
        (void)m;
        requests();
    }
}
