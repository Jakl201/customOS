# To do and known limits

## Open tasks

- [ ] Start the live system on physical computers and collect what does not work
- [ ] Find out who requests interrupt vector 0 at start under WHPX (harmless so far)
- [ ] Fuzz network packets and damaged NovaFS images. Only system calls and program files are fuzzed today.
- [ ] Move the test programs `fuzz`, `fsstress`, `hang` and `utest` out of the normal image
- [ ] Keep the order and places of the windows when the desktop restarts (applications reconnect, positions are not remembered)
- [ ] Reassemble fragmented IP packets
- [ ] IPv6

## Known limits

**Hardware**
- One processor core; further cores stay unused.
- Disks: SATA (AHCI) only, no NVMe. Network: some Intel adapters (I219, I210, 82574L and older ones), one at a time, by cable only; no Realtek, no Wi-Fi. Sound: Intel HD Audio with analogue outputs, playback only; no sound through HDMI. No 3D acceleration.
- USB: controllers of the xHCI type only. Keyboards and mice, directly or behind hubs; no sticks, disks, sound devices or game controllers. Devices behind a USB 3 hub are reached through its USB 2 half.
- No sleep mode. The lid and the brightness of a notebook are not handled.
- The size of the screen can be changed in QEMU only. On a real computer it is the one the firmware sets at the start.
- NovaOS cannot install itself on a computer. The live system forgets everything when the computer is switched off.
- A battery is recognised by its entry in the ACPI tables. Its charge is not read, because this needs an interpreter for ACPI's byte code. The menu bar says so.
- Tested only in QEMU 11 on Windows, with WHPX and with full emulation. No start on a physical computer has been reported yet.

**Security**
- No users and no file permissions. The user name in System Settings is only a name.
- Random numbers are not suitable for cryptography.
- No address space randomisation. No protection against processor side channels such as Spectre.
- No TLS.

**Files**
- The journal protects metadata. After a power cut, a file changed in the last two seconds without `sync` can contain old data.
- The disk is 256 MB with at most 32,768 files. The size is set in `tools/mkimage.py`.
- Consistency is checked by the host tool only; there is no repair program inside NovaOS.

**Desktop**
- The typefaces contain Latin letters, common symbols and box drawing. Other writing systems show as boxes.
- Pictures are read and written as BMP, sounds as WAV (PCM with 8, 16 or 24 bit).
- Web Viewer: no scripts, no style sheets, no `https`, only forms that use GET.
- One workspace. The language of the interface is English.

**Tests**
- The driver for the I219 has never run on a real chip, and QEMU has none. It was tested only with a model written from Intel's data sheets and open drivers, which may share a misunderstanding with it. The same is true for the I210. The adapters tested in QEMU are the 82574L, 82540EM and 82545EM.
- The USB driver was tested with two emulated controllers and with a model written from the specification. Both may share a misunderstanding with the driver that a real controller would reveal.
- Taking the speed of the processor from the processor itself (`timer=cpu`) was never tested, because virtual processors do not state it.
- A power cut is simulated by killing QEMU. This cuts off a series of writes, but does not reorder them as the cache of a real disk might.
- The network tests use servers on the host. Pages from the public internet were opened by hand (version 0.4), not automatically.
- The look of the desktop was judged from screenshots by eye. Automated tests check behaviour, positions, the texts on the screen and some colours.
- The battery was tested with a made-up entry in the firmware tables, not with a notebook.
