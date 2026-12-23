# NovaOS

A graphical operating system for 64-bit PCs, written from scratch in C and assembly. It has its own UEFI boot loader, kernel, file system, network stack, sound driver, window system and applications. No part of it is based on Linux, BSD or Windows, and nothing in the desktop is a web page.

![Desktop with Finder and Terminal](docs/desktop.png)

| Light appearance, Control Center | Applications |
|---|---|
| ![Light appearance](docs/light.png) | ![Applications](docs/applications.png) |

NovaOS runs in a window of the QEMU emulator, directly on a PC from a USB stick, or installed on a drive of the PC. It is developed and tested in QEMU. Nobody has reported a start on a physical computer yet, so expect surprises there.

## Start it in a window

Double-click `NovaOS.bat`, or run:

```powershell
python run.py
```

This builds what changed and opens NovaOS in a window. Files you create in `/home` are kept between runs. To shut down, choose **Shut Down…** in the NovaOS menu (the star at the upper left), or type `shutdown` in the Terminal. `Ctrl+Alt+G` releases the mouse and keyboard from the window.

`python run.py --help` lists the options: memory size, sound, port forwarding, debugging.

## Start it on a PC

The live system starts from a USB stick and works with a copy of itself in memory. Files, settings and programs you add are kept in this copy only: after a restart everything is as it was. The stick is never changed, and the drives of the computer are not touched unless you [install NovaOS](#install-it-on-a-drive).

1. Get `NovaOS.iso` from the [latest release](https://github.com/Jakl201/customOS/releases/latest), or create it:

   ```powershell
   python build.py --iso
   ```

2. Put it on a USB stick. Whatever was on the stick is lost. Either
   - format the stick with FAT32, open `NovaOS.iso` with a double-click and copy the folders `EFI` and `NOVA` to the stick, or
   - write the image to the stick with a program made for that, such as Rufus.
3. Restart the computer and choose the stick. In Windows: hold `Shift` while you click **Restart**, then **Use a device**. Or press the key for the boot menu while the computer starts, often `F8`, `F11` or `F12`.

`python run.py --iso` tries the image in a window first.

| The computer needs | |
|---|---|
| Firmware | 64-bit UEFI with **Secure Boot switched off**; NovaOS is not signed |
| Memory | 1 GB |
| Drive, only to install NovaOS | SATA or NVMe with at least 1 GB, also behind Intel's VMD controller ("RST" in the settings of many firmwares) |
| Keyboard and mouse | USB at a controller of the xHCI type, in PCs since about 2012, directly or through a hub; or PS/2 |
| Sound | Intel HD Audio with an analogue output |
| Network | A cable, and one of these Intel adapters: I219 (on many mainboards with an Intel chipset since 2015; its driver was tested only with a model of the chip so far), I210, 82574L. With any other, for example from Realtek, the computer stays offline. No Wi-Fi. |

If something goes wrong:

- **Press `V`** several times right after choosing the stick to see the messages of the kernel. If the desktop does not appear, they are shown after 20 seconds. A photo of them is the best report.
- **The computer freezes at the start:** choose the stick again and press `S` several times right after it. This starts NovaOS without the drivers for network and sound.
- **No network although the cable is plugged in:** type `ifconfig` in the Terminal. It shows the adapter and its state; `dmesg` shows the messages of the driver, which begin with `e1000e`, `eth0` or `net`.
- **Red and blue are swapped, the screen has the wrong size, or the clock runs too fast or too slow:** if you copied the folders, add a word to the file `NOVA\BOOT.CFG` on the stick: `swap-colours`, `resolution=1280x720` or `timer=acpi`. [ARCHITECTURE.md](ARCHITECTURE.md#booting) lists all of them.

## Install it on a drive

> **Everything on the drive you choose is deleted, other systems such as Windows included.** NovaOS takes the whole drive. Copy what you need to another place first.

1. Start the live system and open **Install to Disk** on the desktop.
2. Choose the drive. The installer shows its name, its size and what is on it. The stick NovaOS was started from cannot be chosen.
3. Read the warning and type `ERASE`. Nothing is written before that.
4. After a few seconds, restart without the stick. Files, settings and programs from the session are on the drive and stay from now on.

| Choosing the drive | The warning |
|---|---|
| ![List of drives](docs/install.png) | ![Warning that everything will be deleted](docs/install-warning.png) |

If the computer still starts another system, choose **NovaOS** in its boot menu or in the settings of the firmware. Not tested on a physical computer yet. If you are not sure which drive is which, unplug the ones that must not be deleted.

## Build it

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
| `python build.py --iso` | Also write `NovaOS.iso`, the live system for CD and USB stick, with the keyboard layout and time zone of this computer |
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
| **Terminal** | Tabs, scrollback, search, selection; 57 commands with `help`, completion, pipes and redirection |
| **Text Editor** | Undo, find and replace, wrapping, syntax colours |
| **System Settings** | Network, sound, display, appearance, wallpaper, Dock, keyboard and mouse, time, storage |
| **System Monitor** | Live graphs, processes, devices |
| **Web Viewer** | Pages over plain HTTP, forms, bookmarks, history |
| **Paint, Player, Calculator, Snake** | Pictures (BMP), music (WAV), sums with functions, a game |
| **Install to Disk** | Puts NovaOS on a drive; only in the live system |

### Terminal

`help` lists the commands, `help NAME` explains one. `fastfetch` shows the NovaOS star next to version, computer, processor, graphics, memory, disk, sound and network. Every line is read from the running system; what the computer does not have is left out.

### Shown only when it is real

The menu bar shows a network cable instead of Wi-Fi, and a battery only on computers that have one. NovaOS has no Wi-Fi driver. It recognises a battery, but cannot read its charge yet. The widgets show measured values; there is no invented weather.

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

- **Kernel:** preemptive multitasking for programs and threads, a separate protected address space per process, memory allocated on first use, 67 system calls.
- **Storage:** NovaFS, a journaling file system that stays consistent after a power cut; SATA and NVMe drives, also behind Intel's VMD; GPT partitions; a live system in memory and an installer.
- **USB:** xHCI controllers, hubs, keyboards and mice, which can be plugged in and out at any time.
- **Network:** drivers for Intel's gigabit adapters including the I219; Ethernet, ARP, IPv4, ICMP, UDP, TCP, DHCP, DNS, HTTP client and server.
- **Sound:** Intel HD Audio, several programs at the same time.

## Main limits

- One processor core. No Wi-Fi or 3D acceleration, network only with some Intel adapters.
- USB sticks and disks cannot be read, nor the file systems of Windows and Linux. NovaOS cannot share a drive with another system.
- An installed NovaOS holds at most 32,768 files, however large the drive is.
- No user accounts or file permissions: every program can read and change every file.
- No encryption. The Web Viewer opens `http` pages only, without scripts or style sheets. Most of today's web needs `https`; for those pages it offers a simplified version through [FrogFind](http://frogfind.com), a service that reads them and passes them on without encryption.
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
