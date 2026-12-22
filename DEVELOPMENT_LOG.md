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

### Not explained yet

- QEMU prints `Ignoring request for interrupt vector 0` once per start under WHPX. No effect was seen. It is not known whether the firmware or the kernel causes it.
- The download problem in entry 3 is explained only by inference.
- Once, on a very busy computer, QEMU itself ended while a test machine was starting. 240 further starts went well. If it happens again, the test report shows QEMU's exit code and message.
