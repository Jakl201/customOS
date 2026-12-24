# The library

Every program contains the same library. The headers in `/sys/sdk/include` are the reference: each function has its description beside it. In Studio, put the cursor on a name and press `F1`. This page shows how the parts belong together.

| Header | For |
|---|---|
| `<stdio.h>`, `<stdlib.h>`, `<unistd.h>`, … | Standard C and POSIX, see [PORTING.md](PORTING.md) |
| `<xev.h>` | The system itself: files, processes, threads, memory, settings, messages, sound, network |
| `<gfx.h>` | Drawing: shapes, paths, text, pictures, glass |
| `<gui.h>` | Windows, controls, menus, widgets, applications; includes the two above |
| `<picture.h>` | Pictures in files: PNG, JPEG, BMP |
| `<zlib.h>`, `<png.h>`, `<jpeglib.h>`, `<ft2build.h>` | Libraries of other projects: zlib 1.4, libpng 1.6.59, libjpeg-turbo 3.2.2, FreeType 2.15.0 |
| `<code.h>` | A field for long texts and program code |
| `<debug.h>` | A debugger as a library |
| `<project.h>` | Projects of Studio and `xdev` |

## Errors

Functions of `<xev.h>` return a negative error number: `-ENOENT`, `-EACCES`. There is no `errno` for them. `strerror(e)` gives the short text, `error_text(e)` a sentence for people. The POSIX headers follow POSIX: `-1` and `errno`.

## Pictures

```c
#include <gui.h>
#include <picture.h>

struct canvas c;
if (picture_load("/home/Pictures/photo.jpg", &c)) {
    g_over(&u->c, 20, 60, &c, R(0, 0, c.w, c.h), 255);
    picture_save("/home/Pictures/photo.png", &c);
    canvas_free(&c);
}
```

`picture_small(path, 256, &c)` is made for thumbnails, `picture_decode` takes data from memory, for example from the network. The libraries below can be used directly as well; their documentation applies unchanged. `xcc` finds all of them without an option.

## A window

```c
#include <gui.h>

static int n;
static void frame(struct ui *u) {
    ui_titlebar(u, "Counter");
    ui_menu(u, "Counter");
    if (ui_command(u, "Count", "Ctrl+Plus", 0)) n++;
    char s[32];
    snprintf(s, sizeof s, "%d", n);
    if (ui_button(u, R(20, TITLE_H + 20, 160, 32), s)) n++;
}
int main(void) {
    static struct app a = {.title = "Counter", .icon = "app:org.example.counter", .w = 200, .h = 120, .frame = frame};
    return app_run(&a);
}
```

`frame()` describes the whole window every time something happens: input, a change of size, another theme. A control is drawn and asked in the same call; nothing has to be created, connected or freed. From this follow a few rules:

- Keep the state in your own variables. The toolkit remembers only which control is pressed and which field has the cursor.
- A control is known by its place. When something that was drawn earlier in the same frame has to change, set `u->again = true`; the frame is then run once more before it is shown.
- `app_redraw()` asks for a new frame when something has happened elsewhere, for example in `tick` or `on_fd`. An application that shows nothing new uses no processor time.
- `frame()` has to return quickly. Work that takes longer belongs in a thread, see below.
- Colours come from `T` (`T.text`, `T.card`, `T.accent`, …). They follow the theme the user has chosen.

Coordinates are pixels from the upper left corner of the window. The window has no frame of its own: the three round buttons lie on your content, `ui_titlebar`, `ui_header` or `ui_sidebar` leave room for them.

| Want | Call |
|---|---|
| Structure | `ui_sidebar`, `ui_side_item`, `ui_header`, `ui_status`, `ui_card`, `ui_heading` |
| Controls | `ui_button`, `ui_button2`, `ui_switch`, `ui_slider`, `ui_segmented`, `ui_tool` with `ui_capsule` |
| Text | `ui_field`, `ui_search`, `ui_secret`, `ui_text` (wrapped), `ui_code` |
| Lists | draw the lines yourself, `ui_click(u, r)` for each, `ui_scroll` at the end |
| Questions | `ui_dialog`, `ui_prompt`, `ui_filedialog`, `ui_sheet`: call them in every frame while they are open |
| Menus | `ui_menu`, `ui_command`, `ui_separator`, `ui_submenu`; `ui_popup_open` and `ui_popup` for a context menu |
| Movement | `ui_anim` returns a value on its way to another one |
| Files dropped on the window | `.on_drop` |

A menu belongs to the menu bar at the top of the screen. Its commands work with their shortcut even when the menu is closed.

## Drawing

`u->c` is the canvas of the window. `g_fill`, `g_round`, `g_line`, `g_disc`, `g_text`, `g_text_fit` are enough for most things. Anything else is a path:

```c
struct paint p = linear(0xFF2F8BFF, 0xFF7A5CFF, 0, 0, 0, 100);
path_new(20, 60, 1, 1);          /* origin and scale */
path_move(0, 0); path_cubic(30, -40, 70, -40, 100, 0); path_line(50, 80);
g_path(&u->c, &p);
```

Colours are `0xAARRGGBB`. To draw only inside a rectangle set `u->c.clip = r_and(u->c.clip, r)` and restore it afterwards. Symbols (`sym_draw`) and icons (`icon_draw`) have names; those in use are in `app.conf` files and in `user/lib/icons.c`.

## Games

A game needs keys that are held down, and all of them:

```c
static bool on_key(int code, bool down, int ch) { held[code & 255] = down; return true; }  /* true: nobody else gets it */
static struct app a = {.title = "Game", .w = 640, .h = 480, .flags = WIN_KEYS, .frame = frame, .tick = tick, .tick_ms = 16, .on_key = on_key};
```

- `on_key` gets every press, repetition and release before the controls do. `code` is the place of the key (`KEY_W`), `ch` the letter in the layout of the user.
- `WIN_KEYS`: `Ctrl+Space`, `F10` and `Ctrl+Alt` with another key go to the window instead of the desktop. `Super`, `Alt+Tab` and `Alt+F4` stay with the desktop, so the user can always leave.
- When `u->focused` becomes false, forget all held keys: their release goes to another window. A good moment for a pause.
- `u->cursor = CUR_NONE` hides the pointer over the window.
- A game with a main loop of its own runs in a second thread and hands over finished pictures; `ports/freedoom/window.c` is an example.

## The whole screen

`app_fullscreen(true)` gives the window the whole screen, without menu bar, Dock and window buttons; `u->full` says whether it has it. Only the active window gets it, and while another one is active, menu bar and Dock are there again. Always offer a way out: `Escape`, and a button or menu item. `app_watched()`, called once a minute, keeps the screen from being locked while a film is running.

## Work in the background

```c
static struct thread t;
static int done[2];
static void work(void *arg) { /* slow */ write(done[1], "x", 1); }
static void finished(int fd) { char c; read(fd, &c, 1); thread_join(&t); app_redraw(); }
/* in main:  pipe(done); app.fds[app.nfds++] = done[0]; app.on_fd = finished; */
```

`app_run` watches the descriptors in `fds`. Pipes, sockets, ports and terminals can all be there. The example **Fetch** is complete.

Only the main thread may call functions that begin with `ui_`, `g_`, `path_` or `app_`.

## Files

`read_file` and `write_file` handle whole files. `write_file` writes beside the old one and then takes its place, so nobody ever sees half a file. `dir_list` returns a sorted folder. `copy_tree`, `move_tree`, `remove_tree` and `trash_put` work on folders too.

`/home` is always the folder of the user who runs the program. For data of the application use `getenv("APP_DATA")`, see [APPLICATIONS.md](APPLICATIONS.md#data).

`conf_get` and `conf_set` read and change lines of the form `key=value`.

Sticks, cards and drives at USB are folders in `/volumes`. The user opens them, not the application, which needs the permission `files` to read there.

```c
struct volumeinfo v[16];
int n = volumes_mine(v, 16);          /* those this user has open: v[i].path, v[i].label, v[i].bytes */
int e = volume_eject(v[0].path, false); /* writes everything first. -EBUSY: a file on it is still open */
```

`volumes_get` lists all of them, also those that are not open. A stick may be pulled out at any time: then every call for a file on it returns `-EIO`. Names there follow the rules of FAT and exFAT: no `" * / : < > ? \ |`, and capital letters make no difference.

`SYS_utime` with a path and seconds since 1970, or `UTIME_NOW_`, sets when a file was changed. The POSIX headers have `utimensat` and `futimens` for this.

## Programs

```c
char *argv[] = {"wc", "-l", "/home/list.txt", NULL};
int out[2], status;
pipe(out);
int pid = spawn("/bin/wc", argv, (int[]){0, out[1], 2}, 0);
close(out[1]);
/* read from out[0], then */
waitpid(pid, &status, 0);
```

Threads and programs run on all cores of the processor at the same time. What two threads share needs a `mutex`, also on a computer where it seemed to work without. `SYS_cpuload` tells how many cores are in use and how long each one had nothing to do.

A program inherits only the descriptors it is given: three, or more with `posix_spawn` and `posix_spawn_file_actions_adddup2`. There is no `fork`. An application needs the permission `programs` for this.

Programs find each other through ports: `port_open` with a name, `port_find`, `port_send`, `port_recv`. A message has a fixed size. `notify(title, text)` shows a notification.

Programs that exchange a lot use the POSIX headers, in a source file without `<xev.h>`: `mmap` with `MAP_SHARED` on a file or on `memfd_create`, and `socketpair` or `socket(AF_UNIX, …)`. `sendmsg` with `SCM_RIGHTS` hands over open files and memory. See [PORTING.md](PORTING.md).

## Rights

A program runs as the user who started it. `cred_get` says who that is. Something that needs an administrator is done by a program of the system: `admin_start` shows the question for the password and runs a command only after it was answered. An application never sees the password.

## Sound and network

`wav_open`, `wav_read` and `/dev/audio` play sound: 48,000 frames per second, 16 bit, two channels. `sound_wav` plays a file. What was written is heard later; `SC(fdctl, fd, FD_QUEUED, 0)` says how many bytes are still waiting. Whoever shows pictures to a sound subtracts them from what was written and knows what is heard now. `ports/cinema/media.c` does it this way.

`http_get` loads an address, `http://` or `https://`. With `https` the server has to prove who it is; otherwise the result is one of `-ECERTISSUER`, `-ECERTNAME`, `-ECERTDATE` and `-ECERTWEAK`, and nothing was sent. After `-ECERTISSUER`, `tls_signer()` names who signed. Do not repeat such a request without encryption.

`<tls.h>` encrypts any other connection:

```c
int fd = tcp_connect("example.com", 443);
struct tls *t;
int e = tls_open(&t, fd, "example.com");   /* the name the certificate has to be for */
if (!e) { tls_write(t, text, length); n = tls_read(t, buffer, sizeof buffer); tls_close(t); }
close(fd);                                 /* tls_close leaves the descriptor open */
```

`tls_read` returns 0 only if the server has said that this was all. A connection that somebody cut is an error.

`tcp_connect` returns a descriptor for `read` and `write`. Servers use `<sys/socket.h>`.

`wifi_state` and `wifi_list` say what Wi-Fi is doing and which networks are there. `wifi_ask` asks the service `wifid` for something, for example `WIFID_JOIN`, and `wifi_answer` waits for the result. Programs without the right `system` get neither names nor lists. Show a name only after `wifi_name`: strangers choose it. `wifi_look` is for windows, which must not wait.

## What stays the same

The version of the interface is `XEV_VERSION_NUMBER` in `<xev.h>`. Before version 1.0 it may change; the changelog names every change. Programs contain the library, so an old program is affected only when a system call changes.
