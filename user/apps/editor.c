/* Text Editor: opens and saves files; the text itself is a field of the library, see code.h. */
#include <code.h>

#define FOOT 30
static struct code doc;
static int dlg;
static char path[PATH_MAX], label[NAME_MAX + 1], msg[PATH_MAX + 64];
static bool closing;
enum { D_NONE, D_OPEN, D_SAVE, D_UNSAVED, D_ERROR, D_REVERT, D_LINE };

static void set_title(void) { strlcpy(label, *path ? path_base(path) : "Untitled", sizeof label); app_title(label); }
static bool fail(const char *name, const char *what, const char *why) { snprintf(msg, sizeof msg, *name ? "“%s” %s %s" : "%s%s %s", name, what, why); dlg = D_ERROR; return false; }

/* ---- files ---- */
#define NOT_OPENED "could not be opened."
static bool load(const char *p) {
    size_t n, w = 0;
    struct stat st;
    int e = stat(p, &st);
    char *f = NULL;
    if (e != -ENOENT) { /* a new name is created when it is saved */
        if (e || st.type != FT_FILE || st.size > 64u << 20) return fail(path_base(p), NOT_OPENED, e ? error_text(e) : st.type != FT_FILE ? error_text(EISDIR) : error_text(EFBIG));
        if (!(f = (char *)read_file(p, &n))) return fail(path_base(p), NOT_OPENED, "It could not be read.");
        for (size_t i = 0; i < n; i++) { if (!f[i]) { free(f); return fail(path_base(p), NOT_OPENED, "It is not a text file."); } if (f[i] != '\r') f[w++] = f[i]; }
    }
    strlcpy(path, p, sizeof path);
    code_lang(&doc, path);
    code_set(&doc, f ? f : "", (int)w);
    free(f);
    set_title();
    return true;
}
static bool save(void) {
    if (!*path) { dlg = D_SAVE; return false; }
    int e = write_file(path, doc.t, (size_t)doc.len);
    if (e) return fail(path_base(path), "could not be saved.", error_text(e));
    code_saved(&doc);
    set_title();
    return true;
}
static void open_file(const char *p) { if (!doc.len && !*path && !code_dirty(&doc)) load(p); else spawn_simple("/apps/editor", p); }
static void on_drop(const char *paths) { char p[PATH_MAX]; while (next_path(&paths, p, sizeof p)) open_file(p); }
static bool on_close(void) { if (!code_dirty(&doc)) return true; closing = true; dlg = D_UNSAVED; return false; }

/* ---- window ---- */
static void store_view(void) { char v[8]; snprintf(v, sizeof v, "%d%d%d%c", doc.numbers, doc.wrap, doc.colours, 'a' + doc.cell); config_set("editor", v); }
static void view_commands(struct ui *u) {
    int was = doc.cell;
    if (ui_command(u, "Bigger Text", "Ctrl++", doc.cell < 16 ? 0 : CMD_OFF)) doc.cell++;
    if (ui_command(u, "Smaller Text", "Ctrl+-", doc.cell > 6 ? 0 : CMD_OFF)) doc.cell--;
    if (ui_command(u, "Default Size", "Ctrl+0", 0)) doc.cell = 8;
    if (was != doc.cell) { doc.follow = CODE_SHOW; store_view(); }
    ui_separator(u);
    if (ui_command(u, "Line Numbers", NULL, doc.numbers ? CMD_ON : 0)) { doc.numbers = !doc.numbers; store_view(); }
    if (ui_command(u, "Wrap Lines", NULL, doc.wrap ? CMD_ON : 0)) { doc.wrap = !doc.wrap; doc.offx = 0; doc.follow = CODE_SHOW; store_view(); }
    if (ui_command(u, "Syntax Colours", NULL, doc.colours ? CMD_ON : 0)) { doc.colours = !doc.colours; code_index(&doc); store_view(); }
}
static void menus(struct ui *u) {
    ui_menu(u, "File");
    if (ui_command(u, "New Window", "Ctrl+N", 0)) spawn_simple("/apps/editor", NULL);
    if (ui_command(u, "Open…", "Ctrl+O", 0)) dlg = D_OPEN;
    ui_separator(u);
    if (ui_command(u, "Save", "Ctrl+S", 0)) save();
    if (ui_command(u, "Save As…", "Ctrl+Shift+S", 0)) dlg = D_SAVE;
    if (ui_command(u, "Revert to Saved", NULL, *path && code_dirty(&doc) ? 0 : CMD_OFF)) dlg = D_REVERT;
    ui_separator(u);
    if (ui_command(u, "Show in Finder", NULL, *path ? 0 : CMD_OFF)) { char d[PATH_MAX]; strlcpy(d, path, sizeof d); char *s = strrchr(d, '/'); if (s) s[s == d] = 0; spawn_simple("/apps/files", d); }
    if (ui_command(u, "Close Window", "Ctrl+W", 0) && on_close()) app_quit();
    ui_menu(u, "Edit");
    if (ui_command(u, "Undo", "Ctrl+Z", doc.unpos ? 0 : CMD_OFF)) code_undo(&doc);
    if (ui_command(u, "Redo", "Ctrl+Shift+Z", doc.unpos < doc.nun ? 0 : CMD_OFF) || (u->key && key_matches("Ctrl+Y", u->key, u->ch, u->mods))) { code_redo(&doc); u->key = u->ch = 0; }
    ui_separator(u);
    ui_edit_commands(u);
    ui_separator(u);
    if (ui_command(u, "Find and Replace…", "Ctrl+F", 0)) { code_find_selection(&doc); ui_focus(u, doc.find); ui_select(0, (int)strlen(doc.find)); }
    if (ui_command(u, "Find Next", "F3", *doc.find ? 0 : CMD_OFF)) code_find(&doc, 1);
    if (ui_command(u, "Find Previous", "Shift+F3", *doc.find ? 0 : CMD_OFF)) code_find(&doc, -1);
    ui_menu(u, "View");
    view_commands(u);
    ui_menu(u, "Go");
    if (ui_command(u, "Go to Line…", "Ctrl+L", 0)) dlg = D_LINE;
    if (ui_command(u, "Beginning of Document", "Ctrl+Home", 0)) code_place(&doc, 0);
    if (ui_command(u, "End of Document", "Ctrl+End", 0)) code_place(&doc, doc.len);
    if (ui_popup(u, "text")) {
        if (ui_command(u, "Undo", NULL, doc.unpos ? 0 : CMD_OFF)) code_undo(&doc);
        ui_separator(u);
        ui_edit_commands(u);
        ui_popup_end(u);
    }
    if (ui_popup(u, "view")) { view_commands(u); ui_popup_end(u); }
}
static void find_bar(struct ui *u) {
    int y = TOOL_H, n = (int)strlen(doc.find);
    char s[40];
    g_fill(&u->c, R(0, y, u->w, 44), T.bg);
    g_fill(&u->c, R(8, y + 43, u->w - 16, 1), T.line);
    if ((u->focus == (u64)doc.find || u->focus == (u64)doc.repl) && u->key == KEY_ESC) { doc.finding = false; u->focus = (u64)&doc; u->key = 0; u->again = true; return; }
    int r = ui_search(u, R(14, y + 3, 220, 32), doc.find, sizeof doc.find, "Find");
    if (r == 1) code_find(&doc, 0);
    if (r == 2) code_find(&doc, u->mods & MOD_SHIFT ? -1 : 1);
    ui_capsule(u, R(242, y + 3, 68, 32));
    if (ui_tool(u, R(242, y + 3, 34, 32), "chevron.up", false, doc.nhit > 0)) code_find(&doc, -1);
    if (ui_tool(u, R(276, y + 3, 34, 32), "chevron.down", false, doc.nhit > 0)) code_find(&doc, 1);
    code_look(&doc);
    if (!n) s[0] = 0; else if (!doc.nhit) strlcpy(s, "Not found", sizeof s); else if (code_on_hit(&doc)) snprintf(s, sizeof s, "%d of %d", code_hit(&doc, MIN(doc.cur, doc.anchor)) + 1, doc.nhit); else snprintf(s, sizeof s, "%d found", doc.nhit);
    g_text_fit(&u->c, F_SMALL, R(318, y + 3, 78, 32), s, T.muted, -1);
    if (u->w >= 740) {
        if (ui_field(u, R(398, y + 4, 146, 30), doc.repl, sizeof doc.repl, "Replace with") == 2) code_replace_one(&doc);
        if (ui_button2(u, R(552, y + 4, 76, 30), "Replace", BTN_NORMAL, doc.nhit > 0)) code_replace_one(&doc);
        if (ui_button2(u, R(634, y + 4, 44, 30), "All", BTN_NORMAL, doc.nhit > 0)) { char done[40]; snprintf(done, sizeof done, "%d replaced", code_replace_all(&doc)); notify(label, done); }
    }
    if (ui_button(u, R(u->w - 68, y + 4, 54, 30), "Done")) doc.finding = false;
}
static void dialogs(struct ui *u) {
    static const char *const ok[] = {"OK"}, *const ask[] = {"Save", "Don't Save", "Cancel"}, *const rev[] = {"Revert", "Cancel"}, *const go[] = {"Go", "Cancel"};
    static char fp[PATH_MAX], q[PATH_MAX + 80];
    static int was;
    bool first = dlg != was;
    if (first) strlcpy(fp, *path ? path : dlg == D_SAVE ? "/home/Documents/Untitled.txt" : "/home/Documents/", sizeof fp);
    was = dlg;
    int d = dlg, r;
    switch (d) {
    case D_ERROR: if (ui_dialog(u, "editor", "That did not work", msg, ok, 1) >= 0) dlg = D_NONE; break;
    case D_UNSAVED:
        snprintf(q, sizeof q, "Do you want to save the changes to “%s”?", label);
        if ((r = ui_dialog(u, "editor", q, "They are lost if you don't save them.", ask, 3)) < 0) break;
        dlg = D_NONE;
        if (r == 1 || (r == 0 && save())) app_quit();
        if (r == 2) closing = false;
        break;
    case D_REVERT:
        if ((r = ui_dialog(u, "editor", "Go back to the saved version?", "All changes since you saved the document last are lost.", rev, 2)) < 0) break;
        dlg = D_NONE;
        if (!r) { strlcpy(fp, path, sizeof fp); load(fp); }
        break;
    case D_OPEN: if ((r = ui_filedialog(u, "Open", fp, sizeof fp, false)) >= 0) dlg = D_NONE; if (r == 1) open_file(fp); break;
    case D_SAVE:
        if ((r = ui_filedialog(u, "Save As", fp, sizeof fp, true)) < 0) break;
        dlg = D_NONE;
        if (r == 1) { strlcpy(path, fp, sizeof path); code_lang(&doc, path); code_index(&doc); if (save() && closing) app_quit(); }
        closing = false;
        break;
    case D_LINE:
        if (first) fp[0] = 0;
        if ((r = ui_prompt(u, "Go to line", fp, 12, go, first)) < 0) break;
        dlg = D_NONE;
        if (!r) code_goto(&doc, atoi(fp));
        break;
    }
    if (dlg != was) u->again = true;
}
static void frame(struct ui *u) {
    if (!u->focus) u->focus = (u64)&doc;
    menus(u);
    int top = TOOL_H + (doc.finding ? 44 : 0);
    doc.under = top;
    ui_code(u, R(0, top, u->w, u->h - top - FOOT), &doc);
    if (doc.failed) { fail("", "The change was not made.", error_text(doc.failed)); doc.failed = 0; }

    int r = u->w - 12 - 34, y = 11;
    if (doc.finding) g_fill(&u->c, R(0, 0, u->w, TOOL_H), T.bg);
    ui_header(u, r - 134, label, code_dirty(&doc) ? "Edited" : NULL);
    if (doc.finding) find_bar(u);
    ui_capsule(u, R(r, y, 34, 34));
    if (ui_tool(u, R(r, y, 34, 34), "search", doc.finding, true)) { if (doc.finding) doc.finding = false; else { code_find_selection(&doc); ui_focus(u, doc.find); ui_select(0, (int)strlen(doc.find)); } u->again = true; }
    r -= 44;
    ui_capsule(u, R(r, y, 34, 34));
    if (ui_tool(u, R(r, y, 34, 34), "textsize", false, true)) ui_popup_open(u, "view");
    r -= 82;
    ui_capsule(u, R(r, y, 72, 34));
    if (ui_tool(u, R(r, y, 36, 34), "undo", false, doc.unpos > 0)) { code_undo(&doc); u->again = true; }
    if (ui_tool(u, R(r + 36, y, 36, 34), "redo", false, doc.unpos < doc.nun)) { code_redo(&doc); u->again = true; }

    char s[96];
    if (doc.cur != doc.anchor) { int k = 0; for (int i = MIN(doc.cur, doc.anchor); i < MAX(doc.cur, doc.anchor); i = code_next(&doc, i)) k++; snprintf(s, sizeof s, "%d characters selected", k); }
    else snprintf(s, sizeof s, "Line %d, Column %d", code_line(&doc, doc.cur), code_column(&doc, code_line_start(&doc, doc.cur), doc.cur) + 1);
    ui_status(u, R(0, u->h - FOOT, u->w, FOOT), *path ? path : "Not saved yet", s);
    if (ui_click(u, R(u->w - text_w(F_SMALL, s) - 24, u->h - FOOT, 200, FOOT))) dlg = D_LINE;
    dialogs(u);
}

/* ---- widget: a note ---- */
#define NOTE "/home/Documents/Note.txt"
static char note[1024];
static void note_tick(void) {
    static i64 seen = -1;
    struct stat st = {0};
    if (stat(NOTE, &st)) st.mtime = 0;
    if (st.mtime == seen) return;
    seen = st.mtime;
    char *s = st.mtime ? (char *)read_file(NOTE, NULL) : NULL;
    strlcpy(note, s ? s : "", sizeof note);
    free(s);
    app_redraw();
}
static void note_widget(struct ui *u) {
    note_tick();
    widget_ground(u, 0xF0FFE27A);
    g_text_fit(&u->c, F_BOLD, R(16, 12, u->w - 32, 20), "Note", 0xFF6B5200, -1);
    struct rect r = R(16, 34, u->w - 32, u->h - 48), old = u->c.clip;
    u->c.clip = r_and(old, r);
    ui_text(u, F_UI, r, *note ? note : "Click to write something down.", *note ? 0xFF2A2415 : 0xFF8A7430, true);
    u->c.clip = old;
    if (!ui_click(u, R(0, 0, u->w, u->h))) return;
    struct stat st;
    if (stat(NOTE, &st)) { mkdir("/home/Documents"); write_file(NOTE, "", 0); }
    widget_open(NOTE);
}

int main(int argc, char **argv) {
    static const struct widget widgets[] = {{"note", note_widget, note_tick, 1000}};
    int shown = widget_run(widgets, 1, argc, argv);
    if (shown >= 0) return shown;
    static struct app a = {.title = "Untitled", .icon = "editor", .w = 780, .h = 560, .min_w = 500, .min_h = 260, .frame = frame, .on_close = on_close, .on_drop = on_drop};
    char v[8];
    code_new(&doc);
    if (config_get("editor", v, sizeof v) && strlen(v) == 4) { doc.numbers = v[0] == '1'; doc.wrap = v[1] == '1'; doc.colours = v[2] == '1'; doc.cell = CLAMP(v[3] - 'a', 6, 16); }
    app_prepare(&a);
    set_title();
    if (argc > 1) load(argv[1]);
    return app_run(&a);
}
