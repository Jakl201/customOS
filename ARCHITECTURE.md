# Architecture

About 43,000 lines of C with some x86-64 assembly, and 8,100 lines of Python for the build and test tools.

| Folder | Contents |
|---|---|
| `boot/` | UEFI loader and `boot.cfg` |
| `include/xevyron/` | Definitions shared by loader, kernel, programs and tools: system calls, disk format, boot hand-off |
| `kernel/arch` | CPU setup, starting the other cores, interrupts, ACPI, firmware services, remapping units, timers, entry code |
| `kernel/mm` | Physical pages, page tables, kernel heap |
| `kernel/core` | Scheduler, processes, system calls, IPC, terminals, log, self-tests |
| `kernel/drivers` | Drives (SATA through AHCI, NVMe, Intel VMD), network adapters (Intel e1000e family, I219, AX200 for Wi-Fi), framebuffer, Intel HD Audio, PCI, PS/2, RAM disk, serial, USB (xHCI, hubs, keyboards and mice, sticks and drives), virtio-input |
| `kernel/fs`, `kernel/net` | Virtual file system, NovaFS, FAT and exFAT, memory file system, drives, partitions and volumes that come and go; network stack |
| `user/lib` | C library and POSIX, maths, HTTP and DNS, sound, accounts, applications and packages, debugger, projects, recognition of what is on a drive; drawing, text, icons, wallpapers, toolkit |
| `third_party` | Libraries of other projects, unchanged, with their licences; `config` holds what was set for Xevyron OS |
| `user/bin`, `user/apps` | Commands, among them the compiler `xcc`; desktop, applications, Studio and installer |
| `sdk/` | What developers get: headers of the C library, templates, examples |
| `docs/` | Documentation for developers, pictures |
| `rootfs/` | Files for the disk: help pages, lists of applications and commands |
| `assets/fonts` | The two typefaces as outlines, with their licence |
| `tools/` | Builders for disk and ISO image, host implementation and checker of NovaFS, virtual machine control, tests, models of a USB controller, of network and Wi-Fi adapters and of drives, access points, and of the kernel for the installer |

## Booting

**Choice: UEFI with an own loader.** The alternatives were a BIOS boot sector and an existing loader such as GRUB or Limine.

- UEFI starts in 64-bit mode, reads files from a FAT partition and hands over the graphics mode, memory map and ACPI tables. A BIOS boot sector has to do all of this in 16-bit code for an interface that new computers no longer have.
- An existing loader would have saved about 300 lines. Writing them keeps the whole path from firmware to desktop in the project, and the hand-off structure (`include/xevyron/boot.h`) contains exactly what this kernel needs.

Sequence: the firmware starts `\EFI\BOOT\BOOTX64.EFI`. The loader reads `\xevyron\boot.cfg` and `\xevyron\kernel.elf`, sets the graphics mode, shows the logo with a progress bar, builds page tables, leaves the firmware's boot services and jumps to `kmain`. The kernel builds its own page tables, starts its devices, mounts the file systems and runs `/bin/init`, which starts the desktop and a shell on the serial port. It restarts the shell whenever it ends, and the desktop up to four times.

Words in `boot.cfg`, separated by spaces:

| Word | Effect |
|---|---|
| `resolution=1280x800` | Size of the screen. `auto` takes the size the monitor reports, or half of it on very fine screens. |
| `live` | Run from memory and leave the drives of the computer alone |
| `sum=1a2b3c4d` | Checksum of `root.img`, to notice a damaged stick |
| `root=GUID` | Mount the partition with this GUID as `/`. Written by the installer. |
| `verbose` | Show the messages of the kernel, as the key `V` does |
| `safe` | Start on one core and without the drivers for network and sound, as the key `S` does |
| `drivetest` | In the live system: look for the drives, show every step before it is taken, and stop, as the key `D` does. Writes nothing to them |
| `cpus=4` | Use at most this many processor cores |
| `swap-colours` | Red and blue the other way round, for firmware that names them wrongly |
| `timer=hpet`, `acpi`, `pit` or `cpu` | Measure the time with this clock only |
| `x2apic` | Use the newer mode of the interrupt controller, even if the firmware did not switch it on |
| `nogui`, `init=/path`, `selftest` | No desktop; another first program; tests of the kernel at the start |

### The live system

`python build.py --iso` writes `XevyronOS.iso`. One FAT volume holds the loader, the kernel and `root.img`, a NovaFS volume cut off behind its last used block. The image describes this volume three times, so that the same file works in three ways:

| Started from | What the firmware reads |
|---|---|
| a CD | The El Torito entry, which points to the FAT volume |
| a stick the image was written to | The GPT at the beginning, whose only partition is the FAT volume |
| a stick with copied files | The files. An ISO 9660 directory points into the FAT volume, so every system can open the image and copy them. |

**The original never changes.** The loader reads `root.img` into memory once and does not need the stick afterwards. The kernel maps this original read-only and makes a RAM disk that begins as a copy of it (`ramdisk.c`). Everything that is created, changed or installed goes there and is gone after a restart. A block gets memory when the file system claims it and gives it back when it is released; an eighth of the memory always stays free for programs. Xevyron OS has no driver that could write to a USB stick at all, and the drive it was started from is refused by the installer. If the checksum of the original is wrong, a notice says that the stick is damaged, and the installer does not use it.

The original can be read as `/dev/original`. The installer takes the system from there, not from the copy that may have been changed.

**The drives of the computer are left alone.** The live system does not start their drivers before a program asks for them, which only the installer and the command `disks` do.

### Installation

`/apps/installer` puts Xevyron OS on a drive. The kernel makes sure that nothing else can write to one:

- A drive can only be read. To write, a program has to *claim* it and state its name, model, serial number and size exactly as they were shown to the person. If any of this does not fit any more, for example because another drive was plugged in meanwhile, the claim fails. So it does if the drive is in use or the system was started from it.
- With the claim comes a file descriptor for this one drive. When it is closed, or the program ends, the drive is protected again. While a drive is claimed the computer cannot be switched off from the desktop.

The installer shows what is on every drive (`user/lib/drives.c` recognises partition tables and the common file systems), then a warning that names the drive and what will be lost. The button that starts works only after the word `ERASE` has been typed. Then it takes these steps:

1. Plan everything and check that it fits. Nothing has been written up to here.
2. Erase the partition tables at both ends of the drive. From now on nothing starts from it until the last step is done, so a half-finished system is never started.
3. Write a FAT32 volume with loader, kernel and `BOOT.CFG`, then a NovaFS volume over the rest of the drive. The files of the system come from the original. `/home`, `/etc` and everything that was added come from the running session, unless the person does not want that.
4. Make the drive save its cache. Read back and compare all that was written.
5. Write the partition table, save again, and add an entry *Xevyron OS* to the start menu of the firmware.

An error in between leaves a drive that nothing can be started from, and the installer says what has happened to the data.

### On real computers

QEMU forgives much that hardware does not. These parts exist only for real computers:

- **The state the firmware leaves behind.** Processor features that the kernel does not use are switched off, sleeping devices are woken, the USB controller is taken over from the firmware, and network adapters stop writing to memory before the memory of the firmware is used again. Units that translate the addresses of devices (VT-d) are switched off, because the drivers use physical addresses.
- **Clocks.** The speed of the processor's counter is measured with the HPET, or else the ACPI timer, the old PIT, or taken from the processor itself, because not every computer has all of them. The hardware clock can keep UTC or local time, as Windows does.
- **Screens.** With several graphics outputs the loader takes the one the firmware writes to. Both orders of colours work.
- **Sound.** Graphics cards contain a sound controller too. The driver tries all until one has an analogue output.
- **Power button.** There is no interpreter for ACPI's byte code. The button and the switch-off registers are described in plain tables, which is enough.
- **Hidden drives.** Many computers with Intel processors put their drives behind a *Volume Management Device* (VMD). The drives are not on the PCI bus then. `vmd.c` opens this second bus, numbers its bridges and gives out addresses, as the firmware does for the first one. No interrupts arrive from there, so the drivers look at their queues themselves.
- **When nothing happens.** If no desktop has taken the screen after 20 seconds, the messages of the kernel appear.

## Memory

| Address | Use |
|---|---|
| `0x400000` to `0x7FFF_FFFF_FFFF` | The running program |
| from `0xFFFF_8000_0000_0000` | All physical memory, mapped directly, never executable. Areas of the firmware and of devices are left out. |
| from `0xFFFF_C900_0000_0000` | Thread stacks and device registers, each followed by an unmapped guard page |
| from `0xFFFF_FFFF_8000_0000` | Kernel image |

- **Physical pages** are tracked in a bitmap. The **kernel heap** has slabs for powers of two and page runs for larger blocks.
- **Program memory** is only reserved at first. The page fault handler supplies a zeroed page on first use.
- **Files in memory** (`filemap.c`). All programs that have a file in their memory use the same pages, one list for each file. `read` and `write` look into them as well, so both ways always show the same. In `/tmp` they are the pages of the file itself. On a drive the processor marks which ones were changed; these are written every two seconds, with `msync`, and when nobody uses the file any more. A private mapping shows the page of the file until it writes there, then it gets a copy. Private executable mappings always get a copy, so that code cannot change under a program that has made it unwritable.
- **Reading a page can take long,** so the kernel lets others in meanwhile. Afterwards the page fault handler looks at everything again: the mapping may be gone and the file shorter. Whoever touches a page behind the end of the file is ended.
- **Protection:** no page is both writable and executable, neither in the kernel nor in programs. What was writable can become executable, but not both at once, and an application that did not ask for the permission `code` cannot do that either. SMEP and SMAP stop the kernel from running or accidentally touching program memory where the processor supports them.
- **Copies between kernel and programs** all go through `user_memcpy`. The address range is checked first. If memory runs out during the copy, the page fault handler makes the system call fail instead of stopping the kernel.

## Processes and scheduling

- The scheduler has four priority levels. A thread that uses up its time slice moves down, one that pauses for 4 ms or more returns to its base level, and every 800 ms all are lifted back so none starves. A program's slices grow from 8 ms to 40 ms on the way down; the timer runs at 250 Hz.
- **Programs run on all cores, the kernel on one at a time.** Whoever enters the kernel takes one lock and gives it back on the way out (`smp.c`). The kernel is not preemptible: switches happen when returning to a program or when a thread waits. So everything that was written for one core stays right, and data needs no locks unless code sleeps while using it. The price is that programs which do little but call the kernel wait for each other. The alternative, a lock for every part of the kernel, is much more code that can go wrong in ways tests rarely show, and can still come step by step.
- **Cores and threads.** There is one queue for all cores, so none has nothing to do while threads wait. A thread goes back to the core it was on if that one is free. A core that wakes a thread interrupts another one that is idle or does something less important. Cores without work sleep, without a timer.
- **Memory of a program on several cores.** Each core remembers translations of addresses. When a page is taken away, the cores that run the same program are told and answer before the page is used for something else.
- **Starting the cores.** The ACPI tables list them. Each begins in 16-bit code below 1 MB, a copy of which the kernel puts there. A core that does not answer is left out. The key `S` starts with one core only.
- Programs enter the kernel with `SYSCALL`. A crash in a program ends that program only.
- Programs are static ELF files. `spawn` starts a program directly; there is no `fork`.
- **Thread-local variables:** the register `FS` points to a block of memory of each thread. The library creates it, the kernel changes the register along with the thread.
- **C++:** constructors of the program run before `main`, destructors after it in reverse order. Exceptions are the work of LLVM's libunwind inside the program, which finds the tables through the header of the program file; the kernel knows nothing of them. An exception that nobody catches ends in `abort`.

## Users and rights

| Part | Task |
|---|---|
| Kernel | Every process has a user (`uid`), abilities (`CAP_*`) and a list of what it is denied (`DENY_*`). It passes them on to everything it starts; nobody can get rid of a denial. |
| NovaFS, `/tmp` | Every file has an owner, a group and rights for reading, writing and running |
| `/etc/passwd`, `/etc/shadow` | Accounts; passwords as PBKDF2 with SHA-256, 60,000 rounds, readable by the system only |
| `init` | Starts services, and the logins on the screen and on the serial line |
| `sudo` | The only way from an administrator to the system. It belongs to `uid` 0 and has the flag that lets it run as its owner. |

`/home` is not a folder. In every path the kernel replaces it with the home folder of the user of the process, `/users/NAME`, so programs need not know who runs them.

Only a process with `CAP_CONSOLE` may take over screen, keyboard and mouse. The desktop runs as the user who is logged in. The login screen and the locked screen are the same program with other rights.

**Applications of others** start with a denial for everything their `app.conf` does not ask for. Of the files of the user such a process sees its own data folder, the folder it was started from (only to read), and the one file that was opened with it. This file is named by the program that starts it, which must have access itself. The desktop learns from the kernel what the sender of a message is denied (`PORT_RIGHTS`), so that nobody can get round a denial by asking the desktop.

A program with `S_SETUID` does not become its owner when anything is denied to the one who starts it.

## Communication

- **Ports** are message queues with a name and fixed-size messages. The desktop uses one named `desktop`. Mouse movements that wait in a queue are joined, so a slow program never lags behind the pointer; a press or a release always keeps the place where it happened, and every event the time. Programs can fill a queue only up to three quarters; the rest is kept for input and for the news that a program has ended.
- **Shared memory** can be opened only by its owner and by processes the owner names.
- **Local sockets** (`local.c`) connect programs in both directions and carry descriptors: whoever receives one has the same open file. A socket can wait in the queue of another one, or in its own, after all programs have closed it. When a socket is closed that is still on its way somewhere, the kernel looks which ones can be reached from a program and empties the rest.
- Pipes, pseudo-terminals and futexes complete the set. `poll` waits for any of them.

## USB

**Choice: xHCI only.** Older computers have up to three other kinds of controllers (UHCI, OHCI, EHCI), each with a driver of its own. xHCI handles all speeds itself and is in every PC since about 2012.

- `xhci.c` runs the controller. Driver and controller exchange blocks of 16 bytes through rings in memory. If the controller reports a failure, it is started again, up to five times.
- `usb.c` finds out what was plugged in, also behind hubs, and cleans up when something is pulled out. One thread per controller does this and may wait. A device that does not answer correctly is tried several times and then switched off, so that it cannot disturb its neighbours.
- `usb_hid.c` reads the description that keyboards and mice give of their reports. That is why wheels, additional buttons and keyboards with unusual reports work. Reports arrive in the interrupt handler.
- `usb_disk.c` talks to sticks, drives and card readers with the commands of SCSI disks. Whoever reads or writes does so in his own thread; only the thread of the controller puts things right after an error. A device can be pulled out at any moment. Everybody who waits for it then gets an error, and the last one frees the memory.

### Sticks and drives

- **The kernel looks, the desktop mounts.** `volumes.c` finds out what is on a stick. Only when somebody who sits at the computer asks for it, the volume appears in `/volumes` and belongs to this user. The desktop does it by itself for everything new, but not while the screen is locked. Until something is written to a volume, nothing on it changes.
- **`fat.c` reads and writes FAT12, FAT16, FAT32 and exFAT.** They are what sticks and cards come with, and Windows, macOS and Linux read them too. Every value on a stick can be wrong, so every one is checked: chains that go in circles, sizes that cannot be, folders inside themselves.
- **Pulled out without asking.** What changes is written after a second at the latest, first the contents of files, then the map of free space (exFAT), then the table, then the folders. The table takes two steps: a cluster that a file has just got says what follows it before anything leads there. So a file never has space of another one or free space, whenever the stick is pulled out. The one thing the formats cannot do is move an entry between two folders in a single step: for a few milliseconds the file has both names. `fat_model.py` runs the driver on the development computer and examines the volume after every single write. A mark on the volume tells other systems when there was no time for that. The desktop says which stick was missing something.
- **The stick the system was started from** is not shown and cannot be written to.

The devices connected to the model described below misbehave on purpose: they answer slowly or not at all, describe themselves with nonsense, or disappear in the middle of a question.

## Models of the hardware

QEMU's devices are forgiving, and some do not exist there at all. A mistake in a driver would then show only on a real computer. Therefore `tools/hwmodel` contains a second counterpart for the drivers of USB, of the network and of drives. The unchanged source files are compiled for the development computer, together with a small stand-in for the kernel, and run against a **model of the chip** in Python.

- The model follows the documentation of the chip strictly and writes down everything a driver should not have done: a wrong bit, a missing pause, a step in the wrong order, an access to memory that is not its own.
- Its time is its own, so ten minutes of waiting take no time, and the longest moment in which a driver keeps the processor can be measured.
- Each scene is a situation that a virtual machine cannot provide: a PHY in deep sleep, firmware that holds the semaphore, interrupts that get lost, a chip that disappears, a drive that is exchanged for another one while it is written to.

`python tools/hwmodel/nic_scenes.py`, `usb_scenes.py` and `disk_scenes.py` list the scenes and play single ones. How strict a model is was measured by leaving out statements of the driver or changing its numbers, one at a time; the model has to notice.

**The installer** is the one program that can do damage outside of Xevyron OS, so it has a counterpart as well (`program_model.py`, `program_scenes.py`). Its unchanged source is compiled for the development computer, and Python answers its system calls. The drives there forget what has not been saved when the power fails, or give back something else than they were given. The scenes let calls of every kind fail, once or from then on, cut the power before every single write, refuse every request for memory once, and check what is then on the drive: the complete system, or nothing that starts. Others let it look at tens of thousands of damaged partition tables and file systems. Damage that leads the program to a new place in its code is kept and damaged further.

A model knows only what its author has understood. If the documentation was misread, driver and model share the mistake.

## Drives

`disk.c` knows all drives and their partitions. Only the volume the system runs from can be written to, and a drive that a program has claimed (see *Installation*). A partition table is used only if its checksums are right; if the one at the beginning is damaged, the one at the end is taken.

The drivers `ahci.c` and `nvme.c` work with one command at a time. What lies in the queue of the drive decides whether a command is finished; an interrupt only wakes up whoever waits for it. So a lost interrupt costs a tenth of a second, and drives without interrupts work as well.

- **Errors.** A command that fails is tried three times. A drive that does not answer for 30 seconds gets a new link, or its controller is started again. Whatever does not help ends as an error for the program, never as an endless wait.
- **Exchanged drives.** SATA drives can be pulled out and plugged in while the computer runs. After every new link the driver asks the drive who it is. If it is not the one from before, it gets nothing.
- **Saving.** `sync` and the journal empty the cache of the drive. Before the computer is switched off, NVMe drives are told so and disks park their heads.

## The compiler and the debugger

`xcc` (`user/bin/xcc`) reads C, checks types, builds a tree for each function and writes machine code from it directly, with hardly any optimisation. There is no assembler and no linker as separate programs.

The library is not compiled again for every program. The build links it once for the fixed address `0x10000000` (`sdk/xev.ld`); `xcc` copies it into the program and takes the addresses of its functions from its table of symbols. This is why a program is ready in a few milliseconds, and why the smallest has more than 300 KB.

The libraries of other projects work the same way, each at an address of its own (`tools/libraries.py`, `sdk/lib.ld`). `xcc` opens them only when a program calls something the system library does not have; `/sys/sdk/lib/libs.list` says which of them need others. Programs of the system are linked by `lld` and contain only the functions they use.

Whether `xcc` is right is tested in two ways: a list of features whose results clang agrees with, and the whole system. All programs are compiled with `xcc`, the compiler included; the compiler made that way has to write the same bytes again.

The debugger uses the system call `SYS_debug`: attach, wait for an event, read and write memory and registers, single steps. Breakpoints are the instruction `int3`. The rules are strict: only processes of the same user, none that has other rights. `user/lib/debug.c` turns this into lines and variables with the help of [the information from the compiler](docs/DEBUG_FORMAT.md); `xdb` and Studio share it.

## Pictures

`<picture.h>` (`user/lib/picture`) stands between the programs and libpng and libjpeg-turbo. A file is recognised by its first bytes, not by its name. Sizes are checked before memory is taken, and both libraries return to one place after an error, so a damaged file ends as "no picture". It is a library of its own: programs that need no pictures do not contain it. Photographs are unpacked at an eighth, a quarter or half of their size when a small picture is wanted, which makes thumbnails fast. In memory every picture has four bytes for a pixel, colours multiplied by the transparency, as the whole drawing library expects them.

## Files

The virtual file system combines three: NovaFS at `/`, a memory file system at `/tmp`, devices at `/dev`.

**NovaFS** uses 4 KB blocks, bitmaps, inodes with direct and indirect blocks, and a journal for metadata. A commit takes these steps:

1. Write file contents to their final place.
2. Write the changed metadata to the journal and flush the disk.
3. Write the journal header with a checksum and flush. From here on the change counts.
4. Write the metadata to its final place and empty the journal.

A power cut therefore leaves either the old or the new state. Data is guaranteed after `sync`, or after the regular commit every two seconds. `tools/novafs.py` is an independent implementation in Python that builds the image and checks its consistency in the tests.

## Network

One kernel thread owns all protocol state; interrupts only wake it. TCP has retransmission with measured round-trip times, fast retransmit, congestion control, reordering, window updates and zero-window probes. Fragmented IP packets are dropped.

The address comes from the router (DHCP). When a cable is plugged in again it may lead to another network, so an address is asked for again. The one from before is used meanwhile, which lets connections survive if the cable was only loose. It is given up when it is refused, after 20 seconds without an answer, or when its time is over.

**Adapters.** `e1000e.c` has what Intel's gigabit adapters share: rings of descriptors, interrupts, and a thread per adapter for everything that takes time. This thread starts the chip and then watches it. If frames are no longer sent or received, it starts the adapter again, but less and less often if that does not help. If no interrupts arrive, it asks for frames instead.

`i219.c` adds what the I219 needs. This adapter consists of a controller inside the chipset and a separate chip on the mainboard that drives the cable, the PHY. The firmware of the computer uses the same PHY, and Windows may leave it in a deep sleep.

- **The gentle start comes first.** It resets only the controller and corrects only those settings of the PHY that are wrong. A link that already works is not interrupted.
- **The thorough start** follows if the PHY does not answer, or if there is no good link after eight seconds. It asks the firmware to wake the PHY, or takes its power away for a moment, resets both chips and loads the settings that the maker of the mainboard has stored in the flash memory. The driver only ever reads that memory.

**Wi-Fi** has four parts.

| Part | Does |
|---|---|
| `kernel/drivers/ax200.c` | Starts the chip with Intel's program (`/sys/firmware`, streamed from the file, unchanged) and gives it orders: search, use this channel, this access point, this key. The chip encrypts, repeats lost frames and chooses the speed. |
| `kernel/net/wifi.c` | What is the same for every adapter: the list of access points, joining, the exchange of keys, new keys, changing between the frames of Wi-Fi and Ethernet, noticing that an access point is gone. |
| `/bin/wifid` | Remembers networks in `/etc/wifi.networks`, which only the system can read, and decides when to connect to which. Programs send it messages; the kernel takes such orders only from the system. |
| `user/lib/wifi.c` | For the command `wifi`, the menu bar and the settings. A password is turned into a key here, and only the key is passed on and stored. |

- **Strict where it matters.** Frames without encryption are dropped once there is a key, and so are frames whose number has been seen, bundles and fragments. A key is never put into the chip a second time, because that would start its numbers again. If the protection named in the exchange of keys differs from the one in the beacons, there is no connection.
- **Only what works is offered.** Networks with WPA3 alone, WEP, the first WPA or an account per person are listed, but say that they cannot be used.
- **Speed.** The driver uses the frames of 802.11a and g, one at a time. The bundles of the newer standards would be several times faster and need much more code.
- **Which way out.** With a link on both, the cable is used.

No virtual machine has such an adapter. The driver is therefore tested with a model of the chip that refuses everything the real one would, as far as that is known. The rest runs in QEMU: with `radio=eth0` in `boot.cfg`, `kernel/drivers/radio.c` sends the frames over an Ethernet adapter to `tools/radio.py`, which plays the chip and the access points. This tests everything above the driver, but says nothing about the real chip.

### Encrypted connections

`user/lib/web` is a thin layer over Mbed TLS: `tls.c` for any connection, `http.c` for addresses. It lies in libraries of its own, so that programs without network do not carry 290 KB they never use.

- **One way in.** `tls_open` checks the certificate before it returns, and there is no option to leave that out. An application cannot be careless by accident.
- **Whom to trust** is a file, not a part of the program: `/sys/certificates.pem` from Mozilla, `/etc/certificates.pem` from the administrator of this computer. Only administrators can write either.
- **An end is something that is said.** If the other computer closes the connection without the farewell of TLS, and the length of the page is not known, the page counts as broken off. Otherwise somebody on the way could shorten it unnoticed.
- **No quiet way back.** The Web Viewer tries an address without a scheme encrypted first. It goes on without encryption only if the server does not offer any, never after a wrong certificate, and then says so in the address bar. Somebody on the way who blocks port 443 can therefore still force such an address to open unencrypted; an address with `https://` cannot be turned down like that.
- **Random numbers** come from the kernel. Mbed TLS keeps no generator of its own.

The tests play the servers in `tools/town.py`, a small network with names, TCP and certificates of its own, joined to the virtual machine by its network cable. Nothing passes through the network of the development computer, where something may open encrypted connections.

## Desktop

`/apps/desktop` is an ordinary program that owns the display. Compositor, window manager, menu bar, Dock and panels are one process. This saves copies and messages between separate programs, and glass can see everything that lies below it. The disadvantage is that a crash affects all of them, so `init` restarts it (at most four times) and applications reconnect with their windows.

| File in `user/apps/desktop` | Contents |
|---|---|
| `scene.c` | Layers from the wallpaper to the cursor, glass, shadows, animations, copy to the screen |
| `wm.c` | Windows: requests from programs, order, geometry, pointer and keyboard |
| `panel.c` | Surfaces of the desktop itself, drawn with the same toolkit as the applications |
| `menubar.c`, `dock.c`, `desk.c`, `overlay.c` | Menu bar and all menus; Dock; desktop icons; applications, Control Center, calendar, notifications |
| `widgets.c` | Widgets: places, gallery, the processes that draw them |
| `guard.c` | Login, locked screen, first start, question for the password of an administrator |

### A picture on its way to the screen

1. An application draws into private memory, copies the changed rows to shared memory and sends a message.
2. The desktop notes the changed area and joins areas that overlap. Whatever is covered by something solid is skipped.
3. Glass above a changed area is made again, from the bottom to the top, so a change travels through several sheets.
4. The areas are painted, brightness and night light are applied, and the result is copied to the screen.

When a window is resized, the old picture stays until the first complete one in the new size arrives, so there is no flicker. Animated layers are drawn once into a picture, which then moves. An application that does not answer a close request within three seconds is ended.

`windows -f` tells how many frames were drawn and how long one took. Measured at 1440 × 900 with hardware virtualisation: moving the glass Terminal window 71 frames per second at 14 ms each, the Dock under a moving pointer 2.5 ms per frame, a desktop at rest one frame per second for the hand of the clock.

### Glass

The processor does all of this; there is no 3D acceleration.

1. What lies below is reduced to a quarter of its size, blurred, made a little more vivid and tinted.
2. The plate enlarges it again. In a band along the edge it samples further inside, which looks like light bent by a rounded edge.
3. A rim is added, brightest where the outline faces the light at the upper left.

Eight styles differ in blur, tint and edge: menus, panels, Dock, sidebars, controls, windows and two for special cases. Light and dark have separate tints. An application lists its glass areas in every frame (`ui_glass`); controls that float above its own content frost what the program has drawn itself (`ui_capsule`).

### Drawing

There are no picture files in the system. Text, symbols, icons and wallpapers are outlines or formulas, so they are sharp at every size.

- `raster.c` fills outlines with exact coverage of each pixel. Rounded corners have continuous curvature.
- `text.c` renders the two typefaces on demand, with quarter-pixel positions, kerning and a cache. `tools/fontimport.py` and `tools/novafont.py` turn the original fonts into the format of Xevyron OS.
- `icons.c` holds line symbols and colour icons as short path descriptions, `wallpaper.c` computes four wallpapers in a light and a dark version.

### Toolkit and menus

Applications use an immediate-mode toolkit (`user/lib/gui.h`): each frame, the program states which controls exist, and the toolkit reports clicks as return values. Menus work the same way. `ui_command(u, "Copy", "Ctrl+C", 0)` adds an entry to the menu bar, handles the shortcut and returns true when either was used. The desktop gets the list as text and shows it while the window is active, so a menu can never show an entry that does nothing.

### Reading the screen

`windows -l` prints every text and control of the active window with its position, `windows -l 0` those of menu bar, Dock, widgets and panels. The toolkit writes this list while it draws. The tests find their buttons this way, and a screen reader could be built on it.

## Sound

The driver for Intel HD Audio looks for the outputs of the codec and plays one stream with 48 kHz. Each program that opens `/dev/audio` gets its own ring buffer; the driver mixes them in the interrupt handler. The stream stops when nobody plays anything. The volume is a system setting that the driver applies, so it works for every program. `FD_QUEUED` tells a program how much of its sound has not been played yet.

The player Cinema uses this as its clock. One thread reads the file into two queues, one unpacks pictures (with threads of its own inside FFmpeg), one unpacks sound and hands it over a sixth of a second in advance. The window asks every few milliseconds how much has been heard, and shows the picture that belongs to this moment. If there is no sound, the clock of the system takes its place.

## Tests

`tools/test.py` starts private virtual machines, several at a time, each with a copy or a temporary overlay of the disk. It types commands, moves the mouse, reads results from the serial port and examines screenshots.

- **Desktop tests** (`tools/test_desktop.py`) work like a person: they look for a text on the screen with `windows -l` and click there. Three groups press random keys and buttons, then check that everything still works.
- **Live system** (`tools/test_live.py`): the image is started as a CD, written to a stick, and as copies of its files; with everything connected through USB; and on machines that lack parts or have unusual ones. One test compares the disks of the computer before and after.
- **Installation** (`tools/test_install.py`): complete installations on SATA and NVMe drives, then a start from the drive without the stick. The volumes are checked from outside, file by file. Other drives have to be the same byte for byte afterwards. Further tests let the drive fail at every stage, damage the stick, change files during the installation and look at drives with everything other systems leave there.
- **Users and applications** (`tools/test_users.py`, `tools/test_apps.py`): what somebody without rights tries is refused, by the command line, by the desktop and by an application that was not given a permission.
- **Development** (`tools/test_developer.py`): compiler, debugger, projects and Studio; all templates and examples are built and used; the C library with one program from two compilers; numbers against a calculation with 60 digits.
- **Models** (`usb_model`, `nic_model`, `disk_model`, `program_model`): 19 scenes for USB, 88 for the network adapters, 158 for drives and 29 for the installer with the strict models described above, without a virtual machine.
- **Several cores** (`cores`): programs and threads on two to eight cores that share memory, take it away from each other, end each other and wake each other. All other tests run with two cores.
- **USB sticks** (`tools/test_usb.py`): all four formats at three kinds of controllers; long series of random changes that are compared with what should be on the stick; names in all languages, full sticks, sticks that are pulled out at every moment, damaged ones. `tools/fatkit.py` makes the sticks and examines them afterwards; it was written separately from the driver.
- **Network** (`net_*`): downloads with three kinds of adapters, a cable that is pulled out and plugged in, and a router made for the tests that is slow, refuses addresses or falls silent.
- **Crash tests** kill the virtual machine while it is writing, then check the disk from outside and after restarting.
- **Memory and local sockets** (`mapping`, `usb_mapping`): one program from two compilers, on NovaFS, in `/tmp` and on four kinds of USB sticks; several threads that change the protection of memory while others read it; a power cut and a stick that is pulled out while files are in memory; sockets that contain each other.
- **Fuzz tests** make random system calls with hostile arguments and start damaged programs.
- **Old faults** (`old_faults`, kernel self-test `mouse`) are faults that were fixed once and that other tests would notice only by chance.
- **Sound tests** record what the sound card plays and take it apart into frequencies.

Tests run both with hardware virtualisation and with full emulation, because timing and strictness differ. The slower machine has found faults that the fast one hides (entry 11 in the [development log](DEVELOPMENT_LOG.md)). Test machines get a new firmware variable store every time (entry 6).

`python run.py --debug` stops before the first instruction and prints the LLDB command that connects to the kernel.
