/* Player: plays WAV files. The sound is fed by a thread of its own, so moving windows never disturbs it. */
#include <gui.h>
#define BARS 144
static struct app a;
static struct wav snd;
static struct mutex lock;
static char path[PATH_MAX], err[160];
static float bars[BARS];
static volatile bool playing;
static bool repeat, opening;
static double at, from;                 /* next frame to send; where playing began */
static u64 since;                       /* and when */
static int loud = 80;

static bool sound_file(const char *n) { size_t l = strlen(n); return l > 4 && !strcasecmp(n + l - 4, ".wav"); }
static double now(void) { return playing ? MIN(from + (double)(clock_ms() - since) * snd.rate / 1000, (double)snd.frames) : at; }
static void trouble(int e) { snprintf(err, sizeof err, e == -ENODEV ? "There is no sound device in this computer." : "The sound device cannot be used. %s", error_text(e)); playing = false; }
static void feed(void *x) {
    static i16 buf[960][2];
    int fd = open("/dev/audio", O_WRONLY), n;
    u64 t0 = clock_ms(), sent = 0;
    if (fd < 0) trouble(fd);
    while (playing) {
        if (sent > (clock_ms() - t0) * 48 + 4800) { sleep_ms(8); continue; } /* only a tenth of a second ahead: a pause is heard at once */
        mutex_lock(&lock);
        n = wav_read(&snd, &at, buf, (int)ARRAY_LEN(buf), loud);
        if (!n) { at = 0; if (repeat) { from = 0; since = clock_ms() + 100; } else playing = false; }
        mutex_unlock(&lock);
        ssize_t e = n ? write(fd, buf, (size_t)n * 4) : 0;
        if (e < 0) trouble((int)e);
        sent += (u64)n;
    }
    if (fd >= 0) close(fd);
    app_redraw();
}
static struct thread th;
static void stop(void) { if (!th.stack) return; double p = now(); bool was = playing; playing = false; thread_join(&th); th.stack = NULL; if (was) at = p; }
static void start(void) {
    stop();
    if (!snd.frames) return;
    err[0] = 0;
    if (at >= snd.frames) at = 0;
    from = at; since = clock_ms();
    playing = true;
    if (thread_start(&th, feed, NULL) < 0) { playing = false; th.stack = NULL; }
}
static void jump(double p) { mutex_lock(&lock); at = from = CLAMP(p, 0.0, (double)snd.frames); since = clock_ms(); mutex_unlock(&lock); }
static void load(const char *p) {
    struct wav w;
    int e = wav_open(&w, p);
    if (e) { snprintf(err, sizeof err, e == -EINVAL ? "“%s” is not a WAV file this program can play." : "“%s” cannot be opened.", path_base(p)); return; }
    stop();
    wav_close(&snd);
    snd = w; at = 0; err[0] = 0;
    strlcpy(path, p, sizeof path);
    float top = 1;
    for (int i = 0; i < BARS; i++) { /* loudest sample of each part, looking at 400 of them */
        u32 b = (u32)((u64)w.frames * (u64)i / BARS), n = (u32)((u64)w.frames * (u64)(i + 1) / BARS) - b, s = MAX(n / 400, 1u);
        int m = 0;
        for (u32 k = 0; k < n; k += s) { int v = wav_sample(&w, b + k, 0); m = MAX(m, ABS(v)); }
        bars[i] = (float)m;
        top = MAX(top, bars[i]);
    }
    for (int i = 0; i < BARS; i++) bars[i] = fsqrt(bars[i] / top);
    app_title(path_base(path));
    start();
}
static void neighbour(int d) { /* the sound file before or after this one in its folder */
    char dir[PATH_MAX], p[PATH_MAX];
    struct dirent *e;
    strlcpy(dir, path, sizeof dir);
    char *s = strrchr(dir, '/');
    if (!s) return;
    if (d < 0 && now() > snd.rate * 3.0) { jump(0); return; } /* first back to the beginning */
    *s = 0;
    int n = dir_list(*dir ? dir : "/", &e, false), me = -1, k = 0;
    for (int i = 0; i < n; i++) if (e[i].type != FT_DIR && sound_file(e[i].name)) { if (!strcmp(e[i].name, path_base(path))) me = k; e[k++] = e[i]; }
    if (k > 1 && me >= 0) { path_join(p, sizeof p, dir, e[(me + d + k) % k].name); load(p); } else jump(0);
    if (n > 0) free(e);
}
static void toggle(void) { if (playing) stop(); else start(); }
static void stamp(char *t, size_t cap, double frames) { int s = snd.rate ? (int)(frames / snd.rate) : 0; snprintf(t, cap, "%d:%02d", s / 60, s % 60); }

static void frame(struct ui *u) {
    bool any = snd.frames;
    char t[200];
    ui_menu(u, "File");
    if (ui_command(u, "Open…", "Ctrl+O", 0)) opening = true;
    if (ui_command(u, "Show in Finder", NULL, any ? 0 : CMD_OFF)) { strlcpy(t, path, sizeof t); char *s = strrchr(t, '/'); if (s) *s = 0; spawn_simple("/apps/files", *t ? t : "/"); }
    ui_separator(u);
    if (ui_command(u, "Close Window", "Ctrl+W", 0)) app_quit();
    ui_menu(u, "Playback");
    if (ui_command(u, playing ? "Pause" : "Play", "Space", any ? 0 : CMD_OFF)) toggle();
    if (ui_command(u, "Previous", "Ctrl+Left", any ? 0 : CMD_OFF)) neighbour(-1);
    if (ui_command(u, "Next", "Ctrl+Right", any ? 0 : CMD_OFF)) neighbour(1);
    ui_separator(u);
    if (ui_command(u, "Back 5 Seconds", "Left", any ? 0 : CMD_OFF)) jump(now() - snd.rate * 5.0);
    if (ui_command(u, "Forward 5 Seconds", "Right", any ? 0 : CMD_OFF)) jump(now() + snd.rate * 5.0);
    ui_separator(u);
    if (ui_command(u, "Repeat", "Ctrl+R", repeat ? CMD_ON : 0)) repeat = !repeat;

    ui_glass(u, R(0, 0, u->w, u->h), WIN_RADIUS, GLASS_WINDOW);
    u->lx = u->ly = TOOL_H / 2;
    u->grip = TOOL_H;
    ui_capsule(u, R(u->w - 84, 11, 72, 34));
    if (ui_tool(u, R(u->w - 84, 11, 36, 34), "repeat", repeat, true)) repeat = !repeat;
    if (ui_tool(u, R(u->w - 48, 11, 36, 34), "folder", false, true)) opening = true;

    icon_draw(&u->c, any ? "tile:music:F2437F" : "tile:music:9A9CA3", 22, 62, 76);
    snprintf(t, sizeof t, "%s", any ? path_base(path) : "No sound opened");
    if (any) t[strlen(t) - 4] = 0;
    g_text_fit(&u->c, FT(BOLD, 190), R(114, 72, u->w - 138, 28), t, T.text, -1);
    if (*err) strlcpy(t, err, sizeof t);
    else if (any) {
        char k[16];
        snprintf(k, sizeof k, snd.rate % 1000 / 100 ? "%u.%u" : "%u", snd.rate / 1000, snd.rate % 1000 / 100);
        snprintf(t, sizeof t, "%s kHz, %s, %u bit", k, snd.channels == 1 ? "mono" : snd.channels == 2 ? "stereo" : "several channels", snd.bits);
    }
    else strlcpy(t, "Drop a WAV file here or choose Open.", sizeof t);
    g_text_fit(&u->c, F_UI, R(114, 102, u->w - 138, 22), t, *err ? T.danger : T.muted, -1);

    struct rect wv = R(24, 152, BARS * 3, 52);
    double p = now(), part = any ? p / snd.frames : 0;
    for (int i = 0; i < BARS; i++) {
        float h = MAX(2.f, (any ? bars[i] : 0) * (float)wv.h), done = (float)part * BARS - (float)i;
        u32 c = done >= 1 ? T.accent : done <= 0 ? T.faint : mix(T.faint, T.accent, (int)(done * 256));
        g_rrectf(&u->c, (float)(wv.x + i * 3), (float)wv.y + ((float)wv.h - h) / 2, 2, h, 1, c);
    }
    if (any && u->pressed && ui_hover(u, r_inset(wv, -6))) u->active = (u64)bars;
    if (any && u->active == (u64)bars && (u->down || u->released)) jump((double)(u->mx - wv.x) / wv.w * snd.frames);
    stamp(t, sizeof t, p); g_text(&u->c, F_SMALL, wv.x, wv.y + wv.h + 8, t, T.muted);
    stamp(t, sizeof t, snd.frames); g_text(&u->c, F_SMALL, wv.x + wv.w - text_w(F_SMALL, t), wv.y + wv.h + 8, t, T.muted);

    int cx = u->w / 2, cy = 250;
    struct rect b = R(cx - 23, cy - 23, 46, 46);
    if (ui_tool(u, R(cx - 76, cy - 18, 40, 36), "previous", false, any)) neighbour(-1);
    if (ui_tool(u, R(cx + 36, cy - 18, 40, 36), "next", false, any)) neighbour(1);
    g_disc(&u->c, (float)cx, (float)cy, 23, any ? T.accent : T.fill);
    if (any && ui_hover(u, b)) g_disc(&u->c, (float)cx, (float)cy, 23, u->down ? 0x20000000 : 0x18FFFFFF);
    sym_draw(&u->c, playing ? "pause" : "play", (float)cx + (playing ? 0 : 1), (float)cy, 24, any ? T.on_accent : T.faint);
    if (any && ui_click(u, b)) toggle();
    sym_draw(&u->c, loud ? loud > 50 ? "speaker.2" : "speaker.1" : "speaker.0", (float)(u->w - 128), (float)cy, 18, T.muted);
    ui_slider(u, R(u->w - 112, cy - 12, 88, 24), &loud, 100);

    static char fp[PATH_MAX] = "/home/Music/";
    if (opening) { int r = ui_filedialog(u, "Open Sound", fp, sizeof fp, false); if (r >= 0) opening = false; if (r == 1) load(fp); }
}
static void tick(void) { static bool was; if (playing || was) app_redraw(); was = playing; }
static void on_drop(const char *l) { char p[PATH_MAX]; while (next_path(&l, p, sizeof p)) if (sound_file(p)) { load(p); return; } }
int main(int argc, char **argv) {
    a = (struct app){.title = "Player", .icon = "player", .w = 480, .h = 296, .min_w = 480, .min_h = 296, .flags = WIN_FIXED, .frame = frame, .tick = tick, .tick_ms = 40, .on_drop = on_drop};
    app_prepare(&a);
    if (argc > 1) load(argv[1]);
    int r = app_run(&a);
    stop();
    return r;
}
