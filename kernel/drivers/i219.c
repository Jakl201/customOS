/* Intel I219, the gigabit Ethernet of Intel's chipsets since 2015. It consists of two chips: the controller is a part of the
 * chipset, the PHY, which drives the cable, sits next to it on the mainboard. They talk to each other in two ways: fast over
 * something like PCI Express, and slowly over SMBus, which still works while the PHY sleeps. The firmware of the computer uses
 * the same PHY, so there is a semaphore for it.
 *
 * There are two ways to start it. The gentle one resets only the controller and corrects what is wrong in the settings of the
 * PHY. That is enough if the firmware has left it awake and ready. The thorough one wakes the PHY, by switching its power off
 * and on if nothing else helps, resets both and loads the settings that the maker of the mainboard has stored.
 *
 * The numbers and the order of the steps are those of Intel's data sheets and of the open drivers Intel maintains. */
#include <e1000e.h>

/* ---- registers of the controller that only this one has ---- */
#define STRAP       0x000C
#define FEXTNVM11   0x5BBC
#define FEXTNVM4    0x0024
#define FEXTNVM     0x0028
#define  NVM_BY_SOFTWARE    (1u << 27)  /* the driver has to load the settings of the PHY */
#define FEXTNVM3    0x003C
#define FEXTNVM7    0x00E4
#define EXTCNF      0x0F00
#define  EXTCNF_SWFLAG      (1u << 5)   /* the semaphore */
#define  EXTCNF_GATE        (1u << 7)   /* the hardware does not configure the PHY by itself */
#define EXTCNF_SIZE 0x0F08
#define LEDCTL      0x0E00
#define IOSFPC      0x0F28
#define PBA         0x1000
#define PBECCSTS    0x100C
#define KABGTXD     0x3004
#define TARC0       0x3840
#define TXDCTL1     0x3928
#define TARC1       0x3940
#define RFCTL       0x5008
#define WUFC        0x5808
#define GCR         0x5B00
#define H2ME        0x5B50
#define  H2ME_ULP           (1u << 11)
#define  H2ME_ENFORCE       (1u << 12)
#define FWSM        0x5B54
#define  FWSM_RESET_OK      (1u << 6)   /* the firmware does not mind if the PHY is reset */
#define  FWSM_ULP_DONE      (1u << 10)
#define  FWSM_VALID         (1u << 15)  /* there is firmware that looks after the PHY */
#define FFLT_DBG    0x5F04
#define MDIC        0x0020
#define  MDIC_WRITE         (1u << 26)
#define  MDIC_READ          (1u << 27)
#define  MDIC_READY         (1u << 28)
#define  MDIC_ERROR         (1u << 30)
#define FLASH       0xE004              /* the lower half is the state, the upper half the command */
#define  FLASH_DONE         (1u << 0)
#define  FLASH_ERROR        (1u << 1)
#define  FLASH_DAEL         (1u << 2)
#define  FLASH_BUSY         (1u << 5)
#define  FLASH_VALID        (1u << 14)
#define  FLASH_GO           (1u << 16)
#define  FLASH_4_BYTES      (3u << 24)
#define FLASH_ADDR  0xE008
#define FLASH_DATA  0xE010
#define EXT_LPCD            (1u << 2)   /* the PHY has its power back */
#define EXT_SMBUS           (1u << 11)  /* talk to the PHY over SMBus */
#define STATUS_INIT_DONE    (1u << 9)
#define STATUS_PHY_RESET    (1u << 10)
#define CTRL_POWER_OVERRIDE (1u << 16)
#define CTRL_POWER_VALUE    (1u << 17)
#define CTRL_MEMORY_ERRORS  (1u << 19)

/* ---- registers of the PHY: page and number ---- */
#define PHY(page, reg) ((u32)(page) << 5 | (reg))
#define PHY_CONTROL PHY(0, 0)
#define PHY_STATUS  PHY(0, 1)
#define PHY_ID1     PHY(0, 2)
#define PHY_ID2     PHY(0, 3)
#define PHY_OFFER   PHY(0, 4)
#define PHY_GIGABIT PHY(0, 9)
#define PHY_EMI_AT  PHY(0, 16)          /* a third level of registers */
#define PHY_EMI     PHY(0, 17)
#define PHY_CROSS   PHY(0, 18)
#define PHY_COPPER  PHY(0, 22)
#define PHY_SAVING  PHY(768, 25)
#define PHY_SMBUS   PHY(768, 26)
#define PHY_LEDS    PHY(768, 30)
#define PHY_WAKE    PHY(769, 17)
#define PHY_BUS     PHY(769, 23)        /* bit 0: listens to SMBus only */
#define PHY_POWER   PHY(770, 17)
#define PHY_EEE     PHY(772, 20)
#define PHY_CLOCK   PHY(772, 28)
#define PHY_GAP     PHY(776, 20)
#define PHY_ULP     PHY(779, 16)        /* ultra low power: the deep sleep that Windows uses without a cable */

static void flush(struct nic *n) { (void)rd(n, STATUS); }

/* ---- access to the PHY ---- */
static bool phy_lock(struct nic *n) {
    for (int i = 0; rd(n, EXTCNF) & EXTCNF_SWFLAG; i++) { if (i == 50) return false; sleep_ns(MS); }
    change(n, EXTCNF, 0, EXTCNF_SWFLAG);
    for (int i = 0; !(rd(n, EXTCNF) & EXTCNF_SWFLAG); i++) {
        if (i == 250) { change(n, EXTCNF, EXTCNF_SWFLAG, 0); return false; }
        sleep_ns(MS);
    }
    return true;
}
static void phy_unlock(struct nic *n) { change(n, EXTCNF, EXTCNF_SWFLAG, 0); }

static bool mdic(struct nic *n, u32 phy, u32 reg, u32 op, u16 *v) {
    wr(n, MDIC, op | phy << 21 | reg << 16 | (op == MDIC_WRITE ? *v : 0));
    u32 m;
    u64 until = now_ns() + 100 * MS;
    int i = 0;
    do {
        if (i++ < 20) udelay(50); else sleep_ns(MS); /* it takes 64 microseconds; a PHY that sleeps may take until the end of time */
        m = rd(n, MDIC);
    } while (!(m & MDIC_READY) && now_ns() < until);
    if (!(m & MDIC_READY) || m & MDIC_ERROR || (m >> 16 & 31) != reg) return false;
    if (op == MDIC_READ && (u16)m == 0xFFFF) return false; /* nobody has answered: no register that is read here has all bits set */
    *v = (u16)m;
    return true;
}
/* One attempt. The PHY appears as two: number 1 has the pages from 768 on, and the register that selects the page for both. */
static bool phy_op(struct nic *n, u32 at, u32 op, u16 *v) {
    u32 page = at >> 5, reg = at & 31;
    u16 select = (u16)(page == 768 ? 0 : page << 5);
    for (int i = 0; reg > 15 && !mdic(n, 1, 31, MDIC_WRITE, &select); i++) if (i == 2) return false;
    return mdic(n, page >= 768 ? 1 : 2, reg, op, v);
}
static bool phy_try(struct nic *n, u32 at, u32 op, u16 *v) {
    for (int i = 0; i < 3; i++) if (phy_op(n, at, op, v)) return true;
    n->phy_failed = true;
    return false;
}
static bool phy_rd(struct nic *n, u32 at, u16 *v) { return phy_try(n, at, MDIC_READ, v); }
static void phy_wr(struct nic *n, u32 at, u16 v) { phy_try(n, at, MDIC_WRITE, &v); }
/* Returns 1 if there was something to change. */
static int phy_change(struct nic *n, u32 at, u16 off, u16 on) {
    u16 v, w;
    if (!phy_rd(n, at, &v) || (w = (u16)((v & ~off) | on)) == v) return 0;
    phy_wr(n, at, w);
    return 1;
}
static bool firmware(struct nic *n) { return rd(n, FWSM) & FWSM_VALID; }
static bool phy_reset_allowed(struct nic *n) {
    for (int i = 0; i < 30; i++) { if (rd(n, FWSM) & FWSM_RESET_OK) return true; sleep_ns(10 * MS); }
    return false;
}

/* ---- waking the PHY ---- */
static void smbus_on(struct nic *n) {
    change(n, CTRL_EXT, 0, EXT_SMBUS);
    sleep_ns(50 * MS); /* the controller may still repeat something */
}
/* Back to the fast connection. The PHY changes over in the middle of the command, which therefore ends with an error. */
static bool smbus_off(struct nic *n) {
    u16 v;
    for (int i = 0; i < 3 && phy_rd(n, PHY_BUS, &v); i++) {
        if (v & 1) { v &= 0xFFFE; phy_op(n, PHY_BUS, MDIC_WRITE, &v); }
        change(n, CTRL_EXT, EXT_SMBUS, 0);
        if (phy_rd(n, PHY_BUS, &v) && !(v & 1)) return true;
        smbus_on(n);
    }
    return false;
}
/* If there is firmware it decides which of the two connections is used, until the PHY is reset. */
static bool phy_answers(struct nic *n) {
    u16 a, b;
    bool ok = false;
    for (int i = 0; i < 3 && !ok; i++) ok = phy_op(n, PHY_ID1, MDIC_READ, &a) && phy_op(n, PHY_ID2, MDIC_READ, &b) && (a || b);
    if (!ok) return false;
    n->phy_id = (u32)a << 16 | b;
    return firmware(n) || smbus_off(n);
}
static void power_cycle(struct nic *n) {
    change(n, FEXTNVM3, 3u << 26, 2u << 26); /* 50 ms for its own start */
    change(n, CTRL, CTRL_POWER_VALUE, CTRL_POWER_OVERRIDE);
    flush(n);
    sleep_ns(MS);
    change(n, CTRL, CTRL_POWER_OVERRIDE, 0);
    flush(n);
    for (int i = 0; i < 20; i++) { sleep_ns(5 * MS); if (rd(n, CTRL_EXT) & EXT_LPCD) break; }
    sleep_ns(30 * MS);
}
/* Out of the deep sleep that Windows leaves it in if no cable is plugged in. */
static bool ulp_off(struct nic *n) {
    u16 v;
    power_cycle(n);
    if (!phy_rd(n, PHY_BUS, &v)) { /* it may have started with the other connection */
        if (rd(n, CTRL_EXT) & EXT_SMBUS) change(n, CTRL_EXT, EXT_SMBUS, 0); else smbus_on(n);
    }
    if (!smbus_off(n)) return false;
    phy_change(n, PHY_POWER, 0, 0x4000); /* the hardware has switched off the saving states of the connection */
    if (phy_rd(n, PHY_ULP, &v)) { v &= (u16)~0x1D74; phy_wr(n, PHY_ULP, v); phy_wr(n, PHY_ULP, v | 1); } /* bit 0: now */
    change(n, FEXTNVM7, 1u << 5, 0);
    return true;
}
static bool phy_wake(struct nic *n) {
    bool ok = false, helper = firmware(n);
    change(n, EXTCNF, 0, EXTCNF_GATE);
    if (helper) { /* it has sent the PHY to sleep and has to wake it */
        change(n, H2ME, H2ME_ULP, H2ME_ENFORCE);
        for (int i = 0; i < 250 && rd(n, FWSM) & FWSM_ULP_DONE; i++) sleep_ns(10 * MS);
        change(n, H2ME, H2ME_ENFORCE, 0);
    }
    if (!phy_lock(n)) return false;
    if (helper && !(ok = phy_answers(n))) { smbus_on(n); ok = phy_answers(n); }
    if (!ok && (!helper || phy_reset_allowed(n))) ok = ulp_off(n) && phy_answers(n);
    phy_unlock(n);
    return ok;
}

/* ---- the chip's settings: a part of the computer's flash memory, two copies; nothing is ever written there ---- */
static bool flash_wait(struct nic *n, u32 bit, u32 state) {
    for (int i = 0; i < 60; i++) {
        if ((rd(n, FLASH) & bit) == state) return true;
        if (i < 50) udelay(10); else sleep_ns(MS);
    }
    return false;
}
static bool flash_read(struct nic *n, u32 at, u32 *v) {
    for (int tries = 0; tries < 10; tries++) {
        if (!(rd(n, FLASH) & FLASH_VALID) || !flash_wait(n, FLASH_BUSY, 0)) return false;
        wr(n, FLASH, FLASH_DONE | FLASH_ERROR | FLASH_DAEL); /* writing 1 clears */
        wr(n, FLASH, FLASH_4_BYTES);
        wr(n, FLASH_ADDR, at);
        wr(n, FLASH, FLASH_4_BYTES | FLASH_GO);
        if (!flash_wait(n, FLASH_DONE, FLASH_DONE)) return false;
        if (!(rd(n, FLASH) & FLASH_ERROR)) { *v = rd(n, FLASH_DATA); return true; }
    }
    return false;
}
static bool nvm_word(struct nic *n, u32 word, u16 *v) {
    u32 d;
    if (!flash_read(n, n->bank + word / 2 * 4, &d)) return false;
    *v = (u16)(word & 1 ? d >> 16 : d);
    return true;
}
static bool nvm_find(struct nic *n) {
    u32 size = ((rd(n, STRAP) >> 1 & 31) + 1) * 4096;
    u16 w;
    for (n->bank = 0; n->bank < size; n->bank += size / 2) if (nvm_word(n, 0x13, &w) && w >> 14 == 2) return true;
    return false;
}
/* After a reset the PHY has forgotten what the maker of the mainboard wants of it. Without that it may only reach 10 Mbit/s. */
static void phy_load(struct nic *n) {
    if (!(rd(n, FEXTNVM) & NVM_BY_SOFTWARE)) return;
    u32 len = rd(n, EXTCNF_SIZE) >> 16 & 0xFF, at = (rd(n, EXTCNF) >> 16 & 0xFFF) * 2, strap = rd(n, STRAP), freq = strap >> 12 & 3;
    u16 smbus, v, reg, page = 0;
    if (!len) return;
    if (phy_rd(n, PHY_SMBUS, &smbus)) {
        smbus = (u16)((smbus & ~0x7F) | (strap >> 17 & 0x7F) | 0x280); /* its address there, with checksums, valid */
        if (freq--) smbus = (u16)((smbus & ~0x1100) | (freq & 1) << 8 | (freq & 2) << 11);
        phy_wr(n, PHY_SMBUS, smbus);
    }
    phy_wr(n, PHY_LEDS, (u16)rd(n, LEDCTL));
    if (!nvm_find(n)) { nic_say(n, "the stored settings of the PHY cannot be read"); return; }
    for (u32 i = 0; i < len; i++) {
        if (!nvm_word(n, at + i * 2, &v) || !nvm_word(n, at + i * 2 + 1, &reg)) { nic_say(n, "the stored settings of the PHY cannot be read"); return; }
        if (reg == 31) page = v; else phy_wr(n, page | (reg & 31), v);
    }
}

/* ---- reset ---- */
static void quiet(struct nic *n) {
    wr(n, IMC, ~0u);
    wr(n, RCTL, 0);
    wr(n, TCTL, TCTL_PSP);
    flush(n);
    sleep_ns(10 * MS);
}
static bool stuck(struct nic *n) { return pci_read(n->pci, 0xE4) & 0x100; }
/* With descriptors that are still waiting inside, the chip does not survive the reset. It tells so in its configuration space.
 * Then a piece of a frame that is never sent pushes them out, and if that does not help, new thresholds for the receiver. */
static void drain(struct nic *n) {
    change(n, FEXTNVM11, 0, 1u << 13);
    if (!rd(n, TDLEN) || !stuck(n)) return;
    if (rd(n, TDBAL) != (u32)n->tx_at || rd(n, TDBAH) != (u32)(n->tx_at >> 32)) { /* the rings of whoever used the chip before are gone */
        memset((void *)n->tx, 0, NTX * sizeof *n->tx);
        wr(n, TDBAL, (u32)n->tx_at); wr(n, TDBAH, (u32)(n->tx_at >> 32)); wr(n, TDLEN, NTX * sizeof(struct txd));
        wr(n, TDH, 0); wr(n, TDT, 0);
        wr(n, RDBAL, (u32)n->rx_at); wr(n, RDBAH, (u32)(n->rx_at >> 32)); wr(n, RDLEN, NRX * sizeof(struct rxd));
        wr(n, RDH, 0); wr(n, RDT, 0);
    }
    pci_enable(n->pci);
    u32 i = rd(n, TDT) % NTX;
    n->tx[i].addr = n->tx_at;
    n->tx[i].len = 512;
    n->tx[i].status = 0;
    n->tx[i].cmd = 2;
    mfence();
    change(n, TCTL, 0, TCTL_EN);
    wr(n, TDT, (i + 1) % NTX);
    flush(n);
    udelay(250);
    if (stuck(n)) {
        change(n, RXDCTL, 0x3FFF, 1u << 24 | 1u << 8 | 31);
        wr(n, RCTL, RCTL_EN);
        flush(n);
        udelay(150);
    }
    quiet(n);
}
static void mac_reset(struct nic *n, bool phy_too) {
    quiet(n);
    drain(n);
    change(n, CTRL, 0, CTRL_NO_MASTER);
    for (int i = 0; i < 20 && rd(n, STATUS) & STATUS_MASTER; i++) sleep_ns(MS);
    if (phy_too) change(n, STATUS, STATUS_INIT_DONE | STATUS_PHY_RESET, 0); /* may still be set from the last time */
    phy_lock(n); /* nobody should be talking to the PHY now. The reset gives the semaphore back, even if somebody has kept it */
    u32 v = rd(n, CTRL);
    (void)pci_read(n->pci, 0); /* takes long enough to keep the access before away from the reset */
    wr(n, CTRL, v | CTRL_RST | (phy_too ? CTRL_PHY_RST : 0));
    sleep_ns(20 * MS); /* a single access now would hang the computer */
    (void)pci_read(n->pci, 0);
    change(n, KABGTXD, 0, 5u << 16);
    if (!phy_too) return;
    for (int i = 0; i < 45 && !(rd(n, STATUS) & STATUS_INIT_DONE); i++) sleep_ns(MS); /* at most 180 ms */
    sleep_ns(20 * MS);
}

/* ---- settings ---- */
/* The PHY offers all speeds to the other end, whatever Windows or the firmware has left behind. A link that is there and
 * right is not touched. */
static bool phy_setup(struct nic *n, bool negotiate) {
    int news = negotiate;
    u16 v;
    n->phy_failed = false;
    news += phy_change(n, PHY_CONTROL, 0x4C00, 0x1000);         /* not looped back, switched off or cut off, but negotiating */
    news += phy_change(n, PHY_OFFER, 0, 0x01E1);                /* 10 and 100 Mbit/s */
    news += phy_change(n, PHY_GIGABIT, 0x1100, 0x0200);         /* 1000 Mbit/s, full duplex, whoever sets the clock */
    news += phy_change(n, PHY_CROSS, 0x0600, 0x0400);           /* any kind of cable */
    news += phy_change(n, PHY_COPPER, 0, 0x8C00);               /* a slower speed if a wire is broken */
    if (phy_rd(n, PHY_SAVING, &v) && v & 0x44) { phy_wr(n, PHY_SAVING, (u16)((v & ~0x44) | 0x400)); news++; } /* no low speeds to save power */
    phy_change(n, PHY_WAKE, 0x10, 0);                           /* frames are no longer kept for waking up the computer */
    if (news && phy_rd(n, PHY_CONTROL, &v)) phy_wr(n, PHY_CONTROL, v | 0x1200);
    return !n->phy_failed;
}
static void mac_setup(struct nic *n) {
    change(n, CTRL_EXT, EXT_IAME | EXT_SMBUS, 1u << 22 | 1u << 20 | 1u << 17 | EXT_DRV_LOAD);
    for (u32 q = 0; q < 2; q++) change(n, q ? TXDCTL1 : TXDCTL, 0x3F003F, 1u << 24 | 1u << 22 | 1u << 16 | 31);
    if (n->gen == 1) { /* or it sends damaged frames */
        change(n, IOSFPC, 0, 1u << 16);
        change(n, TARC0, 3u << 28, 1u << 29);
    }
    change(n, TARC0, 0, 1u << 23 | 1u << 24 | 1u << 26 | 1u << 27);
    change(n, TARC1, 0, 1u << 24 | 1u << 26 | 1u << 28 | 1u << 30);
    change(n, RFCTL, 1u << 15, 3u << 6);                        /* the simple form of descriptors, no filters for NFS */
    change(n, PBECCSTS, 0, 1u << 16);
    change(n, CTRL, 0, CTRL_MEMORY_ERRORS);
    change(n, GCR, 0x3F, 0);
    wr(n, PBA, 26);                                             /* KB of its memory for frames that arrive */
    wr(n, WUFC, 0);
    if (n->gen == 3) change(n, FFLT_DBG, 0, 1u << 12);          /* or it loses frames after a pause */
}

bool i219_start(struct nic *n, bool thorough) {
    for (;; thorough = true) {
        if (thorough && !phy_wake(n)) { nic_say(n, "the PHY of the network adapter does not answer"); return false; }
        bool both = thorough && phy_reset_allowed(n);
        mac_reset(n, both);
        if (rd(n, STATUS) == ~0u) return false;
        bool ok = phy_lock(n);
        if (ok) {
            ok = phy_answers(n);
            if (ok && both) phy_load(n);
            ok = ok && phy_setup(n, thorough);
            phy_unlock(n);
        }
        if (ok) break;
        if (thorough) { nic_say(n, "the PHY of the network adapter cannot be set up"); return false; }
    }
    mac_setup(n);
    n->gentle = thorough ? 0 : now_ns();
    if (!n->known) klog("e1000e: I219, PHY %08x%s%s\n", n->phy_id, firmware(n) ? ", with firmware" : "", thorough ? ", woken up" : "");
    return true;
}

/* Each speed needs its own timing. */
void i219_link_up(struct nic *n) {
    u32 speed = n->nd.speed;
    bool full = n->nd.full, slowest = speed == 10 && !full;
    u16 v;
    if (n->gen == 1) sleep_ns(50 * MS);
    change(n, TIPG, 0x3FF, slowest ? 0xFF : full && speed < 1000 ? 0xC : 8);
    change(n, FEXTNVM4, 7, 7);
    if (!phy_lock(n)) { nic_say(n, "the firmware does not let go of the PHY"); return; }
    n->phy_failed = false;
    phy_wr(n, PHY_EMI_AT, 0xB20C);
    phy_wr(n, PHY_EMI, slowest ? 0 : 1);
    phy_change(n, PHY_CLOCK, 0x7FF, speed == 1000 ? 0xFA : 0x3E8);
    if (speed == 1000) {
        phy_change(n, PHY_POWER, 0, 0x200);
        if (phy_rd(n, PHY_GAP, &v) && (v >> 2 & 0x3FF) < 0x18) phy_wr(n, PHY_GAP, (u16)((v & ~0xFFC) | 0x18 << 2));
    } else phy_wr(n, PHY_GAP, 0xC023);
    phy_change(n, PHY_EEE, 0x6000, 0); /* no short naps between frames */
    phy_unlock(n);
    if (n->phy_failed) nic_say(n, "the PHY does not take the settings for this speed");
}
bool i219_phy_has_link(struct nic *n) {
    u16 v;
    if (!phy_lock(n)) return false;
    bool ok = phy_rd(n, PHY_STATUS, &v) && phy_rd(n, PHY_STATUS, &v) && v & 4; /* the first one remembers the past */
    phy_unlock(n);
    return ok;
}
