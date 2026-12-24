/* The window of Cinema: the picture, and the controls that go away while somebody watches. */
#include <gui.h>
#include "media.h"

static struct app a;
static char path[PATH_MAX], bad[400];
static bool opening, repeat, full, there;  /* there: the window is on the screen */
static int loud = 80;
static u64 stirred;                     /* the pointer was moved, or a key pressed */
static u64 heavy;                       /* so long pictures take to be drawn, ns, on average */
static struct canvas pic;               /* the picture in the size of the window */
#define WHITE 0xFFFFFFFF
#define BAR 58

static const char *const kinds[] = {"mp4", "m4v", "mov", "mkv", "webm", "avi", "mpg", "mpeg", "vob", "ts", "m2ts", "mts", "flv", "wmv", "asf", "ogv", "ogm", "3gp", "divx", "mp3", "m4a", "m4b", "mka", "aac", "ogg", "oga", "opus", "flac", "wma", "ac3", "dts", "aiff", "aif", "ape", "wv", "tta", "amr", "au", "caf", "wav", "gif"};
static bool plays(const char *n) { const char *e = strrchr(n, '.'); for (int i = 0; e && i < (int)ARRAY_LEN(kinds); i++) if (!strcasecmp(e + 1, kinds[i])) return true; return false; }

static void load(const char *p) {
    const char *why = media_open(p);
    strlcpy(path, p, sizeof path);
    *bad = 0;
    stirred = clock_ms();
    app_title(path_base(path));
    if (why) { snprintf(bad, sizeof bad, "%s", why); if (full) app_fullscreen(false); app_redraw(); return; }
    const struct media_info *m = media_info();
    media_volume(loud);
    if (!full) {
        int w = m->video ? m->width : 580, h = m->video ? m->height : 290;
        while (m->video && w < 480) { w = w * 5 / 4 + 1; h = h * 5 / 4 + 1; }
        while (w > 1100 || h > 640) { w = w * 7 / 8; h = h * 7 / 8; }
        if (there) app_resize(MAX(w, 480), MAX(h, 236)); else { a.w = MAX(w, 480); a.h = MAX(h, 236); }
    }
    media_play(true);
    app_redraw();
}
static void neighbour(int d) {          /* the film before or after this one in its folder */
    char dir[PATH_MAX], p[PATH_MAX];
    struct dirent *e;
    if (d < 0 && media_time() > 3) { media_seek(0); return; }
    strlcpy(dir, path, sizeof dir);
    char *s = strrchr(dir, '/');
    if (!s) return;
    *s = 0;
    int n = dir_list(*dir ? dir : "/", &e, false), me = -1, k = 0;
    for (int i = 0; i < n; i++) if (e[i].type != FT_DIR && plays(e[i].name)) { if (!strcmp(e[i].name, path_base(path))) me = k; e[k++] = e[i]; }
    if (k > 1 && me >= 0) { path_join(p, sizeof p, dir, e[(me + d + k) % k].name); load(p); } else media_seek(0);
    if (n > 0) free(e);
}
static void toggle(void) { media_play(!media_playing()); stirred = clock_ms(); }
static void step(double d) { media_seek(media_time() + d); stirred = clock_ms(); }
static void louder(int d) { loud = CLAMP(loud + d, 0, 100); media_volume(loud); stirred = clock_ms(); }
static void stamp(char *t, size_t cap, double s) { int v = (int)s; if (v >= 3600) snprintf(t, cap, "%d:%02d:%02d", v / 3600, v / 60 % 60, v % 60); else snprintf(t, cap, "%d:%02d", v / 60, v % 60); }

/* ---- controls ---- */
static bool press(struct ui *u, struct rect r, const char *symbol, float size, bool on, bool light) { /* light: on a picture, whose colours nobody knows */
    bool hot = ui_hover(u, r);
    if (hot) g_round(&u->c, r, r.h / 2, light ? u->down ? 0x50FFFFFF : 0x30FFFFFF : T.hover);
    if (!strcmp(symbol, "full")) {      /* four corners */
        float x = (float)r.x + (float)r.w / 2, y = (float)r.y + (float)r.h / 2, o = u->full ? 2.5f : 7, s = u->full ? 4.5f : -4.5f;
        u32 c = light ? WHITE : T.text;
        for (int i = 0; i < 4; i++) { float fx = i & 1 ? 1 : -1, fy = i & 2 ? 1 : -1; g_line(&u->c, x + fx * o, y + fy * o, x + fx * (o + s), y + fy * o, 1.6f, c); g_line(&u->c, x + fx * o, y + fy * o, x + fx * o, y + fy * (o + s), 1.6f, c); }
    } else sym_draw(&u->c, symbol, (float)r.x + (float)r.w / 2, (float)r.y + (float)r.h / 2, size, on ? T.accent : light ? WHITE : T.text);
    g_note(&u->c, r, !strcmp(symbol, "full") ? ":full screen" : !strcmp(symbol, "play") ? ":play" : !strcmp(symbol, "pause") ? ":pause" : ":button", -1);
    return ui_click(u, r);
}
static void slide(struct ui *u, struct rect r, bool light) { /* where we are; pulling it goes there */
    static double to;
    static u64 sent;
    const struct media_info *m = media_info();
    double t = media_time(), len = MAX(m->length, .001);
    u64 id = (u64)&to;
    if (u->pressed && ui_hover(u, r_inset(r, -8))) u->active = id;
    if (u->active == id && (u->down || u->released)) {
        to = CLAMP((double)(u->mx - r.x) / r.w, 0., 1.) * len;
        if (u->released || u->now - sent > 160) { media_seek(to); sent = u->now; }
        t = to; stirred = u->now;
    }
    float y = (float)r.y + (float)r.h / 2, x = (float)r.x + (float)(MIN(t / len, 1.) * r.w);
    g_rrectf(&u->c, (float)r.x, y - 2, (float)r.w, 4, 2, light ? 0x55FFFFFF : T.fill);
    g_rrectf(&u->c, (float)r.x, y - 2, x - (float)r.x, 4, 2, light ? WHITE : T.accent);
    g_disc(&u->c, x, y, 6.5f, light ? WHITE : T.accent);
}
static void controls(struct ui *u, struct rect r, bool light) {
    char t[32], l[32];
    const struct media_info *m = media_info();
    int y = r.y + r.h / 2, x = r.x + 10;
    u32 c = light ? WHITE : T.text;
    if (press(u, R(x, y - 18, 36, 36), "previous", 17, false, light)) neighbour(-1);
    if (press(u, R(x + 38, y - 20, 40, 40), media_playing() ? "pause" : "play", 24, false, light)) toggle();
    if (press(u, R(x + 80, y - 18, 36, 36), "next", 17, false, light)) neighbour(1);
    stamp(t, sizeof t, media_time()); stamp(l, sizeof l, m->length);
    int right = r.x + r.w - 10, tw = MAX(text_w(F_SMALL, l), 30);
    if (m->video) { right -= 36; if (press(u, R(right, y - 18, 36, 36), "full", 0, false, light)) app_fullscreen(!u->full); }
    right -= 86;
    if (r.w > 420) {
        if (press(u, R(right - 32, y - 18, 32, 36), loud ? loud > 50 ? "speaker.2" : "speaker.1" : "speaker.0", 17, false, light)) { static int was = 80; if (loud) { was = loud; loud = 0; } else loud = was; media_volume(loud); }
        if (ui_slider(u, R(right, y - 12, 80, 24), &loud, 100)) media_volume(loud);
        right -= 32;
    } else right += 86;
    x += 126;
    g_text_fit(&u->c, F_SMALL, R(x, y - 10, tw, 20), t, c, 1);
    g_text_fit(&u->c, F_SMALL, R(right - tw - 8, y - 10, tw, 20), l, c, -1);
    slide(u, R(x + tw + 14, y - 8, right - tw - 8 - 14 - (x + tw + 14), 16), light);
}

/* ---- the window ---- */
static void menus(struct ui *u) {
    const struct media_info *m = media_info();
    bool any = media_is_open();
    int off = any ? 0 : CMD_OFF;
    char t[PATH_MAX];
    ui_menu(u, "File");
    if (ui_command(u, "Open…", "Ctrl+O", 0)) opening = true;
    if (ui_command(u, "Show in Finder", NULL, off)) { strlcpy(t, path, sizeof t); char *s = strrchr(t, '/'); if (s) *s = 0; app_start("/apps/files", (char *[]){*t ? t : "/", NULL}); }
    ui_separator(u);
    if (ui_command(u, "Close Window", "Ctrl+W", 0)) app_quit();
    ui_menu(u, "Playback");
    if (ui_command(u, media_playing() ? "Pause" : "Play", "Space", off)) toggle();
    if (ui_command(u, "Back 10 Seconds", "Left", off)) step(-10);
    if (ui_command(u, "Forward 10 Seconds", "Right", off)) step(10);
    if (ui_command(u, "Previous", "Ctrl+Left", off)) neighbour(-1);
    if (ui_command(u, "Next", "Ctrl+Right", off)) neighbour(1);
    ui_separator(u);
    if (ui_command(u, "Louder", "Up", off)) louder(5);
    if (ui_command(u, "Softer", "Down", off)) louder(-5);
    if (ui_command(u, "Repeat", "Ctrl+R", repeat ? CMD_ON : 0)) repeat = !repeat;
    if (m->tracks > 1) { ui_submenu(u, "Sound"); for (int i = 0; i < m->tracks; i++) if (ui_command(u, m->track_name[i], NULL, i == m->track ? CMD_ON : 0)) media_track(i); ui_submenu_end(u); }
    if (m->texts) {
        ui_submenu(u, "Subtitles");
        if (ui_command(u, "None", NULL, m->text < 0 ? CMD_ON : 0)) media_text(-1);
        for (int i = 0; i < m->texts; i++) if (ui_command(u, m->text_name[i], NULL, i == m->text ? CMD_ON : 0)) media_text(i);
        ui_submenu_end(u);
    }
    ui_menu(u, "View");
    if (ui_command(u, u->full ? "Leave Full Screen" : "Full Screen", "F", m->video ? 0 : CMD_OFF)) app_fullscreen(!u->full);
}
static void subtitle(struct ui *u, struct rect r, bool up) {
    char t[1000];
    if (!media_subtitle(t, sizeof t)) return;
    int f = FT(BOLD, CLAMP(r.w * 10 / 34, 170, 420)), h = font_get(f)->height, n = 1;
    for (char *p = t; *p; p++) n += *p == '\n';
    int y = r.y + r.h - n * h - (up ? BAR + 26 : MAX(r.h / 24, 10));
    for (char *p = t, *e; p; p = e, y += h) {
        if ((e = strchr(p, '\n'))) *e++ = 0;
        int x = r.x + (r.w - text_w(f, p)) / 2;
        for (int i = 0; i < 9; i++) if (i != 4) g_text(&u->c, f, x + (i % 3 - 1) * 2, y + (i / 3 - 1) * 2, p, 0xD0000000);
        g_text(&u->c, f, x, y, p, WHITE);
    }
}
static void film(struct ui *u) {
    const struct media_info *m = media_info();
    static struct rect at;
    double k = MIN((double)u->w / m->width, (double)u->h / m->height);
    struct rect r = {.w = MAX((int)(m->width * k + .5), 1), .h = MAX((int)(m->height * k + .5), 1)};
    r.x = (u->w - r.w) / 2; r.y = (u->h - r.h) / 2;
    g_clear(&u->c, R(0, 0, u->w, u->h), 0xFF000000);
    bool resized = pic.w != r.w || pic.h != r.h;
    if (resized) { canvas_free(&pic); pic = canvas_new(r.w, r.h); }
    if (pic.px && (media_new_picture() || resized)) {
        u64 t = clock_ns();
        if (media_picture(pic.px, pic.stride, pic.w, pic.h)) { t = clock_ns() - t; heavy = heavy ? (heavy * 15 + t) / 16 : t; } else g_clear(&pic, R(0, 0, pic.w, pic.h), 0xFF000000);
    }
    if (pic.px) g_blit(&u->c, r.x, r.y, &pic, R(0, 0, pic.w, pic.h));
    at = r;
    bool show = !media_playing() || u->now - stirred < 2600 || u->active;
    struct rect b = R((u->w - MIN(u->w - 24, 760)) / 2, u->h - BAR - 14, MIN(u->w - 24, 760), BAR);
    subtitle(u, at, show);
    if (show) {
        g_vgrad(&u->c, R(0, 0, u->w, TITLE_H + 20), 0x90000000, 0);
        g_text_fit(&u->c, F_TITLE, R(90, 0, u->w - 180, TITLE_H), *m->title ? m->title : path_base(path), WHITE, 0);
        g_round(&u->c, b, BAR / 2, 0xB01C1C20);
        g_round_border(&u->c, b, BAR / 2, 0x30FFFFFF);
        controls(u, b, true);
    } else if (u->focused) u->cursor = CUR_NONE;
    if (media_trouble() && show) g_text_fit(&u->c, F_SMALL, R(20, TITLE_H + 6, u->w - 40, 20), media_trouble(), WHITE, 0);
    if (u->dbl && !(show && ui_hover(u, b)) && (u->full || u->my >= TITLE_H)) app_fullscreen(!u->full);
    int n, lost; double apart;
    char t[160];
    media_numbers(&n, &lost, &apart);       /* for the tests, which cannot see a film */
    snprintf(t, sizeof t, ":film %d of %d, %d ms apart, %d ms to draw, %s", n, n + lost, (int)(apart * 1000), (int)(heavy / 1000000), media_playing() ? "plays" : media_ended() ? "ended" : "stands");
    g_note(&u->c, r, t, -1);
}
static void music(struct ui *u) {
    const struct media_info *m = media_info();
    char t[PATH_MAX];
    ui_glass(u, R(0, 0, u->w, u->h), WIN_RADIUS, GLASS_WINDOW);
    int s = CLAMP(u->h - TITLE_H - BAR - 26, 84, 420), x = 24 + s + 20;
    struct rect r = R(24, TITLE_H + 4, s, s);
    if (m->cover) {
        if (pic.w != s || pic.h != s || media_new_picture()) {
            canvas_free(&pic); pic = canvas_new(s, s);
            int w = m->width >= m->height ? s : MAX(s * m->width / m->height, 1), h = m->width >= m->height ? MAX(s * m->height / m->width, 1) : s;
            if (pic.px) media_picture(pic.px + (s - h) / 2 * pic.stride + (s - w) / 2, pic.stride, w, h);
        }
        if (pic.px) g_over_round(&u->c, r, 12, r.x, r.y, &pic, R(0, 0, s, s), 255);
        g_note(&u->c, r, ":cover", -1);
    } else icon_draw(&u->c, "tile:music:F2437F", (float)r.x, (float)r.y, (float)s);
    strlcpy(t, *m->title ? m->title : path_base(path), sizeof t);
    int y = r.y + s / 2 - 38;
    g_text_fit(&u->c, FT(BOLD, 190), R(x, y, u->w - x - 24, 28), t, T.text, -1);
    g_text_fit(&u->c, F_UI, R(x, y + 30, u->w - x - 24, 22), m->artist, T.text, -1);
    g_text_fit(&u->c, F_SMALL, R(x, y + 54, u->w - x - 24, 20), media_trouble() ? media_trouble() : m->kind, media_trouble() ? T.danger : T.muted, -1);
    controls(u, R(14, u->h - BAR - 8, u->w - 28, BAR), false);
    snprintf(t, sizeof t, ":music %s", media_playing() ? "plays" : media_ended() ? "ended" : "stands");
    g_note(&u->c, r, t, -1);
}
static void nothing(struct ui *u) {
    ui_glass(u, R(0, 0, u->w, u->h), WIN_RADIUS, GLASS_WINDOW);
    ui_titlebar(u, "Cinema");
    int y = MAX(u->h / 2 - 96, TITLE_H);
    icon_draw(&u->c, *bad ? "warning" : "tile:play:E0457B", (float)u->w / 2 - 38, (float)y, 76);
    g_text_fit(&u->c, F_TITLE, R(30, y + 86, u->w - 60, 26), *bad ? path_base(path) : "Films and music", T.text, 0);
    const char *say = *bad ? bad : "Drop a file here, or choose Open.";
    if (text_w(F_UI, say) < u->w - 40) g_text_fit(&u->c, F_UI, R(20, y + 112, u->w - 40, 24), say, *bad ? T.danger : T.muted, 0);
    else ui_text(u, F_UI, R(30, y + 114, u->w - 60, 0), say, *bad ? T.danger : T.muted, true);
    if (ui_button2(u, R(u->w / 2 - 52, y + 160, 104, 32), "Open…", BTN_PRIMARY, true)) opening = true;
}
static void frame(struct ui *u) {
    static int ox, oy;
    there = true;
    if (u->mx != ox || u->my != oy || u->key || u->pressed || u->full != full) stirred = u->now;
    ox = u->mx; oy = u->my; full = u->full;
    if (u->full && u->key == KEY_ESC) { app_fullscreen(false); u->key = 0; }
    menus(u);
    if (!media_is_open()) nothing(u); else if (media_info()->video) film(u); else music(u);
    static char fp[PATH_MAX] = "/home/";
    if (opening) { int r = ui_filedialog(u, "Open a Film or Music", fp, sizeof fp, false); if (r >= 0) opening = false; if (r == 1) load(fp); }
}
static void tick(void) {
    static u64 told, drawn;
    static bool was, shown;
    u64 now = clock_ms();
    bool on = media_playing(), film_ = media_is_open() && media_info()->video;
    bool pic_ = media_new_picture(), show = !on || now - stirred < 2600;
    if (media_ended() && was && repeat) { media_seek(0); media_play(true); on = true; }
    if (on && film_ && now - told > 30000) { told = now; app_watched(); }
    if (pic_ || on != was || show != shown || (on && now - drawn > (show && !film_ ? 60u : 200u))) { drawn = now; app_redraw(); }
    was = on; shown = show;
}
static void on_drop(const char *l) { char p[PATH_MAX]; while (next_path(&l, p, sizeof p)) if (plays(p)) { load(p); return; } }
int main(int argc, char **argv) {
    a = (struct app){.title = "Cinema", .icon = "app:org.xevyron.cinema", .w = 640, .h = 400, .min_w = 440, .min_h = 200, .frame = frame, .tick = tick, .tick_ms = 5, .on_drop = on_drop};
    app_prepare(&a);
    if (argc > 1) load(argv[1]);
    int r = app_run(&a);
    media_close();
    return r;
}
