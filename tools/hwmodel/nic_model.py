"""A strict model of Intel's gigabit Ethernet: the I219 with its PHY, the firmware that uses the same PHY, and the cable.

No virtual machine has this chip. The model is made from the same documents as the driver (Intel's data sheets and the open
drivers that Intel maintains), so it shows where the driver breaks the rules written there. Whether these rules are complete
only a real chip can tell."""
from machine import *

BAR = 0xA1200000; SIZE = 0x20000; FN = 0x1F << 11 | 6 << 8
NEVER = 1 << 62
bit = lambda *n: sum(1 << i for i in n)

# name: offset, value after a reset (with odd bits here and there that nobody may change), bits the driver may set, bits it may clear
REGS = {
    'CTRL': (0x0, 0x00100201, bit(2, 6, 16, 17, 19, 26, 31), bit(2, 16, 17)), 'STATUS': (0x8, 0, 0, bit(9, 10)), 'STRAP': (0xC, 0x00901004 | 15 << 1, 0, 0),
    'CTRL_EXT': (0x18, 0x005A0000, bit(11, 17, 20, 22, 28), bit(11, 27, 28)), 'MDIC': (0x20, 1 << 28, 0, 0), 'FEXTNVM4': (0x24, 0x00000A03, 7, 0), 'FEXTNVM': (0x28, 0x08A01234, 0, 0),
    'FEXTNVM3': (0x3C, 0x0C00B1A5, bit(27), bit(26)), 'ICR': (0xC0, 0, 0, 0), 'ITR': (0xC4, 0, 0xFFFF, 0xFFFF), 'IMS': (0xD0, 0, 0, 0), 'IMC': (0xD8, 0, 0, 0), 'FEXTNVM7': (0xE4, 0x00000424, 0, bit(5)),
    'RCTL': (0x100, 0, bit(1, 15, 26), bit(1, 15, 26)), 'TCTL': (0x400, 0x0003F0F8, bit(1, 3, 24) | 0x3FF0F0, ~0), 'TIPG': (0x410, 0x00702006, ~0, ~0), 'LEDCTL': (0xE00, 0x0007A5C3, 0, 0),
    'EXTCNF': (0xF00, 0x00300008, bit(5, 7), bit(5)), 'EXTCNF_SIZE': (0xF08, 0, 0, 0), 'IOSFPC': (0xF28, 0x00000321, bit(16), 0), 'PBA': (0x1000, 0x000E0012, ~0, ~0), 'PBECCSTS': (0x100C, 0x4000, bit(16), 0),
    'RDBAL': (0x2800, 0x5A000000, ~0, ~0), 'RDBAH': (0x2804, 0, ~0, ~0), 'RDLEN': (0x2808, 0, ~0, ~0), 'RDH': (0x2810, 0, 0, ~0), 'RDT': (0x2818, 0, ~0, ~0), 'RDTR': (0x2820, 0x20, 0, ~0), 'RXDCTL': (0x2828, 0x01010000, bit(24) | 0x3FFF, 0x3FFF),
    'RADV': (0x282C, 0x40, 0, ~0), 'KABGTXD': (0x3004, 0x00000A28, 5 << 16, 0), 'TDBAL': (0x3800, 0x5B000000, ~0, ~0), 'TDBAH': (0x3804, 0, ~0, ~0), 'TDLEN': (0x3808, 0, ~0, ~0), 'TDH': (0x3810, 0, 0, ~0), 'TDT': (0x3818, 0, ~0, ~0),
    'TXDCTL': (0x3828, 0x00000A00, bit(16, 22, 24) | 31, 0x3F003F), 'TARC0': (0x3840, 0x30000403, bit(23, 24, 26, 27), 0), 'TXDCTL1': (0x3928, 0x00000A00, bit(16, 22, 24) | 31, 0x3F003F), 'TARC1': (0x3940, 0x00000403, bit(24, 26, 28, 30), 0),
    'MPC': (0x4010, 0, 0, 0), 'RXCSUM': (0x5000, 0x300, 0, ~0), 'RFCTL': (0x5008, 0x00008010, bit(6, 7), bit(15)), 'RAL': (0x5400, 0, ~0, ~0), 'RAH': (0x5404, 0, 0x8000FFFF, 0x8000FFFF), 'WUFC': (0x5808, 0x2, 0, ~0),
    'GCR': (0x5B00, 0x00041015, 0, 0x3F), 'H2ME': (0x5B50, 0x00000100, bit(12), bit(11, 12)), 'FWSM': (0x5B54, 0, 0, 0), 'FEXTNVM11': (0x5BBC, 0x00000041, bit(13), 0), 'FFLT_DBG': (0x5F04, 0x00020003, bit(12), 0),
    'FLASH': (0xE004, 0, 0, 0), 'FLASH_ADDR': (0xE008, 0, ~0, ~0), 'FLASH_DATA': (0xE010, 0, 0, 0),
}
REGS.update({'MTA%d' % i: (0x5200 + 4 * i, 0x11111111 * (i % 16), 0, ~0) for i in range(32)})
KEPT = {'STRAP', 'FEXTNVM', 'EXTCNF_SIZE', 'LEDCTL', 'WUFC', 'H2ME'}     # a reset of the controller does not touch these

PHY = {(0, 0): 0x1140, (0, 1): 0, (0, 2): 0x0154, (0, 3): 0x00A6, (0, 4): 0x0DE1, (0, 9): 0x0200, (0, 16): 0, (0, 17): 0, (0, 18): 0x0050, (0, 22): 0x0060, (768, 25): 0x0008, (768, 26): 0x1155, (768, 30): 0, (769, 17): 0x0015, (769, 23): 0x0C00,
       (770, 17): 0x0C31, (772, 20): 0x6090, (772, 28): 0x3123, (776, 20): 0x0023, (779, 16): 0x0002}
# what the maker of the mainboard has stored: the page, then registers of it with their values
STORED = [(31, 772 << 5), (29, 0x4321), (26, 0x0077), (31, 776 << 5), (23, 0x7E01), (31, 0), (21, 0x5A5A), (31, 769 << 5), (20, 0x2C15)]
def stored():
    out = {}; page = 0
    for r, v in STORED:
        if r == 31: page = v >> 5
        else: out[page, r] = v
    return out
ALL = (10, 100, 1000)

class Chip(Machine):
    """gen 1, 2, 3: an I219; 0: a chip of its own whose queues have to be switched on"""
    def __init__(s, gen=3, firmware=True, allowed=True, asleep=False, silent='error', smbus=False, dead=False, msi=True, delivered=True, cable=ALL, duplex=True, address=0xA6A5A4A3A2A0, address_before=None, pending='', settled=True, phy=None,
                 swflag=False, d3=False, bank=0, flash='good', flaky=0, wake_ms=700, dead_registers=False, by_software=True, power_time=25, refuse=(), lose=0, network_boot=False):
        s.gen, s.firmware, s.allowed, s.silent_kind, s.delivered, s.address, s.pending, s.flash_kind, s.flaky, s.wake_ms, s.power_time, s.refuse, s.lose = gen, firmware, allowed, silent, delivered, address, pending, flash, flaky, wake_ms, power_time, set(refuse), lose
        s.id = {0: 0x1533, 1: 0x15B8, 2: 0x15BC, 3: 0x15FC}[gen]; s.dead = dead; s.todo = []; s.received = []; s.sent = []; s.gone = False; s.mute = dead_registers
        s.cfg = {0: 0x8086 | s.id << 16, 4: 0x00100006, 8: 0x02000011, 0xC: 0, 0x10: BAR, 0x2C: 0x00008086, 0x34: 0xC8, 0xC8: 0xC8230001 | (0xD0 << 8 if msi else 0), 0xCC: 3 if d3 else 0, 0xD0: 0x00800005, 0xD4: 0, 0xD8: 0, 0xDC: 0}
        if d3: s.cfg[0x10] = BAR # forgotten as soon as it wakes up
        s.names = {r[0]: n for n, r in REGS.items()}; s.groups = 32 if gen else 128; s.names.update({0x5200 + 4 * i: 'MTA31' for i in range(32, s.groups)})
        s.v = {n: r[1] for n, r in REGS.items()}; s.silence = s.rst_until = 0; s.look_first = False; s.looked = True; s.wedged = False; s.swflag = swflag; s.asked = False; s.fw_until = 0; s.master = NEVER; s.awake_at = 0
        s.quiet_at = s.asked_at = s.denied = s.smbus_at = s.linked_at = -S; s.left_ulp = False; s.early = s.denials = s.thresholds = 0; s.turns = []
        s.icr = s.ims = 0; s.last_irq = -10**9; s.raised = 0; s.missed = 0; s.mac_link = 0; s.follow_n = 0; s.neg = 0; s.phy_link = 0; s.latched = True; s.checked = True; s.sending = False; s.frozen = False; s.deaf = False; s.blind = False; s.freezes = 0; s.choked = False; s.answers = False; s.seen_by_chip = 0
        s.init_done = True; s.phy_ra = False; s.busy = False; s.page = None; s.mdic_n = 0; s.phy_ready = 0; s.lpcd = False; s.power_off = None; s.resets = s.phy_resets = s.powers = s.restarts = s.flashes = 0; s.emi = {0xB20C: 0x55, 0x8001: 6}; s.duplex = duplex
        s.phy = dict(PHY); s.written = {}; s.known = stored() if flash != 'none' else {}; s.nvm(bank); s.v['EXTCNF_SIZE'] = (len(STORED) if s.known else 0) << 16 | 0x55
        if not by_software: s.v['FEXTNVM'] &= ~(1 << 27)
        s.asleep = asleep if asleep in (False, 'ulp') else 'firmware' if firmware else 'ulp'; s.smbus = smbus
        if settled: s.phy.update({(0, 22): 0x8C60, (0, 18): 0x0450, (769, 17): 0x0005, (768, 25): 8}); s.written = dict(s.known) # as the firmware leaves it
        if phy: s.phy.update(phy)
        if smbus: s.phy[769, 23] |= 1
        if s.asleep == 'ulp': s.phy[779, 16] |= 0x0554
        s.load_address(address if address_before is None else address_before)
        if pending or network_boot: s.v.update(TDLEN=0x1000, TDBAL=0x7F003000, TDBAH=0, TDH=3, TDT=5 if pending else 3, RDLEN=0x1000, RDBAL=0x7F008000, RDBAH=0, RDH=1, RDT=9) # memory that belongs to the firmware
        if network_boot: s.v.update(RCTL=0x04008002, TCTL=0x0103F0FA); s.ims = 0x95
        s.cable = None
        super().__init__('nic', ('kernel/drivers/e1000e.c', 'kernel/drivers/i219.c', 'kernel/drivers/pci.c'), (
            ((ctypes.c_uint32, ctypes.c_uint32), s.cfg_read), ((None, ctypes.c_uint32, ctypes.c_uint32), s.cfg_write), ((None, ctypes.c_void_p, ctypes.c_uint64), lambda p, n: s.received.append(ctypes.string_at(p, n))), ((None,), s.work)))
        ctypes.c_uint64.in_dll(s.lib, 'shim_bar').value = BAR; s.lib.shim_send.argtypes = [ctypes.c_char_p, ctypes.c_uint64]; s.lib.shim_driver.restype = ctypes.c_char_p
        if cable: # the firmware has left a link, if the PHY is awake
            s.cable = set(cable); s.phy_link = 0 if s.asleep or dead or smbus else s.common(); s.latched = False
    tolerant = False # of a wrong setting for the speed
    # ---- PCI configuration
    def cfg_read(s, a):
        fn, o = a & 0xFFFF00, a & 0xFC
        if not a >> 31: s.bad('PCI address %x' % a)
        if fn == 0x1F << 11: return {0: 0x7A868086, 8: 0x06010011, 0xC: 0x00800000}.get(o, 0)
        if fn != FN or s.gone: return ~0 & 0xFFFFFFFF
        s.spend(1000); s.looked = True; s.look_first &= s.now < s.silence
        return 0x100 if o == 0xE4 and s.stuck() else s.cfg.get(o, 0)
    def cfg_write(s, a, v):
        fn, o = a & 0xFFFF00, a & 0xFC
        if fn != FN: return s.bad('something else on the PCI bus is changed: %x' % a)
        if o == 0x10: s.cfg[o] = v & ~(SIZE - 1); s.bad('the address is changed while the chip listens') if s.cfg[4] & 2 else None
        elif o == 4: s.cfg[4] = s.cfg[4] & 0xFFFF0000 | v & 0x407
        elif o == 0xCC:
            if s.cfg[o] & 3 and not v & 3: s.cfg.update({0x10: 0, 4: 0x00100000}); s.awake_at = s.now + 10 * MS
            s.cfg[o] = v & 0x103
        elif o == 0xD0: s.cfg[o] = s.cfg[o] & ~0x710000 | v & 0x710000
        elif o in s.cfg and (o in (0xC, 0x3C) or 0xD0 < o <= 0xDC): s.cfg[o] = v
        elif s.cfg.get(o, 0) != v: s.bad('configuration register %x is written' % o)
    def master_on(s): return s.cfg[4] >> 2 & 1
    def stuck(s): return bool(s.v['TDLEN']) and (bool(s.pending) or s.v['TDH'] != s.v['TDT'])
    # ---- registers
    def spend(s, ns): # an access takes its time
        end = s.now + ns
        while s.now < end: s.step(end)
    def usable(s, o, how):
        if o % 4 or o >= SIZE: s.bad('%s of register %x' % (how, o)); return False
        if s.now < s.silence: s.bad('%s of register %x, %.1f ms after the reset: the computer hangs' % (how, o, 20 - (s.silence - s.now) / MS)); return False
        if s.now < s.early: s.bad('%s of register %x too early after the reset' % (how, o))
        if s.look_first: s.bad('%s of register %x before the look at the configuration space that has to follow a reset' % (how, o)); s.look_first = False
        if s.cfg[0xCC] & 3 or not s.cfg[4] & 2 or s.cfg[0x10] != BAR or s.now < s.awake_at: s.bad('%s of register %x, but the chip does not listen there' % (how, o)); return False
        return not (s.gone or s.wedged or s.mute)
    def read(s, o):
        s.spend(600)
        if not s.usable(o, 'read'): return 0xFFFFFFFF
        s.looked = False; n = s.names.get(o)
        if n is None: s.bad('read of register %x' % o); return 0
        f = getattr(s, 'get_' + n, None); return (f() if f else s.v[n]) & 0xFFFFFFFF
    def write(s, o, v):
        s.spend(100)
        if not s.usable(o, 'write'): return
        n = s.names.get(o); old = s.v.get(n)
        if n is None: return s.bad('write to register %x' % o)
        f = getattr(s, 'set_' + n, None)
        if n in ('IMS', 'IMC', 'ICR', 'MDIC', 'FLASH'): return f(v)
        if n == 'STATUS': old = s.get_STATUS()
        if n == 'CTRL_EXT': v &= ~4
        _, _, on, off = REGS[n]
        if s.gen == 1: on |= {'TARC0': bit(29), 'IOSFPC': bit(16)}.get(n, 0); off |= {'TARC0': bit(28)}.get(n, 0)
        elif n == 'IOSFPC': on = 0
        if s.gen != 3 and n == 'FFLT_DBG': on = 0
        if not s.gen: on |= {'CTRL': bit(5), 'TXDCTL': bit(25), 'RXDCTL': bit(25)}.get(n, 0); off |= {'TARC0': 0}.get(n, 0)
        if v & ~old & ~on: s.bad('%s: %x is set, which the documents do not allow' % (n, v & ~old & ~on))
        if old & ~v & ~off: s.bad('%s: %x is cleared, which has to stay' % (n, old & ~v & ~off))
        if f: f(v, old)
        else: s.v[n] = v
    def get_CTRL(s): return s.v['CTRL'] | (s.now < s.rst_until) << 26
    def get_STATUS(s): return 0x40000000 | bool(s.mac_link and s.full) | bool(s.mac_link) << 1 | {0: 2, 10: 0, 100: 1, 1000: 2}[s.mac_link] << 6 | s.init_done << 9 | s.phy_ra << 10 | (s.now < s.master) << 19
    def set_STATUS(s, v, old): s.init_done &= v >> 9 & 1; s.phy_ra &= v >> 10 & 1
    full = property(lambda s: s.duplex)
    # ---- interrupts
    def cause(s, bits):
        was = s.icr & s.ims; s.icr |= bits
        if s.icr & s.ims and not was: s.at(max(s.now, s.last_irq + s.v['ITR'] * 256), s.interrupt)
    def interrupt(s):
        if not s.icr & s.ims or s.gone or not s.cfg[0xD0] >> 16 & 1: return
        if s.cfg[0xD4] != 0xFEE05000 or s.cfg[0xD8] or s.cfg[0xDC] != 0x47 or not s.cfg[4] >> 10 & 1: return s.bad('interrupts go to %x with %x' % (s.cfg[0xD4], s.cfg[0xDC]))
        if not s.master_on(): return s.bad('an interrupt is lost: the chip may not write to memory')
        s.last_irq = s.now; s.raised += 1
        if s.delivered: s.lib.shim_raise()
    def get_ICR(s):
        v = s.icr | bool(s.icr & s.ims) << 31
        if v >> 31 or not s.ims: s.icr = 0
        return v
    def set_ICR(s, v): s.icr &= ~v
    def set_IMC(s, v): s.ims &= ~v
    def set_IMS(s, v):
        if v & ~0xD5: s.bad('interrupts %x are switched on' % v)
        if not s.v['ITR']: s.bad('interrupts are not limited')
        s.ims |= v; now, s.icr = s.icr, 0; s.cause(now)
    # ---- reset
    def set_CTRL(s, v, old):
        if v >> 26 & 1: return s.reset(v)
        if v >> 31: s.bad('the PHY is reset without the controller')
        if v & 4 and not old & 4: s.master = s.now + 1500_000
        if not v & 4: s.master = NEVER
        off, was = v >> 16 & 3 == 1, s.power_off is not None
        if off and not was:
            if s.v['FEXTNVM3'] >> 26 & 3 != 2: s.bad('the PHY gets no time for its start')
            if s.firmware and not s.allowed: s.bad('the PHY is switched off although the firmware forbids it')
            if not s.swflag: s.bad('the PHY is switched off without the semaphore')
            s.gated('switched off')
            s.power_off = s.now; s.lpcd = False; s.phy_link = 0; s.neg += 1
        if was and not off:
            if s.now - s.power_off < 10_000: s.bad('the PHY is switched off for %d ns only' % (s.now - s.power_off))
            s.power_off = None; s.powers += 1; s.at(s.now + s.power_time * MS, s.power_back); s.phy_ready = NEVER
        s.v['CTRL'] = v; s.follow()
    def gated(s, what):
        if not s.v['EXTCNF'] >> 7 & 1: s.bad('the PHY is %s, and then the hardware configures it as well' % what)
    def power_back(s): s.lpcd = True; s.phy_ready = s.now + 28 * MS; s.asleep = False if s.asleep != 'firmware' else s.asleep; ulp = s.phy[779, 16]; s.forget(); s.phy[779, 16] = ulp; s.phy[769, 23] |= bool(ulp & 0x100)
    def forget(s): s.phy = dict(PHY); s.written = {}; s.page = None; s.emi = {0xB20C: 0x55, 0x8001: 6}; s.negotiate()
    def get_CTRL_EXT(s): return s.v['CTRL_EXT'] & ~4 | s.lpcd << 2
    def set_CTRL_EXT(s, v, old):
        if v & ~old & 0x800: s.smbus_at = s.now
        s.v['CTRL_EXT'] = v; s.follow()
    def load_address(s, a): s.v['RAL'], s.v['RAH'] = a & 0xFFFFFFFF, a >> 32 | (1 << 31 if a else 0)
    def reset(s, v):
        s.resets += 1
        if s.gen:
            if not s.looked: s.bad('the reset follows an access without a pause')
            if not v & 4: s.bad('reset while the chip may start new requests to memory')
            if s.now < s.master and s.master != NEVER: s.bad('reset while requests to memory are on their way')
            if not s.v['FEXTNVM11'] >> 13 & 1: s.bad('reset without the switch against hanging')
            if s.stuck(): s.wedged = True; s.log('MODEL: the chip hangs, there were descriptors inside')
            s.silence = s.now + 20 * MS; s.look_first = True
        if (s.v['RCTL'] | s.v['TCTL']) & 2: s.bad('reset while frames are sent or received')
        if s.ims: s.bad('reset while interrupts are switched on')
        if s.now - s.quiet_at < 10 * MS: s.bad('reset while the last frames may still be on their way to memory')
        if s.now < s.fw_until and s.now - s.denied > 100 * MS: s.bad('reset while the firmware uses the PHY')
        if s.cfg[0xD0] >> 16 & 1: s.at(s.now + 3 * MS, s.lib.shim_raise) # an interrupt from before that comes late
        if not s.gen: s.early = s.now + 3 * MS; s.rst_until = s.now + (14 * MS if s.flash_kind != 'busy' else NEVER)
        gated, slow = s.v['EXTCNF'] & 0x80, s.v['FEXTNVM7'] & 0x20; keep = {n: s.v[n] for n in KEPT}; s.v = {n: r[1] for n, r in REGS.items()}; s.v.update(keep); s.v['EXTCNF'] |= gated; s.load_address(s.address); s.swflag = s.asked = False; s.master = NEVER; s.icr = s.ims = 0; s.busy = False; s.mdic_n += 1; s.missed = 0; s.pending = ''; s.sending = False; s.frozen = s.freezes > 0; s.freezes -= 1; s.mac_link = 0; s.follow()
        if v >> 31:
            if s.firmware and not s.allowed: return s.bad('the PHY is reset although the firmware forbids it')
            s.gated('reset')
            if s.left_ulp and slow: s.bad('the PHY will be back in the slow mode after the next start of the computer')
            s.left_ulp = False; s.phy_resets += 1; s.phy_ra = True; s.phy_ready = NEVER; ulp = s.phy[779, 16]
            if s.asleep != 'firmware': s.forget(); s.phy[779, 16] = ulp & ~1 if not ulp & 0x554 else ulp
            if ulp & 0x554: s.asleep = s.asleep or 'ulp'
            s.at(s.now + 120 * MS, s.set_up)
        s.deaf_until_reset(v >> 31)
    def set_up(s): s.init_done = True; s.phy_ready = s.now + 8 * MS
    def deaf_until_reset(s, phy_too):
        s.choked = False
        if phy_too: s.deaf = s.blind = False
    # ---- the firmware and the semaphore
    def get_FWSM(s): return s.firmware << 15 | (s.allowed and 1) << 6 | (s.asleep == 'firmware') << 10 | 0x0000000C
    def set_H2ME(s, v, old):
        s.v['H2ME'] = v
        if not s.firmware: s.bad('a message to firmware that does not exist')
        if v >> 12 & 1 and not v >> 11 & 1 and s.asleep == 'firmware' and s.wake_ms: s.at(s.now + s.wake_ms * MS, s.woken)
    def woken(s): s.asleep = False; s.phy[769, 23] |= s.smbus; s.negotiate()
    def firmware_takes(s, ms): s.fw_until = s.now + ms * MS; s.at(s.fw_until, s.firmware_gives)
    def firmware_gives(s): s.swflag |= s.asked; s.asked = False
    def get_EXTCNF(s): return s.v['EXTCNF'] & ~0x20 | s.swflag << 5
    def set_EXTCNF(s, v, old):
        s.v['EXTCNF'] = v & ~0x20
        if not v >> 5 & 1:
            if s.asked and s.now - s.asked_at > 900 * MS: s.denied = s.now; s.denials += 1
            s.swflag = s.asked = False
        elif s.swflag: pass
        elif s.now < s.fw_until: s.asked = True; s.asked_at = s.now
        else: s.swflag = True
    # ---- PHY
    def set_MDIC(s, v):
        op, phy, reg, data = v >> 26 & 3, v >> 21 & 31, v >> 16 & 31, v & 0xFFFF
        if s.now < s.fw_until: s.bad('the PHY is used while the firmware uses it')
        elif not s.swflag: s.bad('the PHY is used without the semaphore')
        if s.busy: s.bad('a new command for the PHY before the last one has ended')
        if s.now - s.smbus_at < 50 * MS: s.bad('the PHY is used too early after the change to SMBus')
        if s.gen == 1 and s.mac_link and s.now - s.linked_at < 50 * MS: s.bad('the PHY is used too early after the link has come up')
        if v >> 28 or op not in (1, 2) or phy not in (1, 2) or (op == 2 and data): s.bad('command %x for the PHY' % v)
        s.busy = True; s.v['MDIC'] = v; s.mdic_n += 1; mac_slow = s.v['CTRL_EXT'] >> 11 & 1
        if s.now < s.phy_ready: s.bad('the PHY is used %s' % ('before it has started' if s.phy_ready != NEVER else 'while it is starting'))
        if s.dead or s.asleep or s.power_off is not None or mac_slow != s.phy[769, 23] & 1 or s.now < s.phy_ready:
            if s.silent_kind == 'never': s.at(s.now + 98 * MS, s.answer, s.mdic_n, None, False)
            else: s.at(s.now + 64_000, s.answer, s.mdic_n, 0xFFFF, s.silent_kind == 'error')
            return
        if s.flaky and s.mdic_n % s.flaky == 0: s.at(s.now + 64_000, s.answer, s.mdic_n, 0x1234, True); return
        slow = s.phy[769, 23] & 1; data = s.phy_do(op, phy, reg, data); s.at(s.now + (500_000 if slow else 64_000), s.answer, s.mdic_n, data & 0xFFFF, data < 0 or slow != s.phy[769, 23] & 1)
    def answer(s, n, data, error):
        if n != s.mdic_n: return
        s.busy = False
        if data is not None: s.v['MDIC'] = s.v['MDIC'] & 0x0FFF0000 | data | 1 << 28 | bool(error) << 30
    def phy_do(s, op, phy, reg, data):
        if reg == 31:
            if phy != 1 or op != 1: s.bad('the page of the PHY is selected at address %d' % phy)
            s.page = data >> 5
            if data & 31: s.bad('page %x is selected' % data)
            return data
        if phy == 1 and reg < 16: s.bad('register %d of the PHY at address 1' % reg)
        page = 0 if reg < 16 else s.page if phy == 1 else 0
        if reg > 15 and s.page is None: s.bad('register %d of the PHY without a page' % reg); return 0
        if phy == 2 and reg > 15 and s.page: s.bad('page %d is selected for register %d of page 0' % (s.page, reg))
        if phy == 1: page = page or 768
        k = page, reg
        if k not in s.phy and k not in s.known: s.bad('register %d.%d of the PHY' % k); return 0
        if k in s.refuse: return -1
        if op == 2:
            if k == (0, 1): v = 0x7949 | (0x24 if s.phy_link and not s.latched else 0); s.latched = not s.phy_link; return v
            if k == (0, 17): return s.emi.get(s.phy[0, 16], 0)
            return s.phy.get(k, s.known.get(k, 0))
        old = s.phy.get(k, 0)
        if k == (769, 23) and old & ~data & 1 and s.lose: s.lose -= 1; return -1
        if k in s.known and k not in PHY:
            if data != s.known[k]: s.bad('register %d.%d of the PHY gets %x instead of the stored %x' % (*k, data, s.known[k]))
            s.written[k] = data; return data
        # which bits may be changed: set, cleared
        on, off = {(0, 0): (0x1200, 0x4C00), (0, 4): (0x1E1, 0), (0, 9): (0x200, 0x1100), (0, 16): (0xFFFF, 0xFFFF), (0, 17): (0xFFFF, 0xFFFF), (0, 18): (0x400, 0x200), (0, 22): (0x8C00, 0), (768, 25): (0x400, 0x44), (768, 26): (0x13FF, 0x117F), (768, 30): (0xFFFF, 0xFFFF),
                   (769, 17): (0, 0x10), (769, 23): (0, 1), (770, 17): (0x4200, 0), (772, 20): (0, 0x6000), (772, 28): (0x7FF, 0x7FF), (776, 20): (0xFFFF, 0xFFFF), (779, 16): (1, 0x1D74)}.get(k, (0, 0))
        if data & ~old & ~on or old & ~data & ~off: s.bad('register %d.%d of the PHY is changed from %x to %x' % (*k, old, data))
        if k == (0, 16) and data != 0xB20C: s.bad('EMI register %x' % data)
        if k == (0, 17): s.emi[s.phy[0, 16]] = data
        again = k == (0, 0) and data & 0x200 or k == (768, 25) and data & 0x400; s.phy[k] = data & ~(0x200 if k == (0, 0) else 0x400 if k == (768, 25) else 0)
        if k == (779, 16) and data & 1 and not data & 0x1D74:
            s.asleep = False; s.left_ulp = True
            if not s.phy[770, 17] & 0x4000: s.bad('the PHY leaves its sleep without its saving states')
            if s.phy[769, 23] & 1: s.bad('the PHY leaves its sleep while it is in the slow mode')
        if again: s.restarts += 1; s.negotiate()
        elif k == (0, 0) and (data ^ old) & 0x4C00: s.negotiate()
        s.follow(); return data
    # ---- the link
    def common(s):
        """The speed that both ends agree on."""
        c, a, g, oem = s.phy[0, 0], s.phy[0, 4], s.phy[0, 9], s.phy[768, 25]
        if not s.cable or s.dead or s.asleep or c & 0x4800 or not c & 0x1000: return 0
        both = {sp for sp, on in ((10, a & 0x40), (100, a & 0x100), (1000, g & 0x200 and not oem & 0x40)) if on} & s.cable
        if s.written != s.known and s.v['FEXTNVM'] >> 27 & 1: both &= {10}
        return (min if oem & 4 else max)(both) if both else 0
    def negotiate(s):
        s.neg += 1; s.phy_link = 0; s.latched = True; s.follow(); sp = s.common()
        if sp: s.at(s.now + {1000: 2600, 100: 1700, 10: 1500}[sp] * MS, s.agreed, s.neg)
    def agreed(s, n):
        if n != s.neg: return
        s.phy_link = s.common(); s.follow()
    def follow(s): # the controller sees what the PHY sees a little later
        up = s.phy_link and s.v['CTRL'] & 0x40 and not s.phy[0, 0] & 0x400 and not s.phy[769, 23] & 1 and not s.v['CTRL_EXT'] >> 11 & 1 and not s.blind; s.follow_n += 1; s.at(s.now + 30 * MS, s.followed, s.follow_n, s.phy_link if up else 0)
    def followed(s, n, link):
        if n == s.follow_n and link != s.mac_link: s.mac_link = link; s.linked_at = s.now; s.checked = False; s.cause(4); s.at(s.now, s.send)
    def plug(s, *speeds, full=True): s.cable = set(speeds or ALL); s.duplex = full; s.negotiate()
    def unplug(s): s.cable = None; s.negotiate()
    # ---- the flash memory with the settings
    def nvm(s, bank):
        half = 32768; s.nvm_data = bytearray(b'\xFF' * 65536); base = bank * half; at = 0x30 * 4
        for b in (0, 1): s.nvm_data[b * half + 0x27] = 0x9B if b == bank and s.flash_kind != 'invalid' else 0x5B
        for i, (r, v) in enumerate(STORED): struct.pack_into('<HH', s.nvm_data, base + at + 4 * i, v, r)
        s.f_state = 0 if s.flash_kind == 'locked' else 1 << 14; s.f_until = NEVER if s.flash_kind == 'busy' else 0
    def get_FLASH(s): return s.f_state | (s.now < s.f_until) << 5
    def set_FLASH(s, v):
        if s.now < s.f_until: return s.bad('the flash memory is used while it is busy')
        s.f_state &= ~(v & 7); cmd = v >> 16
        if cmd & ~0x301: s.bad('command %x for the flash memory' % cmd)
        if cmd & 1:
            a = s.v['FLASH_ADDR']; s.flashes += 1
            if cmd != 0x301 or a % 4 or a + 4 > len(s.nvm_data): s.bad('the flash memory is read at %x with %x' % (a, cmd))
            if s.f_state & 7: s.bad('the flash memory is read before the last result has been cleared')
            if s.flash_kind == 'stuck': s.f_until = NEVER; return
            wrong = s.flash_kind == 'flaky' and s.flashes % 3 == 1; s.f_until = s.now + (3 * MS if s.flash_kind == 'slow' else 120_000); s.v['FLASH_DATA'] = 0xDEADBEEF if wrong else struct.unpack_from('<I', s.nvm_data, a % len(s.nvm_data))[0]; s.at(s.f_until, s.flash_done, 3 if wrong else 1)
    def flash_done(s, bits): s.f_state |= bits
    # ---- frames
    def set_PBA(s, v, old): s.v['PBA'] = 0x000E0000 & 0 | v; s.bad('%d KB for frames that arrive' % v) if v != 26 else None
    def get_MPC(s): v, s.missed = s.missed, 0; return v
    def set_TDT(s, v, old):
        if v >= max(s.v['TDLEN'] // 16, 1): s.bad('TDT is %d' % v)
        if s.frozen and v != old and s.rb(s.at_tx(old) + 11, 1, 'transmit ring') == b'\2': s.piece(s.at_tx(old)); s.v['TDH'] = v # what is stuck is driven out
        elif v == s.v['TDH'] != old and s.v['TCTL'] & 2: s.bad('the transmit ring is filled to the last place: for the chip it is empty')
        s.v['TDT'] = v; s.at(s.now + 500, s.send)
    def set_RDT(s, v, old):
        n = s.v['RDLEN'] // 16
        if v >= max(n, 1): return s.bad('RDT is %d' % v)
        i = old if s.v['RCTL'] & 2 else v
        while i != v:
            if s.rb(s.at_rx(i) + 12, 1, 'receive ring')[0]: s.bad('descriptor %d is given back with its old state' % i); break
            i = (i + 1) % n
        if v and not s.v['RCTL'] & 2 or v and not s.gen and not s.v['RXDCTL'] >> 25 & 1: s.bad('buffers are given before the receiver runs')
        s.v['RDT'] = v
    def at_rx(s, i): return (s.v['RDBAL'] | s.v['RDBAH'] << 32) + i * 16
    def at_tx(s, i): return (s.v['TDBAL'] | s.v['TDBAH'] << 32) + i * 16
    def set_RCTL(s, v, old):
        if v & 2 and not old & 2:
            if s.v['RDBAL'] % 128 or s.v['RDLEN'] % 128 or not 128 <= s.v['RDLEN'] <= 1 << 16: s.bad('receive ring at %x, %d bytes' % (s.v['RDBAL'], s.v['RDLEN']))
            if s.own(s.at_rx(0), s.v['RDLEN'], 'receive ring'):
                i = s.v['RDH']
                while i != s.v['RDT']: s.own(s.r64(s.at_rx(i)), 2048, 'buffer for a frame'); i = (i + 1) % (s.v['RDLEN'] // 16)
            if s.pending == 'rx':
                if s.v['RXDCTL'] & 0x1003FFF == 1 << 24 | 0x11F and s.now - s.quiet_at > 100_000: s.at(s.now + 100_000, s.receiver_emptied)
            elif not s.pending: s.settings()
        if old & ~v & 2: s.quiet_at = s.now
        s.v['RCTL'] = v
    def receiver_emptied(s):
        if s.v['RCTL'] & 2: s.pending = ''
    def set_TCTL(s, v, old):
        if v & ~old & 2: s.own(s.at_tx(0), s.v['TDLEN'], 'transmit ring')
        if old & ~v & 2: s.quiet_at = s.now
        if v & 2 and (s.v['TDBAL'] % 128 or s.v['TDLEN'] % 128 or not 128 <= s.v['TDLEN'] <= 1 << 16): s.bad('transmit ring at %x, %d bytes' % (s.v['TDBAL'], s.v['TDLEN']))
        s.v['TCTL'] = v; s.at(s.now, s.send)
    def settings(s):
        """What has to be right before the first frame."""
        v = s.v; want = {'RXCSUM': (~0, 0), 'RDTR': (~0, 0), 'RADV': (~0, 0)}; want.update({'MTA%d' % i: (~0, 0) for i in range(32)})
        if s.gen: want.update({'CTRL_EXT': (bit(11, 17, 20, 22, 27, 28), bit(17, 20, 22, 28)), 'TXDCTL': (0x17F003F, 0x141001F), 'TXDCTL1': (0x17F003F, 0x141001F), 'TARC0': (bit(23, 24, 26, 27) | 3 << 28, bit(23, 24, 26, 27) | (2 if s.gen == 1 else 3) << 28), 'TARC1': (bit(24, 26, 28, 30),) * 2, 'RFCTL': (0x80C0, 0xC0), 'PBECCSTS': (1 << 16,) * 2, 'CTRL': (1 << 19,) * 2,
                                  'GCR': (0x3F, 0), 'WUFC': (~0, 0), 'PBA': (~0, 26), 'KABGTXD': (5 << 16,) * 2, 'FFLT_DBG': (1 << 12, (s.gen == 3) << 12), 'IOSFPC': (1 << 16, (s.gen == 1) << 16)})
        for n, (mask, value) in want.items():
            if v[n] & mask != value: s.bad('%s is %x when the receiver starts' % (n, v[n]))
        if not s.master_on(): s.bad('the receiver starts, but the chip may not write to memory')
    def timing(s):
        """What has to be right for the speed before the first frame is sent."""
        if s.checked: return
        s.checked = True
        if not s.gen: return s.v['TIPG'] == 0x602008 or s.bad('the gap between frames is %x' % s.v['TIPG'])
        sp, slow = s.mac_link, s.mac_link == 10 and not s.full; p = s.phy; want = 0xFF if slow else 0xC if s.full and sp < 1000 else 8
        for what, got, right in (('gap between frames', s.v['TIPG'], 0x602000 | want), ('beacon', s.v['FEXTNVM4'] & 7, 7), ('receiver of the PHY', s.emi[0xB20C], int(not slow)), ('clock of the PHY', p[772, 28], 0x3000 | (0xFA if sp == 1000 else 0x3E8)), ('saving between frames', p[772, 20], 0x0090),
                                 ('clock request', p[770, 17] & 0x200, 0x200 if sp == 1000 else p[770, 17] & 0x200), ('distance of the pointers', p[776, 20] if sp < 1000 else (p[776, 20] >> 2 & 0x3FF) >= 0x18, 0xC023 if sp < 1000 else True)):
            if got != right and not s.tolerant: s.bad('%d Mbit/s: the %s is %x, not %x' % (sp, what, got, right))
    def send(s):
        v = s.v
        if s.sending or s.frozen or not v['TCTL'] & 2 or v['TDH'] == v['TDT'] or not v['TDLEN'] or s.gone or (not s.gen and not v['TXDCTL'] >> 25 & 1): return
        if not s.master_on(): return s.bad('frames cannot be fetched: the chip may not read memory')
        a = s.at_tx(v['TDH']); addr, n, cso, cmd, st, css, sp = struct.unpack('<QHBBBBH', s.rb(a, 16, 'transmit ring'))
        if cmd == 2: # the piece of a frame that drives out what is stuck
            s.piece(a); s.sending = True; return s.at(s.now + 200_000, s.driven_out, s.resets)
        if not s.mac_link: return
        s.timing()
        if cmd != 0xB or cso or css or sp or st: s.bad('transmit descriptor %d: %x %x %x %x %x' % (v['TDH'], cmd, st, cso, css, sp))
        if not 60 <= n <= 1514: s.bad('a frame of %d bytes is sent' % n)
        s.sending = True; s.at(s.now + 700 + (n + 24) * 8000 // s.mac_link, s.is_sent, s.rb(addr, n, 'a frame to send'), a, s.resets)
    def piece(s, a):
        addr, *rest = struct.unpack('<QHBBBBH', s.rb(a, 16, 'transmit ring'))
        if not s.own(addr, 512, 'the piece of a frame') or rest != [512, 0, 2, 0, 0, 0]: s.bad('a piece of a frame: %s' % rest)
    def driven_out(s, r):
        if r == s.resets: s.sending = False; s.v['TDH'] = s.v['TDT']; s.pending = '' if s.pending != 'rx' else 'rx'
    def is_sent(s, data, a, r):
        if r != s.resets or not s.sending: return
        s.sending = False; s.sent.append((s.now, data)); s.at(s.now + MS, s.arrive, s.me() + data[:6] + data[12:]) if s.answers else None; s.wb(a + 12, b'\1', 'transmit ring'); s.v['TDH'] = (s.v['TDH'] + 1) % (s.v['TDLEN'] // 16); s.send()
    def me(s): return s.v['RAL'].to_bytes(4, 'little') + (s.v['RAH'] & 0xFFFF).to_bytes(2, 'little') if s.v['RAH'] >> 31 else b''
    def set_RXDCTL(s, v, old): s.thresholds += s.gen > 0; s.set_queue('RXDCTL', v, old)
    def set_TXDCTL(s, v, old): s.set_queue('TXDCTL', v, old)
    def set_queue(s, name, v, old): # it takes a while until it runs
        s.v[name] = v if s.gen else v & ~(1 << 25) | old & 1 << 25
        if not s.gen and v & ~old & 1 << 25: s.at(s.now + 30_000, s.queue_runs, name, s.resets)
    def queue_runs(s, name, r):
        if r == s.resets: s.v[name] |= 1 << 25; s.send()
    def arrive(s, data, errors=0, parts=0, cut=99):
        """A frame comes over the cable. parts: a chip that does not throw away what is too long, but spreads it over buffers"""
        v = s.v
        if not s.mac_link or not v['RCTL'] & 2 or s.gone or s.deaf or (not s.gen and not v['RXDCTL'] >> 25 & 1): return
        me = s.me(); h = (data[4] >> 4 | data[5] << 4) & 0xFFF
        if not (data[:6] == me or data[:6] == b'\xFF' * 6 and v['RCTL'] >> 15 & 1 or data[0] & 1 and data[:6] != b'\xFF' * 6 and v['MTA%d' % (h >> 5 & 31)] >> (h & 31) & 1): return
        s.seen_by_chip += 1; n = v['RDLEN'] // 16
        for i, chunk in enumerate([data[k:k + 2048] for k in range(0, len(data), 2048)] [:cut] if parts else [data[:2048]]):
            if v['RDH'] == v['RDT'] or s.choked: s.missed += 1; s.cause(0x40); return
            if not s.master_on(): return s.bad('a frame is lost: the chip may not write to memory')
            d = s.at_rx(v['RDH']); end = (i + 1) * 2048 >= len(data) or not parts; tail = 0 if v['RCTL'] >> 26 & 1 else 4
            s.wb(s.r64(d, 'receive ring'), chunk, 'buffer for a frame'); s.wb(d + 8, struct.pack('<HHBBH', len(chunk) + tail, 0x1234, 1 | end << 1, errors if end else 0, 0), 'receive ring')
            v['RDH'] = (v['RDH'] + 1) % n; s.cause(0x80 | 0x10 * ((v['RDT'] - v['RDH']) % n < n // 2))
    # ---- what the scenes ask for
    def finish(s, scene):
        eq('it hears every interrupt', s.said('no interrupts arrive'), scene.startswith('interrupts')); busy = s.number('shim_longest', kind=ctypes.c_uint64) / MS
        ok('it does not keep the processor to itself', busy < 15, '%.1f ms' % busy)
    def state(s):
        o = (ctypes.c_uint64 * 8)(); mac = (ctypes.c_ubyte * 6)(); s.lib.shim_state(o, mac); return dict(zip(('known', 'up', 'speed', 'full', 'rx', 'dropped', 'tx', 'tx_bytes'), o), mac=bytes(mac))
    def link(s): x = s.state(); return x['speed'] * (1 if x['full'] else -1) if x['up'] else 0
    def out(s, data): return s.lib.shim_send(data, len(data))
    def net(s, f, *a): s.todo.append((f, a)); s.lib.shim_wake() # the network thread does it as soon as it has its turn
    def work(s):
        s.turns.append(s.now); now, s.todo = s.todo, []
        for f, a in now: f(*a)
    def pump(s, frames, tries=200):
        while frames:
            if s.out(frames[0]) == 1: frames.pop(0)
            elif tries: return s.at(s.now + 4 * MS, s.net, s.pump, frames, tries - 1)
            else: return
