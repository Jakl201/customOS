# NovaOS

A graphical operating system for 64-bit PCs, written from scratch in C and assembly. It has its own UEFI boot loader, kernel, file system, network stack, sound driver, window system and applications. No part of it is based on Linux, BSD or Windows, and nothing in the desktop is a web page.

![Desktop with Finder and Terminal](docs/desktop.png)

| Light appearance, Control Center | Applications |
|---|---|
| ![Light appearance](docs/light.png) | ![Applications](docs/applications.png) |

NovaOS is developed and tested in the QEMU emulator. It has not been tried on a physical computer.

## Start it

Double-click `NovaOS.bat`, or run:

```powershell
python run.py
```

This builds what changed and opens NovaOS in a window. Files you create in `/home` are kept between runs. To shut down, choose **Shut Down…** in the NovaOS menu (the star at the upper left), or type `shutdown` in the Terminal. `Ctrl+Alt+G` releases the mouse and keyboard from the window.

`python run.py --help` lists the options: memory size, sound, port forwarding, debugging.

### Requirements

Python 3 with Pillow and NumPy (used by the test suite to examine pictures and sound), LLVM (clang, lld), NASM and QEMU. With [Scoop](https://scoop.sh) on Windows:

```powershell
scoop install llvm nasm qemu
```

Build products, including the disk image with your files, are in `%LOCALAPPDATA%\NovaOS`. Set `NOVA_BUILD` to use another folder.

| Command | Effect |
|---|---|
| `python build.py` | Build what changed and update the disk image. Your files in `/home` and `/etc` are kept. |
| `python build.py --fresh` | Create a new disk image. **Deletes everything stored in NovaOS.** |
| `python tools/test.py` | Run the complete test suite in parallel virtual machines and write [TEST_RESULTS.md](TEST_RESULTS.md) |
| `python tools/test.py finder_files terminal` | Run single test groups |

## The desktop

- **Menu bar.** It belongs to the active application: its name, then its own menus, all of them working. On the right are sound, network, power, search, Control Center and the clock with calendar and notifications.
- **Dock.** Icons grow under the pointer, running applications have a dot, minimised windows sink into it as small pictures. Drag icons to reorder them, right-click to keep or remove one, drop files on the Trash.
- **Windows.** Move, resize, minimise, zoom and tile them, with the mouse or the keyboard. Drag a window to the left, right or upper edge of the screen to tile it.
- **Appearance.** Light and dark, seven accent colours, four wallpapers drawn by the system, or a picture of your own.
- **Widgets.** Clock, calendar, and the load of processor, memory and disk.

| Application | What it does |
|---|---|
| **Finder** | Icon and list view, sidebar, path bar, search, Recents, Trash with Put Back, Quick Look, drag and drop, undo |
| **Terminal** | Tabs, scrollback, search, selection; 55 commands with `help`, completion, pipes and redirection |
| **Text Editor** | Undo, find and replace, wrapping, syntax colours |
| **System Settings** | Network, sound, display, appearance, wallpaper, Dock, keyboard, time, storage |
| **System Monitor** | Live graphs, processes, devices |
| **Web Viewer** | Pages over plain HTTP, forms, bookmarks, history |
| **Paint, Player, Calculator, Snake** | Pictures (BMP), music (WAV), sums with functions, a game |

### Terminal

`help` lists the commands, `help NAME` explains one. `fastfetch` shows the NovaOS star next to version, computer, processor, graphics, memory, disk, sound and network. Every line is read from the running system; what the computer does not have is left out.

### Shown only when it is real

The menu bar shows a network cable instead of Wi-Fi and a power plug instead of a battery, because that is what the virtual computer has. NovaOS has no Wi-Fi driver. It recognises a battery, but cannot read its charge yet. The widgets show measured values; there is no invented weather.

### Shortcuts

| Keys | Action |
|---|---|
| `Super` or `Ctrl+Space` | All applications, type to search |
| `Alt+Tab` | Switch windows |
| `F10` | Menu bar, then the arrow keys |
| `Super` + arrows | Tile left or right, zoom, minimise |
| `Super+D`, `Super+M`, `Super+H` | Show the desktop, minimise the window, hide the application |
| `Super+W` or `Alt+F4`, `Super+Q` | Close the window, quit the application |
| `Super+E`, `Super+T`, `Super+I` | Finder, Terminal, System Settings |
| `Super+S` | Screenshot to `/home/Pictures` |
| `Ctrl+Alt+Del` | System Monitor |

`Super` is the key with the Windows logo. When Windows keeps it for itself, use the mouse or the shortcuts with `Ctrl` and `Alt`. **Help** in the menu bar opens the complete list.

## Below the desktop

- **Kernel:** preemptive multitasking for programs and threads, a separate protected address space per process, memory allocated on first use, 65 system calls.
- **Storage:** NovaFS, a journaling file system that stays consistent after a power cut; SATA disks, GPT partitions.
- **Network:** Ethernet, ARP, IPv4, ICMP, UDP, TCP, DHCP, DNS, HTTP client and server.
- **Sound:** Intel HD Audio, several programs at the same time.

## Main limits

- One processor core. No USB, NVMe, Wi-Fi or 3D acceleration, so most real computers would not work.
- No user accounts or file permissions: every program can read and change every file.
- No encryption. The Web Viewer opens `http` pages only, without scripts or style sheets, and most of today's web needs `https`.
- Pictures are BMP only, sounds WAV only.

The full list is in [TODO.md](TODO.md).

## Documentation

- [ARCHITECTURE.md](ARCHITECTURE.md): how it works and why it was built this way
- [ROADMAP.md](ROADMAP.md): what is done and what comes next
- [TODO.md](TODO.md): open tasks and known limits
- [CHANGELOG.md](CHANGELOG.md): changes by version
- [DEVELOPMENT_LOG.md](DEVELOPMENT_LOG.md): problems found, causes and fixes
- [TEST_RESULTS.md](TEST_RESULTS.md): latest full test run

## Typefaces

Two free typefaces are included, converted to the font format of NovaOS: **Aileron** by Sora Sagano (CC0, no rights reserved) and **JetBrains Mono** (Copyright 2020 The JetBrains Mono Project Authors, [SIL Open Font License 1.1](assets/fonts/OFL.txt)). Everything else, including logo, icons, wallpapers and sounds, was made for NovaOS.
