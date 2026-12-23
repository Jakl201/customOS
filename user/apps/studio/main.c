/* Studio: write, build, run and debug applications for Xevyron OS. */
#include "studio.h"

#define SIDE 200
#define LEFT (SIDE + 2 * SIDE_INSET)
#define FOOT 28
enum { D_NONE, D_OPEN, D_NEW, D_FILE, D_FAILURE, D_UNSAVED, D_LINE, D_SEARCH, D_VALUE };
static int dlg, template_, side_off, panel_h = 210, note_off, out_off, var_off, stack_off;
static char project_name[32], folder[PATH_MAX] = "/home/Projects", input[256], watch_[64], question[64];
static struct template templates[12];
static int ntemplates, nexamples; /* the examples follow the templates */
static bool closing;
static char watches[8][64];
static int nwatches;
static struct dbg_value changing;
extern struct app app;

static struct code *shown(void) { return now_ >= 0 && now_ < nfiles && files[now_].loaded ? &files[now_].c : NULL; }

static void symbol(struct ui *u, const char *name, struct rect r, int size, u32 col) { sym_draw(&u->c, name, (float)r.x + (float)r.w / 2, (float)r.y + (float)r.h / 2, (float)size, col); }

/* ---- without a project ---- */
static void welcome(struct ui *u) {
    static char last[PATH_MAX];
    static u64 looked;
    if (!looked || u->now - looked > 1000) { struct stat st; looked = u->now; if (!config_get("studio", last, sizeof last) || stat(last, &st)) *last = 0; }
    int w = MIN(u->w - 80, 640), x = (u->w - w) / 2, y = TITLE_H + 24;
    ui_titlebar(u, "Studio");
    g_text_fit(&u->c, F_LARGE, R(x, y, w, 34), "What do you want to make?", T.text, -1);
    y += 54;
    for (int i = 0; i < ntemplates; i++) {
        static const char *const sym[] = {"terminal", "play", "widgets", "window"};
        struct rect r = R(x + i % 2 * (w / 2 + 6), y + i / 2 * 92, w / 2 - 6, 80);
        bool h = ui_hover(u, r);
        ui_card(u, r);
        if (h) { g_round(&u->c, r, 14, T.hover); u->cursor = CUR_HAND; }
        g_round(&u->c, R(r.x + 14, r.y + 20, 40, 40), 11, T.accent);
        symbol(u, !strcmp(templates[i].id, "console") ? sym[0] : !strcmp(templates[i].id, "game") ? sym[1] : !strcmp(templates[i].id, "widget") ? sym[2] : sym[3], R(r.x + 14, r.y + 20, 40, 40), 22, 0xFFFFFFFF);
        g_text_fit(&u->c, F_BOLD, R(r.x + 66, r.y + 13, r.w - 76, 20), templates[i].name, T.text, -1);
        ui_text(u, F_SMALL, R(r.x + 66, r.y + 34, r.w - 78, 40), templates[i].desc, T.muted, true);
        if (ui_click(u, r)) { template_ = i; strlcpy(project_name, "My Program", sizeof project_name); dlg = D_NEW; u->again = true; }
    }
    y += (ntemplates + 1) / 2 * 92 + 14;
    if (ui_button(u, R(x, y, 150, 32), "Open a Project…")) dlg = D_OPEN;
    if (nexamples && ui_button(u, R(x + 160, y, 110, 32), "Examples…")) ui_popup_open(u, "examples");
    if (ui_popup(u, "examples")) {
        for (int i = ntemplates; i < ntemplates + nexamples; i++) if (ui_command(u, templates[i].name, NULL, 0)) { template_ = i; strlcpy(project_name, templates[i].name, sizeof project_name); dlg = D_NEW; }
        ui_popup_end(u);
    }
    if (*last) {
        char s[96];
        snprintf(s, sizeof s, "Go On with %s", path_base(last));
        if (ui_button2(u, R(x + 280, y, MIN(text_w(F_MED, s) + 36, w - 280), 32), s, BTN_PRIMARY, true)) { const char *bad = open_project(last); if (bad) snprintf(failure, sizeof failure, "%s: %s.", path_base(last), bad); u->again = true; }
    }
}

/* ---- the parts of the window ---- */
static void sidebar(struct ui *u) {
    struct rect sb = ui_sidebar(u, SIDE), old = u->c.clip, v = R(sb.x, sb.y + 26, sb.w, sb.h - 26);
    static const char *const heads[] = {"Sources", "Tests", "Project"};
    char dir[3][PATH_MAX];
    path_join(dir[0], PATH_MAX, proj.dir, "src/"); path_join(dir[1], PATH_MAX, proj.dir, "test/"); path_join(dir[2], PATH_MAX, proj.dir, "");
    g_text_fit(&u->c, F_BOLD, R(sb.x + 8, sb.y - 2, sb.w - 40, 22), proj.app.name, T.text, -1);
    if (ui_tool(u, R(sb.x + sb.w - 26, sb.y - 4, 26, 26), "plus", false, true)) { dlg = D_FILE; question[0] = 0; }
    int y = v.y - side_off, h = 0;
    u->c.clip = r_and(old, v);
    for (int g = 0; g < 3; g++) {
        bool any = false;
        for (int i = 0; i < nfiles; i++) {
            int k = !strncmp(files[i].path, dir[0], strlen(dir[0])) ? 0 : !strncmp(files[i].path, dir[1], strlen(dir[1])) ? 1 : !strncmp(files[i].path, proj.dir, strlen(proj.dir)) ? 2 : 3;
            char name[NAME_MAX + 4];
            if (k != g && !(k == 3 && g == 2)) continue;
            if (!any) { any = true; ui_heading(u, sb.x + 8, y + h + 4, heads[g]); h += 26; }
            snprintf(name, sizeof name, "%s%s", path_base(files[i].path), files[i].loaded && code_dirty(&files[i].c) ? " •" : "");
            const char *e = strrchr(name, '.');
            if (ui_side_item(u, R(sb.x, y + h, sb.w, 26), e && e[1] == 'h' ? "book" : e && !strncmp(e, ".conf", 5) ? "gear" : "doc.text", name, i == now_)) { open_file(files[i].path, 0); u->focus = (u64)shown(); u->again = true; }
            h += 27;
        }
        if (any) h += 8;
    }
    u->c.clip = old;
    ui_scroll(u, v, h, &side_off);
}
static void toolbar(struct ui *u) {
    int x = u->w - 14, y = 11;
    bool debugging = state == DEBUGGING && dbg, stopped = debugging && dbg_state(dbg) == DS_STOPPED;
    struct code *c = shown();
    g_fill(&u->c, R(LEFT - 8, 0, u->w - LEFT + 8, TOOL_H), T.bg);
    if (debugging) {
        static const struct { const char *sym; int how; } b[] = {{"play", 'c'}, {"arrow.right", 'n'}, {"arrow.left", 'o'}};
        x -= 36 * 5;
        ui_capsule(u, R(x, y, 36 * 5, 34));
        if (ui_tool(u, R(x, y, 36, 34), stopped ? "play" : "pause", false, true)) debug_go(stopped ? 'c' : 'p');
        if (ui_tool(u, R(x + 36, y, 36, 34), b[1].sym, false, stopped)) debug_go('n');
        if (ui_tool(u, R(x + 72, y, 36, 34), "chevron.down", false, stopped)) debug_go('s');
        if (ui_tool(u, R(x + 108, y, 36, 34), "chevron.up", false, stopped)) debug_go('o');
        if (ui_tool(u, R(x + 144, y, 36, 34), "stop", false, true)) stop_program();
    } else {
        x -= 36 * 3;
        ui_capsule(u, R(x, y, 36 * 3, 34));
        if (ui_tool(u, R(x, y, 36, 34), "hammer", false, state != BUILDING)) build(IDLE);
        if (ui_tool(u, R(x + 36, y, 36, 34), "bug", false, state == IDLE)) build(DEBUGGING);
        if (ui_tool(u, R(x + 72, y, 36, 34), state == RUNNING ? "stop" : "play", false, state != BUILDING)) { if (state == RUNNING) stop_program(); else build(RUNNING); }
    }
    x -= 46;
    ui_capsule(u, R(x, y, 34, 34));
    if (ui_tool(u, R(x, y, 34, 34), "search", c && c->finding, c != NULL)) { if (c->finding) c->finding = false; else { code_find_selection(c); ui_focus(u, c->find); ui_select(0, (int)strlen(c->find)); } u->again = true; }
    if (now_ >= 0 && now_ < nfiles) {
        char s[PATH_MAX];
        size_t n = strlen(proj.dir);
        strlcpy(s, !strncmp(files[now_].path, proj.dir, n) ? files[now_].path + n + 1 : files[now_].path, sizeof s);
        g_text_fit(&u->c, F_TITLE, R(LEFT + 12, 8, x - LEFT - 24, 24), path_base(s), u->focused ? T.text : T.muted, -1);
        g_text_fit(&u->c, F_SMALL, R(LEFT + 12, 29, x - LEFT - 24, 18), c && code_dirty(c) ? "Edited" : s, T.muted, -1);
    }
}
static void find_bar(struct ui *u, struct code *c, int y) {
    char s[40] = "";
    int x = LEFT;
    g_fill(&u->c, R(x - 8, y, u->w - x + 8, 44), T.bg);
    if (u->focus == (u64)c->find && u->key == KEY_ESC) { c->finding = false; u->focus = (u64)c; u->key = 0; u->again = true; return; }
    int r = ui_search(u, R(x + 6, y + 3, 220, 32), c->find, sizeof c->find, "Find in this file");
    if (r == 1) code_find(c, 0);
    if (r == 2) code_find(c, u->mods & MOD_SHIFT ? -1 : 1);
    ui_capsule(u, R(x + 234, y + 3, 68, 32));
    if (ui_tool(u, R(x + 234, y + 3, 34, 32), "chevron.up", false, c->nhit > 0)) code_find(c, -1);
    if (ui_tool(u, R(x + 268, y + 3, 34, 32), "chevron.down", false, c->nhit > 0)) code_find(c, 1);
    code_look(c);
    if (*c->find) snprintf(s, sizeof s, c->nhit ? "%d found" : "Not found", c->nhit);
    g_text_fit(&u->c, F_SMALL, R(x + 312, y + 3, 100, 32), s, T.muted, -1);
    if (ui_button(u, R(u->w - 68, y + 4, 54, 30), "Done")) c->finding = false;
}
static void notes_panel(struct ui *u, struct rect v) {
    struct rect old = u->c.clip;
    u->c.clip = r_and(old, v);
    for (int i = MAX(note_off / 26 - 1, 0); i < nnotes; i++) {
        struct note *n = &notes[i];
        struct rect r = R(v.x + 8, v.y + 2 + i * 26 - note_off, v.w - 24, 26);
        char s[80] = "";
        if (r.y > v.y + v.h) break;
        if (ui_hover(u, r_and(r, v))) { g_round(&u->c, r, 7, T.hover); if (n->line) u->cursor = CUR_HAND; }
        symbol(u, n->kind == NOTE_ERROR ? "xmark" : n->kind == NOTE_WARNING ? "warning" : n->kind == NOTE_FOUND ? "search" : "info", R(r.x + 6, r.y, 20, 26), 14, n->kind == NOTE_ERROR ? T.danger : n->kind == NOTE_WARNING ? 0xFFE0A100 : T.muted);
        if (n->line) snprintf(s, sizeof s, "%s:%d", path_base(n->file), n->line);
        int w = MIN(text_w(F_SMALL, s) + 10, 200);
        g_text_fit(&u->c, n->kind == NOTE_FOUND ? F_MONO : F_UI, R(r.x + 32, r.y, r.w - 40 - w, 26), n->text, T.text, -1);
        g_text_fit(&u->c, F_SMALL, R(r.x + r.w - w - 4, r.y, w, 26), s, T.muted, 1);
        if (n->line && ui_click(u, r_and(r, v))) { open_file(n->file, n->line); if (shown() && n->kind <= NOTE_WARNING && n->col > 1) { struct code *c = shown(); code_place(c, MIN(code_line_start(c, c->cur) + n->col - 1, c->len)); } u->focus = (u64)shown(); u->again = true; }
    }
    if (!nnotes) g_text_fit(&u->c, F_UI, R(v.x, v.y + v.h / 2 - 14, v.w, 24), "No problems", T.muted, 0);
    u->c.clip = old;
    ui_scroll(u, v, nnotes * 26 + 8, &note_off);
}
static void output_panel(struct ui *u, struct rect v) {
    static int seen;
    bool can = state == RUNNING || state == DEBUGGING;
    struct rect old = u->c.clip;
    int lh = 18, lines = 1, y;
    if (can) v.h -= 38;
    for (int i = 0; i < nout; i++) lines += out[i] == '\n';
    if (seen != nout) { seen = nout; out_off = 1 << 30; }
    ui_scroll(u, v, lines * lh + 12, &out_off);
    u->c.clip = r_and(old, v);
    y = v.y + 6 - out_off;
    for (const char *s = nout ? out : ""; *s; y += lh) {
        size_t n = strcspn(s, "\n");
        char l[400];
        strlcpy(l, s, MIN(sizeof l, n + 1));
        if (y > v.y - lh && y < v.y + v.h) g_text(&u->c, F_MONO, v.x + 16, y, l, T.text);
        s += n + (s[n] == '\n');
    }
    if (!nout) g_text_fit(&u->c, F_UI, R(v.x, v.y + v.h / 2 - 14, v.w, 24), "What the program prints appears here", T.muted, 0);
    u->c.clip = old;
    if (can && ui_field(u, R(v.x + 12, v.y + v.h + 4, v.w - 24, 28), input, sizeof input, "Type something for the program") == 2) { send_input(input); *input = 0; }
}
static u64 opened[64];
static int nopened;
static bool is_open(u64 id) { for (int i = 0; i < nopened; i++) if (opened[i] == id) return true; return false; }
static void turn(u64 id) { for (int i = 0; i < nopened; i++) if (opened[i] == id) { opened[i] = opened[--nopened]; return; } if (nopened < (int)ARRAY_LEN(opened)) opened[nopened++] = id; }
static int variable(struct ui *u, struct rect v, int y, const struct dbg_value *d, int depth, u64 above, int unwatch) { /* -> y below */
    u64 id = above * 31 + 7;
    for (const char *s = d->name; *s; s++) id = id * 131 + (u8)*s;
    struct rect r = R(v.x + 4, y, v.w - 20, 23), in = r_and(r, v);
    int x = r.x + 6 + depth * 16, nw = MAX(130 - depth * 16, 60);
    bool open = d->parts && is_open(id);
    if (y > v.y - 23 && y < v.y + v.h) {
        if (ui_hover(u, in)) g_round(&u->c, r, 6, T.hover);
        if (d->parts) symbol(u, open ? "chevron.down" : "chevron.right", R(x, y, 14, 23), 9, T.muted);
        g_text_fit(&u->c, F_MONO, R(x + 18, y, nw, 23), d->name, T.text, -1);
        g_text_fit(&u->c, F_MONO, R(x + 24 + nw, y, MAX(r.x + r.w - x - nw - 150, 20), 23), d->text, d->type[0] ? T.text : T.danger, -1);
        g_text_fit(&u->c, F_SMALL, R(r.x + r.w - 118, y, 112, 23), d->type, T.faint, 1);
        if (unwatch >= 0 && ui_hover(u, in) && ui_tool(u, R(r.x + r.w - 24, y, 22, 23), "xmark", false, true)) { memmove(watches[unwatch], watches[unwatch + 1], sizeof *watches * (size_t)(--nwatches - unwatch)); u->again = true; return y + 23; }
        if (u->dbl && u->pressed && r_has(in, u->mx, u->my) && d->addr && !d->parts) { changing = *d; strlcpy(question, d->text, sizeof question); question[strcspn(question, " ")] = 0; dlg = D_VALUE; }
        else if (d->parts && ui_click(u, in)) { turn(id); u->again = true; }
    }
    y += 23;
    if (open && depth < 12) {
        struct dbg_value *p = malloc(sizeof *p * 100);
        int n = p ? dbg_parts(dbg, d, p, 0, 100) : 0;
        for (int i = 0; i < n; i++) y = variable(u, v, y, &p[i], depth + 1, id, -1);
        free(p);
    }
    return y;
}
static void debug_panel(struct ui *u, struct rect v) {
    static struct dbg_value l[100];
    struct rect a = R(v.x, v.y, MIN(230, v.w / 3), v.h), b = R(a.x + a.w, v.y, v.w - a.w, v.h - 38), old = u->c.clip;
    bool stopped = dbg && dbg_state(dbg) == DS_STOPPED;
    if (!stopped) { g_text_fit(&u->c, F_UI, R(v.x, v.y + v.h / 2 - 14, v.w, 24), dbg ? "The program is running. A breakpoint or Pause stops it" : "Click beside a line to set a breakpoint, then start the debugger", T.muted, 0); return; }
    g_fill(&u->c, R(a.x + a.w - 1, v.y + 4, 1, v.h - 12), T.line);
    u->c.clip = r_and(old, a);
    for (int i = 0; i < nframes; i++) {
        struct rect r = R(a.x + 8, a.y + 2 + i * 36 - stack_off, a.w - 24, 34);
        char s[NAME_MAX + 16] = "System library";
        if (r.y > a.y + a.h) break;
        if (i == frame_) g_round(&u->c, r, 8, T.fill); else if (ui_hover(u, r_and(r, a))) g_round(&u->c, r, 8, T.hover);
        if (frames[i].line) snprintf(s, sizeof s, "%s:%d", path_base(frames[i].file), frames[i].line);
        g_text_fit(&u->c, F_MED, R(r.x + 8, r.y + 1, r.w - 12, 18), frames[i].func, frames[i].own ? T.text : T.muted, -1);
        g_text_fit(&u->c, F_SMALL, R(r.x + 8, r.y + 17, r.w - 12, 16), s, T.muted, -1);
        if (ui_click(u, r_and(r, a))) { choose_frame(i); u->again = true; }
    }
    u->c.clip = r_and(old, b);
    int y = b.y + 2 - var_off, top = y;
    if (frame_ < nframes) {
        struct dbg_value w;
        for (int i = 0; i < nwatches; i++) { bool ok = dbg_eval(dbg, &frames[frame_], watches[i], &w); strlcpy(w.name, watches[i], sizeof w.name); if (!ok) w.type[0] = 0; y = variable(u, b, y, &w, 0, 1, i); }
        int n = dbg_locals(dbg, &frames[frame_], l, ARRAY_LEN(l));
        for (int i = 0; i < n; i++) y = variable(u, b, y, &l[i], 0, 2, -1);
    }
    u->c.clip = old;
    ui_scroll(u, a, nframes * 36 + 6, &stack_off);
    ui_scroll(u, b, y - top + 6, &var_off);
    if (ui_field(u, R(b.x + 8, v.y + v.h - 34, b.w - 20, 28), watch_, sizeof watch_, "Watch: a variable, a.b, a->b, a[i], *a") == 2 && *watch_ && nwatches < (int)ARRAY_LEN(watches)) { strlcpy(watches[nwatches++], watch_, sizeof *watches); *watch_ = 0; u->again = true; }
}
static void lower(struct ui *u, struct rect r) {
    static const char *const names[] = {"Output", "Debugger"};
    const char *l[3] = {notes_title, names[0], names[1]};
    static bool drag;
    int sel = panel - 1;
    g_fill(&u->c, R(r.x - 8, r.y, r.w + 8, r.h), T.bg);
    g_fill(&u->c, R(r.x, r.y, r.w - 8, 1), T.line);
    struct rect edge = R(r.x, r.y - 4, r.w, 8);
    if (ui_hover(u, edge) || drag) u->cursor = CUR_V;
    if (ui_hover(u, edge) && u->pressed) { drag = true; u->active = 77; }
    if (!u->down) drag = false;
    if (drag) panel_h = CLAMP(u->h - FOOT - u->my, 130, MAX(130, u->h - 260));
    if (ui_segmented(u, R(r.x + 10, r.y + 8, 300, 26), l, 3, &sel)) panel = sel + 1;
    if (ui_tool(u, R(r.x + r.w - 38, r.y + 8, 26, 26), "xmark", false, true)) { panel = PANEL_NONE; return; }
    struct rect in = R(r.x, r.y + 40, r.w, r.h - 40);
    if (panel == PANEL_NOTES) notes_panel(u, in); else if (panel == PANEL_OUTPUT) output_panel(u, in); else debug_panel(u, in);
}

/* ---- menus and questions ---- */
static void look_up(struct code *c) { /* the word at the cursor in the headers of the system */
    char w[64];
    int a = c->cur, b = c->cur;
    while (a > 0 && (isalnum(c->t[a - 1]) || c->t[a - 1] == '_')) a--;
    while (b < c->len && (isalnum(c->t[b]) || c->t[b] == '_')) b++;
    if (a == b || b - a >= (int)sizeof w) return;
    memcpy(w, c->t + a, (size_t)(b - a)); w[b - a] = 0;
    search("/sys/sdk/include", w, true);
}
static bool on_close(void) { if (!unsaved()) { stop_program(); return true; } closing = true; dlg = D_UNSAVED; return false; }
static void menus(struct ui *u) {
    struct code *c = have ? shown() : NULL;
    bool stopped = dbg && dbg_state(dbg) == DS_STOPPED;
    int on = have ? 0 : CMD_OFF, text = c ? 0 : CMD_OFF, step = stopped ? 0 : CMD_OFF;
    ui_menu(u, "File");
    if (ui_command(u, "New File…", "Ctrl+N", on)) { dlg = D_FILE; question[0] = 0; }
    if (ui_command(u, "Open Project…", "Ctrl+O", 0)) dlg = D_OPEN;
    if (ui_command(u, "Close Project", NULL, on)) { if (unsaved()) dlg = D_UNSAVED; else { close_project(); app_title("Studio"); u->again = true; return; } }
    ui_separator(u);
    if (ui_command(u, "Save All", "Ctrl+S", on)) { save_all(); list_files(); }
    if (ui_command(u, "Show in Finder", NULL, on)) spawn_simple("/apps/files", proj.dir);
    if (ui_command(u, "Close Window", "Ctrl+W", 0) && on_close()) app_quit();
    ui_menu(u, "Edit");
    if (ui_command(u, "Undo", "Ctrl+Z", c && c->unpos ? 0 : CMD_OFF)) code_undo(c);
    if (ui_command(u, "Redo", "Ctrl+Shift+Z", c && c->unpos < c->nun ? 0 : CMD_OFF)) code_redo(c);
    ui_separator(u);
    ui_edit_commands(u);
    ui_separator(u);
    if (ui_command(u, "Find…", "Ctrl+F", text)) { code_find_selection(c); ui_focus(u, c->find); ui_select(0, (int)strlen(c->find)); }
    if (ui_command(u, "Find Next", "F3", c && *c->find ? 0 : CMD_OFF)) code_find(c, 1);
    if (ui_command(u, "Find in Project…", "Ctrl+Shift+F", on)) { dlg = D_SEARCH; question[0] = 0; }
    if (ui_command(u, "Go to Line…", "Ctrl+L", text)) { dlg = D_LINE; question[0] = 0; }
    ui_menu(u, "Program");
    if (ui_command(u, "Build", "Ctrl+B", have && state != BUILDING ? 0 : CMD_OFF)) build(IDLE);
    if (ui_command(u, "Run", "Ctrl+R", have && state != BUILDING ? 0 : CMD_OFF)) build(RUNNING);
    if (ui_command(u, "Stop", "Ctrl+Shift+R", state == RUNNING || state == DEBUGGING ? 0 : CMD_OFF)) stop_program();
    ui_separator(u);
    if (ui_command(u, "Make a Package", NULL, have && state == IDLE ? 0 : CMD_OFF)) {
        char n[96], to[PATH_MAX], d[PATH_MAX];
        const char *why = NULL;
        struct stat st;
        if (stat(proj.app.exec, &st)) strlcpy(failure, "Build the program first.", sizeof failure);
        else {
            snprintf(n, sizeof n, "%s-%s.xvapp", proj.app.id, proj.app.version);
            strlcpy(d, proj.dir, sizeof d);
            char *s = strrchr(d, '/');
            if (s) s[s == d] = 0;
            path_join(to, sizeof to, d, n);
            int e = xapp_build(proj.dir, to, &why);
            if (e) snprintf(failure, sizeof failure, "%s", why ? why : error_text(e)); else { snprintf(status, sizeof status, "%s lies beside the project", n); spawn_simple("/apps/files", d); }
        }
    }
    ui_menu(u, "Debug");
    if (ui_command(u, "Start the Debugger", "Ctrl+D", have && state == IDLE ? 0 : CMD_OFF)) build(DEBUGGING);
    if (stopped || !dbg) { if (ui_command(u, "Continue", "F5", step)) debug_go('c'); } else if (ui_command(u, "Pause", "F5", 0)) debug_go('p');
    if (ui_command(u, "Next Line", "F6", step)) debug_go('n');
    if (ui_command(u, "Into the Function", "F7", step)) debug_go('s');
    if (ui_command(u, "Out of the Function", "F8", step)) debug_go('o');
    ui_separator(u);
    if (ui_command(u, "Breakpoint in This Line", "F9", text)) toggle_break(files[now_].path, code_line(c, c->cur));
    if (ui_command(u, "Remove All Breakpoints", NULL, nbrks ? 0 : CMD_OFF)) while (nbrks) { int k = nbrks; toggle_break(brks[0].file, brks[0].line); if (k == nbrks) break; }
    ui_menu(u, "View");
    if (ui_command(u, "Problems", "Ctrl+1", panel == PANEL_NOTES ? CMD_ON : on)) panel = panel == PANEL_NOTES ? 0 : PANEL_NOTES;
    if (ui_command(u, "Output", "Ctrl+2", panel == PANEL_OUTPUT ? CMD_ON : on)) panel = panel == PANEL_OUTPUT ? 0 : PANEL_OUTPUT;
    if (ui_command(u, "Debugger", "Ctrl+3", panel == PANEL_DEBUG ? CMD_ON : on)) panel = panel == PANEL_DEBUG ? 0 : PANEL_DEBUG;
    ui_separator(u);
    if (ui_command(u, "Look Up in the Headers", "F1", text)) look_up(c);
    if (ui_command(u, "Guide for Developers", NULL, 0)) spawn_simple("/apps/browser", "/sys/help/developers.html");
    if (ui_popup(u, "text")) {
        ui_edit_commands(u);
        ui_separator(u);
        if (ui_command(u, "Look Up in the Headers", NULL, text)) look_up(c);
        if (ui_command(u, "Breakpoint in This Line", NULL, text)) toggle_break(files[now_].path, code_line(c, c->cur));
        ui_popup_end(u);
    }
}
static void questions(struct ui *u) {
    static const char *const ok[] = {"OK"}, *const save[] = {"Save", "Don't Save", "Cancel"}, *const create[] = {"Create", "Cancel"}, *const go[] = {"Go", "Cancel"}, *const find[] = {"Find", "Cancel"}, *const set[] = {"Change", "Cancel"};
    static char path[PATH_MAX];
    static int was;
    if (*failure && dlg != D_UNSAVED) dlg = D_FAILURE;
    bool first = dlg != was;
    int d = was = dlg, r;
    switch (d) {
    case D_FAILURE: if (ui_dialog(u, "studio", "That did not work", failure, ok, 1) >= 0) { dlg = D_NONE; *failure = 0; } break;
    case D_OPEN:
        if (first) { snprintf(path, sizeof path, "%s/", folder); struct stat st; if (stat(folder, &st)) strlcpy(path, "/home/", sizeof path); }
        if ((r = ui_filedialog(u, "Open the File app.conf of a Project", path, sizeof path, false)) < 0) break;
        dlg = D_NONE;
        if (r == 1) { char *s = strrchr(path, '/'); if (s && s != path) *s = 0; if (s && !strcmp(path_base(path), "src")) { s = strrchr(path, '/'); *s = 0; } const char *bad = unsaved() && !save_all() ? "there are changes that could not be saved" : open_project(path); if (bad) snprintf(failure, sizeof failure, "%s: %s.", path_base(path), bad); }
        break;
    case D_NEW: {
        const char *bad;
        if ((r = ui_prompt(u, "What is it called?", project_name, sizeof project_name, create, first)) < 0) break;
        dlg = D_NONE;
        if (r) break;
        bad = project_new(templates[template_].id, folder, project_name, path, sizeof path);
        if (!bad) bad = open_project(path);
        if (bad) strlcpy(failure, bad, sizeof failure);
        break;
    }
    case D_FILE:
        if ((r = ui_prompt(u, "Name of the new file, for example game.c", question, sizeof question, create, first)) < 0) break;
        dlg = D_NONE;
        if (!r && *question && !strchr(question, '/')) {
            struct stat st;
            char n[96], p[PATH_MAX];
            const char *text = "#include <gui.h>\n\n";
            size_t l = strlen(question);
            snprintf(n, sizeof n, strchr(question, '.') ? "src/%s" : "src/%s.c", question);
            if (l > 2 && !strcmp(question + l - 2, ".h")) text = "#pragma once\n\n";
            path_join(p, sizeof p, proj.dir, n);
            if (!stat(p, &st)) strlcpy(failure, "There is a file with this name already.", sizeof failure);
            else { int e = write_file(p, text, strlen(text)); if (e) strlcpy(failure, error_text(e), sizeof failure); else { list_files(); if (open_file(p, 0) >= 0) { code_place(shown(), shown()->len); u->focus = (u64)shown(); } } }
        }
        break;
    case D_UNSAVED:
        if ((r = ui_dialog(u, "studio", "Do you want to save the changes?", "They are lost if you don't save them.", save, 3)) < 0) break;
        dlg = D_NONE;
        if (r == 1 || (r == 0 && save_all())) { if (closing) { stop_program(); app_quit(); } else { close_project(); app_title("Studio"); } }
        closing = false;
        break;
    case D_LINE: if ((r = ui_prompt(u, "Go to line", question, 12, go, first)) < 0) break; dlg = D_NONE; if (!r && shown()) { code_goto(shown(), atoi(question)); u->focus = (u64)shown(); } break;
    case D_SEARCH: if ((r = ui_prompt(u, "Find in all files of the project", question, sizeof question, find, first)) < 0) break; dlg = D_NONE; if (!r && *question) search(NULL, question, false); break;
    case D_VALUE:
        if ((r = ui_prompt(u, changing.name, question, sizeof question, set, first)) < 0) break;
        dlg = D_NONE;
        if (!r && dbg && !dbg_assign(dbg, &changing, question)) strlcpy(failure, "This value does not fit.", sizeof failure);
        break;
    }
    if (dlg != was || *failure) u->again = true;
}

static void frame(struct ui *u) {
    menus(u);
    if (!have) { welcome(u); questions(u); return; }
    struct code *c = shown();
    int top = TOOL_H, low = panel ? MIN(panel_h, u->h - 220) : 0;
    if (c && !u->focus) u->focus = (u64)c;
    if (c && c->finding) top += 44;
    struct rect r = R(LEFT, top, u->w - LEFT, u->h - top - FOOT - low);
    if (c) {
        struct file *f = &files[now_];
        c->under = 0;
        int hit = ui_code(u, r, c);
        if (hit) toggle_break(f->path, hit);
        int l = code_line(c, c->cur);
        if (c->lines != f->lines) { int d = c->lines - f->lines, from = MIN(l, f->line); for (int i = 0; i < nbrks; i++) if (!strcmp(brks[i].file, f->path) && brks[i].line > from) brks[i].line += d; f->lines = c->lines; } /* they move with their lines */
        f->line = l;
        if (c->failed) { strlcpy(failure, error_text(c->failed), sizeof failure); c->failed = 0; }
        if (c->finding) find_bar(u, c, TOOL_H);
    }
    toolbar(u);
    if (panel) lower(u, R(LEFT, u->h - FOOT - low, u->w - LEFT, low));
    char s[64] = "";
    if (c) snprintf(s, sizeof s, "Line %d, Column %d", code_line(c, c->cur), code_column(c, code_line_start(c, c->cur), c->cur) + 1);
    ui_status(u, R(LEFT - 8, u->h - FOOT, u->w - LEFT + 8, FOOT), *status ? status : "Ready", s);
    sidebar(u);
    questions(u);
    if (state == DEBUGGING && dbg && dbg_state(dbg) == DS_RUNNING) u->moving = u->moving || false;
}
static void on_drop(const char *paths) { char p[PATH_MAX]; if (have && next_path(&paths, p, sizeof p)) open_file(p, 0); }
struct app app = {.title = "Studio", .icon = "studio", .w = 1080, .h = 720, .min_w = 760, .min_h = 480, .frame = frame, .tick = work_tick, .tick_ms = 40, .on_fd = work_input, .on_close = on_close, .on_drop = on_drop};
int main(int argc, char **argv) {
    int all = project_templates(templates, ARRAY_LEN(templates));
    while (ntemplates < all && !templates[ntemplates].example) ntemplates++;
    nexamples = all - ntemplates;
    app_prepare(&app);
    if (argc > 1) {
        char d[PATH_MAX];
        strlcpy(d, argv[1], sizeof d);
        char *s = strrchr(d, '/');
        if (s && !strcmp(s, "/app.conf")) *s = 0;
        const char *bad = open_project(d);
        if (bad) snprintf(failure, sizeof failure, "%s: %s.", path_base(d), bad);
    }
    return app_run(&app);
}
