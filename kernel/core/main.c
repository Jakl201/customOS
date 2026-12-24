/* Kernel start-up. */
#include <xevyron/boot.h>
#include <dev.h>
#include <vfs.h>
#include <net.h>
#include <ipc.h>
#include <klog.h>

static struct boot_info boot; /* private copy: the original lives in reclaimable memory */
int selftest_run(void);

/* The kernel command line is the text of boot.cfg, plus QEMU's fw_cfg. */
bool cmdline_get(const char *key, char *out, size_t cap) {
    size_t kl = strlen(key);
    bool found = false;
    for (const char *p = boot.cmdline; *p;) {
        while (*p == ' ') p++;
        const char *e = p;
        while (*e && *e != ' ') e++;
        if (!strncmp(p, key, kl) && (p[kl] == '=' || p + kl == e)) { /* later entries win */
            const char *v = p[kl] == '=' ? p + kl + 1 : e;
            size_t l = MIN((size_t)(e - v), cap - 1);
            memcpy(out, v, l);
            out[l] = 0;
            found = true;
        }
        p = e;
    }
    return found;
}

/* QEMU can append kernel options: -fw_cfg name=opt/xevyron/cmdline,string="..." */
static void fw_cfg_cmdline(void) {
    char sig[4];
    if (!cpu.hypervisor) return; /* on a real computer these ports may belong to something else */
    outw(0x510, 0);
    for (int i = 0; i < 4; i++) sig[i] = (char)inb(0x511);
    if (memcmp(sig, "QEMU", 4)) return;
    outw(0x510, 0x19);
    u32 n = 0;
    for (int i = 0; i < 4; i++) n = n << 8 | inb(0x511);
    for (; n--;) {
        u8 e[64];
        for (int i = 0; i < 64; i++) e[i] = inb(0x511);
        if (strcmp((char *)e + 8, "opt/xevyron/cmdline")) continue;
        u32 size = (u32)e[0] << 24 | (u32)e[1] << 16 | (u32)e[2] << 8 | e[3];
        outw(0x510, (u16)(e[4] << 8 | e[5]));
        size_t l = strlen(boot.cmdline);
        if (l + 2 < sizeof boot.cmdline) boot.cmdline[l++] = ' ';
        while (size-- && l < sizeof boot.cmdline - 1) boot.cmdline[l++] = (char)inb(0x511);
        boot.cmdline[l] = 0;
        return;
    }
}

void machine_info(struct hwinfo *o) {
    *o = (struct hwinfo){.battery = acpi_has_battery(), .cpus = (u32)cpu_count, .cpu_mhz = (u32)tsc_mhz(), .live = !boot.root_phys ? 0 : ramdisk_damaged() ? 2 : 1, .input = input_kinds()};
    struct display_info d;
    if (!fb_info(&d)) { o->width = d.width; o->height = d.height; o->can_modeset = d.can_modeset; }
    strlcpy(o->maker, boot.maker, sizeof o->maker);
    strlcpy(o->product, boot.product, sizeof o->product);
    strlcpy(o->firmware, boot.firmware, sizeof o->firmware);
}

static void mount_root(void) {
    struct fs *root = NULL;
    if (!boot.root_phys) root = disk_root();
    else if (!novafs_mount(ramdisk_create(boot.root_phys, boot.root_size), &root)) klog("live system: files are kept in memory only\n");
    if (!root) {
        klog("no NovaFS partition found, using an empty RAM disk as root\n");
        root = tmpfs_create("tmpfs", 0755);
    }
    vfs_mount("/", root);
    vfs_mkdir("/tmp");
    vfs_mkdir("/dev");
    vfs_mkdir("/run");
    vfs_mkdir("/volumes");
    vfs_mount("/tmp", tmpfs_create("tmpfs", 0777 | S_STICKY));
    vfs_mount("/run", tmpfs_create("tmpfs", 0755)); /* what the system knows until it is switched off */
    vfs_mount("/volumes", tmpfs_create("tmpfs", 0755)); /* a folder for each stick */
    devfs_init();
    ramdisk_publish();
}

static ssize_t cmdline_read(struct file *f, void *buf, size_t n) {
    size_t l = strlen(boot.cmdline);
    if (f->pos >= l) return 0;
    n = MIN(n, l - f->pos);
    memcpy(buf, boot.cmdline + f->pos, n);
    f->pos += n;
    return (ssize_t)n;
}
static const struct file_ops cmdline_ops = {.read = cmdline_read};
static ssize_t log_write(struct file *f, const void *buf, size_t n) { /* one line from a program, with its name in front */
    (void)f;
    char b[256];
    size_t k = MIN(n, sizeof b - 1);
    memcpy(b, buf, k);
    for (size_t i = 0; i < k; i++) if ((u8)b[i] < 32) b[i] = i + 1 < k ? ' ' : 0;
    b[k] = 0;
    klog("%s[%d]: %s\n", current->proc->name, current->proc->pid, b);
    return (ssize_t)n;
}
static const struct file_ops log_ops = {.write = log_write};

static void start_init(void) {
    char prog[64] = "/bin/init";
    cmdline_get("init", prog, sizeof prog);
    char *argv[] = {prog};
    int pid = proc_spawn(prog, argv, 1, 0, NULL, NULL);
    if (pid < 0) panic("cannot start %s: error %d", prog, -pid);
    klog("init: %s is pid %d\n", prog, pid);
}

/* If nobody has taken the screen after a while something is wrong. What has happened so far says more than a logo. */
static void watch_start(void) {
    for (int i = 0; i < 200; i++) { if (display_taken()) return; sleep_ns(100000000); }
    klog_show();
}

/* Everything that may sleep runs here, as the first thread. */
static void kinit(void *arg) {
    (void)arg;
    char opt[16];
    fb_splash(20);
    acpi_button_init();
    fb_probe_modeset();
    xhci_init(); /* before the PS/2 ports: firmware likes to imitate them for USB keyboards */
    ps2_init();
    virtio_input_init();
    if (boot.root_phys) klog("live system: the disks of this computer are not touched\n");
    else if (cmdline_get("live", opt, sizeof opt)) panic("the image of the live system is missing");
    else disk_start();
    fb_splash(50);
    mount_root();
    devfs_add("cmdline", &cmdline_ops, NULL, 0444);
    devfs_add("log", &log_ops, NULL, 0222);
    tty_console_init();
    serial_enable_irq();
    fb_splash(70);
    net_init();
    if (cmdline_get("safe", opt, sizeof opt)) klog("safe start: no drivers for network and sound\n");
    else { e1000e_init(); ax200_init(); radio_init(); hda_init(); }
    if (cmdline_get("selftest", opt, sizeof opt)) {
        int failed = selftest_run();
        klog("selftest: %s (%d failed)\n", failed ? "FAIL" : "PASS", failed);
    }
    if (drive_test && boot.root_phys) { /* and nothing else: the messages have to stay on the screen */
        klog("\nDRIVE TEST: the drives of this computer are looked for. Nothing is written to them.\nIf no new lines appear for a minute, please take a photo of the screen.\n\n");
        disk_start();
        klog("\nDRIVE TEST: finished, the computer has not stopped. Please take a photo and hold the power button to switch it off.\n");
        for (;;) sleep_ns(1000000000);
    }
    fb_splash(90);
    start_init();
    watch_start();
}

void kmain(struct boot_info *bi) {
    serial_init();
    if (bi->magic != BOOT_MAGIC) { serial_putc('!'); return; }
    memcpy(&boot, bi, sizeof boot);
    klog("%s (x86_64), built %s %s\n", XEV_VERSION, __DATE__, __TIME__);
    gdt_init(NULL);
    idt_init();
    cpu_init_features();
    pmm_init(&boot);
    vmm_init(&boot);
    disk_init(&boot);
    fw_cfg_cmdline();
    klog("cmdline: %s\n", boot.cmdline);
    fb_init(&boot);
    char opt[16];
    drive_test = cmdline_get("drivetest", opt, sizeof opt);
    if (drive_test || cmdline_get("verbose", opt, sizeof opt)) { klog_screen(true); fb_console_enable(true); }
    fb_splash(5);
    acpi_init(boot.rsdp);
    apic_init();
    time_init();
    pci_init();
    iommu_off();
    efi_init(&boot);
    pmm_reclaim_boot(); /* not before: network adapters may have gone on receiving into the memory of the firmware until now */
    cpu_init_syscall();
    sched_init();
    kthread_create("kinit", kinit, NULL);
    apic_timer_start(250);
    smp_start();
    sched_start();
}
