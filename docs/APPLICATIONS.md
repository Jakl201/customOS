# Applications

An application is a folder with a file `app.conf`. There is no registry and no installer: when the folder is there, the application is installed, when it is gone, it is not.

| Place | For |
|---|---|
| `/apps/ID` | everybody; only an administrator can put one there |
| `/home/Applications/ID` | the user it belongs to |

The name of the folder is the `id`. During development the folder may be anywhere; `xdev run` and `xpkg run FOLDER` start it from there, with the same permissions.

## app.conf

```
id=org.example.notes
name=Notes
version=1.2
exec=notes
author=Ada Lovelace
category=Productivity
description=Short texts that are there again the next time.
icon=tile:doc.text:E8A317
types=.note
permissions=sound
```

| Key | |
|---|---|
| `id` | Needed. 3 to 39 letters, digits, `.`, `-`, `_`. It never changes: the data of the application belong to it. |
| `name` | Needed. What people read, up to 31 bytes |
| `exec` | Needed. File name of the program in this folder |
| `version` | Shown, and compared by eye. Without it: 1.0 |
| `author`, `description` | Shown before the installation |
| `category` | `Productivity`, `Creativity`, `Utilities`, `Games`, `System` or `Other`; another word makes a category of its own |
| `icon` | `tile:SYMBOL:RRGGBB`, a white symbol on a coloured tile, or the name of a PNG, JPEG or BMP file in the folder, best with 256 × 256 pixels |
| `types` | Endings of files it opens, separated by commas. The Finder offers the application for such files, and opens them with it if the system has nothing for them. |
| `permissions` | See below |
| `widget` | See below; there may be several lines |
| `command` | For programs of the Terminal: the name of the command, up to 23 letters, digits, `-` and `_`. The shell finds it as soon as the application is installed; commands of the system come first. Opened from the desktop, it runs in a Terminal window. |
| `requires` | The oldest version of Xevyron OS it works with, for example `0.8` |

Empty lines and lines that begin with `#` are skipped. `xpkg check FILE` says what is wrong.

## Permissions

An application may always show windows, read what is part of the system, use its own data folder, and read and change a file the user has opened with it. The kernel refuses everything else unless `app.conf` asks for it:

| Word | Allows |
|---|---|
| `network` | connections |
| `files` | all files of the user, and reading what the windows of other applications show |
| `sound` | playing sounds |
| `programs` | starting other programs |
| `system` | volume, keyboard layout, resolution, restart, switching off |
| `code` | running machine code that the application creates itself, as fast interpreters do |

The file the user has opened with the application (`argv[1]`) is always open to it, and only this file, not its neighbours. `write_file` takes care of that. The choice of files in `ui_filedialog` needs `files`.

The user sees the list before the installation and can take single ones away in **System Settings › Applications**. Calls then fail with `-EACCES` or `-EPERM`, so check results. What a program starts has no more permissions than the program itself.

## Data

`getenv("APP_DATA")` is a folder that belongs to the application alone. It exists before the program starts. Use it for settings, caches and whatever the user does not see as a file. It is kept when a new version is installed, and removed with the application only if the user wants that.

## Widgets

```
widget=goal|Daily Goal|small|How far you are today
```

is `NAME|TITLE|SIZE|DESCRIPTION`. Sizes: `small` 158 × 158, `wide` 334 × 158, `large` 334 × 334. The user finds it with **Edit Widgets…** in the context menu of the desktop, puts it where it fits, and the place is remembered.

The same program shows the window and the widget:

```c
static void goal_frame(struct ui *u) {
    widget_ground(u, 0);                         /* the tile, in the colours of the theme */
    g_text_fit(&u->c, F_LARGE, R(16, 16, u->w - 32, 30), "3 / 8", T.text, -1);
    if (ui_click(u, R(0, 0, u->w, u->h))) widget_open(NULL);  /* opens the application */
}
static void goal_tick(void) { app_redraw(); }

int main(int argc, char **argv) {
    static const struct widget list[] = {{"goal", goal_frame, goal_tick, 5000}};
    int r = widget_run(list, 1, argc, argv);     /* -1: started as an ordinary program */
    if (r >= 0) return r;
    /* ... app_run() as usual ... */
}
```

A widget is a process of its own. If it crashes, the desktop and the other widgets go on. Keep `tick_ms` as long as possible, and read files again there: the window of the application may have changed them.

## Packages

`xdev package`, or `xpkg build FOLDER FILE.xvapp`, makes one file out of the folder. The folders `src` and `test` are left out.

A double-click on the file shows the application and installs it, for one user or for all. The Finder shows installed applications of both kinds under **Applications**. Packages in `/sys/packages` are offered in **System Settings › Applications** under *Ready to Install*; the system comes with Freedoom and Lua there. Until version 0.7 the ending was `.xapp`. Such files are the same and still open.

The format of a `.xvapp` file, all numbers with the lowest byte first:

| Bytes | |
|---|---|
| 0 | `XAPP` |
| 4 | version of the format, 1 |
| 8 | number of files |
| 12 | 0 |
| 16 | SHA-256 of everything from byte 48 on |
| 48 | the files, one after the other: length of the name (2), flags (2, 1 = program), size (4), name, content |

`xpkg build` puts `app.conf` first, so that a list of packages can be shown without reading them whole.

The checksum detects damage. It does not say who made the package; there are no signatures yet. That is why permissions are shown and enforced.
