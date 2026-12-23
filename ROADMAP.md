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
| Live system for CD and USB stick | `live_image`, `live_cd` |
| Computers that differ from the usual virtual machine | `computers`, `clocks`, `own_clock`, `other_screens`, `power_button`, `messages` |
| Network, address from the router, cable in and out | `net_*` |
| Network adapters: Intel I219 and relatives | `nic_model`, `net_*` |
| Sound | `sound`, `sound_interface` |
| Window management, menu bar, Dock, panels | `windows`, `menu_bar`, `menus`, `dock`, `panels`, `battery`, `desktop_tcg` |
| Applications | `finder_*`, `terminal`, `editor`, `settings`, `monitor`, `web_viewer`, `paint`, `paint_shapes`, `calculator`, `snake`, `sound` |
| Behaviour under wild input and after crashes | `monkey_*`, `robustness` |
| Faults that were fixed stay fixed | `old_faults` |

## Next

In this order, because each step makes the later ones safer or possible:

1. **Real hardware:** reports from physical computers come first. Then more network adapters (Intel I225, Realtek), USB sticks and disks, NVMe, and a way to install NovaOS.
2. **Security:** user accounts, file permissions, a cryptographic random generator, address space randomisation.
3. **TLS:** needs the random generator. Opens most of the web to `wget` and the Web Viewer.
4. **Several processor cores:** the kernel relies on running on one core without preemption. This needs a locking design first.
5. **Notebooks:** an interpreter for ACPI's byte code to read the battery, then Wi-Fi.
6. **Desktop:** PNG and JPEG pictures, more writing systems, several workspaces, a screen reader on top of `windows -l`.
7. **Convenience:** programs built inside NovaOS, a package format.
