/* User accounts.
 *   /etc/passwd   NAME:UID:GID:FULL NAME:HOME:SHELL:admin or user
 *   /etc/shadow   NAME:ROUNDS:SALT:HASH (PBKDF2 with SHA-256), or NAME: for an account without a password */
#include <xev.h>

#define PASSWD "/etc/passwd"
#define SHADOW "/etc/shadow"
#define ROUNDS 60000

static char *field(char **p) { /* cuts the line at the next colon */
    char *s = *p, *e = s ? strchr(s, ':') : NULL;
    if (e) *e++ = 0;
    *p = e;
    return s ? s : "";
}
static bool parse(char *line, struct account *a) {
    memset(a, 0, sizeof *a);
    strlcpy(a->name, field(&line), sizeof a->name);
    a->uid = (u32)atoi(field(&line));
    a->gid = (u32)atoi(field(&line));
    strlcpy(a->full, field(&line), sizeof a->full);
    strlcpy(a->home, field(&line), sizeof a->home);
    strlcpy(a->shell, field(&line), sizeof a->shell);
    a->admin = !strcmp(field(&line), "admin");
    return *a->name && a->uid >= UID_FIRST && a->home[0] == '/';
}
int accounts(struct account *out, int max) {
    char *f = (char *)read_file(PASSWD, NULL);
    int n = 0;
    for (char *p = f; p && *p && n < max;) {
        char *e = strchr(p, '\n');
        if (e) *e = 0;
        if (parse(p, &out[n])) n++;
        if (!e) break;
        p = e + 1;
    }
    free(f);
    return n;
}
bool account_find(const char *name, u32 uid, struct account *out) {
    static struct account all[64];
    if (name ? !strcmp(name, "root") : !uid) {
        *out = (struct account){.name = "root", .full = "System", .home = "/root", .shell = "/bin/sh", .admin = true};
        return true;
    }
    int n = accounts(all, (int)ARRAY_LEN(all));
    for (int i = 0; i < n; i++) if (name ? !strcmp(all[i].name, name) : all[i].uid == uid) { *out = all[i]; return true; }
    return false;
}
const char *account_problem(const char *name) {
    static const char *const taken[] = {"root", "system", "admin", "home", "shared"};
    if (!*name) return "An account needs a name.";
    if (strlen(name) > 24) return "This name is too long.";
    for (const char *p = name; *p; p++) if (!((*p >= 'a' && *p <= 'z') || (p > name && (isdigit(*p) || *p == '-' || *p == '_')))) return "The account name consists of small letters, digits, - and _, and begins with a letter.";
    for (int i = 0; i < (int)ARRAY_LEN(taken); i++) if (!strcmp(name, taken[i])) return "The system uses this name itself.";
    return NULL;
}
void account_name_from(const char *full, char *out, size_t cap) {
    static const struct { u32 c; const char *s; } same[] = {{0xE4, "ae"}, {0xF6, "oe"}, {0xFC, "ue"}, {0xC4, "ae"}, {0xD6, "oe"}, {0xDC, "ue"}, {0xDF, "ss"}, {0xE9, "e"}, {0xE8, "e"}, {0xE1, "a"}, {0xE0, "a"}, {0xF1, "n"}, {0xE7, "c"}};
    size_t n = 0;
    out[0] = 0;
    for (u32 c; (c = utf8_next(&full)) && n + 3 < MIN(cap, 24ul);) {
        if (c == ' ' || c == '-') { if (n) break; continue; }
        if (c >= 'A' && c <= 'Z') c += 32;
        if ((c >= 'a' && c <= 'z') || (n && c >= '0' && c <= '9')) out[n++] = (char)c;
        for (int i = 0; i < (int)ARRAY_LEN(same); i++) if (same[i].c == c) for (const char *s = same[i].s; *s; s++) out[n++] = *s;
        out[n] = 0;
    }
}

/* Replaces the line that begins with NAME: in a file, adds it or, with line == NULL, takes it out. */
static int set_line(const char *file, const char *name, const char *line, u32 mode) {
    char *f = (char *)read_file(file, NULL), *o = malloc((f ? strlen(f) : 0) + (line ? strlen(line) : 0) + 4);
    size_t l = strlen(name), n = 0;
    struct stat st;
    if (!o) { free(f); return -ENOMEM; }
    bool done = !line;
    for (char *p = f; p && *p;) {
        char *e = strchr(p, '\n');
        size_t k = e ? (size_t)(e - p) : strlen(p);
        if (!strncmp(p, name, l) && p[l] == ':') { if (!done) n += (size_t)snprintf(o + n, strlen(line) + 2, "%s\n", line); done = true; }
        else if (k) { memcpy(o + n, p, k); n += k; o[n++] = '\n'; }
        if (!e) break;
        p = e + 1;
    }
    if (!done) n += (size_t)snprintf(o + n, strlen(line) + 2, "%s\n", line);
    if (stat(file, &st)) { int fd = open(file, O_WRONLY | O_CREAT); if (fd >= 0) close(fd); chmod(file, mode); }
    int e = write_file(file, o, n);
    free(f);
    free(o);
    return e;
}
static int own_tree(const char *p, u32 uid, u32 gid) {
    struct stat st;
    struct dirent d;
    char q[PATH_MAX];
    int e = stat(p, &st), fd;
    if (e || (e = chown(p, uid, gid)) || st.type != FT_DIR) return e;
    if ((fd = open(p, O_RDONLY)) < 0) return fd;
    while (readdir(fd, &d) == 1) { path_join(q, sizeof q, p, d.name); own_tree(q, uid, gid); }
    close(fd);
    return 0;
}
static void home_make(const struct account *a) {
    struct stat st;
    char p[PATH_MAX];
    static const char *const folders[] = {"Desktop", "Documents", "Downloads", "Pictures", "Music", ".config"};
    if (stat(a->home, &st)) {
        if (copy_tree("/sys/skel", a->home)) mkdir(a->home);
        for (int i = 0; i < (int)ARRAY_LEN(folders); i++) { path_join(p, sizeof p, a->home, folders[i]); mkdir(p); }
    } else if (st.uid == a->uid) return;
    own_tree(a->home, a->uid, a->gid);
    chmod(a->home, 0700);
}
int account_save(const struct account *a) {
    struct account n = *a, old;
    static struct account all[64];
    char line[400];
    const char *bad = account_problem(n.name);
    if (bad || strpbrk(n.full, ":\n") || strpbrk(n.shell, ":\n")) return -EINVAL;
    if (account_find(n.name, 0, &old)) { n.uid = old.uid; strlcpy(n.home, old.home, sizeof n.home); }
    if (!n.uid) {
        int c = accounts(all, (int)ARRAY_LEN(all));
        if (c == (int)ARRAY_LEN(all)) return -ENOSPC;
        n.uid = UID_FIRST;
        for (int i = 0; i < c; i++) n.uid = MAX(n.uid, all[i].uid + 1);
    }
    if (!n.gid) n.gid = GID_USERS;
    if (!*n.home) snprintf(n.home, sizeof n.home, "/users/%s", n.name);
    if (!*n.shell) strlcpy(n.shell, "/bin/sh", sizeof n.shell);
    if (!*n.full) strlcpy(n.full, n.name, sizeof n.full);
    snprintf(line, sizeof line, "%s:%u:%u:%s:%s:%s:%s", n.name, n.uid, n.gid, n.full, n.home, n.shell, n.admin ? "admin" : "user");
    int e = set_line(PASSWD, n.name, line, 0644);
    if (!e) home_make(&n);
    return e;
}
int account_remove(const char *name, bool files) {
    struct account a;
    if (!account_find(name, 0, &a) || !a.uid) return -ENOENT;
    int e = set_line(PASSWD, name, NULL, 0644);
    if (!e) e = set_line(SHADOW, name, NULL, 0600);
    if (!e && files && !strncmp(a.home, "/users/", 7)) e = remove_tree(a.home);
    return e;
}

/* ---- passwords ---- */
int account_password(const char *name, const char *pw) {
    char line[200], s[33], h[65];
    u8 salt[16], out[32];
    if (!*pw) snprintf(line, sizeof line, "%s:", name);
    else {
        random_get(salt, sizeof salt);
        pbkdf2(pw, salt, sizeof salt, ROUNDS, out);
        hex(s, salt, sizeof salt);
        hex(h, out, sizeof out);
        snprintf(line, sizeof line, "%s:%d:%s:%s", name, ROUNDS, s, h);
    }
    return set_line(SHADOW, name, line, 0600);
}
static int stored(const char *name, u32 *rounds, u8 salt[16], u8 hash[32]) { /* 0, 1: no password, or an error */
    char *f = (char *)read_file(SHADOW, NULL);
    size_t l = strlen(name);
    int r = -ENOENT;
    for (char *p = f; p && *p && r == -ENOENT;) {
        char *e = strchr(p, '\n');
        if (e) *e = 0;
        if (!strncmp(p, name, l) && p[l] == ':') {
            char *q = p + l + 1, *n = field(&q), *s = field(&q), *h = field(&q);
            *rounds = (u32)atoi(n);
            r = !*n ? 1 : strlen(s) == 32 && strlen(h) == 64 && *rounds ? 0 : -EINVAL;
            for (int i = 0; i < 48 && !r; i++) {
                const char *c = i < 16 ? s + i * 2 : h + (i - 16) * 2;
                char two[3] = {c[0], c[1], 0};
                u8 v = 0;
                for (int k = 0; k < 2; k++) v = (u8)(v << 4 | (two[k] >= 'a' ? two[k] - 'a' + 10 : two[k] - '0'));
                if (i < 16) salt[i] = v; else hash[i - 16] = v;
            }
        }
        if (!e) break;
        p = e + 1;
    }
    free(f);
    return r;
}
bool account_open(const char *name) { u32 r; u8 s[16], h[32]; return stored(name, &r, s, h) == 1; }
int account_check(const char *name, const char *pw) {
    u32 rounds = ROUNDS;
    u8 salt[16] = {0}, want[32], got[32];
    int r = stored(name, &rounds, salt, want), diff = 0;
    if (r == 1) return *pw ? -EACCES : 0;
    pbkdf2(pw, salt, sizeof salt, rounds, got); /* also for a name that does not exist: the time it takes says nothing */
    for (int i = 0; i < 32; i++) diff |= got[i] ^ want[i];
    return r || diff ? -EACCES : 0;
}

int account_spawn(const struct account *a, u32 more, char *const argv[], struct spawn_opts *o) {
    char user[48], *env[] = {user, "HOME=/home", "SHELL=/bin/sh", NULL};
    snprintf(user, sizeof user, "USER=%s", a->name);
    o->flags |= SPAWN_CRED;
    o->uid = a->uid;
    o->gid = a->gid;
    o->caps = (a->admin ? CAP_ADMIN : 0) | more;
    o->home = a->home;
    if (!o->envp) o->envp = env;
    return spawn_with(argv[0], argv, o);
}
bool read_password(const char *prompt, char *out, size_t cap) {
    size_t n = 0;
    char c;
    bool tty = isatty(0);
    if (tty) { fdprintf(2, "%s", prompt); ttyctl(0, TTY_SETMODE, TTY_RAW); }
    bool ok = true;
    for (;;) {
        if (read(0, &c, 1) != 1) { ok = n > 0; break; }
        if (c == '\n' || c == '\r') break;
        if (c == 3 || (c == 4 && !n)) { ok = false; break; }
        if ((c == 127 || c == '\b') && tty) { while (n && (out[--n] & 0xC0) == 0x80) {} continue; }
        if ((u8)c >= 32 && n + 1 < cap) out[n++] = c;
    }
    out[n] = 0;
    if (tty) { ttyctl(0, TTY_SETMODE, TTY_COOKED); fdprintf(2, "\n"); }
    return ok;
}
void sys_log(const char *fmt, ...) {
    char b[300];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    int fd = open("/dev/log", O_WRONLY);
    if (fd >= 0) { write(fd, b, MIN((size_t)n, sizeof b - 1)); close(fd); }
}
