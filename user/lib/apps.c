/* Applications: which ones there are, what they may do, how they are started, and packages (.xvapp).
 *
 * The programs of the system are listed in /sys/apps.list. Every other application is a folder with a file app.conf, see docs/APPLICATIONS.md:
 *   /apps/ID                 for all users
 *   /home/Applications/ID    for this user
 * What an application has not asked for in its app.conf, the kernel denies it and everything it starts. */
#include <gui.h>
int sym_index(const char *name);

static const struct { const char *name, *text; u32 deny; } perms[] = {
    {"network", "Use the network", DENY_NET}, {"files", "Read and change all your files", DENY_FILES}, {"sound", "Play sounds", DENY_SOUND},
    {"programs", "Start other programs", DENY_SPAWN}, {"system", "Change the volume, restart the computer", DENY_SYSTEM},
    {"code", "Run code that it creates itself", DENY_CODE},
};
u32 app_permission(const char *name) { for (int i = 0; i < (int)ARRAY_LEN(perms); i++) if (!strcmp(perms[i].name, name)) return perms[i].deny; return 0; }
const char *app_permission_text(int i, u32 *deny) { if (i < 0 || i >= (int)ARRAY_LEN(perms)) return NULL; if (deny) *deny = perms[i].deny; return perms[i].text; }

/* ---- lists: words separated by commas or spaces ---- */
static bool next_word(const char **p, char *out, size_t cap) {
    const char *s = *p;
    while (*s == ',' || *s == ' ') s++;
    if (!*s) return false;
    size_t n = strcspn(s, ", ");
    strlcpy(out, s, MIN(cap, n + 1));
    *p = s + n;
    return true;
}
static bool among(const char *list, const char *word) { char w[24]; while (next_word(&list, w, sizeof w)) if (!strcasecmp(w + (*w == '.'), word)) return true; return false; }

/* ---- app.conf ---- */
static bool plain_name(const char *s, bool dots) { /* one part of a path, nothing else */
    if (!*s || *s == '.' || strlen(s) > 39) return false;
    for (; *s; s++) if (!isalnum(*s) && *s != '-' && *s != '_' && !(dots && *s == '.')) return false;
    return true;
}
/* The text of an app.conf -> *a, without the folder. Returns what is wrong with it, or NULL. */
static const char *manifest(const char *text, struct appinfo *a) {
    char exec[64] = "", icon[48] = "", want[96] = "", line[512], minimum[16] = "";
    memset(a, 0, sizeof *a);
    a->deny = DENY_NET | DENY_FILES | DENY_SOUND | DENY_SPAWN | DENY_SYSTEM | DENY_CODE;
    strlcpy(a->group, "Other", sizeof a->group);
    strlcpy(a->version, "1.0", sizeof a->version);
    for (const char *p = text; *p;) {
        size_t n = strcspn(p, "\n");
        strlcpy(line, p, MIN(sizeof line, n + 1));
        p += n + (p[n] == '\n');
        if (n && line[strlen(line) - 1] == '\r') line[strlen(line) - 1] = 0;
        char *v = strchr(line, '=');
        if (!*line || *line == '#') continue;
        if (!v) return "a line in app.conf has no \"=\"";
        *v++ = 0;
        const struct { const char *key; char *to; size_t cap; } f[] = {{"id", a->id, sizeof a->id}, {"name", a->name, sizeof a->name}, {"version", a->version, sizeof a->version}, {"author", a->author, sizeof a->author},
            {"category", a->group, sizeof a->group}, {"description", a->desc, sizeof a->desc}, {"exec", exec, sizeof exec}, {"icon", icon, sizeof icon}, {"permissions", want, sizeof want}, {"types", a->types, sizeof a->types}, {"requires", minimum, sizeof minimum}, {"command", a->command, sizeof a->command}};
        for (int i = 0; i < (int)ARRAY_LEN(f); i++) if (!strcmp(line, f[i].key)) { if (strlen(v) >= f[i].cap) return "a line in app.conf is too long"; strlcpy(f[i].to, v, f[i].cap); }
    }
    if (!plain_name(a->id, true) || strlen(a->id) < 3) return "\"id\" is missing or has other characters than letters, digits, . - _";
    if (!*a->name) return "\"name\" is missing";
    if (*a->command && (!plain_name(a->command, true) || *a->command == '-')) return "\"command\" has to be a name such as \"lua\"";
    if (!plain_name(exec, true)) return "\"exec\" has to be the name of a file in the folder of the application";
    char w[24];
    for (const char *p = want; next_word(&p, w, sizeof w);) { u32 d = app_permission(w); if (!d) return "\"permissions\" names one that does not exist"; a->deny &= ~d; }
    if (*icon && strncmp(icon, "tile:", 5) && !plain_name(icon, true)) return "\"icon\" is neither tile:SYMBOL:COLOUR nor the name of a file";
    if (!strncmp(icon, "tile:", 5)) { char s[48]; strlcpy(s, icon + 5, sizeof s); s[strcspn(s, ":")] = 0; if (sym_index(s) < 0) return "\"icon\" names a symbol that does not exist"; }
    if (*minimum && atoi(minimum) * 1000 + (strchr(minimum, '.') ? atoi(strchr(minimum, '.') + 1) : 0) > XEV_VERSION_NUMBER) return "it needs a newer version of Xevyron OS";
    strlcpy(a->exec, exec, sizeof a->exec);
    strlcpy(a->look, icon, sizeof a->look);
    snprintf(a->icon, sizeof a->icon, "app:%s", a->id);
    return NULL;
}
const char *app_read(const char *dir, struct appinfo *a) {
    char p[PATH_MAX], e[64];
    path_join(p, sizeof p, dir, "app.conf");
    char *t = (char *)read_file(p, NULL);
    if (!t) return "there is no app.conf";
    const char *bad = manifest(t, a);
    free(t);
    if (bad) return bad;
    if (strlen(dir) + strlen(a->exec) + 2 > sizeof a->exec) return "the path is too long";
    strlcpy(e, a->exec, sizeof e);
    path_join(a->exec, sizeof a->exec, dir, e);
    strlcpy(a->dir, dir, sizeof a->dir);
    return NULL;
}

/* ---- all of them ---- */
static int system_apps(struct appinfo *o, int max) {
    char *f = (char *)read_file("/sys/apps.list", NULL), *p = f;
    int n = 0;
    struct hwinfo hw;
    bool live = !SC(hwinfo, &hw) && hw.live;
    while (p && *p && n < max) {
        char *e = strchr(p, '\n'), *fld[5] = {p};
        if (e) *e = 0;
        int k = 1;
        for (char *q = p; k < 5 && (q = strchr(q, '|')); k++) { *q++ = 0; fld[k] = q; }
        if (k == 5 && *p != '#' && (live || strcmp(p, "/apps/installer"))) { /* it has nothing to do once Xevyron OS is installed */
            memset(&o[n], 0, sizeof *o);
            strlcpy(o[n].exec, fld[0], sizeof o->exec); strlcpy(o[n].name, fld[1], sizeof o->name); strlcpy(o[n].icon, fld[2], sizeof o->icon);
            strlcpy(o[n].group, fld[3], sizeof o->group); strlcpy(o[n].desc, fld[4], sizeof o->desc);
            n++;
        }
        if (!e) break;
        p = e + 1;
    }
    free(f);
    return n;
}
static int folder_apps(const char *root, struct appinfo *o, int n, int max) {
    struct dirent d;
    char p[PATH_MAX];
    int fd = open(root, O_RDONLY | O_DIRECTORY), from = n;
    while (fd >= 0 && n < max && readdir(fd, &d) == 1) {
        if (d.type != FT_DIR || d.name[0] == '.') continue;
        path_join(p, sizeof p, root, d.name);
        if (app_read(p, &o[n]) || strcmp(o[n].id, d.name)) continue;
        bool twice = false; /* the one of the system comes first */
        for (int i = 0; i < n; i++) twice |= !strcmp(o[i].id, o[n].id);
        if (!twice) n++;
    }
    if (fd >= 0) close(fd);
    for (int i = from + 1; i < n; i++) for (int k = i; k > from && strcasecmp(o[k].name, o[k - 1].name) < 0; k--) { struct appinfo x = o[k]; o[k] = o[k - 1]; o[k - 1] = x; }
    return n;
}
int apps_load(struct appinfo *o, int max) { return folder_apps(USER_APPS, o, folder_apps("/apps", o, system_apps(o, max), max), max); }
static struct appinfo all[MAX_APPS];
static int nall = -1;
static u32 generation;
static u64 looked;
static void known(bool at_once) { /* read again when something was installed or removed */
    static i64 was[2];
    static bool settled;                /* what changes twice within a second leaves the same time behind */
    u64 t = clock_ms();
    if (nall >= 0 && t < looked + (at_once ? 200 : 1500)) return;
    looked = t;
    struct stat a = {0}, b = {0};
    stat("/apps", &a); stat(USER_APPS, &b);
    if (nall >= 0 && settled && a.mtime == was[0] && b.mtime == was[1]) return;
    was[0] = a.mtime; was[1] = b.mtime;
    settled = MAX(a.mtime, b.mtime) + 2 < time_now();
    nall = apps_load(all, MAX_APPS);
    generation++;
}
void apps_forget(void) { nall = -1; }
u32 apps_generation(void) { known(false); return generation; }
static const struct appinfo *look_up(const char *key) {
    for (int i = 0; i < nall; i++) if (!strcmp(all[i].exec, key) || !strcmp(all[i].icon, key) || (*all[i].id && (!strcmp(all[i].id, key) || !strcmp(all[i].dir, key)))) return &all[i];
    return NULL;
}
const struct appinfo *app_find(const char *key) {
    known(false);
    const struct appinfo *a = look_up(key);
    if (!a && (!strncmp(key, "app:", 4) || !strncmp(key, "/apps/", 6) || !strncmp(key, USER_APPS, strlen(USER_APPS)))) { known(true); a = look_up(key); } /* it may be new */
    return a;
}
const struct appinfo *app_for(const char *path, int nth) { /* the installed applications that have asked for this kind of file */
    const char *e = strrchr(path_base(path), '.');
    known(false);
    for (int i = 0; e && i < nall; i++) if (*all[i].types && among(all[i].types, e + 1) && !nth--) return &all[i];
    return NULL;
}

/* ---- what the user has taken away from an application: ID=names of permissions ---- */
#define REFUSED "/home/.config/permissions.conf"
u32 app_refused(const char *id) {
    char v[96], w[24];
    u32 d = 0;
    if (!conf_get(REFUSED, id, v, sizeof v)) return 0;
    for (const char *p = v; next_word(&p, w, sizeof w);) d |= app_permission(w);
    return d;
}
int app_refuse(const char *id, u32 deny) {
    char v[96] = "";
    for (int i = 0; i < (int)ARRAY_LEN(perms); i++) if (deny & perms[i].deny) { if (*v) strlcat(v, ",", sizeof v); strlcat(v, perms[i].name, sizeof v); }
    return conf_set(REFUSED, id, *v ? v : NULL);
}

/* ---- starting ---- */
int app_environment(const struct appinfo *a, struct app_env *e) {
    int n = 0;
    memset(e, 0, sizeof *e);
    e->o = (struct spawn_opts){.fds = {0, 1, 2}, .envp = e->env};
    for (char **v = environ; v && *v && n < 60; v++) if (strncmp(*v, "APP_", 4)) e->env[n++] = *v;
    if (!a || !*a->id) return 0;
    struct cred c;
    if (cred_get(&c)) return -EPERM;
    snprintf(e->id, sizeof e->id, "APP_ID=%s", a->id); snprintf(e->dir, sizeof e->dir, "APP_DIR=%s", a->dir); snprintf(e->home, sizeof e->home, "APP_DATA=" APP_DATA "/%s", a->id);
    e->env[n++] = e->id; e->env[n++] = e->dir; e->env[n++] = e->home;
    mkdir(APP_DATA);
    mkdir(e->home + 9);
    snprintf(e->real, sizeof e->real, "%s%s", c.home, e->home + 9 + 5); /* /home/... as the kernel calls it */
    e->o.deny = a->deny | app_refused(a->id);
    e->o.confine = e->real;
    return 0;
}
static int start(const struct appinfo *a, const char *exec, char *const args[], u32 flags, bool grant) { /* args: what follows the name, up to NULL; grant: the first is a file the user has chosen for it */
    struct stat st;
    char *argv[66] = {(char *)(a ? a->exec : exec)};
    struct app_env e;
    int k = 1, bad = app_environment(a, &e);
    if (bad) return bad;
    for (; args && args[k - 1] && k < 65; k++) argv[k] = args[k - 1];
    e.o.flags = flags;
    if (grant && k > 1 && !stat(argv[1], &st) && st.type == FT_FILE) e.o.grant = argv[1];
    return spawn_with(argv[0], argv, &e.o);
}
/* What has a "command=" runs in a window of the Terminal, as if it had been typed there. */
static int in_terminal(const struct appinfo *a, const char *file) {
    char line[PATH_MAX * 2], *args[] = {"-e", line, NULL};
    size_t n = strlcpy(line, a->command, sizeof line);
    for (const char *c = file; c && *c; c++) if ((u8)*c < 32 || *c == 127) return -EINVAL; /* a line break in a name would begin another command */
    if (file) {
        n = strlcat(line, " '", sizeof line);
        for (; *file && n < sizeof line - 8; file++) if (*file == '\'') n = strlcat(line, "'\\''", sizeof line); else { line[n++] = *file; line[n] = 0; }
        strlcat(line, "'", sizeof line);
    }
    return start(app_find("/apps/terminal"), "/apps/terminal", args, SPAWN_DETACH, false);
}
int app_start(const char *exec, char *const args[]) { const struct appinfo *a = app_find(exec); return a && *a->command ? in_terminal(a, args ? args[0] : NULL) : start(a, exec, args, SPAWN_DETACH, false); }
int app_spawn(const struct appinfo *a, char *const args[]) { return start(a, a->exec, args, isatty(0) ? SPAWN_FOREGROUND : 0, true); }
int app_open(const char *exec, const char *file) {
    const struct appinfo *a = app_find(exec);
    char *args[] = {(char *)(u64)file, NULL};
    return a && *a->command ? in_terminal(a, file) : start(a, exec, args, SPAWN_DETACH, true);
}

/* ---- widgets: /sys/widgets.list for the system, "widget=" lines in app.conf for the others. program|name|title|size|description ---- */
static int widget_lines(const char *t, const char *key, const struct appinfo *a, struct widgetinfo *o, int n, int max) {
    static const char *const sizes[] = {"small", "wide", "large"};
    char line[256];
    size_t kl = strlen(key);
    while (t && *t && n < max) {
        size_t l = strcspn(t, "\n");
        strlcpy(line, t, MIN(sizeof line, l + 1));
        t += l + (t[l] == '\n');
        if (*line == '#' || strncmp(line, key, kl)) continue;
        char *f[5] = {line + kl};
        int k = 1, need = a ? 4 : 5;
        for (char *q = f[0]; k < need && (q = strchr(q, '|')); k++) { *q++ = 0; f[k] = q; }
        if (k < need) continue;
        char **g = a ? f : f + 1;
        const struct appinfo *by = a ? a : app_find(f[0]);
        struct widgetinfo w = {0};
        strlcpy(w.exec, a ? a->exec : f[0], sizeof w.exec); strlcpy(w.name, g[0], sizeof w.name); strlcpy(w.title, g[1], sizeof w.title); strlcpy(w.desc, g[3], sizeof w.desc);
        strlcpy(w.app, by ? by->name : "Xevyron OS", sizeof w.app); strlcpy(w.icon, by ? by->icon : "xevyron", sizeof w.icon);
        snprintf(w.key, sizeof w.key, "%s/%s", a ? a->id : path_base(f[0]), g[0]);
        for (int i = 0; i < 3; i++) if (!strcmp(sizes[i], g[2])) w.size = i;
        if (plain_name(w.name, false)) o[n++] = w;
    }
    return n;
}
int widgets_load(struct widgetinfo *o, int max) {
    char p[PATH_MAX], *t = (char *)read_file("/sys/widgets.list", NULL);
    int n = widget_lines(t, "", NULL, o, 0, max);
    free(t);
    known(false);
    for (int i = 0; i < nall; i++) if (*all[i].id) {
        path_join(p, sizeof p, all[i].dir, "app.conf");
        t = (char *)read_file(p, NULL);
        n = widget_lines(t, "widget=", &all[i], o, n, max);
        free(t);
    }
    return n;
}

/* ---- packages ----
 * "XAPP", version 1, number of files, 0 (four numbers of 32 bits), SHA-256 of everything that follows, then for each file:
 * length of the name (16 bits), 1 = can be started (16 bits), size (32 bits), name, contents. */
#define HEAD 48
static u32 get32(const u8 *p) { u32 v; memcpy(&v, p, 4); return v; }
static bool safe_path(const char *s, size_t n) { /* stays inside the folder */
    if (!n || n > 200 || s[0] == '/') return false;
    for (size_t i = 0, part = 0; i <= n; i++) {
        if (i < n && ((u8)s[i] < 32 || s[i] == '\\')) return false;
        if (i == n || s[i] == '/') { size_t l = i - part; if (!l || (l == 1 && s[part] == '.') || (l == 2 && s[part] == '.' && s[part + 1] == '.')) return false; part = i + 1; }
    }
    return true;
}
static bool next_file(const struct xapp *x, size_t *at, char *name, const u8 **data, u32 *size, bool *run) {
    if (x->len - *at < 8) return false;
    const u8 *p = x->bytes + *at;
    size_t nl = p[0] | (size_t)p[1] << 8;
    *run = p[2] & 1;
    *size = get32(p + 4);
    if (x->len - *at - 8 < nl || x->len - *at - 8 - nl < *size || !safe_path((const char *)p + 8, nl)) return false;
    memcpy(name, p + 8, nl);
    name[nl] = 0;
    *data = p + 8 + nl;
    *at += 8 + nl + *size;
    return true;
}
bool xapp_file(const char *name) { const char *e = strrchr(path_base(name), '.'); return e && (!strcasecmp(e, ".xvapp") || !strcasecmp(e, ".xapp")); }
bool xapp_peek(const char *file, struct appinfo *a) {
    static u8 b[8192];
    char name[256];
    int fd = open(file, O_RDONLY);
    if (fd < 0) return false;
    ssize_t n = read(fd, b, sizeof b - 1);
    close(fd);
    if (n < HEAD + 16 || memcmp(b, "XAPP\1\0\0", 8)) return false;
    struct xapp x = {.bytes = b, .len = (size_t)n};
    const u8 *d;
    u32 size;
    bool run;
    size_t at = HEAD;
    if (!next_file(&x, &at, name, &d, &size, &run) || strcmp(name, "app.conf")) return false;
    char t[4096];
    if (size >= sizeof t) return false;
    memcpy(t, d, size);
    t[size] = 0;
    return !manifest(t, a);
}
const char *xapp_open(const char *file, struct xapp *x) { /* NULL: it is in order */
    u8 sum[32];
    char name[256];
    const u8 *d;
    u32 size;
    bool run, program = false;
    size_t at = HEAD;
    const char *bad = NULL;
    memset(x, 0, sizeof *x);
    if (!(x->bytes = read_file(file, &x->len))) return "it cannot be read";
    if (x->len < HEAD || memcmp(x->bytes, "XAPP", 4) || get32(x->bytes + 4) != 1) return "this is not a package of an application";
    sha256(x->bytes + HEAD, x->len - HEAD, sum);
    if (memcmp(sum, x->bytes + 16, 32)) return "the package is damaged: its checksum is wrong";
    x->files = get32(x->bytes + 8);
    for (u32 i = 0; i < x->files; i++) {
        if (!next_file(x, &at, name, &d, &size, &run)) return "the package is damaged";
        x->size += size;
        if (strcmp(name, "app.conf") || *x->app.id) continue;
        char *t = malloc(size + 1);
        if (!t) return "there is not enough memory";
        memcpy(t, d, size);
        t[size] = 0;
        bad = manifest(t, &x->app);
        free(t);
        if (bad) return bad;
    }
    if (!*x->app.id) return "there is no app.conf in it";
    at = HEAD;
    for (u32 i = 0; i < x->files && next_file(x, &at, name, &d, &size, &run); i++) program |= !strcmp(name, x->app.exec) && size > 64 && !memcmp(d, "\177ELF", 4);
    return program ? NULL : "the program that \"exec\" names is not in it";
}
const u8 *xapp_data(const struct xapp *x, const char *want, u32 *size) {
    char name[256];
    const u8 *d;
    bool run;
    size_t at = HEAD;
    for (u32 i = 0; i < x->files && next_file(x, &at, name, &d, size, &run); i++) if (!strcmp(name, want)) return d;
    return NULL;
}
void xapp_close(struct xapp *x) { free(x->bytes); x->bytes = NULL; }
static int make_folders(const char *root, const char *name) {
    char p[PATH_MAX];
    for (const char *s = name; (s = strchr(s, '/')); s++) {
        int n = snprintf(p, sizeof p, "%s/%.*s", root, (int)(s - name), name), e = mkdir(p);
        if (n >= (int)sizeof p) return -ENAMETOOLONG;
        if (e && e != -EEXIST) return e;
    }
    return 0;
}
int xapp_install(const struct xapp *x, bool everybody) { /* first a complete copy beside the old one, then they change places */
    char fresh[PATH_MAX], old[PATH_MAX], to[PATH_MAX], p[PATH_MAX], name[256];
    const char *root = everybody ? "/apps" : USER_APPS;
    const u8 *d;
    u32 size;
    bool run;
    size_t at = HEAD;
    struct stat st;
    int e = 0;
    if (!everybody) mkdir(root);
    snprintf(to, sizeof to, "%s/%s", root, x->app.id); snprintf(fresh, sizeof fresh, "%s/.%s.new", root, x->app.id); snprintf(old, sizeof old, "%s/.%s.old", root, x->app.id);
    if (!stat(to, &st) && st.type != FT_DIR) return -EEXIST; /* a program of the system has this name */
    remove_tree(fresh); remove_tree(old);
    if ((e = mkdir(fresh))) return e;
    for (u32 i = 0; i < x->files && !e; i++) {
        if (!next_file(x, &at, name, &d, &size, &run)) { e = -EINVAL; break; }
        if ((e = make_folders(fresh, name))) break;
        path_join(p, sizeof p, fresh, name);
        if (!(e = write_file(p, d, size))) e = chmod(p, run || !strcmp(name, x->app.exec) ? 0755 : 0644);
    }
    if (!e) chmod(fresh, 0755);
    bool had = !stat(to, &st);
    if (!e && had) e = rename(to, old);
    if (!e && (e = rename(fresh, to)) && had) rename(old, to);
    remove_tree(fresh);
    if (!e) { remove_tree(old); sync(); apps_forget(); desktop_send(GUI_RELOAD, 0, 0, 0); }
    return e;
}
int app_remove(const struct appinfo *a, bool data) {
    char p[PATH_MAX];
    if (!*a->id || !*a->dir) return -EPERM; /* part of the system */
    int e = remove_tree(a->dir);
    if (!e && data) { snprintf(p, sizeof p, APP_DATA "/%s", a->id); remove_tree(p); }
    if (!e) { sync(); apps_forget(); desktop_send(GUI_RELOAD, 0, 0, 0); }
    return e;
}
static int pack_file(struct xapp *x, size_t *cap, const char *dir, const char *r, const char *exec) {
    char p[PATH_MAX];
    size_t size = 0;
    path_join(p, sizeof p, dir, r);
    u8 *d = read_file(p, &size);
    if (!d) return -EIO;
    size_t nl = strlen(r), need = 8 + nl + size;
    if (x->len + need > *cap) { u8 *b = realloc(x->bytes, *cap = (x->len + need) * 3 / 2); if (!b) { free(d); return -ENOMEM; } x->bytes = b; }
    u8 *q = x->bytes + x->len;
    u32 s = (u32)size;
    q[0] = (u8)nl; q[1] = (u8)(nl >> 8); q[2] = !strcmp(r, exec) || (size > 4 && !memcmp(d, "\177ELF", 4)); q[3] = 0;
    memcpy(q + 4, &s, 4); memcpy(q + 8, r, nl); memcpy(q + 8 + nl, d, size);
    x->len += need;
    x->files++;
    free(d);
    return 0;
}
static int pack(struct xapp *x, size_t *cap, const char *dir, const char *rel, const char *exec) {
    struct dirent *l;
    char p[PATH_MAX], r[256];
    path_join(p, sizeof p, dir, rel);
    int n = dir_list(*rel ? p : dir, &l, false), e = n < 0 ? n : 0;
    for (int i = 0; i < n && !e; i++) {
        if (snprintf(r, sizeof r, "%s%s%s", rel, *rel ? "/" : "", l[i].name) > 200) { e = -ENAMETOOLONG; break; }
        if (!*rel && (l[i].type == FT_DIR ? !strcmp(l[i].name, "src") || !strcmp(l[i].name, "test") : !strcmp(l[i].name, "app.conf"))) continue;
        if (l[i].type == FT_DIR) e = pack(x, cap, dir, r, exec); else if (l[i].type == FT_FILE) e = pack_file(x, cap, dir, r, exec);
    }
    free(l);
    return e;
}
int xapp_build(const char *dir, const char *out, const char **why) { /* everything in the folder except hidden files, and src and test of a project */
    struct appinfo a;
    struct xapp x = {0};
    size_t cap = 1 << 16;
    if ((*why = app_read(dir, &a))) return -EINVAL;
    if (!(x.bytes = calloc(1, cap))) return -ENOMEM;
    x.len = HEAD;
    int e = pack_file(&x, &cap, dir, "app.conf", ""); /* comes first, see xapp_peek() */
    if (!e) e = pack(&x, &cap, dir, "", path_base(a.exec));
    memcpy(x.bytes, "XAPP\1\0\0\0", 8);
    memcpy(x.bytes + 8, &x.files, 4);
    sha256(x.bytes + HEAD, x.len - HEAD, x.bytes + 16);
    if (!e) e = write_file(out, x.bytes, x.len);
    xapp_close(&x);
    if (!e) { *why = xapp_open(out, &x); xapp_close(&x); if (*why) { unlink(out); e = -EINVAL; } }
    return e;
}
