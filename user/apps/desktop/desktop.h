/* The desktop process: compositor, window manager and shell (menu bar, dock, panels, desktop icons). */
#pragma once
#include <gui.h>

#define BAR_H 28
#define GAP 8                   /* between tiled windows and the edges of the work area */
#define MAX_WINS 64
#define INSTALLER "/apps/installer"
#define MAX_GLASS 12

/* ---- scene ---- */
enum { Z_DESK = 0, Z_WIDGET = 10, Z_WIN = 1000, Z_SNAP = 2000, Z_DOCK = 3000, Z_BAR = 4000, Z_PANEL = 5000, Z_MENU = 6000, Z_TOAST = 7000, Z_HUD = 8000, Z_DRAG = 9000, Z_GUARD = 10000 };
enum shadow { SH_NONE, SH_WINDOW, SH_IDLE, SH_MENU, SH_PANEL, SH_DOCK, SH_TILE, SH_COUNT };
enum { FX_NONE, FX_SCALE, FX_GENIE };

struct plate { struct canvas c; struct rect at; bool dirty; };      /* rendered glass and the place it was made for */
struct frect { float x, y, w, h; };
struct layer {
    int z, radius, shadow, ng;
    bool on, added;
    bool window;                /* body clipped to the radius, shadow around the body; otherwise shadows follow the glass */
    bool solid;                 /* opaque except for the glass and the corners */
    struct rect r;              /* body in screen coordinates */
    struct canvas *px;          /* content, same origin as the body */
    struct glass_region g[MAX_GLASS];
    struct plate p[MAX_GLASS];
    void (*under)(struct layer *, struct canvas *);
    void (*over)(struct layer *, struct canvas *);
    bool (*hit)(struct layer *, int x, int y);                      /* body coordinates; NULL: anywhere on the glass */
    void (*mouse)(struct layer *, int kind, int x, int y, int buttons, int wheel, int clicks);
    struct { int kind, ms, margin; u64 t0; struct frect a, b; float fa, fb; struct canvas pic; void (*done)(struct layer *); } fx;
};
extern struct canvas scr, wall;
extern bool hit_dirty;          /* layers appeared, moved or vanished: look below the pointer again */
extern u64 now;                 /* time of the current frame, ms */
extern int mx, my;
extern bool login_only;         /* this process only asks who it is */
extern u64 last_input;
extern int bright, warm, fade;  /* 0..256 */

bool display_open(void);
void layer_add(struct layer *l);
void layer_remove(struct layer *l);
void layer_sort(void);
void layer_show(struct layer *l, bool on);
void layer_damage(struct layer *l);
struct layer *layer_at(int x, int y);
void layer_fx(struct layer *l, int kind, int ms, struct frect from, struct frect to, float fa, float fb, void (*done)(struct layer *));
static inline struct frect FR(struct rect r) { return (struct frect){(float)r.x, (float)r.y, (float)r.w, (float)r.h}; }
struct frect grown(struct rect r, float k);                         /* scaled around the centre */
void damage(struct rect r, int z);                                  /* z of the layer that changed; glass above it follows */
void damage_all(void);
void scene_expose(void);                                            /* brightness or tint changed */
bool scene_tick(void);                                              /* true while something moves */
bool scene_pending(void);
void scene_frame(void);
void scene_report(int reply);                                        /* answers GUI_FRAMES */
void cursor_set(int shape);
void cursor_moved(int ox, int oy);
void wallpaper_make(void);
bool bar_on_light(void);                                            /* the wallpaper is light behind the menu bar */
void farewell(const char *text);

/* ---- panels: shell surfaces drawn with the toolkit ---- */
struct panel {
    struct layer l;
    struct canvas px;
    struct ui u;
    void (*frame)(struct ui *);
    bool dirty, keys;           /* keys: receives the keyboard while open */
    bool drawing, moved;        /* a frame is being drawn; a new place was asked for meanwhile */
    struct rect next;           /* this one */
    float ax, ay;               /* the point it grows out of */
    int blink;
};
void panel_init(struct panel *p, int z, int shadow, void (*frame)(struct ui *));
void panel_place(struct panel *p, struct rect r);
void panel_open(struct panel *p, struct rect r, float ax, float ay); /* grows out of the point (ax, ay), 0..1 inside the panel */
bool panel_shown(const struct panel *p);                             /* open and not on its way out */
void panel_close(struct panel *p);
void panel_key(struct panel *p, const struct key_event *k);
void panel_mouse(struct layer *l, int kind, int x, int y, int btn, int wheel, int clicks);
int  panels_run(void);          /* draws dirty panels; returns ms until one wants a frame */
void panels_dirty(void);        /* theme or data changed */
void panels_read(struct readout *o);

/* ---- windows ---- */
struct script { char s[4096]; size_t n; };
struct win {
    struct layer l;             /* first member; l.r is what is on the screen */
    int id, port, pid;
    struct rect want, asked;    /* where the window should be; the geometry the client is drawing for right now */
    struct rect restore;        /* geometry before zooming or tiling */
    char title[64], icon[48];
    u32 flags;
    int min_w, min_h, lx, ly, cursor;
    struct canvas buf, next;    /* client surface in shared memory; next: announced but not drawn yet */
    struct glass_region staged[MAX_GLASS];
    int nstaged;
    struct tile *tile;          /* set for a widget: it is not in z[] and only a part of the requests works */
    bool restage, shown, minimized, hidden, maximized, snapped, waiting, full;
    struct canvas thumb;        /* picture for the dock while minimised */
    struct { struct rect from, to; u64 t0; int ms; } anim; /* geometry moving to a new place */
    u64 asked_at, kill_at;      /* deadline for answering a close request */
    struct script menu[2], menu_in[2]; /* menu bar and context menu, as text; the second pair is still arriving */
};
extern struct win *z[MAX_WINS]; /* bottom to top */
extern int nz;
extern struct win *focus;
struct win *widget_window(const struct msg *m, struct rect r, struct tile *t); /* answers GUI_CREATE of a widget */
void widget_window_free(struct win *w);
void widget_mouse(struct win *w, int kind, int x, int y, int btn, int wheel, int clicks);
void to_client(struct win *w, int type, int a, int b, int c, int d, int e, int f);
void client(struct msg *m);
void process_gone(int pid);
void crashed(int pid, const char *icon);     /* tells about it if this process has crashed */
struct rect work_area(void);
void win_focus(struct win *w);
void win_minimize(struct win *w);
void win_maximize(struct win *w, bool on);
void win_full(struct win *w, bool on);       /* the whole screen */
void win_snap(struct win *w, int side);     /* -1 left, 1 right */
void win_center(struct win *w);
void win_close(struct win *w);
bool win_visible(const struct win *w);
void windows_refit(void);
void show_desktop(void);
void app_hide(const char *icon, bool others);
void app_show(const char *icon);            /* NULL: every application */
void app_quit_all(const char *icon);
void drag_file(const char *paths);          /* attaches files to the pointer, one path per line */
void pointer(const struct mouse_event *e);
extern int mouse_speed;                 /* pixels for a hundred steps of the mouse */
void pointer_refresh(void);                 /* the scene changed below the pointer */
void keyboard(const struct key_event *k);
int  windows_tick(void);
void wm_init(void);

/* ---- login, first start and lock (guard.c) ---- */
bool guard_active(void);                    /* it has the screen, the pointer and the keyboard */
void guard_login(void);                     /* asks who it is, or sets up the first account; ends the process with SESSION_USER + uid */
void guard_lock(void);
void guard_key(const struct key_event *k);
void guard_power(void);
void guard_refit(void);
int  guard_tick(void);

/* ---- session (main.c) ---- */
void log_out(void);
void launch(const char *exec, const char *arg);
void launch_for(const char *exec, const char *arg);   /* the same for a program: a file in arg is not opened up to the application */
void session_end(int how);
bool installing(void);                      /* a drive is being written: the computer has to stay on */
void reload(void);                          /* the configuration changed */
void appearance(bool dark);
int  setting(const char *key, int fallback);
void setting_store(const char *key, int v);
void screenshot(void);
bool night_on(void);
void night_set(bool on);
void brightness_set(int percent);           /* 20..100 */
int  brightness(void);

/* ---- shell ---- */
extern struct appinfo apps[MAX_APPS];
extern int napps;
const struct appinfo *app_by_icon(const char *icon);

/* menubar.c */
void bar_init(void);
void bar_layout(void);
void bar_changed(void);                     /* another window became active or changed its menus */
void bar_tick(void);                        /* once a second */
bool menu_active(void);
void menu_close(void);
void menu_mouse(int down, int up, bool moved);
void menu_key(const struct key_event *k);
void menu_open_bar(void);                   /* from the keyboard */
void menu_popup(const char *script, int x, int y, struct win *w, void (*pick)(const char *label));
bool server_command(const char *menu, const char *label); /* entries of the menus the desktop provides */

/* dock.c */
void dock_init(void);
void dock_layout(void);
void dock_launched(const char *icon);       /* bounces until a window appears */
struct rect dock_slot(struct win *w);       /* where a minimised window goes */
bool dock_drop(const char *paths);          /* at the pointer */
bool dock_has(struct layer *l);
void dock_reload(void);
int  dock_space(void);                      /* height it takes from the screen */
void dock_badge(void);                      /* the trash changed */

/* overlay.c */
enum { ST_NONE, ST_VOLUME, ST_POWER, ST_NETWORK, ST_WIFI, ST_SEARCH, ST_CONTROL, ST_CLOCK };
void overlay_init(void);
void overlay_reload(void);
void apps_toggle(void);
void status_toggle(int which, int x);       /* x: centre of the item in the menu bar */
int  status_open(void);
bool overlays_open(void);
bool overlay_owns(struct layer *l);
void overlays_close(void);
bool overlay_key(const struct key_event *k);
int  overlay_tick(void);
void overlay_refit(void);
void toast(const char *title, const char *body);
void toast_from(const char *icon, const char *title, const char *body);
void confirm(const char *icon, const char *title, const char *text, const char *button, void (*yes)(void));
bool confirming(void (*yes)(void));     /* this question is on the screen */
void power_button(void);                /* the one of the computer */
void about_app(const char *icon);
void hud(const char *symbol, int percent);
bool switcher_active(void);
void switcher_step(int dir);
void switcher_commit(void);
void volume_change(int delta, bool toggle_mute);
extern struct netinfo net;
extern struct wifiview air;
void wifi_tick(void);                   /* once a second */
extern struct audioinfo snd;

/* widgets.c */
void widgets_init(void);
void widgets_layout(void);                  /* the size of the screen or the list of applications changed */
void widgets_tick(void);                    /* once a second */
void widgets_show(bool on);
bool widgets_shown(void);
void widgets_edit(bool on);                 /* with the gallery */
bool widgets_editing(void);
void widgets_theme(void);
bool widgets_key(const struct key_event *k);
bool widget_create(const struct msg *m);    /* false: this process is no widget */
void widget_ready(struct win *w);           /* it has drawn itself for the first time */
void widget_launch(struct win *w, const char *arg);
bool widget_gone(int pid);
struct win *widget_by_id(int id);
void widgets_read(struct readout *o);
struct builtin { const char *name; void (*frame)(struct ui *); int every; }; /* seconds between two pictures */
extern const struct builtin builtins[];     /* desk.c */
bool desk_covers(struct rect r);            /* there are icons below it */

/* desk.c */
void desk_init(void);
void desk_layout(void);
void desk_tick(void);                       /* once a second */
void desk_reload(void), desk_settings(void);
bool desk_drop(const char *paths);
bool desk_key(const struct key_event *k);
const char *desk_menus(void);               /* menu bar entries while no window is active */
void desk_command(const char *menu, const char *label);
bool desk_has(struct layer *l);
void desk_unselect(void);
void desk_read(struct readout *o);
void desk_finish(void);                     /* before the session ends: waits for files that are being copied */

/* sticks.c */
int  sticks_tick(void);                     /* mounts what is plugged in; ms until it wants to be called again */
void stick_eject(const char *path);
