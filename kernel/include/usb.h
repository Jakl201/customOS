/* USB. xhci.c drives the controllers, usb.c finds the devices and runs hubs, usb_hid.c turns the reports of keyboards and
 * mice into input, usb_disk.c makes disks of sticks and drives. Each controller has one kernel thread that does everything
 * that has to wait; reports are taken by the interrupt handler, and disks have a thread of their own. */
#pragma once
#include <sched.h>
#include <dev.h>

enum { USB_FULL = 1, USB_LOW, USB_HIGH, USB_SUPER }; /* speeds, with the numbers of xHCI; USB_SUPER: that of USB 3 and everything above */
#define USB_DEPTH 5                             /* hubs in a row */
#define USB_EPS 8

struct xhci;
struct usb_dev;
struct trb { u64 ptr; u32 status, control; };
struct usb_ring { struct trb *trb; phys_t phys; u32 at, cycle; };

enum { EP_BULK = 2, EP_INTERRUPT };
struct usb_ep {                                 /* an interrupt endpoint: the device sends reports through it; or a bulk endpoint */
    struct usb_dev *dev;
    void (*got)(struct usb_ep *e, const u8 *data, u32 len); /* called by the interrupt handler */
    void *arg;
    struct usb_ring ring;
    phys_t buf;
    u64 retry;                                  /* after an error: when to go on */
    u32 len;                                    /* what one transfer asks for, a multiple of mps */
    u16 mps;
    u8 addr, dci, interval, burst, error, errors, type;
    volatile bool done;                         /* bulk: the transfer is over, */
    u8 code;                                    /* how, */
    u32 left;                                   /* how much of it has not been moved, */
    phys_t last;                                /* and which one it was */
};
struct usb_iface { struct usb_ep *ep, *in, *out; u16 report_len; u8 number, cls, sub, proto; }; /* ep: for reports; in, out: bulk */

struct usb_dev {
    struct xhci *hc;
    struct usb_hub *at;                         /* the hub and its port where it is plugged in */
    u8 port, root, depth;                       /* root: the port of the controller that leads here */
    u8 speed, slot, cls;
    u8 rate;                                    /* the speed as the controller calls it */
    u8 tt_slot, tt_port;                        /* slow device behind a fast hub: that hub and its port */
    u8 ports, think;                            /* a hub: number of ports, think time of its translator */
    u8 neps, nifs;
    bool slow;                                  /* it did not answer in time before: wait longer */
    u16 vendor, product, mps0;
    u8 serial;                                  /* which of its texts is the serial number */
    u32 route;                                  /* the ports on the way here, four bits for each hub */
    struct usb_ep ep[USB_EPS];
    struct usb_iface iface[USB_EPS];
    struct usb_ring ring;                       /* endpoint 0 */
    phys_t ctx;
    struct usb_hub *hub;                        /* if it is one */
    struct usb_disk *disk;
};

struct usb_port { struct usb_dev *child; u64 since, again; u8 tries; }; /* again: when to try the next time */
struct usb_hub {
    struct xhci *hc;
    struct usb_dev *dev;                        /* NULL: the ports of the controller itself */
    struct usb_hub *next;
    u32 changed[8];                             /* ports to look at, one bit each; bit 0 is the hub */
    u32 ports;
    bool settled;                               /* all ports have been looked at once */
    struct usb_port port[];                     /* counted from 1 */
};

struct xhci {
    struct pci_dev *pci;
    volatile u8 *cap, *op, *rt, *db;            /* its four groups of registers */
    u32 ctx, ports, slots, pads;                /* ctx: size of a context; pads: pages the controller wants for itself */
    bool wide, halted;                          /* wide: reaches memory above 4 GiB */
    u8 usb2[32], usb3[32];                      /* ports that are the USB 2 side of a socket, and the USB 3 side */
    u64 *dcbaa;                                 /* where the contexts of the devices are, by slot */
    phys_t dcbaa_phys, pad_phys, in_phys, buf_phys;
    u32 *in;                                    /* input context of the command that is being given */
    u8 *buf;                                    /* data of the control transfer that is on its way */
    struct usb_ring cmd, ev;
    struct usb_dev *dev[256];                   /* by slot */
    struct usb_hub *hubs;                       /* the first one is the controller */
    struct waitq q, bulk;                       /* bulk: who waits for a bulk transfer */
    volatile bool work, dead, cmd_done, ctl_done;
    u8 cmd_code, cmd_slot, ctl_code;
    struct usb_dev *ctl;
    u32 ctl_left;
    phys_t ctl_last, cmd_trb;
    u64 poll, irqs, found;                      /* found: events that came without an interrupt */
    struct xhci *next;
};

/* xhci.c. Unless said otherwise only for the thread of the controller; 0 or -errno */
int  xhci_open(struct usb_dev *d, bool address);/* a slot and endpoint 0. address: the device also gets its USB address */
void xhci_close(struct usb_dev *d);
int  xhci_set_mps0(struct usb_dev *d);
int  xhci_configure(struct usb_dev *d);         /* its endpoints */
int  xhci_make_hub(struct usb_dev *d);
int  xhci_listen(struct usb_ep *e);             /* start to take reports */
int  xhci_restart(struct usb_ep *e);            /* the same after an error */
/* Bulk transfers may be made by any thread, one at a time for each endpoint. buf: does not cross a 64 KB boundary. Returns the number of bytes,
 * -EPIPE when the device refuses, -EIO, -ETIMEDOUT, or -ENODEV when *gone is set: then e and its device do not exist any more. */
int  usb_bulk(struct usb_ep *e, phys_t buf, u32 len, u32 ms, const volatile bool *gone);
int  xhci_bulk_reset(struct usb_ep *e, bool halted); /* after one that failed; for the thread of the controller */
phys_t xhci_buffer(struct xhci *x, u32 pages);  /* memory the controller reaches, all in one piece and aligned to its size */
void xhci_kick(struct xhci *x);                 /* there is work for the thread; from anywhere */
enum { PORT_CONNECTED = 1, PORT_ENABLED = 2, PORT_NEW = 4, PORT_RESETTING = 8, PORT_STUCK = 16 }; /* the speed is in bits 8 to 11 */
u32  xhci_port_status(struct xhci *x, u32 port);/* PORT_NEW is reported once */
bool xhci_port_usb3(struct xhci *x, u32 port);
void xhci_port_reset(struct xhci *x, u32 port, bool warm); /* warm: for a USB 3 link that is stuck */
void xhci_port_disable(struct xhci *x, u32 port); /* until its next reset */
int  usb_control(struct usb_dev *d, u8 type, u8 request, u16 value, u16 index, void *data, u16 len); /* -> bytes */

/* usb.c */
void usb_serial(struct usb_dev *d, char *out, size_t cap); /* the number of this very device, "" when it has none */
bool usb_start(struct xhci *x);                 /* the controller runs: look at all of its ports */
u64  usb_work(struct xhci *x);                  /* -> when to come back at the latest */
void usb_forget(struct xhci *x);                /* the controller has been reset */

/* usb_hid.c */
u32  hid_attach(struct usb_dev *d, struct usb_iface *i); /* -> HID_KEYBOARD | HID_MOUSE, 0: neither */
enum { HID_KEYBOARD = 1, HID_MOUSE = 2 };
void hid_detach(struct usb_dev *d);
void hid_work(struct usb_dev *d);

/* usb_disk.c: storage that speaks SCSI over bulk endpoints, as all sticks, drives and card readers can */
void udisk_attach(struct usb_dev *d, struct usb_iface *i);
void udisk_detach(struct usb_dev *d);           /* before the device is closed */
void udisk_closed(struct usb_disk *u);          /* and afterwards: nothing is written to its memory any more */
void udisk_work(struct usb_dev *d);
