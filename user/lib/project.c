/* What xdev and Studio know about projects. See project.h */
#include "project.h"

static const char *const places[] = {"/sys/sdk/templates", "/sys/sdk/examples"};

static char *between(char *line, const char *key) { size_t n = strlen(key); return strncmp(line, key, n) ? NULL : line + n; }
static int from_place(int place, struct template *out, int max) {
    struct dirent *l;
    int n = dir_list(places[place], &l, false), k = 0;
    for (int i = 0; i < n && k < max; i++) {
        char p[PATH_MAX], line[256];
        struct reader r = {0};
        if (l[i].type != FT_DIR) continue;
        snprintf(p, sizeof p, "%s/%s/template", places[place], l[i].name);
        if ((r.fd = open(p, O_RDONLY)) < 0) continue;
        memset(&out[k], 0, sizeof *out);
        out[k].example = place;
        strlcpy(out[k].id, l[i].name, sizeof out->id);
        while (read_line(&r, line, sizeof line)) { char *v; if ((v = between(line, "name="))) strlcpy(out[k].name, v, sizeof out->name); if ((v = between(line, "description="))) strlcpy(out[k].desc, v, sizeof out->desc); }
        close(r.fd);
        k++;
    }
    if (n > 0) free(l);
    return k;
}
int project_templates(struct template *out, int max) { int n = from_place(0, out, max); return n + from_place(1, out + n, max - n); }
static int fill_in(const char *from, const char *to, const char *const (*words)[2], int nw) { /* copies, with the names in their places */
    struct dirent *l;
    int n = dir_list(from, &l, false), e = n < 0 ? n : mkdir(to);
    if (e == -EEXIST) e = 0;
    for (int i = 0; i < n && !e; i++) {
        char a[PATH_MAX], b[PATH_MAX];
        if (!strcmp(l[i].name, "template")) continue;
        path_join(a, sizeof a, from, l[i].name); path_join(b, sizeof b, to, l[i].name);
        if (l[i].type == FT_DIR) { e = fill_in(a, b, words, nw); continue; }
        size_t len, w = 0;
        char *s = (char *)read_file(a, &len), *o = s ? malloc(len * 4 + 256) : NULL;
        if (!o) { free(s); e = -EIO; break; }
        for (size_t k = 0; k < len;) {
            int hit = -1;
            for (int j = 0; j < nw && s[k] == '@'; j++) if (!strncmp(s + k, words[j][0], strlen(words[j][0]))) hit = j;
            if (hit < 0 || w > len * 3) { o[w++] = s[k++]; continue; }
            memcpy(o + w, words[hit][1], strlen(words[hit][1])); w += strlen(words[hit][1]); k += strlen(words[hit][0]);
        }
        e = write_file(b, o, w);
        free(o); free(s);
    }
    if (n > 0) free(l);
    return e;
}
const char *project_new(const char *template, const char *folder, const char *name, char *dir, size_t cap) {
    char exec[32], id[40], from[PATH_MAX], user[16] = "me";
    size_t k = 0;
    struct stat st;
    struct cred c;
    struct account a;
    for (const char *s = name; *s && k < 20; s++) if (isalnum(*s)) exec[k++] = (char)tolower(*s); else if (k && exec[k - 1] != '-' && s[1]) exec[k++] = '-';
    exec[k] = 0;
    if (!k) return "The name needs letters or digits.";
    if (strlen(name) > 31 || strchr(name, '/') || strchr(name, '=') || strchr(name, '"') || strchr(name, '\\') || *name == '.') return "This cannot be the name of an application.";
    if (!cred_get(&c) && account_find(NULL, c.ruid, &a)) strlcpy(user, a.name, sizeof user);
    snprintf(id, sizeof id, "dev.%s.%s", user, exec);
    for (int i = 0; i < 2; i++) { snprintf(from, sizeof from, "%s/%s", places[i], template); if (!stat(from, &st)) break; if (i) return "There is no such template."; }
    path_join(dir, cap, folder, name);
    if (!stat(dir, &st)) return "There is a folder with this name already.";
    if (strlen(dir) > 80) return "This folder lies too deep in others.";
    mkdir(folder);
    const char *const words[][2] = {{"@NAME@", name}, {"@ID@", id}, {"@EXEC@", exec}};
    int e = fill_in(from, dir, words, 3);
    return e ? error_text(e) : NULL;
}
const char *project_open(const char *dir, struct project *p) {
    const char *bad;
    char full[PATH_MAX], src[8][96];
    memset(p, 0, sizeof *p);
    if (*dir == '/') strlcpy(p->dir, dir, sizeof p->dir);
    else { getcwd(full, sizeof full); if (!strcmp(dir, ".") || !*dir) strlcpy(p->dir, full, sizeof p->dir); else path_join(p->dir, sizeof p->dir, full, dir); }
    size_t n = strlen(p->dir);
    while (n > 1 && p->dir[n - 1] == '/') p->dir[--n] = 0;
    if ((bad = app_read(p->dir, &p->app))) return bad;
    int k = project_sources(p, "src", src, 8);
    if (!k) return "there is no C source in the folder src";
    for (int i = 0; i < k && !p->window; i++) { path_join(full, sizeof full, p->dir, src[i]); char *s = (char *)read_file(full, NULL); p->window = s && (strstr(s, "<gui.h>") || strstr(s, "<code.h>")); free(s); }
    return NULL;
}
int project_sources(const struct project *p, const char *sub, char (*out)[96], int max) {
    char d[PATH_MAX];
    struct dirent *l;
    int k = 0;
    path_join(d, sizeof d, p->dir, sub);
    int n = dir_list(d, &l, false);
    for (int i = 0; i < n && k < max; i++) { size_t s = strlen(l[i].name); if (l[i].type == FT_FILE && s > 2 && s < 80 && !strcmp(l[i].name + s - 2, ".c")) snprintf(out[k++], 96, "%s/%s", sub, l[i].name); }
    if (n > 0) free(l);
    return k;
}
void project_test_program(const struct project *p, const char *test, char *out, size_t cap) {
    char b[96];
    strlcpy(b, path_base(test), sizeof b);
    b[strlen(b) - 2] = 0;
    snprintf(out, cap, "/tmp/%s-test-%s", p->app.id, b);
}
int project_compile(const struct project *p, const char *test, int output) {
    static char src[128][96];
    char *av[140] = {"xcc", "-I", "src", "-o"}, here[PATH_MAX], out[PATH_MAX];
    int n = 4, k = project_sources(p, "src", src, 127);
    if (test) project_test_program(p, test, out, sizeof out); else strlcpy(out, p->app.exec, sizeof out);
    av[n++] = out;
    for (int i = 0; i < k; i++) if (!test || strcmp(src[i], "src/main.c")) av[n++] = src[i]; /* a test has a main of its own */
    if (test) av[n++] = (char *)(u64)test;
    int fds[3] = {-1, output, output};
    getcwd(here, sizeof here);
    if (chdir(p->dir)) return -ENOENT;
    int pid = spawn("/bin/xcc", av, fds, 0);
    chdir(here);
    return pid;
}
bool compiler_note(const char *s, const struct project *p, struct compiler_note *o) {
    const char *c = strchr(s, ':');
    char *e;
    if (!c || c == s || !isdigit(c[1])) return false;
    memset(o, 0, sizeof *o);
    o->line = (int)strtol(c + 1, &e, 10);
    if (*e != ':' || !isdigit(e[1])) return false;
    o->col = (int)strtol(e + 1, &e, 10);
    o->error = !strncmp(e, ": error: ", 9);
    if (!o->error && strncmp(e, ": warning: ", 11)) return false;
    char f[PATH_MAX];
    strlcpy(f, s, MIN(sizeof f, (size_t)(c - s) + 1));
    if (*f == '/') strlcpy(o->file, f, sizeof o->file); else path_join(o->file, sizeof o->file, p->dir, f);
    strlcpy(o->text, e + (o->error ? 9 : 11), sizeof o->text);
    return true;
}
