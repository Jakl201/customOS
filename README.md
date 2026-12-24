# Xevyron OS

A graphical operating system for 64-bit PCs, written from scratch in C and assembly. It has its own UEFI boot loader, kernel, file system, network stack, sound driver, window system and applications, and programs for it are written, compiled and debugged on it. No part of it is based on Linux, BSD or Windows, and nothing in the desktop is a web page. Up to version 0.5 it was called NovaOS.

![Desktop with Finder and Terminal](docs/desktop.png)

| Light appearance, Control Center | Applications |
|---|---|
| ![Light appearance](docs/light.png) | ![Applications](docs/applications.png) |
| **Studio, stopped at a breakpoint** | **Choosing widgets** |
| ![Studio with a debugger](docs/studio.png) | ![Gallery of widgets](docs/widgets.png) |

Xevyron OS runs in a window of the QEMU emulator, directly on a PC from a USB stick, or installed on a drive of the PC. It is developed and tested in QEMU. Nobody has reported a start on a physical computer yet, so expect surprises there.

## Start it in a window

Double-click `XevyronOS.bat`, or run:

```powershell
python run.py
```

This builds what changed and opens Xevyron OS in a window. Files you create in `/home` are kept between runs. To shut down, choose **Shut Down…** in the Xevyron OS menu (the star at the upper left), or type `shutdown` in the Terminal. `Ctrl+Alt+G` releases the mouse and keyboard from the window.

`python run.py --help` lists the options: memory size, sound, port forwarding, debugging.

## Start it on a PC

The live system starts from a USB stick and works with a copy of itself in memory. Files, settings and programs you add are kept in this copy only: after a restart everything is as it was. The stick is never changed, and the drives inside the computer are not touched unless you [install Xevyron OS](#install-it-on-a-drive). To take files with you, copy them to another USB stick.

1. Get `XevyronOS.iso` from the [latest release](https://github.com/Jakl201/xevyronOS/releases/latest), or create it:

   ```powershell
   python build.py --iso
   ```

2. Put it on a USB stick. Whatever was on the stick is lost. Either
   - format the stick with FAT32, open `XevyronOS.iso` with a double-click and copy the folders `EFI` and `XEVYRON` to the stick, or
   - write the image to the stick with a program made for that, such as Rufus.
3. Restart the computer and choose the stick. In Windows: hold `Shift` while you click **Restart**, then **Use a device**. Or press the key for the boot menu while the computer starts, often `F8`, `F11` or `F12`.

`python run.py --iso` tries the image in a window first.

| The computer needs | |
|---|---|
| Firmware | 64-bit UEFI with **Secure Boot switched off**; Xevyron OS is not signed |
| Memory | 1 GB |
| Drive, only to install Xevyron OS | SATA or NVMe with at least 1 GB, also behind Intel's VMD controller ("RST" in the settings of many firmwares) |
| Keyboard and mouse | USB at a controller of the xHCI type, in PCs since about 2012, directly or through a hub; or PS/2 |
| USB sticks and drives | USB 2 and USB 3, with FAT12, FAT16, FAT32 or exFAT, as almost all sticks and memory cards come |
| Sound | Intel HD Audio with an analogue output |
| Network | A cable, and one of these Intel adapters: I219 (on many mainboards with an Intel chipset since 2015; its driver was tested only with a model of the chip so far), I210, 82574L. With any other, for example from Realtek, the computer stays offline unless it has Wi-Fi. |
| Wi-Fi | Intel AX200. **Its driver was tested only with a model of the chip so far, never with a real one.** Networks with WPA2 and a password, or without one, at up to 54 Mbit/s |

If something goes wrong:

- **Press `V`** several times right after choosing the stick to see the messages of the kernel. If the desktop does not appear, they are shown after 20 seconds. A photo of them is the best report.
- **The computer freezes when "Install to Disk" opens:** choose the stick again and press `D` several times right after it. Instead of the desktop you see a test of the drives, which writes nothing to them. When no new lines appear any more, take a photo of the screen: the last line names the step at which the computer has stopped.
- **The computer freezes at the start:** choose the stick again and press `S` several times right after it. This starts Xevyron OS on one processor core and without the drivers for network and sound.
- **No network although the cable is plugged in:** type `ifconfig` in the Terminal. It shows the adapter and its state; `dmesg` shows the messages of the driver, which begin with `e1000e`, `eth0` or `net`.
- **No Wi-Fi symbol in the menu bar, or no network in its list:** type `wifi`, then `dmesg`. The messages of this driver begin with `wlan0` or `wifi`.
- **Red and blue are swapped, the screen has the wrong size, or the clock runs too fast or too slow:** if you copied the folders, add a word to the file `XEVYRON\BOOT.CFG` on the stick: `swap-colours`, `resolution=1280x720` or `timer=acpi`. [ARCHITECTURE.md](ARCHITECTURE.md#booting) lists all of them.

## Install it on a drive

> **Everything on the drive you choose is deleted, other systems such as Windows included.** Xevyron OS takes the whole drive. Copy what you need to another place first.

1. Start the live system and open **Install to Disk** on the desktop.
2. Choose the drive. The installer shows its name, its size and what is on it. The stick Xevyron OS was started from cannot be chosen.
3. Read the warning and type `ERASE`. Nothing is written before that.
4. After a few seconds, restart without the stick. Files, settings and programs from the session are on the drive and stay from now on.

| Choosing the drive | The warning |
|---|---|
| ![List of drives](docs/install.png) | ![Warning that everything will be deleted](docs/install-warning.png) |

If the computer still starts another system, choose **Xevyron OS** in its boot menu or in the settings of the firmware. Not tested on a physical computer yet. If you are not sure which drive is which, unplug the ones that must not be deleted.

## Build it

### Requirements

Python 3 with Pillow and NumPy (used by the test suite to examine pictures and sound), LLVM (clang, lld), NASM and QEMU. With [Scoop](https://scoop.sh) on Windows:

```powershell
scoop install llvm nasm qemu
```

Build products, including the disk image with your files, are in `%LOCALAPPDATA%\XevyronOS`. Set `XEV_BUILD` to use another folder.

| Command | Effect |
|---|---|
| `python build.py` | Build what changed and update the disk image. Your files in `/home` and `/etc` are kept. |
| `python build.py --fresh` | Create a new disk image. **Deletes everything stored in Xevyron OS.** |
| `python build.py --iso` | Also write `XevyronOS.iso`, the live system for CD and USB stick, with the keyboard layout and time zone of this computer |
| `python tools/test.py` | Run the complete test suite in parallel virtual machines and write [TEST_RESULTS.md](TEST_RESULTS.md) |
| `python tools/test.py finder_files terminal` | Run single test groups |

## The desktop

- **Menu bar.** It belongs to the active application: its name, then its own menus, all of them working. On the right are sound, network, power, search, Control Center and the clock with calendar and notifications.
- **Dock.** Icons grow under the pointer, running applications have a dot, minimised windows sink into it as small pictures. Drag icons to reorder them, right-click to keep or remove one, drop files on the Trash.
- **Windows.** Move, resize, minimise, zoom and tile them, with the mouse or the keyboard. Drag a window to the left, right or upper edge of the screen to tile it.
- **Appearance.** Light and dark, seven accent colours, four wallpapers drawn by the system, or a picture of your own.
- **Widgets.** Clock, calendar, load of the computer, notes, pictures, recent files and more. Drag them anywhere; their place is kept. Installed applications can bring their own.
- **USB sticks and drives.** They appear in the Finder and on the desktop as soon as they are plugged in. Eject them before you pull them out; the desktop says so if something was still open.
- **Users.** Each person has an account with files and settings of their own. The screen can be locked.

| Application | What it does |
|---|---|
| **Finder** | Icon and list view, sidebar, path bar, search, Recents, Trash with Put Back, Quick Look, drag and drop, undo |
| **Terminal** | Tabs, scrollback, search, selection; 73 commands with `help`, completion, pipes and redirection |
| **Text Editor** | Undo, find and replace, wrapping, syntax colours |
| **Studio** | Write, build, run and debug programs: templates, editor, list of mistakes, breakpoints, variables |
| **System Settings** | Users, applications and their permissions, network, sound, display, appearance, wallpaper, Dock, keyboard and mouse, time, storage |
| **System Monitor** | Live graphs, processes, devices |
| **Web Viewer** | Pages over `https` and `http`, forms, bookmarks, history |
| **Paint, Player, Calculator, Snake** | Pictures (PNG, JPEG, BMP), music (WAV), sums with functions, a game |
| **Cinema** | Films and music in nearly all usual formats, such as MP4, MKV, WebM, MP3 and FLAC, with subtitles and full screen |
| **Freedoom, Lua** | The shooter of 1993 with free levels, and a programming language. Like Cinema they come with the system as packages and are installed when you want them. |
| **Install to Disk** | Puts Xevyron OS on a drive; only in the live system |

### Users and rights

There are administrators and standard users. A standard user can change what is their own. Adding accounts, installing for everybody, setting the clock or the name of the computer, and writing to drives need the password of an administrator, in a window of the system or with `sudo` in the Terminal. The kernel enforces this, not the applications. Files have an owner and rights for reading, writing and running.

At the first start Xevyron OS asks for a name and makes an account that is an administrator; a password is optional. The live system does this at every start, because it forgets everything.

### Applications of others

An application is a folder, and to pass it on a single `.xvapp` file. A double-click on it shows what it may do and installs it. It may ask to use the network, read all files, play sounds, start programs, control the system. The kernel refuses everything it has not asked for, and permissions can be taken away later in System Settings. There is no signature yet that proves who made it.

Ready programs to download are in the release [Programs for Xevyron OS](https://github.com/Jakl201/xevyronOS/releases/tag/programs). Installed programs appear in the Finder under **Applications** and in the overview that opens with the Super key.

VLC, GIMP and Firefox do not run on Xevyron OS. They need Rust, GTK or Qt and about a hundred libraries. [docs/PORTING.md](docs/PORTING.md) shows what is missing and a sensible order.

### Terminal

`help` lists the commands, `help NAME` explains one. `fastfetch` shows the Xevyron OS star next to version, computer, processor, graphics, memory, disk, sound and network. Every line is read from the running system; what the computer does not have is left out.

### Shown only when it is real

The menu bar shows Wi-Fi and a battery only on computers that have them. Xevyron OS recognises a battery, but cannot read its charge yet. The widgets show measured values; there is no invented weather.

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
| `Super+L` | Lock the screen |
| `Super+S` | Screenshot to `/home/Pictures` |
| `Ctrl+Alt+Del` | System Monitor |

`Super` is the key with the Windows logo. When Windows keeps it for itself, use the mouse or the shortcuts with `Ctrl` and `Alt`. **Help** in the menu bar opens the complete list.

## Write programs for it

Open **Studio**, choose a template or an example and press `Ctrl+R`. Or in the Terminal:

```sh
xdev new window "First Window"
cd "First Window"
xdev run
```

Part of the system are the C compiler `xcc`, which also compiles the system's own programs and itself, the debugger `xdb`, the project tool `xdev`, the package tool `xpkg`, headers, templates and examples. The library has the interface of Xevyron OS for windows, drawing, sound and network, and standard C with a part of POSIX for programs from other systems. On another computer, `tools/xevcc.py` compiles C and C++ for it, with the whole standard library of C++. zlib, libpng, libjpeg-turbo and FreeType are there too; `xcc` links them by itself when a program calls them. For large or fast C programs `tools/xevcc.py` runs clang on another computer.

Start with [docs/DEVELOPING.md](docs/DEVELOPING.md).

## Below the desktop

- **Kernel:** preemptive multitasking for programs and threads on all processor cores (up to 64), a separate protected address space per process, memory allocated on first use, files in memory, sockets between programs, 82 system calls, users, file permissions, limits, and a debugging interface.
- **Storage:** NovaFS, a journaling file system that stays consistent after a power cut; SATA and NVMe drives, also behind Intel's VMD; GPT partitions; a live system in memory and an installer.
- **USB:** xHCI controllers, hubs, keyboards, mice, sticks, drives and card readers, which can be plugged in and out at any time; FAT12, FAT16, FAT32 and exFAT for reading and writing.
- **Network:** drivers for Intel's gigabit adapters including the I219; Ethernet, ARP, IPv4, ICMP, UDP, TCP, DHCP, DNS, HTTP client and server.
- **Wi-Fi:** Intel AX200 with the unchanged program that Intel provides for the chip, WPA2 with a password. Networks are remembered.
- **Sound:** Intel HD Audio, several programs at the same time.

## Main limits

- Programs run on all processor cores, the kernel itself on one at a time. No 3D acceleration, network only with some Intel adapters. Wi-Fi has the speed of the older standards (54 Mbit/s), and no WPA3.
- USB sticks with NTFS, APFS or a file system of Linux are recognized, but cannot be read, and sticks cannot be formatted. Drives inside the computer that belong to other systems cannot be opened. Xevyron OS cannot share a drive with another system.
- An installed Xevyron OS holds at most 32,768 files, however large the drive is.
- Files on the drive are not encrypted, and packages are not signed.
- `xcc` compiles C only and optimises little.
- The Web Viewer opens `https` and `http` pages, but without scripts or style sheets, so many of today's pages look plain or stay empty. For those it offers a simplified version through [FrogFind](https://frogfind.com), a service that gets to know which pages are read. Withdrawn certificates are not recognized.
- Pictures: PNG, JPEG and BMP; no GIF, WebP or SVG. Films and music other than WAV need the package Cinema, which has no HEVC and no AV1. All films are unpacked by the processor.

The full list is in [TODO.md](TODO.md).

## Documentation

- [docs/DEVELOPING.md](docs/DEVELOPING.md): writing programs, with [applications](docs/APPLICATIONS.md), [library](docs/API.md) and [porting](docs/PORTING.md)
- [ARCHITECTURE.md](ARCHITECTURE.md): how it works and why it was built this way
- [ROADMAP.md](ROADMAP.md): what is done and what comes next
- [TODO.md](TODO.md): open tasks and known limits
- [CHANGELOG.md](CHANGELOG.md): changes by version
- [DEVELOPMENT_LOG.md](DEVELOPMENT_LOG.md): problems found, causes and fixes
- [TEST_RESULTS.md](TEST_RESULTS.md): latest full test run

## Typefaces

Two free typefaces are included, converted to the font format of Xevyron OS: **Aileron** by Sora Sagano (CC0, no rights reserved) and **JetBrains Mono** (Copyright 2020 The JetBrains Mono Project Authors, [SIL Open Font License 1.1](assets/fonts/OFL.txt)).

## Software of others

Five libraries of other projects are part of the system, unchanged. Their sources, licences and exact versions are in [third_party](third_party/README.md), and every installation carries the licences in `/sys/licenses`:

- **zlib** 1.4 by Jean-loup Gailly and Mark Adler
- **libpng** 1.6.59 by the PNG Reference Library Authors
- **libjpeg-turbo** 3.2.2. This software is based in part on the work of the Independent JPEG Group.
- **FreeType** 2.15.0. Portions of this software are copyright © 1996-2026 The FreeType Project (www.freetype.org). All rights reserved.
- **Mbed TLS** 4.1.2 by the Mbed TLS Contributors, under the Apache License 2.0

The list of authorities for certificates is Mozilla's, under the [Mozilla Public License 2.0](third_party/certificates/LICENSE).

Three packages in `/sys/packages` can be installed, and are not needed for anything else:

- **Cinema** uses libraries of the [FFmpeg](https://ffmpeg.org) project 9.1 under the [LGPL 2.1 or later](third_party/ffmpeg/COPYING.LGPLv2.1), see [third_party](third_party/README.md#the-package-cinemaxvapp).
- **Freedoom** 0.13, levels, pictures and music by the Freedoom project, with the engine doomgeneric after the source of Doom by id Software. The program is under the GNU General Public License 2, see [third_party](third_party/README.md#the-package-freedoomxvapp).
- **Lua** 5.5.1 by Lua.org, PUC-Rio

Everything else, including logo, icons, wallpapers and sounds, was made for Xevyron OS.
