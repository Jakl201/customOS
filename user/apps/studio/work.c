/* What Studio does: files, the compiler, the running program, the debugger. */
#include "studio.h"

struct project proj;
bool have;
struct file files[MAX_FILES];
int nfiles, now_ = -1;
struct brk brks[64];
int nbrks;
struct note notes[400];
int nnotes, errors;
char notes_title[64] = "Problems";
char *out;
int nout;
static int outcap;
int state, panel;
struct dbg *dbg;
struct dbg_frame frames[64];
int nframes, frame_;
char status[160], failure[400];
static int pid, then_, from = -1, to = -1; /* from: what the program writes, to: what it reads */
static char line[1024];
static size_t nline;
static u64 since;
static int seen_state;
extern struct app app;

/* ---- files ---- */
static bool text_file(const char *n) { const char *e = strrchr(n, '.'); return e && strstr(".c.h.conf.txt.md.html.list.sh.", e) && strlen(e) > 1; }
static void add_files(const char *sub) {
    char d[PATH_MAX];
    struct dirent *l;
    path_join(d, sizeof d, proj.dir, sub);
    int n = dir_list(*sub ? d : proj.dir, &l, false);
    for (int i = 0; i < n && nfiles < MAX_FILES; i++) {
        char p[PATH_MAX];
        path_join(p, sizeof p, *sub ? d : proj.dir, l[i].name);
        if (l[i].type != FT_FILE || !text_file(l[i].name)) continue;
        int k = 0;
        while (k < nfiles && strcmp(files[k].path, p)) k++;
        if (k == nfiles) { memset(&files[nfiles], 0, sizeof *files); strlcpy(files[nfiles++].path, p, sizeof files->path); }
    }
    if (n > 0) free(l);
}
void list_files(void) { /* new ones appear; what is open stays */
    for (int i = 0; i < nfiles; i++) {
        struct stat st;
        if (files[i].loaded || !stat(files[i].path, &st)) continue;
        memmove(&files[i], &files[i + 1], sizeof *files * (size_t)(--nfiles - i));
        if (now_ > i) now_--;
        i--;
    }
    add_files("src"); add_files("test"); add_files("");
}
void close_project(void) {
    stop_program();
    for (int i = 0; i < nfiles; i++) if (files[i].loaded) code_free(&files[i].c);
    nfiles = nnotes = nbrks = nout = errors = 0; now_ = -1; have = false; panel = PANEL_NONE; *status = 0;
}
const char *open_project(const char *dir) {
    struct project p;
    const char *bad = project_open(dir, &p);
    if (bad) return bad;
    close_project();
    proj = p;
    have = true;
    list_files();
    char m[PATH_MAX];
    path_join(m, sizeof m, proj.dir, "src/main.c");
    open_file(m, 0);
    if (now_ < 0 && nfiles) open_file(files[0].path, 0);
    config_set("studio", proj.dir);
    app_title(proj.app.name);
    return NULL;
}
static bool load(struct file *f) {
    size_t n;
    struct stat st = {0};
    char *s = (char *)read_file(f->path, &n);
    if (!s) return false;
    stat(f->path, &st);
    if (!f->loaded) { code_new(&f->c); f->c.wrap = false; f->c.marks = marks; f->c.marks_arg = f; f->loaded = true; code_lang(&f->c, f->path); }
    code_set(&f->c, s, (int)strlen(s));
    f->mtime = st.mtime; f->lines = f->c.lines; f->line = 1;
    free(s);
    return true;
}
int open_file(const char *path, int at) {
    int i = 0;
    while (i < nfiles && strcmp(files[i].path, path)) i++;
    if (i == nfiles) { if (nfiles == MAX_FILES) return -1; memset(&files[i], 0, sizeof *files); strlcpy(files[i].path, path, sizeof files->path); nfiles++; }
    if (!files[i].loaded && !load(&files[i])) { nfiles -= i == nfiles - 1; snprintf(status, sizeof status, "%s could not be opened", path_base(path)); return -1; }
    now_ = i;
    if (at > 0) code_goto(&files[i].c, at);
    app_redraw();
    return i;
}
bool unsaved(void) { for (int i = 0; i < nfiles; i++) if (files[i].loaded && code_dirty(&files[i].c)) return true; return false; }
bool save_all(void) {
    for (int i = 0; i < nfiles; i++) {
        struct file *f = &files[i];
        struct stat st = {0};
        if (!f->loaded || !code_dirty(&f->c)) continue;
        int e = write_file(f->path, f->c.t, (size_t)f->c.len);
        if (e) { snprintf(failure, sizeof failure, "“%s” could not be saved. %s", path_base(f->path), error_text(e)); return false; }
        code_saved(&f->c);
        stat(f->path, &st);
        f->mtime = st.mtime;
    }
    return true;
}
static void look_at_files(void) { /* changed by somebody else, for example in the Text Editor? */
    for (int i = 0; i < nfiles; i++) { struct stat st; if (files[i].loaded && !code_dirty(&files[i].c) && !stat(files[i].path, &st) && st.mtime != files[i].mtime) { int l = code_line(&files[i].c, files[i].c.cur); load(&files[i]); code_goto(&files[i].c, l); app_redraw(); } }
}

/* ---- notes and output ---- */
static void add_note(const char *file, int l, int col, int kind, const char *text) {
    if (nnotes == (int)ARRAY_LEN(notes)) return;
    struct note *n = &notes[nnotes++];
    memset(n, 0, sizeof *n);
    strlcpy(n->file, file, sizeof n->file); strlcpy(n->text, text, sizeof n->text);
    n->line = l; n->col = col; n->kind = (u8)kind;
    errors += kind == NOTE_ERROR;
}
static void add_output(const char *s, size_t n) {
    if (nout + (int)n + 1 > outcap) { char *g = realloc(out, (size_t)(outcap = (nout + (int)n) * 2 + 4096)); if (!g) return; out = g; }
    for (size_t i = 0; i < n; i++) if (s[i] == '\n' || s[i] == '\t' || (u8)s[i] >= 32) out[nout++] = s[i];
    if (nout > 200000) { memmove(out, out + nout - 100000, 100000); nout = 100000; } /* only the end of very long ones */
    out[nout] = 0;
}
static void say(const char *s) { if (nout && out[nout - 1] != '\n') add_output("\n", 1); add_output(s, strlen(s)); add_output("\n", 1); }
static bool wordch(int c) { return isalnum(c) || c == '_'; }
static void search_in(const char *path, const char *word, bool whole) {
    char *s = (char *)read_file(path, NULL), *l = s;
    size_t n = strlen(word);
    for (int k = 1; l && *l; k++) {
        char *e = strchr(l, '\n'), *h;
        if (e) *e = 0;
        for (h = l; (h = strstr(h, word)); h++) if (!whole || ((h == l || !wordch(h[-1])) && !wordch(h[n]))) break;
        if (h) { while (*l == ' ' || *l == '\t') l++; add_note(path, k, 0, NOTE_FOUND, l); }
        if (!e) break;
        l = e + 1;
    }
    free(s);
}
void search(const char *folder, const char *word, bool whole) {
    nnotes = errors = 0;
    if (!save_all()) return;
    if (!folder) for (int i = 0; i < nfiles; i++) search_in(files[i].path, word, whole);
    else {
        static const char *const h[] = {"xev.h", "gfx.h", "gui.h", "code.h", "debug.h", "project.h", "xevyron/abi.h", "xevyron/string.h", "xevyron/types.h", "xevyron/errno.h"};
        for (int i = 0; i < (int)ARRAY_LEN(h); i++) { char p[PATH_MAX]; path_join(p, sizeof p, folder, h[i]); search_in(p, word, whole); }
    }
    snprintf(notes_title, sizeof notes_title, "“%.40s”", word);
    if (!nnotes) add_note("", 0, 0, NOTE_INFO, folder ? "This word is not in the headers of the system." : "This is nowhere in the project.");
    panel = PANEL_NOTES;
}

/* ---- breakpoints ---- */
void toggle_break(const char *file, int l) {
    for (int i = 0; i < nbrks; i++) if (brks[i].line == l && !strcmp(brks[i].file, file)) { if (dbg) dbg_unbreak(dbg, file, l); brks[i] = brks[--nbrks]; return; }
    if (nbrks == (int)ARRAY_LEN(brks)) return;
    if (dbg && dbg_state(dbg) == DS_STOPPED) { int r = dbg_break(dbg, file, l); if (r < 0) { strlcpy(status, "There is no code behind this line", sizeof status); return; } l = r; }
    strlcpy(brks[nbrks].file, file, sizeof brks->file);
    brks[nbrks++].line = l;
}
int marks(void *arg, int l) {
    const struct file *f = arg;
    int m = 0;
    for (int i = 0; i < nbrks; i++) if (brks[i].line == l && !strcmp(brks[i].file, f->path)) m |= CODE_BREAK;
    if (dbg && dbg_state(dbg) == DS_STOPPED && frame_ < nframes && frames[frame_].line == l && !strcmp(frames[frame_].file, f->path)) m |= CODE_HERE;
    for (int i = 0; i < nnotes; i++) if (notes[i].line == l && notes[i].kind <= NOTE_WARNING && !strcmp(notes[i].file, f->path)) m |= notes[i].kind == NOTE_ERROR ? CODE_ERROR : CODE_WARNING;
    return m;
}

/* ---- building and running ---- */
static void watch(int fd) { app.nfds = 0; from = fd; if (fd >= 0) { app.fds[0] = fd; app.nfds = 1; } }
static void unwatch(void) { if (from >= 0) close(from); if (to >= 0) close(to); to = -1; watch(-1); }
static void start_program(bool debug) {
    static struct app_env env;
    int in[2], back[2];
    char *av[] = {proj.app.exec, NULL}, why[200];
    int e = app_environment(&proj.app, &env);
    if (!e) e = pipe(in);
    if (!e && (e = pipe(back))) { close(in[0]); close(in[1]); }
    if (e) { strlcpy(failure, error_text(e), sizeof failure); return; }
    env.o.fds[0] = in[0]; env.o.fds[1] = env.o.fds[2] = back[1];
    nout = 0;
    to = in[1]; watch(back[0]);
    since = clock_ms();
    if (debug) {
        dbg = dbg_open(proj.app.exec, why, sizeof why);
        if (!dbg) { strlcpy(failure, why, sizeof failure); e = -EINVAL; }
        for (int i = 0; dbg && i < nbrks;) { int l = dbg_break(dbg, brks[i].file, brks[i].line); if (l < 0) brks[i] = brks[--nbrks]; else brks[i++].line = l; } /* on lines with code */
        if (dbg) e = dbg_start(dbg, av, &env.o);
        if (e >= 0 && dbg_state(dbg) == DS_STOPPED && dbg_reason(dbg) == DW_START && nbrks) dbg_continue(dbg);
        seen_state = -1;
        state = DEBUGGING; panel = PANEL_DEBUG;
    } else {
        e = pid = spawn_with(proj.app.exec, av, &env.o);
        state = RUNNING;
        if (!proj.window || panel == PANEL_NOTES) panel = PANEL_OUTPUT;
    }
    close(in[0]); close(back[1]);
    if (e < 0) { if (!*failure) strlcpy(failure, error_text(e), sizeof failure); if (dbg) dbg_close(dbg); dbg = NULL; unwatch(); state = IDLE; return; }
    snprintf(status, sizeof status, debug ? "Debugging" : "Running");
}
static void ended(int code) {
    char s[80];
    if (code >= 128) snprintf(s, sizeof s, code == 137 ? "Stopped" : "Crashed (%d). Start it with the debugger to see where", code); else snprintf(s, sizeof s, code ? "Ended with %d" : "Ended", code);
    strlcpy(status, s, sizeof status);
    if (from >= 0) { char b[4096]; struct pollfd p = {from, POLLIN, 0}; i64 n; while (poll(&p, 1, 0) > 0 && (n = read(from, b, sizeof b)) > 0) add_output(b, (size_t)n); }
    say(s);
    unwatch();
    state = IDLE; pid = 0;
    app_redraw();
}
void build(int then) {
    int fd[2];
    if (state == BUILDING) return;
    if (state != IDLE) stop_program();
    if (!save_all() || !have) return;
    struct appinfo a;
    const char *bad = app_read(proj.dir, &a); /* app.conf may have been changed */
    if (bad) { snprintf(failure, sizeof failure, "There is a mistake in app.conf: %s.", bad); return; }
    proj.app = a;
    if (pipe(fd)) return;
    nnotes = errors = 0; nline = 0; nout = 0;
    strlcpy(notes_title, "Problems", sizeof notes_title);
    pid = project_compile(&proj, NULL, fd[1]);
    close(fd[1]);
    if (pid < 0) { close(fd[0]); strlcpy(failure, error_text(pid), sizeof failure); return; }
    since = clock_ms();
    then_ = then; state = BUILDING;
    watch(fd[0]);
    strlcpy(status, "Building", sizeof status);
}
static void built(void) {
    int st = 1;
    struct stat s = {0};
    waitpid(pid, &st, 0);
    unwatch();
    state = IDLE; pid = 0;
    if (st) {
        if (!errors) add_note("", 0, 0, NOTE_ERROR, nout ? out : "The compiler has stopped.");
        snprintf(status, sizeof status, "Not built: there is a mistake");
        panel = PANEL_NOTES;
        for (int i = 0; i < nnotes; i++) if (notes[i].kind == NOTE_ERROR && *notes[i].file) { int f = open_file(notes[i].file, notes[i].line); if (f >= 0) { struct code *c = &files[f].c; code_place(c, MIN(code_line_start(c, c->cur) + MAX(notes[i].col - 1, 0), c->len)); c->follow = CODE_CENTRE; } break; }
        return;
    }
    stat(proj.app.exec, &s);
    snprintf(status, sizeof status, "Built in %lu ms, %lu KB%s", (unsigned long)(clock_ms() - since), s.size / 1024, nnotes ? ", with warnings" : "");
    if (nnotes) panel = PANEL_NOTES; else if (panel == PANEL_NOTES) panel = PANEL_NONE;
    if (then_) start_program(then_ == DEBUGGING);
}
void work_input(int fd) {
    char b[4096];
    i64 n = read(fd, b, sizeof b);
    if (n > 0) add_output(b, (size_t)n);
    if (state == BUILDING) for (i64 i = 0; i < n; i++) {
        struct compiler_note c;
        if (b[i] != '\n') { if (nline < sizeof line - 1) line[nline++] = b[i]; continue; }
        line[nline] = 0; nline = 0;
        if (compiler_note(line, &proj, &c)) add_note(c.file, c.line, c.col, c.error ? NOTE_ERROR : NOTE_WARNING, c.text);
    }
    if (n <= 0) { if (state == BUILDING) built(); else { watch(-1); close(fd); } }
    app_redraw();
}
void stop_program(void) {
    if (state == DEBUGGING) { dbg_close(dbg); dbg = NULL; nframes = 0; ended(137); }
    else if (state == RUNNING) { int st; SC(kill, pid); waitpid(pid, &st, 0); ended(137); }
    else if (state == BUILDING) { int st; SC(kill, pid); waitpid(pid, &st, 0); unwatch(); state = IDLE; pid = 0; }
}
void send_input(const char *s) { if (to >= 0) { write_all(to, s, strlen(s)); write_all(to, "\n", 1); add_output(s, strlen(s)); add_output("\n", 1); } }

/* ---- the debugger ---- */
void choose_frame(int i) { frame_ = i; if (i < nframes && frames[i].line) open_file(frames[i].file, frames[i].line); }
void debug_go(int how) {
    if (!dbg) return;
    if (how == 'p') { dbg_pause(dbg); return; }
    if (dbg_state(dbg) != DS_STOPPED) return;
    if (how == 'c') dbg_continue(dbg); else if (how == 'n') dbg_over(dbg); else if (how == 's') dbg_into(dbg); else dbg_out(dbg);
    seen_state = -1;
    dbg_poll(dbg, 20); /* most steps are over by then */
    work_tick();
}
static void come_forward(void) { struct msg m = {.type = GUI_SHOW}; strlcpy(m.s + 4, "studio", sizeof m.s - 4); port_send(desktop_port(), &m); }
void work_tick(void) {
    static u64 looked;
    if (clock_ms() - looked > 1500) { looked = clock_ms(); look_at_files(); }
    if (state == RUNNING) { int st; if (waitpid(pid, &st, WAIT_NOHANG) == pid) ended(st); return; }
    if (state != DEBUGGING) return;
    dbg_poll(dbg, 0);
    int s = dbg_state(dbg);
    if (s == seen_state) return;
    seen_state = s;
    app_redraw();
    if (s == DS_ENDED) { int c = dbg_exit_code(dbg); dbg_close(dbg); dbg = NULL; nframes = 0; ended(c); if (panel == PANEL_DEBUG) panel = PANEL_OUTPUT; return; }
    if (s == DS_STOPPED) {
        strlcpy(status, dbg_text(dbg), sizeof status);
        nframes = dbg_frames(dbg, frames, ARRAY_LEN(frames));
        int i = 0;
        while (i < nframes - 1 && !frames[i].line) i++; /* what matters is the part we have written */
        choose_frame(i);
        panel = PANEL_DEBUG;
        if (dbg_reason(dbg) != DW_STEP) come_forward();
    } else strlcpy(status, "Running in the debugger", sizeof status);
}
