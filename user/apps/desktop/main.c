/* The desktop process: start, session, settings, main loop. */
#include "desktop.h"
#include <picture.h>
#include <xevyron/init.h>

struct appinfo apps[MAX_APPS];
int napps;
static struct port P;
static int ending = -1;
static u64 ending_until;
static bool night;
static int level = 100;
bool login_only;
u64 last_input;
static int lock_after;              /* minutes without input, 0 = never */
static struct { char key[16]; int v; u64 at; } later[6];   /* settings that still change often, written a moment later */

const struct appinfo *app_by_icon(const char *icon) { for (int i = 0; i < napps; i++) if (!strcmp(apps[i].icon, icon)) return &apps[i]; return NULL; }

/* ---- settings ---- */
int setting(const char *key, int fallback) {
    char v[32];
    for (int i = 0; i < (int)ARRAY_LEN(later); i++) if (!strcmp(later[i].key, key)) return later[i].v; /* not written yet */
    return config_get(key, v, sizeof v) ? atoi(v) : fallback;
}
static void store(int i) { char t[16]; snprintf(t, sizeof t, "%d", later[i].v); config_set(later[i].key, t); later[i].key[0] = 0; }
void setting_store(const char *key, int v) {
    int k = 0;
    for (int i = 0; i < (int)ARRAY_LEN(later); i++) { if (!strcmp(later[i].key, key)) { k = i; break; } if (!later[i].key[0]) k = i; }
    if (later[k].key[0] && strcmp(later[k].key, key)) store(k);
    strlcpy(later[k].key, key, sizeof later->key);
    later[k].v = v;
    later[k].at = clock_ms() + 600;
}
bool night_on(void) { return night; }
void night_set(bool on) { night = on; setting_store("night", on); }
int brightness(void) { return level; }
void brightness_set(int p) { level = CLAMP(p, 20, 100); setting_store("brightness", level); }
void reload(void) {
    bool dark = T.dark;
    char w[PATH_MAX] = "";
    static char last[PATH_MAX];
    apps_forget();
    napps = apps_load(apps, (int)ARRAY_LEN(apps));
    theme_load();
    config_get("wallpaper", w, sizeof w);
    if (dark != T.dark || strcmp(w, last)) wallpaper_make();
    strlcpy(last, w, sizeof last);
    for (int i = 0; i < nz; i++) to_client(z[i], GUI_THEME, 0, 0, 0, 0, 0, 0);
    widgets_theme();
    widgets_layout();
    night = setting("night", night);
    level = CLAMP(setting("brightness", level), 20, 100);
    mouse_speed = CLAMP(setting("mousespeed", 100), 10, 1000);
    lock_after = CLAMP(setting("lockafter", 0), 0, 240);
    bar_layout();
    dock_reload();
    overlay_reload();
    dock_badge();
    desk_reload();
    desk_settings();
    panels_dirty();
    damage_all();
}
void appearance(bool dark) { config_set("theme", dark ? "dark" : "light"); reload(); }
/* Brightness, night light and the fade at the start move smoothly towards their values. */
static bool tint_tick(void) {
    static u64 last;
    int b = level * 256 / 100, w = night ? 256 : 0, step = CLAMP((int)(now - last) * 3 / 4, 1, 40);
    last = now;
    if (bright == b && warm == w && fade == 256) return false;
    bright += CLAMP(b - bright, -step, step);
    warm += CLAMP(w - warm, -step, step);
    fade = MIN(fade + step, 256);
    scene_expose();
    return true;
}

/* ---- session ---- */
static void start_app(const char *exec, const char *arg, bool chosen) { /* chosen: arg comes from the user, not from a program */
    int pid;
    if (!strcmp(exec, INSTALLER)) { char *a[] = {(char *)(u64)exec, NULL}; pid = admin_start("“Install to Disk” wants to write to the drives of this computer.", a, NULL); }
    else if (chosen) pid = app_open(exec, arg);
    else { char *a[] = {(char *)(u64)arg, NULL}; pid = app_start(exec, a); }
    if (pid < 0) { const struct appinfo *a = app_find(exec); char t[128]; snprintf(t, sizeof t, "“%s” could not be started", a ? a->name : path_base(exec)); toast(t, error_text(pid)); return; }
    for (int i = 0; i < napps; i++) if (!strcmp(apps[i].exec, exec)) { /* remember it, newest first */
        char old[200] = "", s[256];
        config_get("recent", old, sizeof old);
        strlcpy(s, apps[i].icon, sizeof s);
        int k = 1;
        for (char *p = old, *e; p && *p && k < 8; p = e) { if ((e = strchr(p, ','))) *e++ = 0; if (strcmp(p, apps[i].icon)) { strlcat(s, ",", sizeof s); strlcat(s, p, sizeof s); k++; } }
        config_get("recent", old, sizeof old);
        if (strcmp(old, s)) config_set("recent", s);
        dock_launched(apps[i].icon);
    }
}
void launch(const char *exec, const char *arg) { start_app(exec, arg, true); }
void launch_for(const char *exec, const char *arg) { start_app(exec, arg, false); }
bool installing(void) {
    struct stat st;
    if (stat("/tmp/.installing", &st)) return false;
    for (int i = 0; i < nz; i++) if (!strcmp(z[i]->icon, "installer")) { toast_from("installer", "Xevyron OS is being installed", "The computer can be switched off as soon as that is finished."); return true; }
    unlink("/tmp/.installing"); /* the installer is gone */
    return false;
}
void session_end(int how) {
    if (installing()) return;
    ending = how;
    ending_until = clock_ms() + 60000;
    overlays_close();
    for (int i = 0; i < nz; i++) win_close(z[i]);
}
void log_out(void) { session_end(SESSION_LOGOUT); }
static struct { struct thread th; struct canvas c; char path[64]; int result; bool busy; } shot;
static void shot_save(void *arg) { /* its own thread: packing a large screen takes longer than a frame */
    (void)arg;
    for (int i = 0; i < shot.c.stride * shot.c.h; i++) shot.c.px[i] |= 0xFF000000;
    shot.result = picture_save_quick(shot.path, &shot.c);
}
static bool shot_tick(void) {
    if (!shot.busy) return false;
    if (!shot.th.done) return true;
    thread_join(&shot.th);
    canvas_free(&shot.c);
    shot.busy = false;
    toast_from("tile:photo:3FA9F5", shot.result ? "The screenshot was not saved" : "Screenshot saved", shot.result ? error_text(shot.result) : path_base(shot.path));
    return false;
}
void screenshot(void) {
    if (shot.busy) return;
    struct date m;
    time_split(time_now() + timezone_offset(), &m);
    mkdir("/home/Pictures");
    snprintf(shot.path, sizeof shot.path, "/home/Pictures/Screenshot %04d-%02d-%02d %02d.%02d.%02d.png", m.year, m.mon, m.day, m.hour, m.min, m.sec);
    shot.c = canvas_new(scr.w, scr.h);
    if (!shot.c.px) return;
    g_blit(&shot.c, 0, 0, &scr, R(0, 0, scr.w, scr.h));
    shot.busy = true;
    if (thread_start(&shot.th, shot_save, NULL) < 0) { shot_save(NULL); shot.th.done = 1; shot.th.stack = NULL; }
}
static void start_mode(void) { /* apply the resolution chosen in the settings */
    char v[32], *x;
    if (!config_get("resolution", v, sizeof v) || !(x = strchr(v, 'x'))) return;
    if (atoi(v) != scr.w || atoi(x + 1) != scr.h) if (!SC(display_mode, atoi(v), atoi(x + 1))) display_open();
}
static void hints(void) { /* once a second: what somebody should know who starts Xevyron OS on this computer */
    static int age;
    struct hwinfo hw;
    if (age > 12 || ++age < 3 || SC(hwinfo, &hw)) return;
    if (age == 3 && hw.live == 1) toast_from("installer", "Xevyron OS is running from memory", "Changes are lost when you switch it off. “Install to Disk” keeps them.");
    if (age == 3 && hw.live == 2) toast_from("warning", "This copy of Xevyron OS is damaged", "The USB stick or disc has errors. Write XevyronOS.iso to it again.");
    if (age == 12 && hw.input != (INPUT_KEYBOARD | INPUT_MOUSE)) /* by now everything that is plugged in has been set up */
        toast_from("settings", !hw.input ? "No keyboard and no mouse were found" : hw.input & INPUT_MOUSE ? "No keyboard was found" : "No mouse was found", "Try another USB port. A device works as soon as it is plugged in.");
}
static int session_tick(void) {
    static u64 second;
    int wait = 1000;
    if (login_only) return guard_tick();
    wait = MIN(wait, guard_tick());
    if (lock_after && !guard_active() && now - last_input > (u64)lock_after * 60000) guard_lock();
    if (now >= second) { second = now + 1000; bar_tick(); desk_tick(); hints(); static int k; if (++k % 3 == 0) { static int had = -1; int c = trash_count() > 0; if (c != had) dock_badge(); had = c; } }
    wait = MIN(wait, (int)(second - now));
    wait = MIN(wait, sticks_tick());
    for (int i = 0; i < (int)ARRAY_LEN(later); i++) if (later[i].key[0]) { if (now >= later[i].at) store(i); else wait = MIN(wait, (int)(later[i].at - now)); }
    if (ending < 0) return wait;
    if (!nz) {
        for (int i = 0; i < (int)ARRAY_LEN(later); i++) if (later[i].key[0]) store(i);
        desk_finish();
        if (ending == SESSION_LOGOUT) {
            for (int i = 0; i < 10; i++) { fade = 256 - i * 28; scene_expose(); scene_frame(); sleep_ms(14); }
            sync();
            exit(SESSION_LOGOUT);
        }
        farewell(ending == POWER_REBOOT ? "Restarting" : "Shutting down");
        sync();
        SC(power, ending);
        ending = -1; /* a program is writing to a drive */
        scene_expose();
        damage_all();
    }
    if (now > ending_until) ending = -1;
    return MIN(wait, 100);
}

int main(int argc, char **argv) {
    icon_picture = picture_load;
    login_only = argc > 1 && !strcmp(argv[1], "--login");
    int e = port_open(&P, "desktop", PORT_EXITS | PORT_RIGHTS);
    if (e) die("desktop: %s", e == -EEXIST ? "already running" : strerror(e));
    if (!display_open()) return 1;
    start_mode();
    u64 t0 = clock_ms();
    now = t0;
    theme_load();
    napps = apps_load(apps, (int)ARRAY_LEN(apps));
    night = setting("night", 0);
    warm = night ? 256 : 0;
    level = CLAMP(setting("brightness", 100), 20, 100);
    bright = level * 256 / 100;
    int v = setting("volume", -1);
    if (v >= 0) SC(audio, AUDIO_VOLUME, v);
    wallpaper_make();
    wm_init();
    last_input = now;
    if (login_only) guard_login();
    else { desk_init(); dock_init(); overlay_init(); bar_init(); reload(); }
    if ((e = (int)SC(input_attach, P.fd))) die("desktop: input: %s", strerror(e));
    panels_run();
    scene_frame();
    if (!login_only) printf("desktop: %dx%d, ready after %lu ms\n", scr.w, scr.h, (unsigned long)(clock_ms() - t0));
    flush();
    for (;;) {
        now = clock_ms();
        bool busy = tint_tick();
        int wait = session_tick();
        wait = MIN(wait, windows_tick());
        if (!login_only) wait = MIN(wait, overlay_tick());
        busy |= scene_tick();
        if (shot_tick()) wait = MIN(wait, 50);
        wait = MIN(wait, panels_run());
        if (hit_dirty) pointer_refresh();
        scene_frame();
        u64 spent = clock_ms() - now;
        if (busy || scene_pending()) wait = 0;
        if (wait < 16) wait = spent < 15 ? (int)(15 - spent) : 0; /* animations: about 60 frames a second */
        struct msg m;
        u64 until = clock_ms() + (u64)wait;
        int r = port_recv(P.fd, &m, (u64)wait);
        for (int n = 0; !r && n < 400; n++, r = port_recv(P.fd, &m, 0)) {
            if (m.type == MSG_INPUT_KEY) keyboard((struct key_event *)m.d);
            else if (m.type == MSG_INPUT_MOUSE) pointer((struct mouse_event *)m.d);
            else if (m.type == MSG_PROC_EXIT) process_gone(m.d[0]);
            else client(&m);
        }
        spent = clock_ms() - now;
        if (spent < 6 && clock_ms() < until) sleep_ms(6 - spent); /* limits the frame rate, lets damage accumulate */
    }
}
