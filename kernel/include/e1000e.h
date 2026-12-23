/* Intel gigabit Ethernet. e1000e.c has what all adapters of this family share: rings, interrupts, and the thread that starts
 * the chip and watches the link. i219.c has what the one inside Intel's chipsets needs on top of that. */
#pragma once
#include <dev.h>
#include <net.h>
#include <sched.h>
#include <klog.h>

#define NRX 256
#define NTX 128
struct rxd { u64 addr; u16 len, csum; u8 status, errors; u16 special; };
struct txd { u64 addr; u16 len; u8 cso, cmd, status, css; u16 special; };

enum nic_kind {
    NIC_CLASSIC,                /* a chip of its own that looks after its PHY itself */
    NIC_QUEUES,                 /* the same, but each queue has to be switched on */
    NIC_I219,                   /* inside the chipset, with a PHY chip on the mainboard */
};
struct nic {
    struct nic *next;
    struct netdev nd;
    struct pci_dev *pci;
    volatile u8 *r;
    enum nic_kind kind;
    int gen;                    /* I219: 1 the first ones, 2, 3 from Tiger Lake on */
    volatile struct rxd *rx;
    volatile struct txd *tx;
    phys_t rx_at, tx_at, rxbuf_at, txbuf_at;
    u8 *rxbuf, *txbuf;
    u32 rxi, txi, sent;         /* next to receive, next to fill, the oldest that is not known to be sent */
    u64 done;                   /* frames known to be sent */
    bool partial;               /* the rest of a frame follows that was too long for its buffer */
    bool known;                 /* the network stack uses it: the address stays as it is */
    bool on;                    /* false: only the adapter's own thread may touch the chip */
    bool up;                    /* there is a link and everything is set up for its speed */
    bool stopped;               /* the computer is being switched off */
    bool polling;               /* no interrupts: look 250 times a second */
    bool event;                 /* the interrupt handler has seen that the link has changed */
    struct waitq q;
    u32 irqs;
    u64 frames, linked;         /* frames received; when the link has come up */
    u64 frames_then, sent_then; /* what they were at that time */
    u64 patience, pause;        /* no new attempt to mend something before / how long to wait after the next one */
    u64 gentle;                 /* I219: when it was started without the PHY; 0 if the PHY was started as well or has shown that it works */
    u32 phy_id;
    bool phy_failed;            /* set by every access to the PHY that has not worked */
    u32 bank;                   /* where the valid copy of the chip's settings begins in the flash memory */
    const char *trouble;        /* what has been said last; not repeated */
};
static inline u32  rd(struct nic *n, u32 reg) { return mmio_read(n->r + reg); }
static inline void wr(struct nic *n, u32 reg, u32 v) { mmio_write(n->r + reg, v); }
static inline void change(struct nic *n, u32 reg, u32 off, u32 on) { wr(n, reg, (rd(n, reg) & ~off) | on); }
void nic_say(struct nic *n, const char *trouble);
bool i219_start(struct nic *n, bool thorough);
void i219_link_up(struct nic *n);
bool i219_phy_has_link(struct nic *n);

#define MS 1000000ull

/* ---- registers of the whole family ---- */
#define CTRL        0x0000
#define  CTRL_NO_MASTER     (1u << 2)   /* no new requests to memory */
#define  CTRL_LINK_RESET    (1u << 3)
#define  CTRL_ASDE          (1u << 5)   /* find out the speed from the signals of the PHY */
#define  CTRL_SLU           (1u << 6)   /* the link may come up */
#define  CTRL_ILOS          (1u << 7)
#define  CTRL_FORCED        (3u << 11)  /* speed and duplex are not negotiated */
#define  CTRL_RST           (1u << 26)
#define  CTRL_PAUSE         (3u << 27)  /* flow control, both directions */
#define  CTRL_VLAN          (1u << 30)
#define  CTRL_PHY_RST       (1u << 31)
#define STATUS      0x0008
#define  STATUS_FD          (1u << 0)
#define  STATUS_LU          (1u << 1)
#define  STATUS_MASTER      (1u << 19)  /* requests to memory are on their way */
#define CTRL_EXT    0x0018
#define  EXT_IAME           (1u << 27)
#define  EXT_DRV_LOAD       (1u << 28)  /* tells the management engine that a driver is at work */
#define ICR         0x00C0
#define ITR         0x00C4
#define IMS         0x00D0
#define IMC         0x00D8
#define  INT_LSC            (1u << 2)
#define  INT_RXDMT0         (1u << 4)
#define  INT_RXO            (1u << 6)
#define  INT_RXT0           (1u << 7)
#define RCTL        0x0100
#define  RCTL_EN            (1u << 1)
#define  RCTL_BAM           (1u << 15)
#define  RCTL_SECRC         (1u << 26)
#define TCTL        0x0400
#define  TCTL_EN            (1u << 1)
#define  TCTL_PSP           (1u << 3)
#define  TCTL_CT            (15u << 4)
#define  TCTL_COLD          (63u << 12)
#define  TCTL_RTLC          (1u << 24)
#define TIPG        0x0410
#define RDBAL       0x2800
#define RDBAH       0x2804
#define RDLEN       0x2808
#define RDH         0x2810
#define RDT         0x2818
#define RDTR        0x2820
#define RXDCTL      0x2828
#define RADV        0x282C
#define TDBAL       0x3800
#define TDBAH       0x3804
#define TDLEN       0x3808
#define TDH         0x3810
#define TDT         0x3818
#define TXDCTL      0x3828
#define  DCTL_ENABLE        (1u << 25)
#define MPC         0x4010
#define RXCSUM      0x5000
#define MTA         0x5200
#define RAL         0x5400
#define RAH         0x5404
