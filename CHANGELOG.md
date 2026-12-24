# Changelog

## 0.13 (2026-12-24)

Encrypted connections. `https` works, and with it most addresses of the web can be reached. **VLC, GIMP and Firefox do not run yet**; [docs/PORTING.md](docs/PORTING.md) says what is missing.

### Added

- **`https` in the Web Viewer, `wget` and `http_get`**, with TLS 1.3 and 1.2 by Mbed TLS 4.1.2. The certificate of the server is always checked: who signed it, for which address, for which time, and whether its signature is still considered safe. This check cannot be switched off.
- **Web Viewer:** a lock in the address bar for encrypted pages, "not encrypted" behind the address of the others. An address without `https://` is tried encrypted first; a server without encryption is still opened, one with a wrong certificate is not. Pictures on an encrypted page are fetched encrypted too, and left out where a server does not offer that.
- If a certificate is refused, the message names who signed it. That helps where a virus scanner or the network of a company reads encrypted connections.
- **`/sys/certificates.pem`**, the 118 authorities that Mozilla trusts. An administrator can add others in `/etc/certificates.pem`.
- For programs: `<tls.h>` with `tls_open`, `tls_read`, `tls_write` and `tls_close`, and the headers of Mbed TLS, with both compilers
- `inet_pton` and `inet_ntop` for IPv6 addresses in text. The network itself still speaks IPv4 only.

### Changed

- The Web Viewer searches with FrogFind over `https`. "Simplify with FrogFind" in the menu View opens the simplified version of any page.
- `inet_pton` takes exactly the notation of POSIX: four decimal numbers without leading zeros.

### Not included

- Withdrawn certificates are not recognized: there is no OCSP and no list of them.
- The Web Viewer still has no scripts and no style sheets, so many pages open but look plain or stay empty.

### Fixed

- **In a virtual machine under Windows (QEMU with WHPX) a restart sometimes ended with a black screen.** After it, all processors ran through the firmware at once instead of only the first. This was so in all versions that use several processors. It was seen in virtual machines only.

Programs made for older versions run unchanged.

## 0.12 (2026-12-24)

Films and music. FFmpeg runs on Xevyron OS, and with it comes a player. This is the fourth of the six steps on the way to VLC, GIMP and Firefox. **None of the three runs yet**; [docs/PORTING.md](docs/PORTING.md) says what is missing.

### Added

- **Cinema**, a player for films and music, as a package that comes with the system. A double-click on a film offers to install it.
  - Films: H.264, MPEG-1, 2 and 4, VP8, VP9, Theora, WMV, ProRes and older formats, in MP4, MKV, WebM, AVI, MOV, MPEG, OGG, WMV and FLV files
  - Music: MP3, AAC, FLAC, Opus, Vorbis, ALAC, WMA, AC-3, DTS, WAV and others, with title and cover
  - Full screen, several languages, subtitles inside the file, films that were recorded on their side, the next file of the folder
  - Not included: HEVC (H.265) and AV1
- Applications can fill the whole screen (`app_fullscreen`) and keep it from being locked while somebody watches (`app_watched`).
- `/dev/audio` tells how much sound has not been played yet: `SNDCTL_DSP_GETODELAY` in `<sys/soundcard.h>`, `FD_QUEUED` for `SYS_fdctl`.
- **The variable `TZ`** sets the time zone of a single program, in the notation of POSIX: `CET-1CEST,M3.5.0,M10.5.0/3`
- The Bessel functions of `<math.h>` (`j0`, `j1`, `jn`, `y0`, `y1`, `yn`), and the constants in `<termios.h>` that were missing

### Changed

- The list `types` of an application can be up to 383 characters long.

### Fixed

- `mktime` always took the second of the two equal hours in autumn, even if the program had said that it means the one in summer time.

Programs made for older versions run unchanged.

## 0.11 (2026-12-24)

C++. This is the third of the six steps on the way to VLC, GIMP and Firefox. **None of the three runs yet**; [docs/PORTING.md](docs/PORTING.md) says what is missing.

### Added

- **C++ for programs that are compiled on another computer:** `tools/xevcc.py` takes C++ up to C++23, with exceptions, threads, streams, `<filesystem>`, `<format>`, `<regex>` and the rest of the standard library. It is libc++ of LLVM 23, with libc++abi and libunwind.
- **Wide characters** in the C library: `<wchar.h>`, `<wctype.h>`, `<uchar.h>`, with the properties of all Unicode characters, and wide texts (`L"…"`, `u"…"`, `U"…"`, `u8"…"`) in `xcc`
- `<fenv.h>`, `<langinfo.h>`, `<sys/statvfs.h>`, `fmemopen`, `open_memstream`, `openat` and its relatives, `futimens`, `fchmod`, `fchown`, the functions of `<math.h>` for `long double`, and all types and limits of `<stdint.h>`
- **`touch -d "2024-02-29 13:05"`** gives a file another time. Times can be set on NovaFS, in `/tmp` and on USB sticks.
- `/dev/urandom`
- For programs: `SYS_utime`, and `SYS_fdctl` with `FD_PATH`, `FD_UTIME`, `FD_CHMOD` and `FD_CHOWN`

### Changed

- A program can be started with up to 4,096 arguments and 128 KB of text.
- The clock gives programs the time of day in nanoseconds instead of whole seconds.
- Several threads can use the same `FILE`.

### Fixed

- **The shell dropped every word of a command after the 64th without a message.** `rm *` in a folder with 100 files left some of them, `cp * folder` copied only a part. This was so in all versions before.
- Deleting files in a folder of `/tmp` while it is being listed skipped some of them, so `rm -r` could fail there.
- The shell read a damaged program file as if it were a list of commands. Now it says that the file cannot be run.
- `strtof` rounded twice, and `strtod` was wrong in the last place for some very long numbers. A text with spaces but no number was reported as read up to its first character.
- `pthread_cond_signal` could wake a thread that began to wait only afterwards, instead of one that was waiting already.

Programs made for older versions run unchanged.

## 0.10 (2026-12-24)

What large programs from other systems expect of a kernel. This is the second of the six steps on the way to VLC, GIMP and Firefox. **None of the three runs yet**; [docs/PORTING.md](docs/PORTING.md) says what is missing.

### Added

- **Files in memory:** `mmap`, `munmap`, `mprotect`, `msync`, `madvise`, `memfd_create` and `shm_open`, on NovaFS, in `/tmp` and on USB sticks. Several programs can share a file this way, and what they change is written back by itself.
- **Local sockets:** `AF_UNIX` with `SOCK_STREAM` and `SOCK_SEQPACKET`, and pairs with `SOCK_DGRAM`. Open files, memory and other sockets can be handed to another program with `sendmsg` (`SCM_RIGHTS`), and `SO_PEERCRED` tells who the other one is.
- **Thread-local variables** (`_Thread_local`) in programs compiled with `tools/xevcc.py`
- **A permission `code`** for applications that translate something into machine code and run it. Without it, only the program itself is ever run. Memory is still never writable and executable at the same time, for nobody.
- `posix_spawn` hands over more than three descriptors, `aligned_alloc` and `posix_memalign` know every power of two, `readv` and `writev`, and `sysconf` tells the real number of cores and the size of the memory
- For programs: `SYS_map`, `SYS_vm`, `SYS_memfile`, `SYS_threadptr`, `SYS_local`

### Changed

- A program can have 256 files open instead of 64, and up to 256 threads.

### Fixed

- **USB sticks that are pulled out while something is being written.** At a few moments, on sticks with FAT16, FAT32 and exFAT, a file could be left with space that was marked as free. The next file could get the same space, and both were damaged. A file that was being renamed or moved could disappear. Versions 0.9 to 0.9.3 have this fault. Ejecting a stick first was always safe.

Programs made for older versions run unchanged.

## 0.9.3 (2026-12-24)

### Added

- **A test of the drives:** the key `D` at the start of the live system looks for the drives of the computer and shows every step on the screen before it is taken. It writes nothing to them. If a computer freezes when "Install to Disk" opens, the last line says where.

## 0.9.2 (2026-12-24)

### Fixed

- **The notice "Xevyron OS is running from memory" could not be clicked away.** A click on it opened "Install to Disk", even a click on its cross, and that started the drivers for the drives of the computer. On one computer the whole system froze at this moment. A click only closes the notice now; the installer opens with its icon on the desktop or in System Settings › Storage. The freeze itself did not occur in any virtual machine, so opening the installer may still cause it on that computer.

## 0.9.1 (2026-12-24)

### Changed

- Programs as `.xvapp` files have [a release of their own](https://github.com/Jakl201/xevyronOS/releases/tag/programs) now. The releases of the system contain only the ISO.
- Applications in the Finder is sorted by name, whether a program came with the system or was installed.

### Fixed

- **Applications in the Finder** showed only the programs of the system and those installed for all users. What you have installed for yourself is there too now, and appears at once in an open window. The search in this folder finds it as well.
- An installed application could be renamed in the Finder and was then no longer found by the system. It keeps its name now.
- A file dropped on an installed application in the Finder was moved into the folder of the application.

## 0.9 (2026-12-23)

Uses the whole processor, reads and writes USB sticks, and knows a first Wi-Fi adapter.

### Added

- **Wi-Fi** with the Intel AX200: networks with WPA2 or without a password, in the menu bar, in Control Center, in System Settings › Network and with the command `wifi`. Networks are remembered, and it connects again by itself. **The driver was tested only with a model of the chip so far.** At most 54 Mbit/s, no WPA3.
- **All processor cores:** programs and their threads run at the same time on up to 64 cores. System Monitor shows each of them.
- **USB sticks, drives and memory cards** at USB 2 and USB 3, with FAT12, FAT16, FAT32 and exFAT, for reading and writing. They appear in the Finder and on the desktop when they are plugged in, and are ejected there. Sticks with another format are shown with its name.
- Commands `mount` and `eject`; `df` and `disks` show sticks too
- `python run.py --cpus 4`, and the word `cpus=4` in `boot.cfg`
- For programs: `SYS_cpuload`, `SYS_volume`, `volumes_get`, `volume_eject` and `PORT_SYSTEM`; `SYS_wifi`, `wifi_state`, `wifi_list`, `wifi_ask`

### Changed

- The key `S` at the start also leaves the other cores switched off.
- The menu bar shows the symbol for a cable on computers with Wi-Fi only while a cable is plugged in.
- Several network adapters may be in the computer: the one with a link is used, and a cable before Wi-Fi.

## 0.8 (2026-12-23)

The first two programs of other projects can be installed, a game and a programming language.

### Added

- **Freedoom**, the shooter of 1993 with free levels: window of any size, sound effects, music, saved games, settings, maps of your own (`.wad`)
- **Lua 5.5.1** with the command `lua`
- **Ready to Install** in System Settings › Applications: packages that come with the system. They are also files of their own beside each release.
- `command=` in `app.conf`: applications can add commands to the Terminal, with completion
- For games: `on_key`, `WIN_KEYS` and an invisible pointer (`CUR_NONE`) in `gui.h`
- C library: `flockfile`, `getc_unlocked` and their relatives
- `terminal -e COMMAND`

### Changed

- Packages end with `.xvapp` now. Files that end with `.xapp` still open.
- Before the installation the window shows the application's own picture.

### Fixed

- `<math.h>` declared `sinsin` instead of `sinf`, and the library had the same mistake: none of the functions for `float` could be used.
- `requires=0.7` was refused by version 0.7, because the number of the version had stayed at 0.6. The build compares both numbers now.

## 0.7 (2026-12-23)

The first libraries of other projects run on Xevyron OS, and with them PNG and JPEG pictures.

### Added

- **PNG and JPEG** in the Finder, Quick Look, Paint, the wallpaper, the picture widget and the Web Viewer. Photos appear the way the camera was held, transparent parts stay transparent.
- **zlib 1.4, libpng 1.6.59, libjpeg-turbo 3.2.2 and FreeType 2.15.0** for programs, unchanged, with headers in the SDK. `xcc` links them by itself when a program calls them. Nothing in the system uses FreeType yet.
- `<picture.h>`: reads and writes pictures with one call
- Shell: `2>&1`, `2>>` and `>&2`
- The tests these projects bring along run in the system, 308 checks

### Changed

- Screenshots are PNG files. The desktop goes on while they are written.
- Paint suggests PNG for new pictures, and asks for a name before it replaces a picture with transparent parts, because it draws on white.
- Web Viewer: pictures that are wider than the page are made smaller.
- Pictures of applications (`icon` in `app.conf`) can be PNG.
- `crc32` of `<xev.h>` is called `crc32_sum` now, because zlib has a function of that name.
- `xcc` accepts `-l`, `-L`, `-O`, `-W`, `-g`, `-std=` and `-pthread` and ignores them, so Makefiles work.

## 0.6 (2026-12-23)

NovaOS is called Xevyron OS now. The star stays its logo. The system has users with rights, applications of others with permissions, widgets of any program, and everything needed to write programs on it.

### Added

- **Users.** Accounts with a password, files and settings of their own; administrators and standard users; login screen, locked screen, first start. A window of the system asks for the password of an administrator before anything that concerns the whole computer. Commands: `user`, `passwd`, `sudo`, `id`, `chmod`, `chown`, `sysconf`, `ulimit`.
- **Rights in the kernel.** Files have an owner and rights; limits for memory and processes; good random numbers.
- **Applications of others.** An application is a folder with `app.conf`, or a `.xapp` package. It gets only the permissions it has asked for, and they can be taken away in System Settings › Applications. Command: `xpkg`.
- **Widgets.** Nine come with the system. They can be added, moved anywhere and removed, places are kept, and applications can bring their own.
- **Studio**, an application for writing programs: templates and examples, editor with several files, list of mistakes, output and input, breakpoints, single steps, variables, search, packages
- **Tools for developers:** the C compiler `xcc`, which can compile every program of the system and itself, the debugger `xdb`, the project tool `xdev`
- **Standard C and POSIX** for programs from other systems: files, processes, threads, sockets, the terminal; `printf` and `strtod` are exact, the usual mathematical functions differ from the exact result by three units of the last digit at most
- `tools/xevcc.py`, clang for programs of Xevyron OS on another computer
- Services that are started, watched and logged: `service`, `logd`, `crond` with `/etc/crontab`, `timesyncd`
- A window and a report in `/var/crash` when a program has crashed
- Documentation for developers in `docs/` and in the help of the system

### Changed

- The name everywhere: folders, build variable `XEV_BUILD`, `XevyronOS.bat`, `XevyronOS.iso`. At the first build the old disk image is copied to its new place; the original stays where it was.
- `/home` is the folder of the user who is logged in. What was there belongs to the account `user` now.
- Settings of the person and of the computer are stored apart from each other.

### Not included

- VLC, GIMP and Firefox. They cannot run yet; `docs/PORTING.md` shows what is missing and in which order it can be done.

## 0.5 (2026-12-23)

The system on the USB stick never changes, everything done in a session is kept in memory, and "Install to Disk" puts NovaOS on a drive for good.

### Added

- "Install to Disk" on the desktop of the live system and in System Settings › Storage. It shows what is on every drive, warns that everything on the chosen one will be deleted, and starts only after the word `ERASE` has been typed. Files, settings and programs of the session can come along.
- Driver for NVMe drives
- Drives behind Intel's VMD controller, as many computers with Intel processors have it
- `disks`, a command that lists the drives, their partitions and the systems on them
- The installed system appears in the boot menu of the computer
- A notice when the USB stick or disc is damaged
- Strict models of drives and their controllers, and of the kernel around the installer, in which every fault can be played

### Changed

- The disk of the live system is a copy in memory. The original stays as it was read from the stick, and the kernel itself cannot change it.
- A drive can only be written to by a program that has named it with its model, serial number and size
- The driver for SATA was written anew: it wakes drives, waits for slow ones, tries again after errors and notices when a drive is exchanged
- The live system leaves the drives of the computer alone until a program asks for them
- When the system cannot start, it says in plain words why

### Fixed

- Programs with several threads could crash, depending on what the compiler had made of them
- Notifications did not go away while the pointer was at the right edge of the screen
- Ctrl+W did nothing in the Finder
- System Settings offered a screen size of 1366 × 768, which NovaOS cannot set. It is 1360 × 768 now.
- Text that was not valid UTF-8 could get through to programs

## 0.4 (2026-12-23)

NovaOS has a driver for the network adapter in Intel's chipsets and copes with cables and routers as they are at home.

### Added

- Driver for the Intel I219 in all versions up to the chipsets of 2022, tested with a model of the chip only
- The network adapter is watched and started again if it no longer sends or receives; without interrupts it is asked regularly
- System Settings and `ifconfig` show the speed of the connection
- The key `S` at the start, or the word `safe` in `boot.cfg`, leaves out the drivers for network and sound, in case one of them stops the computer
- The Web Viewer offers a simplified version of pages that need encryption, through the service FrogFind
- Strict model of Intel's network adapters with 88 scenes, tests with cables, older adapters and difficult routers

### Changed

- When a cable is plugged in, the router is asked for an address again, because it may be another one. Connections survive a cable that was only loose.
- An address is given up when the router refuses it or its time is over
- Programs learn at once that there is no network instead of waiting for an answer
- Routers may divide large packets on the way, as some DSL lines need it

### Fixed

- A real adapter could have stopped sending when very many frames were waiting
- Answers of routers that already use the new address were ignored if there was an old one
- Web servers that redirect to a relative address were not understood

## 0.3 (2026-12-22)

NovaOS starts on real computers: from a CD or a USB stick, without touching their disks.

### Added

- `python build.py --iso` writes `NovaOS.iso`, a live system that runs from memory; `python run.py --iso` tries it in a window
- USB: driver for xHCI controllers, hubs, keyboards and mice with all their buttons and wheels; plugging in and out at any time
- Logo with progress bar from the first second, kernel messages with the key `V`, and by themselves if the desktop does not appear
- The power button of the computer asks before switching off; a second press means yes
- Pointer speed in System Settings
- Hardware clock in local time, as Windows keeps it
- `notify`, a command that shows a notification
- Notifications that say when the system runs from memory, and when neither keyboard nor mouse was found
- Tests that start the image as a CD and as a stick on differently built machines, and a strict model of a USB controller

### Changed

- The screen takes the size that the monitor reports
- The time is measured with whatever clock the computer has: HPET, ACPI timer, PIT or the processor's own statement
- The sound driver looks at every controller until one has an output; with a graphics card in the computer it used to stop at the wrong one
- Only real memory is mapped by the kernel, not the areas of firmware and devices
- Long notifications are shortened to two lines; the list behind the clock shows all of the text

### Fixed

- A computer without a battery was shown with one if its firmware describes a battery that is never there, as many boards do
- Double clicks were lost on a slow or busy computer
- A press on the title bar stopped a window halfway to its new size
- Keys and clicks could get lost while programs kept the desktop very busy

## 0.2 (2026-12-22)

A new desktop. Every application was rewritten or redesigned for it.

### Added

- Menu bar that belongs to the active application, with working menus for every program
- Dock with magnification, running indicators, minimised windows, reordering and Trash
- Glass surfaces with blur, bent edges and light rims; light and dark appearance, seven accent colours, four wallpapers
- Control Center, calendar with notifications, network, sound and power panels, widgets, overview of all applications with search
- Finder with icon and list view, sidebar, search, Trash, Quick Look, drag and drop, undo
- Terminal with tabs, search and selection; `fastfetch`, `help` with explanations, `whoami`, `open`, `volume`, `play`, `windows -l` and `-f`
- Outline typefaces, icons and symbols that are sharp at every size
- Sound driver for Intel HD Audio, Player, system sounds, volume keys
- Night Light, brightness, Do Not Disturb, choice of resolution, time zone and keyboard in System Settings
- Tests that operate the whole desktop with mouse and keyboard

### Changed

- Updating the disk image removes system files that no longer exist and never touches files you changed
- Messages in windows are full sentences instead of system errors
- `sysfetch` is now `fastfetch`; the Launcher became part of the applications overview

### Fixed

- A press could land a few pixels away from where it was made while the computer was busy
- Quick drags of a window were lost on slow computers
- The mouse wheel scrolled in the wrong direction
- Many smaller faults, listed in the [development log](DEVELOPMENT_LOG.md), entry 11

## 0.1 (2026-12-22)

First complete version.

### Added

- UEFI loader, 64-bit kernel with memory protection, preemptive multitasking, threads, processes and 63 system calls
- Drivers: AHCI (SATA), e1000e network, PCI, PS/2 keyboard and mouse, virtio tablet, framebuffer with mode setting, serial port, ACPI shutdown and reboot
- NovaFS with a metadata journal, memory file system, device files
- Network stack with TCP, UDP, ICMP, DHCP and DNS
- Desktop with window manager, taskbar, start menu, notifications, two themes and ten applications
- Shell and about 50 commands
- Parallel test suite in virtual machines, with power loss, robustness and fuzz tests
- `run.py` and `NovaOS.bat` for daily use, kernel debugging with LLDB

### Fixed before release

- Kernel crash through `close` with a 64-bit descriptor number
- System freeze when a program with a very large reservation ended
- Kernel panic when memory ran out during a system call
- Files could be closed by another thread while a system call was using them
- Delays of up to 128 ms for interactive programs under processor load
- Reboot under the Windows hypervisor
- Lost keyboard input while the shell started
