# To do and known limits

## Open tasks

- [ ] Start the live system on physical computers, install it there, and collect what does not work
- [ ] Find out who requests interrupt vector 0 at start under WHPX (harmless so far)
- [ ] Fuzz network packets and damaged NovaFS images. Only system calls, program files and partition tables are fuzzed today.
- [ ] Move the test programs `fuzz`, `fsstress`, `hang` and `utest` out of the normal image
- [ ] Keep the order and places of the windows when the desktop restarts (applications reconnect, positions are not remembered)
- [ ] Finder: leave out programs in `/apps` that are not meant to be opened by hand
- [ ] Shell: `read`, `if`, `for`
- [ ] Reassemble fragmented IP packets
- [ ] IPv6

## Known limits

**Hardware**
- Programs use up to 64 processor cores. The kernel runs on one core at a time, so programs that do little but call it do not get faster. Fast and slow cores of the same processor are treated alike. Interrupts of devices go to the first core.
- Drives: SATA (AHCI) and NVMe, also behind Intel's VMD controller. No IDE, no other RAID controllers, no card readers other than those at USB. They are looked for once per start; one that is plugged in later appears after a restart. Only USB drives can be plugged in at any time. Network: some Intel adapters (I219, I210, 82574L and older ones), one at a time; no Realtek. Sound: Intel HD Audio with analogue outputs, playback only; no sound through HDMI. No 3D acceleration.
- Wi-Fi: Intel AX200 only, and its driver has never run on a real one. WPA2 with a password (AES) or no protection; no WPA3, WPA, WEP or accounts of companies. 802.11a/g frames without bundles, so at most 54 Mbit/s. Channels on which a radar has priority are only listened to, never searched actively. No change to a stronger access point while connected, no access point of its own, no saving of energy, no Bluetooth.
- USB: controllers of the xHCI type only. Keyboards, mice, sticks, drives and card readers, directly or behind hubs; no sound devices, game controllers, printers or cameras. Devices behind a USB 3 hub are reached through its USB 2 half, so a stick there is slower than it could be. Drives are used with one command at a time ("bulk only"), not with the faster UAS.
- Sticks, cards and USB drives: FAT12, FAT16, FAT32 and exFAT. NTFS, ext4, APFS, XFS, BitLocker and NovaFS are recognized by name, but not opened. They cannot be formatted, checked or repaired. Rights and owners do not exist on them: everything belongs to whoever is logged in. If a stick is pulled out exactly while a file is moved or renamed, the file can have both names afterwards; then only a repair program of another system should delete one of them.
- No sleep mode. The lid and the brightness of a notebook are not handled.
- The size of the screen can be changed in QEMU only. On a real computer it is the one the firmware sets at the start.
- The live system forgets everything when the computer is switched off. That is its purpose, and "Install to Disk" is the way to keep things.
- The installer needs a whole drive of 1 GB or more. It cannot share a drive with another system, change the size of partitions, or install on USB drives. There is no way to uninstall Xevyron OS except by using the drive for something else.
- Computers have to start through UEFI, with Secure Boot switched off. There is no start through an old BIOS.
- A battery is recognised by its entry in the ACPI tables. Its charge is not read, because this needs an interpreter for ACPI's byte code. The menu bar says so.
- Tested only in QEMU 11 on Windows, with WHPX and with full emulation. No start on a physical computer has been reported yet.

**Security**
- Files on the drive are not encrypted. Whoever takes the drive out can read them.
- Packages carry a checksum, but no signature. Who made an application is only a claim.
- Every application can read the clipboard. Permissions cover files, network, sound, starting programs, functions of the system and the windows of others.
- Programs of the same user are not protected from each other, unless they were installed as applications.
- The random generator (ChaCha20, fed by RDRAND and interrupts) was not examined by anybody else.
- Only the stack lies at a random address. No protection against processor side channels such as Spectre.
- Encrypted connections: withdrawn certificates are not recognized (no OCSP, no lists). There is no server side, and no resumption, so every connection makes the whole greeting. Somebody who can read the network still sees the names of the servers.
- The time of the clock counts for certificates. A computer with an empty battery refuses every page until the clock is set.

**Files**
- The journal protects metadata. After a power cut, a file changed in the last two seconds without `sync` can contain old data.
- A volume holds at most 32,768 files, on a drive of any size. The disk image for QEMU and the RAM disk of the live system have 256 MB. The size is set in `tools/mkimage.py`.
- Consistency is checked by the host tool only; there is no repair program inside Xevyron OS.

**Desktop**
- The typefaces contain Latin letters, common symbols and box drawing. Other writing systems show as boxes.
- Pictures: PNG, JPEG and BMP, at most 64 million pixels. No GIF, WebP, TIFF or SVG. Colour profiles are ignored, and Exif data other than the direction is not kept when Paint saves. Sounds without Cinema: WAV (PCM with 8, 16 or 24 bit).
- The text of the system does not use FreeType yet; typefaces have to be in its own format.
- Web Viewer: no scripts, no style sheets, only forms that use GET.
- One workspace. The language of the interface is English.

**Development**
- `xcc`: C only, C++ needs `tools/xevcc.py` on another computer; no inline assembly, variable-length arrays, `<stdatomic.h>`, `_Complex` or thread-local variables. Hardly any optimisation. It stops at the first mistake.
- libjpeg-turbo runs without its parts in assembly, so photos take several times longer to unpack than on other systems. Its second interface, TurboJPEG, is not included.
- A program that `xcc` links contains the libraries it calls as a whole: about 0.25 MB more for libpng, 0.8 MB for pictures of all kinds, 0.9 MB for FreeType. With `tools/xevcc.py` it is only what is used.
- C library: no `fork`, no signals from other programs, no links, no `mkfifo`, no shared libraries, IPv4 only. `long double` has 64 bits. Times of files are kept in seconds, on sticks with FAT in steps of two seconds.
- C++: no `import std`, no time zones, no parallel algorithms, no exceptions through functions of the C library. See [docs/PORTING.md](docs/PORTING.md#c).
- Local sockets: `SOCK_DGRAM` only in pairs. All together can hold an eighth of the memory and 8,192 descriptors that nobody has received yet; one program can use that up for the others until it ends.
- Files in memory: a change made through `mmap` reaches the drive after a few seconds, with `msync` or when the last mapping ends. If the drive is full or gone at that moment, only `msync` tells.
- Lua: `^C` ends it, because programs cannot catch it. Modules in C cannot be loaded; there are no shared libraries. The official test suite of Lua has not been run.
- Cinema: no HEVC, no AV1, no copy-protected files. The processor does all the work; no help from the graphics card. Subtitles only as text and only inside the file, without the styles of ASS; no pictures of DVD or Blu-ray, no separate `.srt` files. Sound is always mixed to two channels. HDR films are shown without a conversion of their colours. The order of the pictures is checked by the test, their beauty was judged by eye.
- FFmpeg: the tests that need its sample files (about 1 GB) have not been run.
- Time zones: no database of places; `TZ=Europe/Berlin` counts as UTC.
- Freedoom: keyboard only, no mouse. Phase 1 is included; other WAD files can be opened, but only a map of its own was tested. No game over the network.
- Packages are not compressed and not signed.
- VLC, GIMP and Firefox do not run, see [docs/PORTING.md](docs/PORTING.md).

**Tests**
- The drivers for drives have never run on a physical computer. SATA and NVMe were tested in QEMU and, much more strictly, with models written from the specifications. QEMU has no VMD controller: there a separate PCI bus takes its place, and the controller itself exists only as a model. Driver and models may share a misunderstanding.
- Whether a computer starts from the drive after an installation was tested with the firmware of QEMU (OVMF) only. The firmware of real computers has peculiarities of its own.
- The driver for the I219 has never run on a real chip, and QEMU has none. It was tested only with a model written from Intel's data sheets and open drivers, which may share a misunderstanding with it. The same is true for the I210. The adapters tested in QEMU are the 82574L, 82540EM and 82545EM.
- The USB driver was tested with two emulated controllers and with a model written from the specification. Both may share a misunderstanding with the driver that a real controller would reveal.
- Taking the speed of the processor from the processor itself (`timer=cpu`) was never tested, because virtual processors do not state it.
- A power cut is simulated by killing QEMU. This cuts off a series of writes, but does not reorder them as the cache of a real disk might. Only for the installation such a cache is part of the test (`program_model`).
- The network tests use servers on the host. Pages from the public internet were opened by hand (version 0.4), not automatically.
- The look of the desktop was judged from screenshots by eye. Automated tests check behaviour, positions, the texts on the screen and some colours.
- The battery was tested with a made-up entry in the firmware tables, not with a notebook.
