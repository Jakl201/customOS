/* Window system protocol (messages to and from the "desktop" port) and the immediate-mode toolkit. */
#pragma once
#include <gfx.h>

enum gui_msg {
    /* client -> server; d[0] = window id unless noted */
    GUI_CREATE = MSG_USER,  /* d: reply port, w, h, flags, min w, min h; then GUI_TITLE */
    GUI_TITLE,              /* s + 4: up to 51 bytes */
    GUI_ICON,               /* s + 4: icon name, also identifies the application */
    GUI_BUFFER,             /* d: win, shm id, w, h */
    GUI_GLASS,              /* d: win, index, count, x << 16 | y, w << 16 | h, radius << 16 | style; takes effect with the next PRESENT */
    GUI_PRESENT,            /* d: win, x, y, w, h */
    GUI_DESTROY,
    GUI_CURSOR,             /* d: win, shape */
    GUI_LIGHTS,             /* d: win, x, y: centre of the close button */
    GUI_DRAG,               /* the press that was just delivered moves the window */
    GUI_ZOOM,               /* d: win, ZOOM_* */
    GUI_SIZE,               /* d: win, w, h: the application wants another size */
    GUI_MENU,               /* d: win, kind | last << 8; s + 8: next 48 bytes of the menu text, see gui.c */
    GUI_POPUP,              /* d: win, x, y: show the menu of kind 1 there */
    GUI_DRAG_FILE,          /* d: win, last << 8; s + 8: next 48 bytes of a list of paths; the press that was just delivered drags files */
    GUI_NOTIFY,             /* d[0]: 1 = last part; s + 4: text, title and body separated by \n */
    GUI_RELOAD,             /* configuration changed: theme, wallpaper, dock */
    GUI_MODE,               /* d: width, height */
    GUI_LIST,               /* d: reply port; answered with GUI_WINDOW messages, id 0 ends the list */
    GUI_READ,               /* d: win (0 = menu bar, menus, Dock and panels), reply port: write what is visible to READ_FILE; also passed on to the client */
    GUI_END,                /* d: POWER_*: ask all windows to close, then switch off or restart */
    GUI_FRAMES,             /* d: reply port; the answer has d: frames drawn since the last question, microseconds for one, for the longest one, milliseconds since then */
    GUI_SHOW,               /* s + 4: icon name; the windows of this application come to the front */
    GUI_OPEN,               /* d: win; s + 4: argument; a widget wants the application it belongs to */
    /* server -> client */
    GUI_CREATED,            /* d: win, w, h */
    GUI_KEY,                /* d: win, code, down, mods, ch */
    GUI_MOUSE,              /* d: win, kind, x, y, buttons | 64 while a file is dragged | mods << 8, wheel, clicks */
    GUI_RESIZE,             /* d: win, w, h, it has the whole screen */
    GUI_CLOSE,              /* the user asked to close; echoed back as a sign of life */
    GUI_FOCUS,              /* d: win, focused */
    GUI_THEME,
    GUI_COMMAND,            /* d: win, kind, hash of menu and entry; hash 0 = the popup was dismissed */
    GUI_DROP,               /* d: win, last << 8; s + 8: next 48 bytes of the dropped paths; the pointer position precedes it */
    GUI_WINDOW,             /* d: id, pid, x, y, w, h, WS_* state; title from s + 28 */
};
enum { MOUSE_MOVE, MOUSE_DOWN, MOUSE_UP, MOUSE_WHEEL, MOUSE_LEAVE };
enum { CUR_ARROW, CUR_TEXT, CUR_HAND, CUR_H, CUR_V, CUR_NWSE, CUR_NESW, CUR_MOVE, CUR_CROSS, CUR_NONE }; /* CUR_NONE: for games, as long as the pointer is over their picture */
enum { WS_FOCUS = 1, WS_MIN = 2, WS_MAX = 4, WS_SNAP = 8, WS_MOVES = 16, WS_FULL = 32 }; /* WS_MOVES: on its way to the place and size that are listed */
enum { ZOOM_TOGGLE, ZOOM_FULL, ZOOM_BACK, ZOOM_WATCHED }; /* between the size of the user and the work area; the whole screen, and back; nobody touches anything because somebody watches */
#define WIN_FIXED 1         /* not resizable */
#define WIN_KEYS 4          /* a game: Ctrl+Space, F10 and Ctrl+Alt+... go to the window and not to the desktop */
#define WIN_WIDGET 2        /* a widget: lies on the desktop. Only for programs that the desktop has started as one, see widget_run() */

#define READ_FILE "/tmp/.window"     /* made by the program that asks, which may belong to another user */
void read_answer(const char *text, size_t n);
struct glass_region { struct rect r; int radius, style; };

/* ---- look: colours are straight ARGB, many of them translucent so they work on glass too ---- */
struct theme { bool dark; u32 bg, card, fill, hover, line, text, muted, faint, accent, on_accent, select, danger, good; };
extern struct theme T;
void theme_load(void);
u32  theme_accent(int i, const char **name);   /* 0 when i is out of range */
#define WIN_RADIUS 22
#define SIDE_INSET 8
#define TOOL_H 56           /* height of a unified toolbar */
#define TITLE_H 40          /* height of a plain title bar */

/* ---- toolkit ---- */
struct ui {
    struct canvas c;
    int w, h;
    int mx, my;             /* pointer, -1 when outside */
    bool down, pressed, released, right, dbl, focused;
    bool carry;             /* a file is being dragged over the window */
    bool full;              /* the window has the whole screen, see app_fullscreen() */
    int wheel;
    int key, ch, mods;      /* key press being delivered in this frame, 0 = none */
    int cursor;
    u64 now;                /* ms */
    u64 active, focus;      /* widget ids */
    int press_x, press_y;
    bool again;             /* run another frame right away, before showing this one */
    bool moving;            /* an animation is running: next frame in a few milliseconds */
    struct rect live;       /* the part of the window that takes pointer input now */
    int ng;
    struct glass_region g[12]; /* regions through which the desktop shows, set again in every frame */
    int lx, ly;             /* centre of the close button */
    int grip;               /* height of the area at the top that moves the window */
};
bool ui_hover(struct ui *u, struct rect r);
bool ui_click(struct ui *u, struct rect r);     /* pressed and released inside */
u64  ui_id(struct rect r);
float ui_anim(struct ui *u, u64 id, float target, float ms); /* value moving smoothly towards target */

/* window structure */
struct rect ui_sidebar(struct ui *u, int width);             /* inset glass panel; returns the area below the window buttons */
void ui_titlebar(struct ui *u, const char *title);           /* plain centred title */
void ui_toolbar(struct ui *u, struct rect r);                /* fades out what scrolls below a toolbar */
void ui_header(struct ui *u, int right, const char *title, const char *note); /* toolbar of a window without sidebar; right: where its buttons start */
void ui_status(struct ui *u, struct rect r, const char *left, const char *right); /* bar at the lower edge */
void ui_glass(struct ui *u, struct rect r, int radius, int style); /* lets the desktop shine through */
void ui_capsule(struct ui *u, struct rect r);                /* floating glass group for toolbar buttons */
bool ui_tool(struct ui *u, struct rect r, const char *symbol, bool on, bool enabled);
bool ui_side_item(struct ui *u, struct rect r, const char *symbol, const char *label, bool selected);
void ui_heading(struct ui *u, int x, int y, const char *text);

enum { BTN_NORMAL, BTN_PRIMARY, BTN_DANGER };
bool ui_button(struct ui *u, struct rect r, const char *label);
bool ui_button2(struct ui *u, struct rect r, const char *label, int kind, bool enabled);
bool ui_switch(struct ui *u, struct rect r, bool *v);         /* the switch alone, right-aligned in r */
bool ui_slider(struct ui *u, struct rect r, int *v, int max); /* true while it changes */
bool ui_segmented(struct ui *u, struct rect r, const char *const *labels, int n, int *sel); /* a label starting with ':' is a symbol */
int  ui_field(struct ui *u, struct rect r, char *buf, size_t cap, const char *hint);  /* 1 = changed, 2 = enter */
int  ui_search(struct ui *u, struct rect r, char *buf, size_t cap, const char *hint); /* same, as a glass capsule */
int  ui_line(struct ui *u, struct rect r, int font, char *buf, size_t cap, const char *hint); /* just the text, without a frame */
int  ui_secret(struct ui *u, struct rect r, char *buf, size_t cap, const char *hint); /* a field for a password: dots, changed only at its end */
int  ui_password(struct ui *u, struct rect r, char *buf, size_t cap, const char *hint, u32 col); /* the same without a frame */
void ui_focus(struct ui *u, const char *buf);
void ui_select(int from, int to);                            /* selection of the focused field */
/* Vertical scroll state for a region; draws the bar and returns the (clamped) offset. */
int  ui_scroll(struct ui *u, struct rect view, int content, int *off);
void ui_card(struct ui *u, struct rect r);
int  ui_text(struct ui *u, int font, struct rect r, const char *s, u32 col, bool draw); /* word-wrapped; returns the height */

/* Modal sheets. ui_dialog returns -1 while open, otherwise the button index; buttons[0] is the default one. */
int  ui_dialog(struct ui *u, const char *icon, const char *title, const char *text, const char *const *buttons, int n);
int  ui_prompt(struct ui *u, const char *title, char *buf, size_t cap, const char *const *ok_cancel, bool first);
int  ui_filedialog(struct ui *u, const char *title, char *path, size_t cap, bool save); /* -1 open, 0 cancelled, 1 accepted */
struct rect ui_sheet(struct ui *u, int w, int h);            /* an own sheet: call in every frame while it is open, draw into the result, */
void ui_sheet_end(struct ui *u, bool done);                  /* and end it with this */
bool sheet_open(struct ui *u);                               /* used by gui.c: input is withheld from the window below */
void sheet_frame_begin(struct ui *u);
void sheet_frame_end(struct ui *u);

/* ---- menus: the global menu bar and context menus are described by calls made in every frame ---- */
enum { CMD_OFF = 1, CMD_ON = 2 };
void ui_menu(struct ui *u, const char *title);               /* starts a menu in the menu bar */
void ui_submenu(struct ui *u, const char *title);
void ui_submenu_end(struct ui *u);
bool ui_command(struct ui *u, const char *label, const char *keys, int flags); /* true when chosen, or when its shortcut was pressed */
void ui_separator(struct ui *u);
void ui_edit_commands(struct ui *u);                         /* cut, copy, paste, select all: arrive as Ctrl+X, C, V, A at the focused text */
void ui_edit_menu(struct ui *u);                             /* an Edit menu with just these */
void ui_popup_open(struct ui *u, const char *id);            /* at the pointer */
bool ui_popup(struct ui *u, const char *id);                 /* true: describe the entries, then call ui_popup_end */
void ui_popup_end(struct ui *u);
u32  menu_hash(const char *menu, const char *entry);
bool key_matches(const char *keys, int code, int ch, int mods);

/* ---- applications ---- */
struct app {
    const char *title, *icon;
    int w, h, min_w, min_h;
    u32 flags;
    void (*frame)(struct ui *);
    void (*tick)(void);     /* called every tick_ms; return via app_redraw() to repaint */
    int tick_ms;
    int fds[8], nfds;       /* extra descriptors to watch; may change while the application runs */
    void (*on_fd)(int fd);
    bool (*on_close)(void); /* return false to stay open */
    void (*on_drop)(const char *paths); /* files were dropped on the window, one path per line; the pointer is up to date */
    bool (*on_key)(int code, bool down, int ch); /* for games: every press, repetition and release of a key, before anything else gets it; true: that was all. When the window loses the focus (ui.focused), releases are no longer reported */
};
void app_prepare(struct app *a);                /* makes app_title() usable before app_run() */
int  app_run(struct app *a);
void app_redraw(void);
void app_quit(void);
void app_title(const char *t);
void app_resize(int w, int h);
void app_fullscreen(bool on);                   /* the whole screen without a menu bar, Dock and window buttons, as long as the window is active; ui.full tells. The application gives a way back: Escape */
void app_watched(void);                         /* for films, once a minute: the screen is not locked while this window is active */
void app_drag_file(const char *paths);          /* turns the current press into a file drag; one path per line */
#define DRAG_MAX 4096
int  desktop_port(void);
void desktop_send(int type, int a, int b, int c);

int  admin_start(const char *reason, char *const argv[], const char *input); /* runs a program as the system once an administrator agrees; -> pid of the question, its status is that of the program (2: refused) */

/* ---- applications (apps.c) ---- */
#define MAX_APPS 96
#define USER_APPS "/home/Applications"
#define APP_DATA "/home/.apps"                  /* each application has a folder of its own in there; getenv("APP_DATA") names it */
struct appinfo { char exec[128], name[32], icon[48], group[24], desc[96], id[40], dir[112], version[16], author[48], types[384], look[48], command[24]; u32 deny; }; /* from id on only for installed ones; look: their "icon="; command: it runs in the Terminal under this name */
int  apps_load(struct appinfo *out, int max);
void apps_forget(void);                                   /* look again at the next question */
u32  apps_generation(void);                               /* another number after something was installed or removed */
const struct appinfo *app_find(const char *icon_exec_id_or_folder);
const struct appinfo *app_for(const char *path, int nth); /* installed applications for this kind of file, NULL = no more */
const char *app_read(const char *dir, struct appinfo *a); /* the application in this folder; NULL, or what is wrong with it */
int  app_start(const char *exec, char *const args[]);     /* with the permissions it has asked for; args without the name, ends with NULL */
int  app_open(const char *exec, const char *file);        /* the user has chosen this file for it: it may read and change it, whatever its permissions are */
int  app_spawn(const struct appinfo *a, char *const args[]); /* like app_open as a child to wait for; the folder need not be installed (app_read) */
struct app_env { struct spawn_opts o; char *env[64], id[64], dir[160], home[160], real[128]; };
int  app_environment(const struct appinfo *a, struct app_env *e); /* what it is started with: for spawn_with(), when more has to be chosen. *e must live until then */
u32  app_permission(const char *name);                    /* -> DENY_* */
const char *app_permission_text(int i, u32 *deny);        /* NULL after the last one */
u32  app_refused(const char *id);                         /* what the user has taken away from it */
int  app_refuse(const char *id, u32 deny);                /* counts from its next start on */
int  app_remove(const struct appinfo *a, bool data);
struct widgetinfo { char exec[128], name[24], title[32], desc[96], app[32], icon[48], key[72]; int size; };
enum { WIDGET_SMALL, WIDGET_WIDE, WIDGET_LARGE };         /* 158 x 158, 334 x 158, 334 x 334 */
int  widgets_load(struct widgetinfo *out, int max);
#define WIDGET_RADIUS 30
static inline struct rect widget_size(int size) { return (struct rect){0, 0, size == WIDGET_SMALL ? 158 : 334, size == WIDGET_LARGE ? 334 : 158}; }
/* A program that offers widgets calls widget_run() first in main(). When the desktop has started it to show one of them, the call returns
 * its exit status when the widget ends; otherwise -1, and the program goes on as usual. A widget gets clicks; dragging moves it on the desktop. */
struct widget { const char *name; void (*frame)(struct ui *); void (*tick)(void); int tick_ms; }; /* name as in "widget=" of app.conf */
int  widget_run(const struct widget *list, int n, int argc, char **argv);
void widget_ground(struct ui *u, u32 colour);             /* the usual tile on glass; colour 0: that of the theme */
void widget_open(const char *argument);                   /* starts the application the widget belongs to, NULL: without an argument */
struct xapp { struct appinfo app; u8 *bytes; size_t len; u64 size; u32 files; }; /* a package; app.exec is only the name of the file */
const char *xapp_open(const char *file, struct xapp *x);  /* NULL, or what is wrong with it */
bool xapp_file(const char *name);                         /* does it end like a package? .xvapp, before version 0.8 .xapp */
bool xapp_peek(const char *file, struct appinfo *a);      /* only what is at its beginning, without checking the rest: for lists */
const u8 *xapp_data(const struct xapp *x, const char *name, u32 *size); /* a file in the opened package */
void xapp_close(struct xapp *x);
int  xapp_install(const struct xapp *x, bool everybody);
int  xapp_build(const char *dir, const char *out, const char **why);

/* ---- files ---- */
int  dir_list(const char *path, struct dirent **out, bool hidden); /* sorted, directories first; returns the count, caller frees */
const char *file_icon(const char *path, u32 type);
const char *file_kind(const char *path, u32 type);
void file_label(const char *path, char *out, size_t cap);    /* name to show: applications without path */
void open_path(const char *path);               /* with the matching application */
bool bmp_load(const char *path, struct canvas *c);   /* only BMP; <picture.h> reads PNG and JPEG as well */
extern bool (*icon_picture)(const char *path, struct canvas *c); /* reads the pictures of applications: bmp_load, or picture_load for PNG as well */
bool bmp_decode(const u8 *data, size_t n, struct canvas *c);
int  bmp_save(const char *path, const struct canvas *c);

bool next_path(const char **list, char *out, size_t cap); /* takes one line from a list of paths */
void date_label(char *out, size_t cap, i64 t);  /* "Today at 16:35" */

/* clipboard, shared through /tmp: text, or files as a list of paths */
void clip_set(const char *s, size_t n);
char *clip_get(void);
void clip_set_files(const char *paths, bool cut);
bool clip_has_files(void);
char *clip_get_files(bool *cut);                /* NULL when the clipboard holds no files */

/* wallpapers */
int  wallpaper_list(int i, const char **id, const char **name);
void wallpaper_draw(struct canvas *c, const char *id, bool dark);
