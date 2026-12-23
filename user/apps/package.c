/* Opens a package (.xvapp): shows what it is and what it may do, and installs it. */
#include <gui.h>
#include <picture.h>

static struct xapp x;
static const char *bad;
static char file[PATH_MAX], hint[120];
static int who, pid;
static bool done, update;
static struct canvas look_of;                       /* its picture, before it is installed */

static void finished(int e) {
    if (e) snprintf(hint, sizeof hint, "It was not installed: %s", e == -EEXIST ? "a program of the system has this name" : error_text(e)); else done = true;
    app_redraw();
}
static void install(void) {
    hint[0] = 0;
    if (!who) { finished(xapp_install(&x, false)); return; }
    char why[96], *a[] = {"/bin/xpkg", "install", "-s", file, NULL};
    snprintf(why, sizeof why, "“%s” is going to be installed for all users.", x.app.name);
    if ((pid = admin_start(why, a, NULL)) <= 0) finished(pid ? pid : -EIO);
}
static void tick(void) {
    int st;
    if (pid <= 0 || waitpid(pid, &st, WAIT_NOHANG) != pid) return;
    pid = 0;
    if (st == 2) app_redraw(); else finished(st ? -EIO : 0);
}
static void frame(struct ui *u) {
    char t[160];
    int w = u->w - 44, y = 150;
    ui_glass(u, R(0, 0, u->w, u->h), WIN_RADIUS, GLASS_WINDOW);
    u->grip = 60;
    const char *look = !strncmp(x.app.look, "tile:", 5) ? x.app.look : "tile:package:B07B45";
    if (look_of.px && !done) g_over_round(&u->c, R(28, 52, 64, 64), 15, 28, 52, &look_of, R(0, 0, 64, 64), 255);
    else icon_draw(&u->c, done ? x.app.icon : bad ? "warning" : look, 22, 46, 76);
    if (bad) {
        g_text_fit(&u->c, F_TITLE, R(116, 50, u->w - 138, 26), "This cannot be installed", T.text, -1);
        snprintf(t, sizeof t, "%s: %s.", path_base(file), bad);
        ui_text(u, F_UI, R(116, 80, u->w - 138, 0), t, T.muted, true);
        if (ui_button2(u, R(u->w - 126, u->h - 48, 104, 32), "Close", BTN_PRIMARY, true) || u->key == KEY_ENTER || u->key == KEY_ESC) app_quit();
        return;
    }
    g_text_fit(&u->c, F_TITLE, R(116, 46, u->w - 138, 28), x.app.name, T.text, -1);
    snprintf(t, sizeof t, "Version %s%s%s", x.app.version, *x.app.author ? " by " : "", x.app.author);
    g_text_fit(&u->c, F_SMALL, R(116, 74, u->w - 138, 18), t, T.muted, -1);
    ui_text(u, F_UI, R(116, 96, u->w - 138, 0), x.app.desc, T.text, true);
    if (done) {
        snprintf(t, sizeof t, "It is installed for %s and can be found under Applications.", who ? "all users" : "you");
        ui_text(u, F_UI, R(22, y + 6, w, 0), t, T.text, true);
        if (ui_button2(u, R(u->w - 126, u->h - 48, 104, 32), "Open", BTN_PRIMARY, true) || u->key == KEY_ENTER) { app_open(x.app.id, NULL); app_quit(); }
        if (ui_button(u, R(u->w - 240, u->h - 48, 104, 32), "Close") || u->key == KEY_ESC) app_quit();
        return;
    }
    const char *p;
    u32 d;
    int k = 0;
    g_text_fit(&u->c, F_BOLD, R(22, y, w, 20), "This application may", T.text, -1);
    y += 26;
    for (int i = 0; (p = app_permission_text(i, &d)); i++) if (!(x.app.deny & d)) { sym_draw(&u->c, "check", 32, (float)y + 9, 15, T.accent); g_text_fit(&u->c, F_UI, R(46, y, w - 24, 18), p, T.text, -1); y += 22; k++; }
    if (!k) { sym_draw(&u->c, "check", 32, (float)y + 9, 15, T.accent); g_text_fit(&u->c, F_UI, R(46, y, w - 24, 18), "Only use its own files", T.text, -1); y += 22; }
    y += 6;
    ui_text(u, F_SMALL, R(22, y, w, 0), "Install only what comes from somebody you trust: nobody has checked this package.", T.muted, true);
    static const char *const ways[] = {"Only for me", "For all users"};
    if (!pid) ui_segmented(u, R(22, u->h - 98, 260, 30), ways, 2, &who);
    if (*hint) g_text_fit(&u->c, F_SMALL, R(22, u->h - 64, w, 16), hint, T.danger, -1);
    if ((ui_button2(u, R(u->w - 126, u->h - 48, 104, 32), pid ? "Installing…" : update ? "Update" : "Install", BTN_PRIMARY, !pid) || u->key == KEY_ENTER) && !pid) install();
    if (ui_button2(u, R(u->w - 240, u->h - 48, 104, 32), "Cancel", BTN_NORMAL, !pid) || (u->key == KEY_ESC && !pid)) app_quit();
}
int main(int argc, char **argv) {
    static struct app a = {.title = "Install an Application", .icon = "tile:package:B07B45", .w = 460, .h = 400, .flags = WIN_FIXED, .frame = frame, .tick = tick, .tick_ms = 60};
    if (argc < 2) die("usage: package FILE.xvapp");
    strlcpy(file, argv[1], sizeof file);
    if (!(bad = xapp_open(file, &x))) update = app_find(x.app.id) != NULL; else a.h = 210;
    u32 size;
    const u8 *d = bad || !strncmp(x.app.look, "tile:", 5) ? NULL : xapp_data(&x, x.app.look, &size);
    struct canvas c;
    if (d && picture_decode(d, size, 128, &c)) { look_of = canvas_scaled(&c, 64, 64); canvas_free(&c); }
    icon_picture = picture_load;
    return app_run(&a);
}
