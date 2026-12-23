/* @NAME@: counts what you have done today. The window changes the number, the widget on the desktop shows it. */
#include <gui.h>

#define GOAL 8
static int done;

/* The folder APP_DATA belongs to this application alone; window and widget are two programs that meet there. */
static const char *file(void) { static char p[PATH_MAX]; const char *d = getenv("APP_DATA"); path_join(p, sizeof p, d ? d : "/tmp", "done"); return p; }
static void load(void) {
    char *s = (char *)read_file(file(), NULL);
    int n = s ? atoi(s) : 0;
    free(s);
    if (n != done) { done = n; app_redraw(); }
}
static void store(void) { char s[16]; int n = snprintf(s, sizeof s, "%d\n", done); write_file(file(), s, (size_t)n); }

static void ring(struct canvas *c, float x, float y, float r) {
    struct paint back = solid(T.fill), front = solid(T.accent);
    path_new(0, 0, 1, 1); path_arc(x, y, r, 0, 2 * PI); g_stroke(c, 10, &back);
    if (done) { path_new(0, 0, 1, 1); path_arc(x, y, r, -PI / 2, -PI / 2 + 2 * PI * (float)MIN(done, GOAL) / GOAL); g_stroke(c, 10, &front); }
}
static void frame(struct ui *u) {
    char s[32];
    ui_titlebar(u, "@NAME@");
    ring(&u->c, (float)u->w / 2, TITLE_H + 80, 56);
    snprintf(s, sizeof s, "%d / %d", done, GOAL);
    g_text_fit(&u->c, F_TITLE, R(0, TITLE_H + 64, u->w, 32), s, T.text, 0);
    if (ui_button2(u, R(u->w / 2 - 104, u->h - 52, 100, 32), "One less", BTN_NORMAL, done > 0)) { done--; store(); u->again = true; }
    if (ui_button2(u, R(u->w / 2 + 4, u->h - 52, 100, 32), "One more", BTN_PRIMARY, true)) { done++; store(); u->again = true; }
}
static void widget(struct ui *u) {
    char s[32];
    load();
    widget_ground(u, 0);
    ring(&u->c, (float)u->w / 2, (float)u->h / 2, 50);
    snprintf(s, sizeof s, "%d / %d", done, GOAL);
    g_text_fit(&u->c, F_TITLE, R(0, u->h / 2 - 16, u->w, 32), s, T.text, 0);
    if (ui_click(u, R(0, 0, u->w, u->h))) widget_open(NULL);
}

int main(int argc, char **argv) {
    static const struct widget widgets[] = {{"goal", widget, load, 1000}};
    int shown = widget_run(widgets, 1, argc, argv); /* has to be the first thing: the desktop starts the same program for the widget */
    if (shown >= 0) return shown;
    static struct app a = {.title = "@NAME@", .icon = "app:@ID@", .w = 320, .h = 260, .flags = WIN_FIXED, .frame = frame};
    load();
    return app_run(&a);
}
