/* Device drivers and the PCI bus interface. */
#pragma once
#include <irq.h>
#include <nova/abi.h>
#include <nova/boot.h>

/* serial */
void serial_init(void);
void serial_putc(char c);
void serial_enable_irq(void);

/* PCI */
struct pci_dev {
    u8 bus, dev, fn, cls, sub, prog;
    u16 vendor, device;
    const char *driver;
    struct pci_dev *next;
};
extern struct pci_dev *pci_devs;
void pci_init(void);
u32  pci_read(struct pci_dev *d, u8 off);       /* 32-bit, aligned */
void pci_write(struct pci_dev *d, u8 off, u32 v);
u16  pci_read16(struct pci_dev *d, u8 off);
u8   pci_read8(struct pci_dev *d, u8 off);
u64  pci_bar(struct pci_dev *d, int i, u64 *size);
u8   pci_find_cap(struct pci_dev *d, u8 id, u8 after);
void pci_wake(struct pci_dev *d);               /* its registers can be used */
void pci_enable(struct pci_dev *d);             /* and it may write to memory */
int  pci_msi(struct pci_dev *d, irq_fn fn, void *arg, const char *name); /* MSI or MSI-X vector 0 */

void ahci_init(void);
struct blockdev;
struct blockdev *ramdisk_create(u64 phys, u64 size); /* NULL: not a volume */
void xhci_init(void);
void usb_stop(void);                            /* this and e1000e_stop(): before the machine goes off */
void ps2_init(void);
void virtio_input_init(void);
void e1000e_init(void);
void e1000e_stop(void);
void hda_init(void);
int  audio_info(struct audioinfo *o);
void audio_set(int volume, int muted);          /* -1 leaves a value as it is */
void machine_info(struct hwinfo *o);

/* display */
void fb_init(struct boot_info *bi);
void fb_console_write(const char *s, size_t n);
void fb_console_enable(bool on);
void fb_splash(u32 percent);                    /* never moves backwards */
int  fb_info(struct display_info *i);
u64  fb_phys(void);
int  fb_set_mode(u32 w, u32 h);
void fb_probe_modeset(void);
bool display_taken(void);                       /* by the desktop */
