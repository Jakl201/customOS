# To do and known limits

## Open tasks

- [ ] Find out who requests interrupt vector 0 at start under WHPX (harmless so far)
- [ ] Fuzz network packets and damaged NovaFS images. Only system calls and program files are fuzzed today.
- [ ] Move the test programs `fuzz`, `fsstress`, `hang` and `utest` out of the normal image
- [ ] Keep the order and places of the windows when the desktop restarts (applications reconnect, positions are not remembered)
- [ ] Reassemble fragmented IP packets
- [ ] IPv6

## Known limits

**Hardware**
- One processor core; further cores stay unused.
- Disks: SATA (AHCI) only. Network: Intel e1000e only, no Wi-Fi. Sound: Intel HD Audio, playback only. Input: PS/2 and virtio only. No USB, NVMe or 3D acceleration.
- A battery is recognised by its entry in the ACPI tables. Its charge is not read, because this needs an interpreter for ACPI's byte code. The menu bar says so.
- Tested only in QEMU 11 on Windows, with WHPX and with full emulation. Never started on a physical computer.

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
- A power cut is simulated by killing QEMU. This cuts off a series of writes, but does not reorder them as the cache of a real disk might.
- Network tests use servers on the host. Pages from the public internet were not opened.
- The look of the desktop was judged from screenshots by eye. Automated tests check behaviour, positions, the texts on the screen and some colours.
- The battery was tested with a made-up entry in the firmware tables, not with a notebook.
