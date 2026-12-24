# Development log

State notes so work can resume at any point. Newest entry last. Dates are when the work was done.

## 2026-12-22

1. **Boot and kernel.** UEFI loader, higher-half kernel, GDT/IDT, physical and virtual memory, heap, scheduler, processes, system calls, NovaFS, AHCI, PCI, PS/2, virtio-input, serial.
   - Hang on the very first VM run: a stray shell command was waiting for input, QEMU never started. Fix: `tools/vm.py` has a hard time limit.
   - Windows hypervisor (WHPX) with `-cpu max` faulted inside the firmware. Cause: nested virtualisation (VMX) is advertised but not available. Fix: `vmx=off`.
2. **User space.** C library, shell, commands, `utest` (2143 checks at that time).
3. **Networking.** e1000e, ARP, IPv4, ICMP, UDP, DHCP, DNS, TCP, HTTP client and server.
   - A 3 MB download failed when the host server closed the connection right after its last write. A packet capture showed that the guest had acknowledged everything it received and advertised a 43 KB window, while the host side went silent 62,400 bytes before the end. With a server that waits for the client to close, the same download always passes. Conclusion (an inference from the capture, not proven inside QEMU): QEMU's user-mode network on Windows drops data still buffered when the host side closes. The HTTP client now uses HTTP/1.1 and closes first, which avoids the situation with well-behaved servers.
4. **Desktop.** Compositor, window manager, shell, widget toolkit, ten applications.
   - Closed two holes first: any process could take over the display and raw input, and a client could announce a surface larger than its shared memory.
5. **Tests in parallel; persistence, power loss, reboot.**
   - Reboot hung under hardware virtualisation, but not under emulation. The firmware log showed an assertion on the MTRR default type register, which WHPX does not reset. Fix: the kernel clears it before resetting (`machine_reboot`).
   - Text typed while the shell switched the terminal to raw mode was lost. Fix in `tty.c`.
   - System Monitor dropped the selected process at once, because it looked for it before the selection was set.
   - Crash tests took 52 s, mostly host disk work. Sparse image copies brought them to 15 to 20 s.
6. **Intermittent boot failure: no output for 40 s.**
   - First suspicion: races in the test harness (two machines getting the same port). These existed and were removed, but the failure came back.
   - After the harness had been changed to print the firmware's own log on such a timeout, it was clear: the firmware was compacting its variable store.
   - Cause: it appends about 4 KB of variables per boot and never erases. After some 58 boots with the same store it compacts, which takes longer than ten seconds in QEMU. Reproduced on purpose with both accelerators at exactly boot 14 of a series that started from a nearly full store.
   - Fix: every machine gets a new store. NovaOS keeps nothing in it. Before the fix, the daily machine would have been affected as well.
7. **System call fuzzer (`fuzz`), three kernel bugs found.** Each has a test in `utest` or in the fuzz groups.
   - `close(0x100000003)`: the descriptor was checked as a 32-bit number but used as a 64-bit index. Any program could write outside the table and crash the kernel.
   - A program that reserved terabytes of address space froze the machine when it ended, because every page was visited one by one with interrupts off. Regions without page tables are now skipped.
   - When memory ran out while the kernel copied into a program's untouched buffer, the kernel panicked. The system call now returns `-EFAULT`. The first version of this test passed even without the fix, because it never used up the memory. It was corrected and then checked against a kernel without the fix.
   - Found by reading on the way: `readdir`, `seek`, `fstat` and terminal control did not hold the file while sleeping, so another thread could have closed it.
   - The first version of the fuzzer ended 95% of its batches early and counted calls it never made. The count now comes from the kernel.
8. **Launcher and kernel debugging.** `run.py`, `NovaOS.bat`. QEMU does not lock raw images on Windows, so a lock file now prevents a second machine or a rebuild while NovaOS runs. The Scoop build of GDB cannot read QEMU's register description (no XML support), so debugging uses LLDB, which comes with LLVM. Verified: breakpoints in `kmain` and `proc_spawn`, backtrace and variables.
9. **Wake-up delays of up to 128 ms under load.** The scheduler test failed in three groups of a full run. Raising its limit would have been wrong: the delay also appeared on an idle host.
   - Main cause: every 800 ms all threads are lifted to their base level, but they kept the rest of a slice of up to 40 ms and blocked that level for each other. The slice is now reset as well.
   - Contributing: a thread that had used much processor time climbed back only one level per pause. After a pause of 4 ms or more it now returns to its base level.
   - Worst delay with three competing programs: 70 ms before, 18 ms after (49 measurements after the fix, 36 of them with six machines running at once). The test limit went from 60 to 40 ms.
10. **Redesign of the desktop, version 0.2.** Goal: a premium desktop in the style of the reference pictures of macOS Tahoe, with an identity of its own (star logo, own icons and wallpapers).
   - *Drawing:* outline fonts instead of bitmaps (`tools/fontimport.py`, `tools/novafont.py`, `user/lib/raster.c`, `text.c`), exact path rendering, line symbols and colour icons drawn from paths (`icons.c`), glass surfaces with blur, refraction and rim light (`gfx.c`), four procedural wallpapers.
   - *Desktop process* (`user/apps/desktop/`): compositor, window manager, global menu bar, Dock, Applications overlay, Control Center, widgets, desktop icons, notifications.
   - *Toolkit:* applications describe their menus in every frame (`ui_menu`, `ui_command`); the desktop shows them in the menu bar.
   - *Applications:* all rewritten: Finder, Terminal, Text Editor, Web Viewer, System Settings, Calculator, System Monitor, Paint, Snake, About; new: Player.
   - *Sound:* driver for Intel HD Audio with a mixer (`kernel/drivers/hda.c`), `/dev/audio`, volume keys, `play`, `volume`.
   - *No pretending:* the machine has no Wi-Fi and no battery, so the menu bar shows the wired connection and mains power that are really there.
   - *Disk image:* the build keeps a list of what it installed (`/sys/manifest`). It removes system files that no longer exist, updates files in `/home` only when nobody changed them, and does not bring back what was deleted. Tried on a copy with simulated user files before it touched the real image.
   - *Tests:* `windows -l` prints what is on the screen, so tests find a button by its text and click it. `tools/test_desktop.py` operates every program this way.
   - *Speed:* `windows -f` measures the frames. Moving the glass Terminal window: 71 frames per second, 14 ms each, 18.5 ms at most (1440 × 900, WHPX).
11. **Faults in the new desktop, found by operating it.** All are fixed, and each has a test unless marked otherwise. To be sure of that, 20 of the faults were put back into a copy of the project, one at a time. Five of them had no test that was certain to notice them, so the group `old_faults` and the kernel self-test `mouse` were added. Now the tests notice all 20.
   - *A press landed a few pixels off.* Found because one group failed once, on the emulated processor, with a window 7 pixels from its place. That was exactly the first step of the drag. The kernel joins waiting mouse movements into one event, and it also joined the first movement into the press before it. Only pure movements are joined now.
   - *Quick drags were lost on a slow machine* (14 of 14 in a test made for it). The program decides whether a press moves its window, and its answer came after the button was up. The desktop now remembers where the press began and ended and catches up.
   - *Menus:* after a command the first row of a list was hidden until the next frame, and the first click after a closed menu was swallowed.
   - *Crash* when a click in a panel replaced that panel while it was still being drawn.
   - *Keyboard:* pressing Ctrl alone cleared the Terminal's selection, so copying with the keyboard never worked. Shortcuts with named keys such as Alt+Home did nothing.
   - *Mouse:* the wheel scrolled the wrong way. Copying with Ctrl and drag could not start in the Finder.
   - *System Monitor:* a click never selected a process, so none could be ended.
   - *Web Viewer:* buttons in pages did nothing, because the selection of text took the press.
   - *Settings:* the widgets switch worked only after a restart.
   - *Paint:* Enter in the size dialog did nothing, because the number field kept the key.
   - *Volume:* the display was missing while a panel faded out. The Player said nothing when there was no sound card.
   - *Battery:* one whose entry is at the very end of a firmware table was not recognised.
   - *Notifications* covered an open calendar. They now stand beside open panels, and new ones go straight into an open list. One that was clicked away stayed until six seconds after the start of the computer.
   - *New disk images* came without the welcome text.
   - *Found by looking at pictures, without a test:* end points of the graphs were cut off, bars in `fastfetch` were empty at low values, a label in the Control Center touched the edge, the glass of light panels let too much colour through.
12. **A live system for real computers, version 0.3.** Goal: an image that starts an ordinary PC from a USB stick and leaves its disks alone. No physical test computer was available, so the work was split into what virtual machines can show, what a strict model can show, and what only the specifications say.
   - *From memory:* the loader reads the whole root volume, the kernel mounts it as a RAM disk. This needs no driver for the disks of the computer (many are NVMe), and a mistake cannot damage them. A test compares two attached disks before and after.
   - *One image, three ways to start it:* as a CD, written to a stick, or as copies of its files on a FAT32 stick. All three are tested, the third because it is the easiest for a person at a Windows computer.
   - *USB:* driver for xHCI, hubs, keyboards and mice. QEMU's controller forgives much: it accepted wrong bits, missing pauses and commands in the wrong state. So a second counterpart was written, a model of a controller that follows the specification and writes down every offence (now in `tools/hwmodel`). It runs the same driver files. Faults found with it that QEMU had not shown:
     - A device that did not take its address went on listening to address 0 and disturbed the next one behind the same hub. Its port is now switched off.
     - Some devices sent less of their description than announced; the rest was read as if it had arrived.
     - When the computer was switched off, the thread of the controller could start it again.
     - A controller that had vanished, whose registers read as ones, held up the start for 20 seconds.
     - To check the model itself, 83 mistakes were put into copies of the driver, one at a time. The model noticed 82. The last one has no effect, because another line does the same a moment later. One had shown a gap in the model: a hub that takes the power away from a port. That is a scene now.
   - *What else real computers do differently:* unused processor features and units that translate device addresses are switched off, sleeping devices woken, every old clock may be missing, network adapters stop writing before the firmware's memory is reused, the first megabyte is left alone, only real memory is mapped, and firmware tables outside of it are mapped when needed. The timer of the interrupt controller is stopped first, because firmware may leave it in a mode in which it does not count. Each of these came from reading, not from a failure; those that QEMU can imitate have a test in `computers`, `clocks` or `other_screens`.
   - *Power button and switching off* were also played with the firmware tables of a real desktop computer, outside of any machine: the registers that would have been written were compared with the specification. This showed a fault: the computer was taken for one with a battery. Its firmware describes three, each with a status that is always zero. Such batteries are ignored now, and `battery` tests it.
   - *When something goes wrong,* there is no serial port to read. The kernel log therefore appears on the screen after 20 seconds without a desktop, or at once with the key `V`.
   - *Found by looking at pictures:* long notifications were cut off at the bottom. They are shortened to two lines now.
   - *Double clicks on a busy computer.* One of 803 checks failed in a complete run with further machines beside it: a double click had not restored a window. The desktop had compared the times at which it got to the clicks, not those at which they were made. On the emulated processor it recognised 35 of 42 before the correction and 25 of 25 after it. Every mouse event now carries its time. The search showed two more faults: a press on the title bar stopped a window that was still gliding to its new size, and programs could fill the queue of the desktop so far that a key or a click got lost. `hang desktop` keeps the desktop busy for a chosen time, so these tests do not depend on luck. Each of the faults was put back once into a copy, and the tests noticed all of them.
   - *Two failures were faults of the tests.* In one run of `live_usb` the first letter was missing: the test had typed 0.6 seconds after the start of the kernel, while the keyboard behind the hub was still being set up. It waits for the keyboard now. In one run of `computers` a message of the kernel landed in the middle of a line that the test tool was reading from the serial port, and the tool no longer recognised its own command. It puts such messages aside now. Checked with 3754 commands while a keyboard was plugged in 370 times.
   - Not tested in any way: a physical computer, a real sound codec, a real battery, and the speed of the processor taken from the processor itself (`timer=cpu`).

## 2026-12-23

13. **Network on real computers, version 0.4.** Goal: a driver for the Intel I219, which many mainboards with an Intel chipset have. QEMU does not offer it and no test computer was available, so the work of entry 12 was repeated for it: a strict model of the chip instead of the chip.
   - *Sources:* Intel's data sheets, the open drivers that Intel maintains, and iPXE. Registers, bits and the order of the steps come from there, the code does not. At the end every address and bit in the driver was compared with the published definitions once more.
   - *Two ways to start:* iPXE resets only the controller, Intel's driver wakes and resets the PHY as well. The first cannot break a link that works, the second helps when the PHY sleeps. The driver does the first and, if that gives no good link, the second.
   - *Model:* `tools/usbmodel` became `tools/hwmodel` with one stand-in kernel for both drivers. 88 scenes for the network. Faults that they showed:
     - The ring for frames to send was filled completely. A chip takes a full ring for an empty one and stops. QEMU does not.
     - A new command went to the PHY although the last one had not ended.
     - A register that read as ones without an error was taken for an answer of a PHY that was not there.
     - A PHY that slept without the firmware knowing about it was never woken.
     - A PHY that the firmware had left half set up stayed at 10 Mbit/s for ever. This led to the second attempt after eight seconds.
     - Waiting for the flash memory held up the whole computer for 25 ms.
     - When the computer was switched off, the thread of the driver could start the adapter again. The USB driver had made the same mistake.
   - *How strict is the model?* Statements of the driver were left out and conditions reversed, one at a time. Of 458 such variants 107 went unnoticed at first. After stricter rules and more scenes 15 were left, none of which has an effect. Another round, in which conditions always held, showed seven more gaps, which were closed as well.
   - *At home, cables are pulled out.* Until now an address once received was kept for ever, even in another network. It is asked for again now whenever a cable is plugged in, and given up when its time is over. A small router written for the tests answers late, refuses, moves to another network or falls silent.
   - *The public internet,* opened by hand for the first time: names, redirects, downloads, the search of the Web Viewer. It worked, but pages that need encryption were a dead end. The message now offers the way through FrogFind, with which an article of Wikipedia could be read.
   - Not tested in any way: a real I219 or I210.
14. **A session in memory, and a way to keep it, version 0.5.** Goal: the system on the stick never changes, everything done in a session is gone after a restart, and "Install to Disk" puts NovaOS on a drive for good.
   - *The original.* Since 0.3 the live system had worked in memory, but in the very pages into which the loader had put the system. After the first change the original no longer existed. Now it stays as it is, the kernel itself cannot write to it, and the disk of the session is a copy. The installer takes the system from the original, the files from the session. A checksum tells whether the stick is damaged.
   - *Drives of real computers.* The driver for SATA was written for QEMU and very trusting. It was rewritten; a driver for NVMe is new. Many computers with Intel processors hide their drives behind a controller called VMD, and then a system without a driver for it sees no drives at all. This one gives out the numbers and addresses behind it anew instead of trusting what the firmware has left.
   - *Nobody writes to a drive by accident.* The kernel accepts it only from a program that names the drive with model, serial number and size as they were shown to the person. The start is the last thing the installer makes possible. So a drive whose installation was interrupted does not start half a system.
   - *A model of the drives.* As with USB and the network, strict counterparts of the controllers run against the unchanged drivers (`disk_model.py`). Faults that they showed, none of which QEMU had shown:
     - The list of pages for a transfer was wiped when a drive had to be started again in the middle of one.
     - Registers of a SATA controller were read before it had been switched to the mode in which they mean anything.
     - After a drive had been pulled out the controller reported this without end, and the computer did nothing else any more.
     - A drive that was exchanged in the middle of its work would have received the data of the first one. After every new connection a drive has to say now who it is.
     - Slow drives were given up too early, and drives with more than 16 formats read with the wrong size of blocks.
     - Devices behind VMD for which there were no addresses left stayed half switched on.
   - *How strict is it?* Small faults were put into the three drivers, one at a time: a statement left out, a number changed by one, a condition turned round. Of 1,058 such variants 339 went unnoticed at first. Stricter rules and 51 more scenes brought them down to 245. Each of these was looked at: a wait that is longer by a millisecond, a larger piece of memory, or a mistake that a second check catches.
   - *A model of the kernel for the installer.* The installer itself is an ordinary program. `program_model.py` compiles it for the development computer and plays the system calls: installations in which one call fails, at some 200 places, one in which the power is cut before every write, drives that give back something else than they were given, too little memory at every place, files that change meanwhile, drives of 1 GB to 12 TB, and tens of thousands of damaged partition tables (1.2 million in a longer run by hand). Faults that it showed: files that could not be read were left out without a word, or the message blamed the wrong cause; the name of a drive could contain bytes that are not text.
   - *Found by operating it in QEMU:* threads began with a stack that was not aligned as compilers expect, and the first thread that used a certain instruction crashed. Notifications stayed for ever as long as the pointer was somewhere at the right edge of the screen, because it was taken to be on them. In the Finder Ctrl+W did nothing, although the list of shortcuts in System Settings promised it. On small screens the way to the installer in System Settings was out of sight.
   - *Found by testing the finished image the way people use it,* after 4,815 checks had passed: started from a stick, the installer offered no drive at all. It leaves out the drive NovaOS was started from, and knew that one by the number in its partition table. On many sticks this number is 0, and at the same place of nearly every drive with a GPT there is a 0, too. All tests of the installer had started from a CD. Now the place of the partition counts as well, after a start from USB no drive is left out, and the main test begins with a stick to which the files were copied.
   - *A test that filled the disk.* Drives of 2.5 and 8 TB were tried as well, with files that should take no space. On Windows `os.truncate` fills the new part of a file with real zeros, and so the disk of the development computer was full for a minute. `tools/disks.py` writes a single byte at the end of a sparse file instead; 8 TB take 64 KB.
   - Not tested in any way: a physical computer, and so no real drive, no real VMD controller, and no start by the firmware of a real mainboard.
15. **Xevyron OS, version 0.6.** Goal: a new name, users with rights, applications of others, widgets of any program, and writing programs on the system itself.
   - *The name.* NovaOS became Xevyron OS. The star, the file system NovaFS and the marks on the disk stayed, so old images can still be read. The old image is copied, never moved.
   - *Users.* Until now every program could do everything. Rights are checked in the kernel, in one place for files (`real_path` and the owner of each file) and at each call that concerns the computer. `/home` stands for the folder of the user, so no program had to be changed for it.
   - *Applications of others* get only what they have asked for. While writing the documentation two mistakes in this were found that no test had looked for:
     - It said that an application can always read the file that was opened with it. The kernel refused exactly that. Now the program that starts an application names the file, and the kernel opens this one to it.
     - An application without permission could ask the desktop to switch the computer off, or to write down what the windows of others show, because the desktop has these rights and did not know who was asking. The kernel now adds to each message what its sender is denied.
   - *The compiler.* A list of small examples says little about a compiler. `xcc` was held to a harder measure: all programs of the system, and itself. The compiler that it makes of its own source makes the same bytes again.
   - *Numbers.* The new C library was compared with a calculation of 60 digits. The old functions had been good enough for the calculator only: `printf` wrote "inf" for everything above 9.2 · 10^18, and the sine of large numbers was wrong, because π had been taken with too few digits. Printing, reading and the mathematics were written anew.
   - *VLC, GIMP and Firefox* were asked for and are not there. Each needs C++ or Rust and dozens of libraries that nobody has brought to this system. A program of that name with something else inside would have been a lie. What was made instead is what a port needs first: a C library, clang for this system (`tools/xevcc.py`), packages, permissions, and a list of what is missing.
   - *Three checks failed in one full run* and never when repeated: twice the double click on the emulated machine, once the load of the processor. The computer was compiling at the same time. They depend on real time and are only reliable when nothing else is running.
   - *A test that was wrong for a long time:* a file that never stops growing should keep the installer from copying. It was written with `yes`, which fills the disk within seconds and then stands still. On a busy computer the installer came after that, and rightly succeeded.
   - Not tested in any way: a physical computer; source code of other projects with the C library or the compiler.
16. **Libraries of others, version 0.7.** Goal: bring the first software of other projects to the system, and with it PNG and JPEG.
   - *The C library was good enough.* zlib, libpng, libjpeg-turbo and FreeType, together about 160 source files, compiled at the first attempt, without a changed line. Their own test programs were the harder question, and they pass: checksums that the projects state for their results, thousands of conversions that libpng calculates twice, damaged files. FreeType draws the same letters, point for point, as the FreeType inside Python's Pillow.
   - *What was missing* was elsewhere. The shell did not know `2>&1`, which every test script uses. Both zlib and the library of the system had a function `crc32`; the one of the system has a new name. And `xcc` could link one library only.
   - *A test that proved nothing.* One check looked for the colour of a photo on a web page and passed, although the page was not there yet: the wallpaper had the same colour. It was found by looking at the screenshot. The check now asks where the picture lies on the page, and compares it with what is beside it.
   - *A limit that was wrong.* The loss of a written JPEG was above the limit of the test. Pillow loses exactly the same with the same quality, so the test compares with Pillow now, not with a number that was guessed.
   - *Screenshots became slow.* Packing one as PNG took 160 ms, and in a full run of the tests the notification came too late once. It is written in its own thread, and with libpng's quick setting it takes 23 ms.
   - *Failures that came once.* Each of the first three full runs had one to three failures, every time others. Looked at one by one:
     - The notification of a screenshot came late, see above.
     - `utest` waited for "no message" at a port that is also told when any program ends. If one ended in these 10 ms, it failed, rightly. It leaves these messages out now.
     - QEMU got no memory for one machine, because eight ran at once.
     - The kernel took the oldest clock instead of the ACPI timer, because the timer seemed to stand still for 30 ms while it was measured. This is what the fallback is for, and the time was right. On a machine that had to wait for the processor for 53 ms the test of the scheduler failed. Both only happened with other machines running beside, and never in repetitions alone.
   - Not tested: TurboJPEG, which is not included, and fonts from outside the tests of FreeType except Aileron.

### Version 0.8: two programs of others

   - *Which ones.* Lua needs only standard C and therefore tests it. doomgeneric needs a picture, keys, time and sound, which is what every game needs. Neither had to be changed.
   - *What the ports found.* `<math.h>` built the names of the functions for `float` with `f##f` in a macro whose parameter was also called `f`, so it declared `sinsin`. The definitions had the same mistake, so both fitted together and no test noticed. `posix.c` calls every one of them now, and my first version of this test contained the mistake a third time. The number behind `requires=` had stayed at 0.6 in version 0.7; the build compares it with the version now.
   - *Sound.* The music comes from an own synthesizer with two operators for each voice, after the instruments in the WAD file. It imitates the chip of the time, but not exactly. Half waves have a constant part, which is filtered out. The level was too low at first (0.025 of full scale on average) and is about twice as high now. The test compares the first notes of the title with those in the file.
   - *Pause.* The engine carries out a pause one step after it was asked for. Asking in every picture until it happens switches it on and off again. The port waits for the effect.
   - *Settings.* doomgeneric has switched off its file of settings, so the port keeps the six values of the menu itself. They have to be written before the engine's own last function, which ends the program.
   - *Size.* The package has 29 MB, nearly all of it the WAD file. It is not compressed, and is installed in less than half a second in QEMU. The ISO has grown by as much.
   - *File names as commands.* Applications with `command=` are opened by typing a line into a Terminal. A file name with a line break in it ran what came after the break as a second command. Such names are refused now, and a test holds this: without the guard it finds the file that the second command creates.
   - *The last full run* had 5519 of 5520 checks passed. The failure is the scheduler test under full emulation (`kernel_tcg`): a delay of 52 ms with 40 allowed, while four other machines were running. Alone, the group passed five times out of five, and the kernel differs from version 0.7 only in its version number. The same was seen with version 0.7.
   - *Not tested:* the official test suite of Lua, whole foreign games in WAD files, and how the game feels on a real computer.

### All processor cores

   - *One lock.* Until now the kernel relied on running on one core. It still runs on one at a time, and whoever enters takes a lock; programs run on all cores. This keeps every assumption that is written into the kernel, and a program that calculates does not notice the lock.
   - *What had to change* was what several cores see at the same time without entering the kernel: translations of addresses that a core remembers, the timer, the clock, the choice of the next thread, and the way a program is stopped while it runs somewhere else.
   - *Tests* run with two cores from now on, `cores` with up to eight.

### Sticks, cards and drives at USB

   - *Who mounts.* The kernel only finds out what is on a stick. The desktop asks for it to be mounted, so it belongs to the user who sits there, and nothing happens while the screen is locked.
   - *A model that pulls the plug.* The model of the controller got sticks that answer wrongly, late or not at all, and that disappear in the middle of a transfer. It found three faults: a stick that had been ejected appeared again, an answer about an error that belonged to the command before, and packets that were counted wrongly after a timeout.
   - *Written twice.* `tools/fatkit.py` knows the four formats as well, and was written from the specifications without a look at the driver. Every test ends with its examination of the stick, and with a comparison with what should be there.
   - *A test that was too old.* In `live_usb` three devices are unplugged, and the test counted three messages. The stick the system was started from has a driver now and says goodbye as well.
   - *What the whole test suite found.* Four faults, all in new code: space of a deleted file was used again before the deletion was on the stick; a new folder could show what had been in its place before; the stick the system was started from was offered as a volume; and the installer wanted to take along what was on a stick.
   - *Not tested:* real sticks, and drives larger than those in the tests.

### Wi-Fi

   - *No adapter to test with.* QEMU has no Wi-Fi, so the driver talks to a model of the chip. The layouts of its messages were taken from the driver in OpenBSD, which was only read. The model was written after the driver by the same author. It finds mistakes in order and size, but shares every misunderstanding of how the chip behaves.
   - *One such misunderstanding* was noticed in time: the driver left out an order about the chip's memory for received frames, because newer programs of the chip do that themselves. The list of abilities in the file says that this one does not. The model demands the order now.
   - *What the model found:* an answer that had been read was used once more after its memory had been returned, so the second half of joining never happened; two orders with the wrong size.
   - *What the test radio found:* the command `wifi join` took a network for an open one if nobody had searched before; right after leaving, the state said "connected" to a network without a name; switched off and on quickly, it reported a broken adapter; and if the strongest access point of a network had disappeared, the others with the same name were not tried.
   - *A button that did nothing.* "Forget" lies in a row that can be clicked as a whole. The row took the click.
   - *A test that hit the wrong folder.* After the program with random system calls, the home folder was locked. One of its rounds had deleted the folder it works in, and the next one went on in the folder of the user. It had always been possible; the additional system call only changed the order. The folder is made again before each round now.
   - *Not our fault:* downloads in the tests stopped shortly before the end, over the cable too. The server had written a megabyte or more at once, and QEMU's network under Windows did not go on. In pieces of 16 KB, 6 MB take 0.12 seconds.
   - *Not tested:* a real AX200, real access points, and distances. The first start on a real computer is likely to show something.

### Version 0.9.1: Applications in the Finder

   - *Two folders, one place.* Applications for all users are in `/apps`, those of one user in `/home/Applications`. The overview of the desktop has always read both, the Finder only the first, and installing "only for me" is the default. The Finder shows both as one folder now.
   - *What came with it.* Installed applications are folders. In the Finder they could be renamed, after which the system did not find them any more, and files dropped on them went into them. Both had been possible in `/home/Applications` before, where hardly anybody looked.

### Version 0.9.2: The notice that could not be clicked away

   - *Two clicks in one place.* The cross of a notification lay inside a second surface for clicks, the whole notification. Whichever is asked last gets the press, so the cross never did anything, and a notice of the live system opened the installer instead. No test had clicked there; the tests of the installer even used this way in. Now a click only closes a notification, and a test does it at the cross and beside it.
   - *Why it mattered.* The live system leaves the drives alone until a program asks for them. The installer does that as soon as it opens.

### Version 0.9.3: A test of the drives

   - *A freeze that leaves nothing behind.* The freeze from 0.9.2 happened on a real computer whose drives lie behind Intel's VMD controller, which no virtual machine has. The addresses its firmware gives this controller are ones the driver accepts, and reading the driver again showed no fault. Changing it on suspicion would have been guessing next to somebody's files.
   - *So it has to tell.* With the key `D` every step of the drivers for VMD, SATA and NVMe is on the screen before it is taken. Video memory is written through a buffer in the processor, which is emptied each time; otherwise the last line could be missing.

### Version 0.10: What large programs expect of a kernel

   - *The wish was Firefox.* It cannot even be compiled for this system: C++, Rust and encryption are missing, and so are a toolkit and a hundred libraries. Instead of a window with a false name, the next step of the order in `docs/PORTING.md` was taken, which every program of this size needs.
   - *Sleeping in a page fault.* Until now a page fault never waited for anything. With a file it may have to wait for the drive, and then other threads run in the kernel. Everything that was looked up before has to be looked up again. The debugger's access to foreign memory relied on the opposite and was rewritten.
   - *Two ways to the same file.* `read` and `write` go to the blocks of the drive, a mapping has pages of its own. Both have to agree at every moment, also when the file becomes shorter: what is cut off must be gone if the file grows again, even bytes that a program wrote behind the end.
   - *Sockets inside sockets.* A descriptor on its way keeps its socket alive. Two sockets that wait in each other's queues would stay for ever. The answer is the one of garbage collectors: mark what can be reached, throw away the rest. Closing a chain of 3,000 sockets must not be a recursion, because the stack of the kernel has 32 KB.
   - *What the tests found:* bytes sent after a descriptor were added to its message, so the receiver got more at once than on other systems; and messages without content did not count, so a program could have filled the whole memory of the kernel with them. When reading the finished code again, nothing limited what is on its way in sockets altogether; there is a limit now.

   - *An old fault that one run in many showed.* In the full test run a stick was left with a file whose clusters were marked as free. 160 further attempts to pull out a stick did not repeat it. So the driver was compiled for the development computer, and the volume examined after every single write instead of at random moments. In three of the four formats it found such moments within seconds: exFAT's map and table were written in the order of their place, a longer chain could be written before the clusters it led to, and of the two entries of a renamed file either could come first. All three had been there since version 0.9. The model is a test of its own now (`stick_model`).

### Version 0.11: C++

   - *Nothing changed in the sources of LLVM.* The library asks which system it is on and has no answer for this one. It is told that the C library is like newlib, the one of small devices, and gets a table of characters of its own. For atomic variables that wait it knows the futex of Linux and few others; the kernel has the same thing under other names, so two small headers translate.
   - *A mark that nobody else needs.* `extern "C"` had to go into all headers of the C library. Clang has an option that treats a whole folder this way, but not for a target without a system.
   - *Exceptions* need tables that the linker script used to throw away, and a start that calls the constructors of the program. An exception cannot cross a function of the C library, because that has no such tables; it would add a tenth to every program in the system.
   - *Tests of others.* The tests of the three LLVM projects were run once in virtual machines, leaving out those that do not apply here, two that write files of more than 4 GB, the groups `depr`, `experimental`, `library`, `modules` and `text`, and some of those for the inner parts of the library. 7,963 programs pass, 26 fail and 8 cannot be compiled. Nearly all of these 34 need something the system lacks (handlers for signals, links, `mkfifo`, time zones), expect messages that begin with a capital letter, or a text in which every character has the same length. One counts an allocation that clang leaves out, and one asks for 2 GB at once.
   - *What these tests found in the system* was older than C++. The shell gave a program at most 64 words and was silent about the rest, so `rm *` left files behind. A folder in `/tmp` that was listed while files in it were deleted skipped some, because places were counted and not remembered. `strtof` rounded to 53 bits first and then to 24. `strtod` did not give back the beginning of a text without a number if spaces came first. A condition variable was a counter: a thread that began to wait after the signal could take it from one that had waited before.
   - *A type with a sign.* `wint_t` became a number with a sign because LLVM expects the same type clang uses. From then on `iswdigit` took the full stop for a digit, since a comparison with 10 was made for numbers without a sign. The test for wide texts found it in `swprintf`, where `%5.2f` became a number 482 places wide.
   - *A hole that was closed before anybody had it.* Rights and times can now be changed through an open file. An application without the permission for files may open the home folder to see its names, and could have opened it to everybody that way. Folders are never open for writing, so for them the place decides now. A test does it with an application of its own.

### Version 0.12: FFmpeg and a player

   - *Nothing changed in the sources of FFmpeg.* Its `configure` was run once on the development computer with `tools/xevcc.py` as the compiler. It found nearly everything it asks for; the Bessel functions and some constants of `<termios.h>` were missing and are there now. A small program reads FFmpeg's makefiles to find the 704 files that belong to this configuration.
   - *Tests of others.* FATE, the test suite of FFmpeg, is a shell script around `make`. A second small program runs that script on the development computer with commands that only write down what they are asked to do. A runner in the virtual machine then carries out the 13,000 commands, and the results are compared with FFmpeg's reference files by the rules of the script. Of 2,895 tests that need no sample files 2,885 were run, and all pass. In the first run 193 seemed to fail. Nearly all of these were mistakes of the tools: a pattern of `make` read wrongly, a file that was cleared away too early. Some were a lack of memory: encoding films of 4096 × 2160 points needs more than the 512 MB the machine had.
   - *What these tests found in the system.* One of them sets `TZ`, which the C library ignored. When it was added, the new test for it showed that `mktime` had never been able to return the first of the two equal hours in autumn.
   - *The clock is the sound.* A film is watched with the ears: a missing picture is hardly seen, a gap in the sound is heard. So the driver tells how much it has not played yet, and pictures follow. In a recording of the sound card the beeps of a test film come every second, and the picture that belongs to them is at most 45 ms away.
   - *The first tone was broken.* The driver starts when it is given something, and fills up with silence what is missing in its first buffer. The player handed over 10 ms at a time, so 5 ms of tone, 50 ms of silence and then the rest were heard. It now begins with 80 ms at once. Only the recording showed it.
   - *Two tests, one file.* A full test run failed in a place that had nothing to do with films: two groups had given their USB stick the same file name, which only matters when both run at the same moment. A second test run beside the first also cleared away its images. And a game that wrote its messages into the echo of a command made the test helper wait for that command for ever. All three are repaired.
   - *Speed.* H.264 with 1920 × 1080 points, 30 pictures per second and 18 Mbit/s played without leaving out a picture on four virtual cores, in a window and on the whole screen.

### Version 0.13: encrypted connections

   - *Tests of others.* 139 of the 141 test programs of Mbed TLS were built and run in virtual machines, with the settings of the project. 51,437 of 51,447 tests passed. The ten others were all about addresses in certificates: `inet_pton` of Xevyron OS took "01.2.3.4" and did not know IPv6. It was written again, and the ten pass. Two programs could not be built, because they need `fork` and `<sys/resource.h>`.
   - *Settings that were ignored.* The first build was larger than expected. The two files with the settings had the same names as those of Mbed TLS, whose own were found first. They have names of their own now.
   - *A good certificate that was refused.* The first test servers ran on the development computer, and Xevyron OS refused even the right certificate. It was right to: something on the way opened the encrypted connections and signed them again with a certificate of its own, as virus scanners and the networks of companies do. The tests now have a network that never leaves the test program. And because this can happen to anybody, the message names who has signed.
   - *Real pages.* For the same reason no page of the real web could be opened over `https` on the development computer. What was tested are the servers of the test network and the list of authorities, which can be read completely.
   - *Tests that listen to the clock.* In the first full test run three checks of older parts failed. Two were questions put badly: the widget and `free` were read at different moments, and "0:01" was only looked for in the one second it is shown. The third, the distances between the beeps of a film, had been 0.09 s off once. Alone the group passes every time; beside four busy ones a film once lost one of 50 pictures as well. The groups that need every picture and every sound in time now run last, two at a time. Their limits are the same as before.
   - *The machine that stood still in the firmware*, unexplained since version 0.11, came back in the second full run, at a restart. Restarting five machines over and over showed it again: version 0.12, started as a live system, stood still 5 times in 36 restarts. The log of the firmware ended with a failed assertion while it woke the second processor, and showed that the firmware had begun once more than there had been starts. After a reset, WHPX lets every core run that was running before, so two of them go through the firmware. The cores are now sent back to the state in which they wait to be started, before the reset. After that, none of 123 restarts of the live system failed, and none of 380 from a drive. The group `restarts` watches over it.

### Not explained yet

- On one computer the whole system froze when the installer was opened by such a click. In QEMU it does not: with SATA and NVMe drives, with 4 and 12 cores, the shell never paused for more than 0.02 s. The likely place is a driver for drives on real hardware, but that is a guess until the last messages of the kernel are known.
- QEMU prints `Ignoring request for interrupt vector 0` once per start under WHPX. No effect was seen. It is not known whether the firmware or the kernel causes it.
- The download problem in entry 3 is explained only by inference.
- Once, on a very busy computer, QEMU itself ended while a test machine was starting. 240 further starts went well. If it happens again, the test report shows QEMU's exit code and message.
