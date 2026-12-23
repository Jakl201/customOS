/* @NAME@: what a real application needs: a list, a text field, a place for its files, menus, a question before something is deleted.
 * Every note is a file in the folder that belongs to the application alone: getenv("APP_DATA"). No permission is needed for that. */
#include <code.h>
#include <string.h>

#define SIDE 190
#define LEFT (SIDE + 2 * SIDE_INSET)
struct note { char file[NAME_MAX + 1], title[64]; i64 time; };
static struct note list[200];
static int n, shown = -1, off;
static struct code text;                                         /* the field: undo, search, wrapping, selection */
static bool asking;
static char folder[PATH_MAX], outside[PATH_MAX];                 /* outside: a file that was opened with this application */

static void path_of(int i, char *out) { path_join(out, PATH_MAX, folder, list[i].file); }
static void title_of(const char *s, char *out, size_t cap) {     /* the first line that is not empty */
    s += strspn(s, " \n\t");
    snprintf(out, cap, "%.*s", (int)MIN(strcspn(s, "\n"), 60), s);
    if (!*out) strlcpy(out, "Empty Note", cap);
}
static int newest_first(const void *a, const void *b) { const struct note *x = a, *y = b; return (x->time < y->time) - (x->time > y->time); }
static void read_list(void) {
    struct dirent *d;
    int k = dir_list(folder, &d, false);
    n = 0;
    for (int i = 0; i < k && n < (int)ARRAY_LEN(list); i++) {
        char p[PATH_MAX], *s, *e = strrchr(d[i].name, '.');
        if (!e || strcmp(e, ".note")) continue;
        strlcpy(list[n].file, d[i].name, sizeof list->file);
        list[n].time = d[i].mtime;
        path_of(n, p);
        s = (char *)read_file(p, NULL);
        title_of(s ? s : "", list[n++].title, sizeof list->title);
        free(s);
    }
    if (k > 0) free(d);
    sort(list, (size_t)n, sizeof *list, newest_first);
}
static void save(void) {
    char p[PATH_MAX];
    if (!code_dirty(&text) || (shown < 0 && !*outside)) return;
    if (*outside) strlcpy(p, outside, sizeof p); else path_of(shown, p);
    int e = write_file(p, text.t, (size_t)text.len);
    if (e) notify("@NAME@", error_text(e)); else code_saved(&text);
    if (shown >= 0) title_of(text.t, list[shown].title, sizeof list->title);
}
static void show(int i) {
    char p[PATH_MAX], *s = NULL;
    save();
    shown = i; *outside = 0;
    if (i >= 0) { path_of(i, p); s = (char *)read_file(p, NULL); }
    code_set(&text, s ? s : "", s ? (int)strlen(s) : 0);
    free(s);
}
static void create(void) {
    char p[PATH_MAX];
    save();
    snprintf(list[0].file, sizeof list->file, "%ld.note", time_now());
    unique_path(p, sizeof p, folder, list[0].file);
    write_file(p, "", 0);
    read_list();
    for (int i = 0; i < n; i++) if (!strcmp(list[i].file, path_base(p))) show(i);
}
static void remove_shown(void) {
    char p[PATH_MAX];
    path_of(shown, p);
    unlink(p);
    code_saved(&text);
    shown = -1;
    read_list();
    show(n ? 0 : -1);
}

static void frame(struct ui *u) {
    static const char *const buttons[] = {"Delete", "Cancel"};
    bool any = shown >= 0 || *outside;
    ui_menu(u, "File");
    if (ui_command(u, "New Note", "Ctrl+N", 0)) { create(); u->focus = (u64)&text; }
    if (ui_command(u, "Delete Note…", NULL, shown >= 0 ? 0 : CMD_OFF)) asking = true;
    ui_separator(u);
    if (ui_command(u, "Close Window", "Ctrl+W", 0)) { save(); app_quit(); }
    ui_edit_menu(u);

    if (any) ui_code(u, R(LEFT, TOOL_H, u->w - LEFT, u->h - TOOL_H), &text);
    else g_text_fit(&u->c, F_UI, R(LEFT, 0, u->w - LEFT, u->h), "Ctrl+N makes a note", T.muted, 0);
    ui_capsule(u, R(u->w - 88, 11, 74, 34));
    if (ui_tool(u, R(u->w - 86, 11, 36, 34), "trash", false, shown >= 0)) asking = true;
    if (ui_tool(u, R(u->w - 51, 11, 36, 34), "plus", false, true)) { create(); u->focus = (u64)&text; u->again = true; }
    if (*outside) g_text_fit(&u->c, F_TITLE, R(LEFT + 12, 11, u->w - LEFT - 120, 34), path_base(outside), T.text, -1);
    else if (shown >= 0) { char d[64]; date_label(d, sizeof d, list[shown].time); g_text_fit(&u->c, F_SMALL, R(LEFT + 12, 11, u->w - LEFT - 120, 34), d, T.muted, -1); }

    struct rect side = ui_sidebar(u, SIDE), old = u->c.clip;
    u->c.clip = r_and(old, side);
    for (int i = 0; i < n; i++) if (ui_side_item(u, R(side.x, side.y + i * 30 - off, side.w, 29), "doc.text", list[i].title, i == shown)) { show(i); u->again = true; }
    u->c.clip = old;
    ui_scroll(u, side, n * 30, &off);

    if (asking) {
        int b = ui_dialog(u, "app:@ID@", "Delete this note?", "This cannot be undone.", buttons, 2);
        if (b >= 0) { asking = false; if (!b) remove_shown(); u->again = true; }
    }
}
static void tick(void) { save(); }                                /* nobody has to think of saving */
static bool on_close(void) { save(); return true; }

int main(int argc, char **argv) {
    static struct app a = {.title = "@NAME@", .icon = "app:@ID@", .w = 720, .h = 460, .min_w = 460, .min_h = 260, .frame = frame, .tick = tick, .tick_ms = 2000, .on_close = on_close};
    const char *data = getenv("APP_DATA");
    strlcpy(folder, data ? data : "/tmp", sizeof folder);
    code_new(&text);
    text.numbers = false;
    app_prepare(&a);
    read_list();
    if (argc > 1) {
        char *s = (char *)read_file(argv[1], NULL);
        code_set(&text, s ? s : "", s ? (int)strlen(s) : 0);
        strlcpy(outside, argv[1], sizeof outside);
        free(s);
    } else show(n ? 0 : -1);
    return app_run(&a);
}
