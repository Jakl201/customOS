# Roadmap

## Done

| Milestone | Checked by test group |
|---|---|
| Boot through UEFI, own kernel | all |
| Memory management and protection | `kernel_*`, `small_memory`, `fuzz_*` |
| Interrupts, timers, multitasking, user programs | `kernel_*` |
| Shell and commands | `shell`, `terminal` |
| File system, persistence, power loss | `persistence`, `crash_*` |
| Shutdown and reboot | `persistence` |
| Keyboard and mouse | `windows`, `ps2_mouse` |
| USB: xHCI, hubs, keyboards, mice | `usb_model`, `live_usb`, `live_usb_old` |
| USB sticks, drives and cards: FAT12, FAT16, FAT32, exFAT | `usb_model`, `usb_files`, `usb_random`, `usb_names`, `usb_full`, `usb_pull`, `usb_damaged`, `usb_ports`, `usb_desktop`, `usb_live` |
| Several processor cores | `cores`, `kernel_*`, and every other group, with two cores |
| Live system for CD and USB stick | `live_image`, `live_cd` |
| A session lives in a RAM disk, the original never changes | `live_reset`, `live_damaged` |
| Drives: SATA, NVMe, behind Intel's VMD controller | `drives`, `hidden_bus`, `no_drives`, `disk_model` |
| Users, rights, administrators | `users_*` |
| Applications with permissions, packages | `apps_*` |
| Widgets of any application | `apps_widgets` |
| Compiler, debugger, projects, Studio, examples | `compiler*`, `debugger`, `projects`, `studio`, `examples` |
| Standard C and POSIX, exact numbers | `standard_c`, `numbers` |
| zlib, libpng, libjpeg-turbo, FreeType | `lib_*` |
| PNG and JPEG everywhere | `pictures`, `pictures_desktop` |
| Installation on a drive | `install`, `install_nvme`, `install_faults`, `install_source`, `install_files`, `installer_window`, `program_model` |
| Computers that differ from the usual virtual machine | `computers`, `clocks`, `own_clock`, `other_screens`, `power_button`, `messages`, `restarts` |
| Network, address from the router, cable in and out | `net_*` |
| Network adapters: Intel I219 and relatives | `nic_model`, `net_*` |
| Wi-Fi: Intel AX200 (with a model), networks, keys, settings | `wifi_model`, `wifi_*` |
| Sound | `sound`, `sound_interface` |
| Window management, menu bar, Dock, panels | `windows`, `menu_bar`, `menus`, `dock`, `panels`, `battery`, `desktop_tcg` |
| Applications | `finder_*`, `terminal`, `editor`, `settings`, `monitor`, `web_viewer`, `paint`, `paint_shapes`, `calculator`, `snake`, `sound` |
| Behaviour under wild input and after crashes | `monkey_*`, `robustness` |
| The packages Freedoom and Lua | `ports_*` |
| FFmpeg and the player Cinema | `cinema_*` |
| Encrypted connections and certificates | `tls_*` |
| Faults that were fixed stay fixed | `old_faults` |

## Next

In this order, because each step makes the later ones safer or possible:

1. **Real hardware:** reports from physical computers come first. Then more network adapters (Intel I225, Realtek), and an installation that leaves other systems on the drive alone.
2. **For large ports:** VLC without Qt, or the libraries below GTK. The small libraries in C, what the kernel lacked, C++ with its library, FFmpeg and TLS are done. The way from there to VLC, GIMP and Firefox is in [docs/PORTING.md](docs/PORTING.md).
3. **Signed packages**, now that the code for signatures is there. And style sheets in the Web Viewer, without which much of the web looks plain.
4. **Several cores inside the kernel:** programs run on all cores, but the kernel on one at a time. Locks of its own for memory, files and the network would let programs that call the kernel often run faster.
5. **Notebooks:** an interpreter for ACPI's byte code to read the battery.
6. **Wi-Fi:** first of all reports from computers with an AX200. Then its relatives, WPA3, and the bundles of 802.11n and later for more speed.
7. **Desktop:** text through FreeType, more writing systems, several workspaces, a screen reader on top of `windows -l`.
8. **Security:** encrypted drives, programs at random addresses.
