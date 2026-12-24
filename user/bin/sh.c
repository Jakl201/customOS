/* The Xevyron OS shell: line editing, history, completion, pipelines, redirection, globbing, ; && || &. */
#include <xev.h>

static int last_status;
static bool interactive, gui;           /* gui: inside the Terminal application */

/* ---- variables ---- */
static struct { char name[24]; char *val; } vars[64];
static int nvars;
static bool name_char(char c, bool first) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || (!first && isdigit(c)); }
static void var_set(const char *name, const char *val) {
    int i = 0;
    if (getenv(name)) { setenv(name, val, 1); return; } /* what has been exported stays so */
    while (i < nvars && strcmp(vars[i].name, name)) i++;
    if (i == (int)ARRAY_LEN(vars)) return;
    if (i == nvars) { strlcpy(vars[nvars++].name, name, sizeof vars->name); vars[i].val = NULL; }
    free(vars[i].val);
    vars[i].val = strdup(val);
}
static const char *var_get(const char *name) {
    static char b[PATH_MAX];
    if (!strcmp(name, "?")) { snprintf(b, sizeof b, "%d", last_status); return b; }
    if (!strcmp(name, "PWD")) { getcwd(b, sizeof b); return b; }
    for (int i = 0; i < nvars; i++) if (!strcmp(vars[i].name, name)) return vars[i].val;
    const char *e = getenv(name);
    return e ? e : "";
}

/* ---- line editor ---- */
static char *history[200];
static int nhist;

static void hist_add(const char *l) {
    if (!*l || *l == ' ' || (nhist && !strcmp(history[nhist - 1], l))) return;
    if (nhist == ARRAY_LEN(history)) { free(history[0]); memmove(history, history + 1, sizeof history - sizeof *history); nhist--; }
    history[nhist++] = strdup(l);
}
static int cols_of(const char *s, int n) { /* width on the screen, without colour codes */
    int c = 0;
    for (int i = 0; i < n; i++) {
        if (s[i] == 27) { while (i < n && s[i] != 'm') i++; continue; }
        c += (s[i] & 0xC0) != 0x80;
    }
    return c;
}
static int screen_w(void) { return gui ? MAX(ttyctl(0, TTY_GETSIZE, 0) >> 16, 10) : 1 << 20; }

/* Complete the word before the cursor: commands for the first word, file names otherwise.
 * Returns the new length; when there are several possibilities and nothing to add, lists them and returns -1. */
/* Added applications that are used in the Terminal say so with "command=NAME" in their app.conf. Calls f for each, until it returns true. */
static bool added(bool (*f)(const char *command, const char *id, void *x), void *x) {
    static const char *const roots[] = {"/apps", "/home/Applications"};
    bool done = false;
    for (int i = 0; i < 2 && !done; i++) {
        struct dirent d;
        char p[PATH_MAX], c[24];
        int fd = open(roots[i], O_RDONLY | O_DIRECTORY);
        while (fd >= 0 && !done && readdir(fd, &d) == 1) {
            if (d.type != FT_DIR || d.name[0] == '.') continue;
            snprintf(p, sizeof p, "%s/%s/app.conf", roots[i], d.name);
            if (conf_get(p, "command", c, sizeof c) && *c) done = f(c, d.name, x);
        }
        if (fd >= 0) close(fd);
    }
    return done;
}
static bool is_command(const char *command, const char *id, void *x) { char **w = x; if (strcmp(command, w[0])) return false; strlcpy(w[1], id, 64); return true; }
struct names { char s[32][24]; int n; };
static bool note_command(const char *command, const char *id, void *x) { struct names *l = x; (void)id; strlcpy(l->s[l->n++], command, 24); return l->n == 32; }

static int by_text(const void *a, const void *b) { return strcasecmp(*(char *const *)a, *(char *const *)b); }
static int complete(char *b, int len, int pos) {
    int ws = pos;
    while (ws && (!strchr(" |;>&<", b[ws - 1]) || (ws > 1 && b[ws - 2] == '\\'))) ws--;
    int f = ws;
    while (f && b[f - 1] == ' ') f--;
    bool cmd = !f || strchr("|;&", b[f - 1]);
    char word[256], dir[300], common[256] = "", *found[256];
    int w = 0;
    for (int i = ws; i < pos && w < 255; i++) if (b[i] != '\\' && b[i] != '"') word[w++] = b[i];
    word[w] = 0;
    char *sl = strrchr(word, '/');
    const char *pre = sl ? sl + 1 : word;
    if (sl && word[0] == '~') snprintf(dir, sizeof dir, "/home%.*s", (int)(sl - word), word + 1);
    else if (sl) snprintf(dir, sizeof dir, "%.*s", (int)(sl - word) + 1, word);
    else strlcpy(dir, cmd ? "/bin" : ".", sizeof dir);
    int n = 0;
    bool isdir = false;
    static const char *const own[] = {"cd", "exit", "help", "history"};
    static struct names more;
    more.n = 0;
    if (cmd && !sl) added(note_command, &more);
    for (int pass = 0; pass < (cmd && !sl ? 3 : 1); pass++) {
        int fd = pass == 2 ? -1 : open(pass ? "/apps" : dir, O_RDONLY | O_DIRECTORY);
        struct dirent d;
        for (int i = 0; pass == 2 ? i < (int)ARRAY_LEN(own) + more.n : fd >= 0 && readdir(fd, &d) == 1; i++) {
            if (pass == 2) { strlcpy(d.name, i < (int)ARRAY_LEN(own) ? own[i] : more.s[i - (int)ARRAY_LEN(own)], sizeof d.name); d.type = FT_FILE; }
            if (strncmp(d.name, pre, strlen(pre)) || (d.name[0] == '.' && *pre != '.')) continue;
            isdir = d.type == FT_DIR;
            if (n < (int)ARRAY_LEN(found)) { char t[NAME_MAX + 2]; snprintf(t, sizeof t, "%s%s", d.name, isdir ? "/" : ""); found[n] = strdup(t); }
            if (!n++) strlcpy(common, d.name, sizeof common);
            else { int k = 0; while (common[k] && common[k] == d.name[k]) k++; common[k] = 0; }
        }
        if (fd >= 0) close(fd);
    }
    char add[600];
    int k = 0;
    if (n) for (const char *p = common + strlen(pre); *p && k < 590; p++) { if (strchr(" \"'\\&;|<>*?$()", *p)) add[k++] = '\\'; add[k++] = *p; }
    if (n == 1) add[k++] = isdir ? '/' : ' ';
    int shown = MIN(n, (int)ARRAY_LEN(found));
    if (n > 1 && !k) {
        int wide = 0, across;
        sort(found, (size_t)shown, sizeof *found, by_text);
        for (int i = 0; i < shown; i++) wide = MAX(wide, cols_of(found[i], (int)strlen(found[i])) + 2);
        across = MAX(1, MIN(screen_w(), 80) / wide);
        for (int i = 0; i < shown; i++) printf("%s%s%*s", i % across ? "" : "\n", found[i], wide - cols_of(found[i], (int)strlen(found[i])), "");
        printf("\n");
        len = -1;
    } else if (k && len + k <= 1000) {
        memmove(b + pos + k, b + pos, (size_t)(len - pos));
        memcpy(b + pos, add, (size_t)k);
        len += k;
    }
    for (int i = 0; i < shown; i++) free(found[i]);
    return len;
}
/* Draws the line again. `at` is the distance of the cursor from the start of the prompt; long lines go over several rows. */
static void redraw(const char *b, int len, int pos, int pw, int at) {
    int w = screen_w(), end = pw + cols_of(b, len), want = pw + cols_of(b, pos);
    if (at / w) printf("\033[%dA", at / w);
    printf("\r\033[%dC", pw);
    printf("%s\033[J", b);
    if (end % w == 0) printf("\n");
    if (end / w > want / w) printf("\033[%dA", end / w - want / w);
    printf("\r");
    if (want % w) printf("\033[%dC", want % w);
}
static bool edit_line(const char *prompt, char *b, size_t cap) {
    int len = 0, pos = 0, h = nhist, pw = cols_of(prompt, (int)strlen(prompt));
    b[0] = 0;
    ttyctl(0, TTY_SETMODE, TTY_RAW);
    printf("%s", prompt);
    flush();
    bool ok = true;
    for (;;) {
        char c;
        if (read(0, &c, 1) != 1) { ok = false; break; }
        int at = pw + cols_of(b, pos);
        if (c == '\r' || c == '\n') { if (pos < len) redraw(b, len, len, pw, at); break; }
        if (c == 4) { if (!len) { ok = false; break; } continue; }
        if (c == 3) { redraw(b, len, len, pw, at); printf("^C\n%s", prompt); len = pos = 0; h = nhist; b[0] = 0; flush(); continue; }
        if (c == 27) {
            char s[2];
            if (read(0, s, 1) != 1 || (s[0] != '[' && s[0] != 'O') || read(0, s + 1, 1) != 1) continue;
            char k = s[1];
            if (isdigit(k)) { char t; read(0, &t, 1); if (k == '3' && pos < len) { c = 127; do pos++; while (pos < len && (b[pos] & 0xC0) == 0x80); } else { pos = k == '1' ? 0 : k == '4' ? len : pos; } }
            if (k == 'A' || k == 'B') {
                h = CLAMP(h + (k == 'A' ? -1 : 1), 0, nhist);
                strlcpy(b, h < nhist ? history[h] : "", cap);
                len = pos = (int)strlen(b);
            }
            if (k == 'C' && pos < len) do pos++; while (pos < len && (b[pos] & 0xC0) == 0x80);
            if (k == 'D' && pos) do pos--; while (pos && (b[pos] & 0xC0) == 0x80);
            if (k == 'H') pos = 0;
            if (k == 'F') pos = len;
        }
        if (c == 1) pos = 0;
        if (c == 5) pos = len;
        if (c == 21) { memmove(b, b + pos, (size_t)(len - pos)); len -= pos; pos = 0; }
        if (c == 23) { int s = pos; while (s && b[s - 1] == ' ') s--; while (s && b[s - 1] != ' ' && b[s - 1] != '/') s--; if (s == pos && s) s--; memmove(b + s, b + pos, (size_t)(len - pos)); len -= pos - s; pos = s; } /* a word */
        if (c == 11) len = pos;
        if (c == 12) { printf("\033[2J\033[H%s", prompt); at = pw; }
        if (c == 9) {
            int n = complete(b, len, pos);
            if (n < 0) { printf("%s", prompt); at = pw; } else { pos += n - len; len = n; }
        }
        if ((c == 127 || c == '\b') && pos) {
            int s = pos;
            do s--; while (s && (b[s] & 0xC0) == 0x80);
            memmove(b + s, b + pos, (size_t)(len - pos));
            len -= pos - s;
            pos = s;
        }
        if ((u8)c >= 32 && c != 127 && len + 1 < (int)cap) {
            memmove(b + pos + 1, b + pos, (size_t)(len - pos));
            b[pos++] = c;
            len++;
            b[len] = 0;
            if (pos == len && (pw + cols_of(b, len)) % screen_w()) { putch(c); flush(); continue; } /* fast path: typing at the end */
        }
        b[len] = 0;
        redraw(b, len, pos, pw, at);
        flush();
    }
    printf("\n");
    flush();
    ttyctl(0, TTY_SETMODE, TTY_COOKED);
    return ok;
}

/* ---- parsing ---- */
struct cmd { char **argv; int argc, room; char *in, *out, *err; bool append, err_append; char join; }; /* join: 2>&1 before ('b') or after ('a') the output went to a file; 'o': >&2 */

static bool match(const char *p, const char *s) {
    for (; *p; p++, s++) {
        if (*p == '*') { while (*++p == '*') {} if (!*p) return true; for (; *s; s++) if (match(p, s)) return true; return false; }
        if (!*s || (*p != '?' && *p != *s)) return false;
    }
    return !*s;
}
static bool is_text(const char *path) { /* a damaged program must not be read as a list of commands */
    char b[256];
    int fd = open(path, O_RDONLY);
    ssize_t n = fd < 0 ? 0 : read(fd, b, sizeof b);
    if (fd >= 0) close(fd);
    return n >= 0 && !memchr(b, 0, (size_t)n);
}
static int by_name(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
static void push(struct cmd *c, const char *w) { /* the list ends with NULL and is as long as it has to be */
    if (c->argc + 2 > c->room) {
        char **more = realloc(c->argv, (size_t)(c->room = c->room * 2 + 16) * sizeof *more);
        if (!more) die("sh: %s", strerror(ENOMEM));
        c->argv = more;
    }
    if (!(c->argv[c->argc++] = strdup(w))) die("sh: %s", strerror(ENOMEM));
    c->argv[c->argc] = NULL;
}
static void add_arg(struct cmd *c, const char *w, bool globbing) {
    if (globbing) {
        char dir[256] = "";
        const char *sl = strrchr(w, '/'), *pat = sl ? sl + 1 : w;
        if (sl) snprintf(dir, sizeof dir, "%.*s", (int)(sl - w) + 1, w);
        int fd = open(*dir ? dir : ".", O_RDONLY | O_DIRECTORY), first = c->argc;
        struct dirent d;
        while (fd >= 0 && readdir(fd, &d) == 1)
            if (match(pat, d.name) && (d.name[0] != '.' || *pat == '.')) {
                char full[512];
                snprintf(full, sizeof full, "%s%s", dir, d.name);
                push(c, full);
            }
        if (fd >= 0) close(fd);
        if (c->argc > first) { sort(c->argv + first, (size_t)(c->argc - first), sizeof(char *), by_name); return; }
    }
    push(c, w);
}
/* Next word or operator; returns 0 at the end, 'w' for a word, otherwise the operator ('&&' = 'A', '||' = 'O', '>>' = 'a', '2>' = 'e', '2>>' = 'E', '2>&1' = 'j', '>&2' = 'J'). */
static int token(const char **sp, char *w, size_t cap, bool *globbing) {
    const char *s = *sp;
    size_t n = 0;
    bool quoted = false;
    *globbing = false;
    while (*s == ' ' || *s == '\t') s++;
    if (!*s || *s == '#') { *sp = s; return 0; }
    static const struct { const char *t; int r; } ops[] = {{"&&", 'A'}, {"||", 'O'}, {"2>&1", 'j'}, {">&2", 'J'}, {">>", 'a'}, {"2>>", 'E'}, {"2>", 'e'}, {"|", '|'}, {"&", '&'}, {";", ';'}, {"<", '<'}, {">", '>'}};
    for (u32 i = 0; i < ARRAY_LEN(ops); i++)
        if (!strncmp(s, ops[i].t, strlen(ops[i].t))) { *sp = s + strlen(ops[i].t); return ops[i].r; }
    char q = 0;
    for (; *s; s++) {
        if (q) {
            if (*s == q) { q = 0; continue; }
            if (*s == '\\' && q == '"' && (s[1] == '"' || s[1] == '\\')) s++;
        } else {
            if (strchr(" \t|&;<>", *s)) break;
            if (*s == '\'' || *s == '"') { q = *s; quoted = true; continue; }
            if (*s == '\\' && s[1]) s++;
            else if (*s == '*' || *s == '?') *globbing = true;
        }
        if (*s == '$' && q != '\'' && (s[1] == '?' || name_char(s[1], true))) {
            char name[24];
            size_t k = 0;
            do { if (k < sizeof name - 1) name[k++] = *++s; else s++; } while (*s != '?' && name_char(s[1], false));
            name[k] = 0;
            n += strlcpy(w + n, var_get(name), cap - n);
            n = MIN(n, cap - 1);
            continue;
        }
        if (*s == '~' && !q && !n && (!s[1] || strchr("/ \t;|&<>", s[1]))) { n += strlcpy(w, "/home", cap); continue; }
        if (n + 1 < cap) w[n++] = *s;
    }
    w[n] = 0;
    *sp = s;
    if (q) { fdprintf(2, "sh: missing closing quote\n"); return -1; }
    if (quoted) *globbing = false;
    return 'w';
}

/* ---- help ---- */
/* The command reference: name|group|usage|description, one line per command. */
static bool next_entry(char **p, char *f[4]) {
    while (*p && **p) {
        char *l = *p, *nl = strchr(l, '\n');
        if (nl) *nl = 0;
        *p = nl ? nl + 1 : l + strlen(l);
        f[0] = l;
        int k = 1;
        for (; k < 4 && (l = strchr(l, '|')); k++) { *l++ = 0; f[k] = l; }
        if (k == 4 && *f[0] != '#') return true;
    }
    return false;
}
static int help(const char *what) {
    char *text = (char *)read_file("/sys/commands.list", NULL), *p = text, *f[4], group[24] = "";
    bool all = what && !strcmp(what, "-a"), found = false;
    int w = screen_w() > 1000 ? 80 : screen_w(), x = 0;
    if (!text) { fdprintf(2, "help: the command reference is missing\n"); return 1; }
    if (!what) printf("\033[1mXevyron OS commands\033[0m, \033[1mhelp NAME\033[0m explains one of them, \033[1mhelp -a\033[0m all\n");
    while (next_entry(&p, f)) {
        if (what && !all) { if (!strcmp(f[0], what)) { printf("\033[1m%s\033[0m\n  %s\n", f[2], f[3]); found = true; } continue; }
        if (!strcmp(f[1], "Internal")) continue;
        if (strcmp(group, f[1])) { strlcpy(group, f[1], sizeof group); printf(all ? "\n\033[1;36m%s\033[0m\n" : "\n\033[1;36m%-10s\033[0m", group); x = 10; }
        int l = (int)strlen(f[0]);
        if (all) printf("  \033[1m%-11s\033[0m%s\n", f[0], f[3]);
        else { if (x + l + 1 > w) { printf("\n%-10s", ""); x = 10; } printf("%s ", f[0]); x += l + 1; }
    }
    if (!what) printf("\n\n\033[1;36m%-10s\033[0m| > >> 2> 2>&1 < ; && || &   * ?   ~   NAME=value $NAME $?\n\033[1;36m%-10s\033[0mTab completes, arrows recall, Ctrl+C stops, Ctrl+L clears\n\033[1;36m%-10s\033[0m\"fastfetch\" shows this computer, \"open .\" the folder in the Finder\n", "Operators", "Keys", "Try");
    free(text);
    if (what && !all && !found) { fdprintf(2, "help: nothing is known about %s\n", what); return 1; }
    return 0;
}

/* ---- execution ---- */
static bool builtin(struct cmd *c) {
    const char *n = c->argv[0], *eq = strchr(n, '=');
    if (!strcmp(n, "cd")) {
        char old[PATH_MAX];
        const char *to = c->argc > 1 ? c->argv[1] : "/home";
        bool back = !strcmp(to, "-");
        if (back) to = *var_get("OLDPWD") ? var_get("OLDPWD") : "/home";
        getcwd(old, sizeof old);
        int e = chdir(to);
        if (e) fdprintf(2, "cd: %s: %s\n", to, strerror(e));
        else { if (back) printf("%s\n", to); var_set("OLDPWD", old); }
        last_status = e != 0;
    } else if (!strcmp(n, "exit")) exit(c->argc > 1 ? atoi(c->argv[1]) : last_status);
    else if (!strcmp(n, "history")) { for (int i = 0; i < nhist; i++) printf("%3d  %s\n", i + 1, history[i]); last_status = 0; }
    else if (!strcmp(n, "export")) {
        for (int i = 1; i < c->argc; i++) { char *e = strchr(c->argv[i], '='); if (e) *e = 0; const char *v = e ? e + 1 : var_get(c->argv[i]); setenv(c->argv[i], v, 1); }
        if (c->argc == 1) for (char **e = environ; *e; e++) printf("%s\n", *e);
        last_status = 0;
    } else if (!strcmp(n, "unset")) { for (int i = 1; i < c->argc; i++) { unsetenv(c->argv[i]); var_set(c->argv[i], ""); } last_status = 0; }
    else if (!strcmp(n, "help")) last_status = help(c->argc > 1 ? c->argv[1] : NULL);
    else if (eq && name_char(*n, true) && c->argc == 1) {
        char name[24];
        strlcpy(name, n, MIN(sizeof name, (size_t)(eq - n) + 1));
        for (const char *p = name; *p; p++) if (!name_char(*p, p == name)) return false;
        var_set(name, eq + 1);
        last_status = 0;
    } else return false;
    return true;
}
static int launch(struct cmd *c, int in, int out, u32 flags, bool *window) {
    int fds[3] = {in, out, 2}, extra[3] = {-1, -1, -1}, e = 0;
    if (c->in && (extra[0] = fds[0] = open(c->in, O_RDONLY)) < 0) { e = fds[0]; fdprintf(2, "sh: %s: %s\n", c->in, strerror(e)); }
    if (!e && c->out && (extra[1] = fds[1] = open(c->out, O_WRONLY | O_CREAT | (c->append ? O_APPEND : O_TRUNC))) < 0) { e = fds[1]; fdprintf(2, "sh: %s: %s\n", c->out, strerror(e)); }
    if (!e && c->err && (extra[2] = fds[2] = open(c->err, O_WRONLY | O_CREAT | (c->err_append ? O_APPEND : O_TRUNC))) < 0) { e = fds[2]; fdprintf(2, "sh: %s: %s\n", c->err, strerror(e)); }
    if (c->join == 'o') fds[1] = fds[2]; else if (c->join) fds[2] = c->join == 'a' ? fds[1] : out;
    int pid = -1;
    if (!e) {
        char path[PATH_MAX];
        static const char *const dirs[] = {"/bin/", "/apps/", ""};
        pid = -ENOENT;
        for (int i = strchr(c->argv[0], '/') ? 2 : 0; i < 3 && pid == -ENOENT; i++) {
            if (i == 2 && !strchr(c->argv[0], '/')) break;
            snprintf(path, sizeof path, "%s%s", dirs[i], c->argv[0]);
            bool app = i == 1 && flags & SPAWN_FOREGROUND; /* applications have windows: the prompt returns at once */
            pid = spawn(path, c->argv, fds, app ? SPAWN_DETACH : flags);
            if (app && pid > 0) *window = true;
        }
        char id[64], *look[2] = {c->argv[0], id};
        if (pid == -ENOENT && !strchr(c->argv[0], '/') && added(is_command, look)) { /* of an added application: with the permissions it has */
            char **av = malloc((size_t)(c->argc + 3) * sizeof *av);
            if (av) { av[0] = "xpkg"; av[1] = "run"; av[2] = id; memcpy(av + 3, c->argv + 1, (size_t)c->argc * sizeof *av); }
            pid = av ? spawn("/bin/xpkg", av, fds, flags) : -ENOMEM;
            free(av);
        }
        if (pid == -ENOEXEC && is_text(path)) { /* not a binary: treat it as a shell script */
            char **av = malloc((size_t)(c->argc + 2) * sizeof *av);
            if (av) { av[0] = "sh"; av[1] = path; memcpy(av + 2, c->argv + 1, (size_t)c->argc * sizeof *av); }
            pid = av ? spawn("/bin/sh", av, fds, flags) : -ENOMEM;
            free(av);
        }
        if (pid < 0) fdprintf(2, "sh: %s: %s\n", c->argv[0], pid == -ENOENT ? "command not found" : strerror(pid));
    }
    for (int i = 0; i < 3; i++) if (extra[i] >= 0) close(extra[i]);
    return pid;
}

static void run_line(const char *s) {
    char w[1024];
    bool globbing;
    int skip = 0; /* 1: skip the next pipeline because of && or || */
    for (int op = ';'; op;) {
        struct cmd cmds[8] = {0};
        int n = 0, pids[8];
        struct cmd *c = &cmds[0];
        for (;;) {
            op = token(&s, w, sizeof w, &globbing);
            if (op < 0) { last_status = 2; return; }
            if (op == 'w') { add_arg(c, w, globbing); continue; }
            if (op == 'j' || op == 'J') { c->join = op == 'J' ? 'o' : c->out ? 'a' : 'b'; continue; }
            if (op == '<' || op == '>' || op == 'a' || op == 'e' || op == 'E') {
                int kind = op;
                if (token(&s, w, sizeof w, &globbing) != 'w') { fdprintf(2, "sh: missing file name\n"); last_status = 2; return; }
                char *f = strdup(w);
                if (kind == '<') c->in = f; else if (kind == 'e' || kind == 'E') { c->err = f; c->err_append = kind == 'E'; } else { c->out = f; c->append = kind == 'a'; }
                continue;
            }
            if (op == '|' && c->argc && n < 7) { c = &cmds[++n]; continue; }
            break;
        }
        n += c->argc > 0;
        if (n && !skip && !(n == 1 && !c->out && !c->join && builtin(c))) {
            int in = 0, k = 0;
            bool bg = op == '&', window = false;
            for (int i = 0; i < n; i++) {
                int p[2] = {-1, 1};
                if (i < n - 1 && pipe(p) < 0) break;
                if (n > 1 && builtin(&cmds[i])) pids[k++] = -1;
                else pids[k++] = launch(&cmds[i], in, i < n - 1 ? p[1] : 1, bg ? SPAWN_DETACH : interactive ? SPAWN_FOREGROUND : 0, &window);
                if (in > 0) close(in);
                if (i < n - 1) close(p[1]);
                in = p[0];
            }
            if (bg) { if (pids[k - 1] > 0) printf("[%d]\n", pids[k - 1]); last_status = 0; }
            else if (window && n == 1) last_status = 0;
            else {
                last_status = 127;
                for (int i = 0; i < k; i++) {
                    int st = 127;
                    if (pids[i] > 0) waitpid(pids[i], &st, 0);
                    last_status = st;
                }
                if (interactive) { ttyctl(0, TTY_SETFG, 0); ttyctl(0, TTY_SETMODE, TTY_COOKED); }
                if (last_status == 139) fdprintf(2, "segmentation fault\n");
            }
        }
        for (int i = 0; i < 8; i++) { for (int a = 0; a < cmds[i].argc; a++) free(cmds[i].argv[a]); free(cmds[i].argv); free(cmds[i].in); free(cmds[i].out); free(cmds[i].err); }
        if (op == 'A') skip = last_status != 0;
        else if (op == 'O') skip = last_status == 0;
        else skip = 0;
    }
}

int main(int argc, char **argv) {
    char line[1024];
    if (argc > 2 && !strcmp(argv[1], "-c")) { run_line(argv[2]); return last_status; }
    if (argc > 1 || !isatty(0)) {
        static struct reader r;
        if (argc > 1 && (r.fd = open(argv[1], O_RDONLY)) < 0) die("sh: %s: %s", argv[1], strerror(r.fd));
        while (read_line(&r, line, sizeof line)) run_line(line);
        return last_status;
    }
    interactive = true;
    static struct procinfo pr[128];
    int np = (int)SC(proclist, pr, 128), parent = 0;
    for (int i = 0; i < np; i++) if (pr[i].pid == getpid()) parent = pr[i].ppid;
    for (int i = 0; i < np; i++) if (pr[i].pid == parent) gui = !strcmp(pr[i].name, "terminal");
    char user[32], host[32] = "";
    struct cred cr;
    struct account me;
    cred_get(&cr);
    strlcpy(user, account_find(NULL, cr.uid, &me) ? me.name : "?", sizeof user);
    if (!conf_get(CONFIG_SYSTEM, "hostname", host, sizeof host) || !*host) strlcpy(host, "xevyron", sizeof host);
    setenv("HOME", "/home", 1); setenv("USER", user, 1);
    struct sysinfo si;
    sysinfo(&si);
    printf("\033[1m%s\033[0m - type \033[1mhelp\033[0m for a list of commands\n", si.version);
    for (;;) {
        char cwd[PATH_MAX], prompt[PATH_MAX + 100], *dir = cwd;
        getcwd(cwd, sizeof cwd);
        if (!strncmp(cwd, "/home", 5) && (!cwd[5] || cwd[5] == '/')) { dir = cwd + 4; *dir = '~'; }
        if (gui) printf("\033]0;%s — sh\007", dir);
        snprintf(prompt, sizeof prompt, "\033[1;32m%s@%s\033[0m \033[1;34m%s\033[0m %s%s\033[0m ", user, host, dir, last_status ? "\033[1;31m" : "", cr.uid ? "$" : "#");
        if (!edit_line(prompt, line, sizeof line)) break;
        hist_add(line);
        if (gui && *line) { char name[40]; int k = 0; while (line[k] && line[k] != ' ' && k < 39) { name[k] = line[k]; k++; } name[k] = 0; printf("\033]0;%s — %s\007", dir, name); flush(); }
        run_line(line);
    }
    return 0;
}
