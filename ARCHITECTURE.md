# Architecture

About 23,900 lines of C with some x86-64 assembly, and 3,800 lines of Python for the build and test tools.

| Folder | Contents |
|---|---|
| `boot/` | UEFI loader and `boot.cfg` |
| `include/nova/` | Definitions shared by loader, kernel, programs and tools: system calls, disk format, boot hand-off |
| `kernel/arch` | CPU setup, interrupts, ACPI, remapping units, timers, entry code |
| `kernel/mm` | Physical pages, page tables, kernel heap |
| `kernel/core` | Scheduler, processes, system calls, IPC, terminals, log, self-tests |
| `kernel/drivers` | AHCI, network adapters (Intel e1000e family, I219), framebuffer, Intel HD Audio, PCI, PS/2, RAM disk, serial, USB (xHCI, hubs, keyboards and mice), virtio-input |
| `kernel/fs`, `kernel/net` | Virtual file system, NovaFS, memory file system; network stack |
| `user/lib` | C library, maths, HTTP and DNS, sound; drawing, text, icons, wallpapers, toolkit |
| `user/bin`, `user/apps` | Commands; desktop and applications |
| `rootfs/` | Files for the disk: help pages, lists of applications and commands |
| `assets/fonts` | The two typefaces as outlines, with their licence |
| `tools/` | Builders for disk and ISO image, host implementation and checker of NovaFS, virtual machine control, tests, models of a USB controller and of network adapters |

## Booting

**Choice: UEFI with an own loader.** The alternatives were a BIOS boot sector and an existing loader such as GRUB or Limine.

- UEFI starts in 64-bit mode, reads files from a FAT partition and hands over the graphics mode, memory map and ACPI tables. A BIOS boot sector has to do all of this in 16-bit code for an interface that new computers no longer have.
- An existing loader would have saved about 300 lines. Writing them keeps the whole path from firmware to desktop in the project, and the hand-off structure (`include/nova/boot.h`) contains exactly what this kernel needs.

Sequence: the firmware starts `\EFI\BOOT\BOOTX64.EFI`. The loader reads `\nova\boot.cfg` and `\nova\kernel.elf`, sets the graphics mode, shows the logo with a progress bar, builds page tables, leaves the firmware's boot services and jumps to `kmain`. The kernel builds its own page tables, starts its devices, mounts the file systems and runs `/bin/init`, which starts the desktop and a shell on the serial port. It restarts the shell whenever it ends, and the desktop up to four times.

Words in `boot.cfg`, separated by spaces:

| Word | Effect |
|---|---|
| `resolution=1280x800` | Size of the screen. `auto` takes the size the monitor reports, or half of it on very fine screens. |
| `live` | Run from memory, never start the disk driver |
| `verbose` | Show the messages of the kernel, as the key `V` does |
| `safe` | Start without the drivers for network and sound, as the key `S` does |
| `swap-colours` | Red and blue the other way round, for firmware that names them wrongly |
| `timer=hpet`, `acpi`, `pit` or `cpu` | Measure the time with this clock only |
| `x2apic` | Use the newer mode of the interrupt controller, even if the firmware did not switch it on |
| `nogui`, `init=/path`, `selftest` | No desktop; another first program; tests of the kernel at the start |

### The live system

`python build.py --iso` writes `NovaOS.iso`. One FAT volume holds the loader, the kernel and `root.img`, a NovaFS volume cut off behind its last used block. The image describes this volume three times, so that the same file works in three ways:

| Started from | What the firmware reads |
|---|---|
| a CD | The El Torito entry, which points to the FAT volume |
| a stick the image was written to | The GPT at the beginning, whose only partition is the FAT volume |
| a stick with copied files | The files. An ISO 9660 directory points into the FAT volume, so every system can open the image and copy them. |

The loader copies `root.img` to memory, and the kernel mounts it like a disk (`ramdisk.c`). A block gets memory when the file system claims it and gives it back when it is released; an eighth of the memory always stays free for programs. The live system does not start the driver for disks at all, so a mistake in it cannot damage the computer's own data.

### On real computers

QEMU forgives much that hardware does not. These parts exist only for real computers:

- **The state the firmware leaves behind.** Processor features that the kernel does not use are switched off, sleeping devices are woken, the USB controller is taken over from the firmware, and network adapters stop writing to memory before the memory of the firmware is used again. Units that translate the addresses of devices (VT-d) are switched off, because the drivers use physical addresses.
- **Clocks.** The speed of the processor's counter is measured with the HPET, or else the ACPI timer, the old PIT, or taken from the processor itself, because not every computer has all of them. The hardware clock can keep UTC or local time, as Windows does.
- **Screens.** With several graphics outputs the loader takes the one the firmware writes to. Both orders of colours work.
- **Sound.** Graphics cards contain a sound controller too. The driver tries all until one has an analogue output.
- **Power button.** There is no interpreter for ACPI's byte code. The button and the switch-off registers are described in plain tables, which is enough.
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
- **Protection:** no page is both writable and executable, neither in the kernel nor in programs. SMEP and SMAP stop the kernel from running or accidentally touching program memory where the processor supports them.
- **Copies between kernel and programs** all go through `user_memcpy`. The address range is checked first. If memory runs out during the copy, the page fault handler makes the system call fail instead of stopping the kernel.

## Processes and scheduling

- The scheduler has four priority levels. A thread that uses up its time slice moves down, one that pauses for 4 ms or more returns to its base level, and every 800 ms all are lifted back so none starves. A program's slices grow from 8 ms to 40 ms on the way down; the timer runs at 250 Hz.
- **One processor, and the kernel is not preemptible.** Switches happen when returning to a program or when a thread waits. Kernel data therefore needs no locks unless code sleeps while using it. The price is that long loops in the kernel delay everything, and that several processors would need a new locking design.
- Programs enter the kernel with `SYSCALL`. A crash in a program ends that program only.
- Programs are static ELF files. `spawn` starts a program directly; there is no `fork`, so no copy-on-write is needed.

## Communication

- **Ports** are message queues with a name and fixed-size messages. The desktop uses one named `desktop`. Mouse movements that wait in a queue are joined, so a slow program never lags behind the pointer; a press or a release always keeps the place where it happened, and every event the time. Programs can fill a queue only up to three quarters; the rest is kept for input and for the news that a program has ended.
- **Shared memory** can be opened only by its owner and by processes the owner names.
- Pipes, pseudo-terminals and futexes complete the set. `poll` waits for any of them.

## USB

**Choice: xHCI only.** Older computers have up to three other kinds of controllers (UHCI, OHCI, EHCI), each with a driver of its own. xHCI handles all speeds itself and is in every PC since about 2012.

- `xhci.c` runs the controller. Driver and controller exchange blocks of 16 bytes through rings in memory. If the controller reports a failure, it is started again, up to five times.
- `usb.c` finds out what was plugged in, also behind hubs, and cleans up when something is pulled out. One thread per controller does this and may wait. A device that does not answer correctly is tried several times and then switched off, so that it cannot disturb its neighbours.
- `usb_hid.c` reads the description that keyboards and mice give of their reports. That is why wheels, additional buttons and keyboards with unusual reports work. Reports arrive in the interrupt handler.

The devices connected to the model described below misbehave on purpose: they answer slowly or not at all, describe themselves with nonsense, or disappear in the middle of a question.

## Models of the hardware

QEMU's devices are forgiving, and some do not exist there at all. A mistake in a driver would then show only on a real computer. Therefore `tools/hwmodel` contains a second counterpart for the drivers of USB and of the network. The unchanged source files are compiled for the development computer, together with a small stand-in for the kernel, and run against a **model of the chip** in Python.

- The model follows the documentation of the chip strictly and writes down everything a driver should not have done: a wrong bit, a missing pause, a step in the wrong order, an access to memory that is not its own.
- Its time is its own, so ten minutes of waiting take no time, and the longest moment in which a driver keeps the processor can be measured.
- Each scene is a situation that a virtual machine cannot provide: a PHY in deep sleep, firmware that holds the semaphore, interrupts that get lost, a chip that disappears.

`python tools/hwmodel/nic_scenes.py` and `usb_scenes.py` list the scenes and play single ones. How strict a model is was measured by leaving out statements of the driver one at a time; the model has to notice.

A model knows only what its author has understood. If the documentation was misread, driver and model share the mistake.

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

## Desktop

`/apps/desktop` is an ordinary program that owns the display. Compositor, window manager, menu bar, Dock and panels are one process. This saves copies and messages between separate programs, and glass can see everything that lies below it. The disadvantage is that a crash affects all of them, so `init` restarts it (at most four times) and applications reconnect with their windows.

| File in `user/apps/desktop` | Contents |
|---|---|
| `scene.c` | Layers from the wallpaper to the cursor, glass, shadows, animations, copy to the screen |
| `wm.c` | Windows: requests from programs, order, geometry, pointer and keyboard |
| `panel.c` | Surfaces of the desktop itself, drawn with the same toolkit as the applications |
| `menubar.c`, `dock.c`, `desk.c`, `overlay.c` | Menu bar and all menus; Dock; desktop icons and widgets; applications, Control Center, calendar, notifications |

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
- `text.c` renders the two typefaces on demand, with quarter-pixel positions, kerning and a cache. `tools/fontimport.py` and `tools/novafont.py` turn the original fonts into the format of NovaOS.
- `icons.c` holds line symbols and colour icons as short path descriptions, `wallpaper.c` computes four wallpapers in a light and a dark version.

### Toolkit and menus

Applications use an immediate-mode toolkit (`user/lib/gui.h`): each frame, the program states which controls exist, and the toolkit reports clicks as return values. Menus work the same way. `ui_command(u, "Copy", "Ctrl+C", 0)` adds an entry to the menu bar, handles the shortcut and returns true when either was used. The desktop gets the list as text and shows it while the window is active, so a menu can never show an entry that does nothing.

### Reading the screen

`windows -l` prints every text and control of the active window with its position, `windows -l 0` those of menu bar, Dock, widgets and panels. The toolkit writes this list while it draws. The tests find their buttons this way, and a screen reader could be built on it.

## Sound

The driver for Intel HD Audio looks for the outputs of the codec and plays one stream with 48 kHz. Each program that opens `/dev/audio` gets its own ring buffer; the driver mixes them in the interrupt handler. The stream stops when nobody plays anything. The volume is a system setting that the driver applies, so it works for every program.

## Tests

`tools/test.py` starts private virtual machines, several at a time, each with a copy or a temporary overlay of the disk. It types commands, moves the mouse, reads results from the serial port and examines screenshots.

- **Desktop tests** (`tools/test_desktop.py`) work like a person: they look for a text on the screen with `windows -l` and click there. Three groups press random keys and buttons, then check that everything still works.
- **Live system** (`tools/test_live.py`): the image is started as a CD, written to a stick, and as copies of its files; with everything connected through USB; and on machines that lack parts or have unusual ones. One test compares the disks of the computer before and after.
- **Models** (`usb_model`, `nic_model`): 13 scenes for USB and 88 for the network adapters with the strict models described above, without a virtual machine.
- **Network** (`net_*`): downloads with three kinds of adapters, a cable that is pulled out and plugged in, and a router made for the tests that is slow, refuses addresses or falls silent.
- **Crash tests** kill the virtual machine while it is writing, then check the disk from outside and after restarting.
- **Fuzz tests** make random system calls with hostile arguments and start damaged programs.
- **Old faults** (`old_faults`, kernel self-test `mouse`) are faults that were fixed once and that other tests would notice only by chance.
- **Sound tests** record what the sound card plays and take it apart into frequencies.

Tests run both with hardware virtualisation and with full emulation, because timing and strictness differ. The slower machine has found faults that the fast one hides (entry 11 in the [development log](DEVELOPMENT_LOG.md)). Test machines get a new firmware variable store every time (entry 6).

`python run.py --debug` stops before the first instruction and prints the LLDB command that connects to the kernel.
