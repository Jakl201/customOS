"""A strict model of an xHCI controller with USB devices, made to find mistakes that virtual machines forgive.

It follows the xHCI 1.2 and USB 2.0 specifications and writes down everything the driver should not have done: wrong or
reserved bits, commands in the wrong state, too little time after a reset, memory that is not its own, and so on."""
from machine import *

CAPLEN, RT, DB, EXT = 0x80, 0x2000, 0x3000, 0x8000
FULL, LOW, HIGH, SUPER = 1, 2, 3, 4
OK, BABBLE, NOANSWER, TRB_ERROR, STALL, SHORT, NOT_ENABLED, STATE, RING_STOPPED, ABORTED, STOPPED = 1, 3, 4, 5, 6, 13, 12, 19, 24, 25, 26

# ---------------------------------------------------------------- devices
class Dev:
    """A device with descriptors; `quirks` make it behave like the less well made ones."""
    def __init__(s, name, speed, device, config, reports=None, hub=0, tt=0, mps0=None, **quirks):
        s.name, s.speed, s.config, s.reports, s.q = name, speed, config, reports or {}, quirks; s.mps0 = mps0 or {HIGH: 64, SUPER: 512}.get(speed, 8)
        s.device = struct.pack('<BBHBBBBHHHBBBB', 18, 1, {HIGH: 0x200, SUPER: 0x300}.get(speed, 0x110), device[0], 0, device[3] if len(device) > 3 else 0, 9 if speed == SUPER else s.mps0, device[1], device[2], 0x100, 0, 0, 3 if quirks.get('serial') else 0, 1)
        s.state = 'powered'; s.addr = 0; s.ready = 0; s.eps = {}; s.leds = None; s.protocol = {}; s.idle = {}; s.asked = False; s.resets = 0; s.where = None
        s.ports = {p: Port() for p in range(1, hub + 1)}; s.ttt = tt; s.depth = None
        for p in s.ports.values(): p.speed = speed
        i = 0
        while i < len(config):
            if config[i + 1] == 4: iface = config[i + 2]; alt = config[i + 3]
            if config[i + 1] == 5 and not alt: s.eps[config[i + 2]] = Ep(iface, struct.unpack_from('<H', config, i + 4)[0], config[i + 6], config[i + 3] & 3); last = s.eps[config[i + 2]]
            if config[i + 1] == 0x30: last.burst = config[i + 2]
            i += config[i]
    def reset(s, now): s.state = 'default'; s.addr = 0; s.ready = now + 10 * MS; s.resets += 1; [e.clear() for e in s.eps.values()]; [p.off() for p in s.ports.values()]
class Ep:
    def __init__(s, iface, mps, interval, kind): s.iface, s.mps, s.interval, s.kind, s.burst = iface, mps, interval, kind, 0; s.clear()
    def clear(s): s.toggle = 0; s.queue = []; s.errors = 0; s.halted = False
class Port:
    """A port of a hub."""
    def __init__(s): s.dev = None; s.off()
    speed = HIGH
    def off(s): s.power = s.conn = s.enable = s.reset = False; s.change = 0
    def status(s):
        if s.speed == SUPER: return s.conn | s.enable << 1 | s.reset << 4 | (0 if s.conn else 5) << 5 | s.power << 9
        return s.conn | s.enable << 1 | s.reset << 4 | s.power << 8 | (s.conn and s.dev.speed == LOW) << 9 | (s.conn and s.dev.speed == HIGH) << 10

def config(*ifaces, value=1):
    """ifaces: (class, sub, proto, report descriptor or None, [(address, kind, mps, interval)...]) with optional alternate setting number at the end"""
    b = b''; n = -1; reps = {}
    for f in ifaces:
        alt = f[5] if len(f) > 5 else 0; n += not alt; b += struct.pack('<9B', 9, 4, n, alt, len(f[4]), f[0], f[1], f[2], 0)
        if f[3] is not None: b += struct.pack('<BBHBBBH', 9, 0x21, 0x111, 0, 1, 0x22, len(f[3])); reps[n] = f[3]
        for a, k, m, i, *burst in f[4]:
            b += struct.pack('<BBBBHB', 7, 5, a, k, m, i)
            if burst: b += struct.pack('<BBBBH', 6, 0x30, burst[0], 0, 0) # only at USB 3
    return struct.pack('<BBHBBBBB', 9, 2, 9 + len(b), n + 1, value, 0, 0xA0, 50) + b, reps

KEYBOARD = bytes.fromhex('05010906a101050719e029e71500250175019508810275089501810105081901290375019503910275059501910105071900 2aff00 150026ff00 750895068100c0')
MOUSE = bytes.fromhex('05010902a1010901a100050919012905150025019505750181029501750381010501 0930 0931 160180 26ff7f 7510 9502 8106 0938 1581 257f 7508 9501 8106 050c 0a3802 9501 8106 c0c0')
MOUSE_ID = bytes.fromhex('05010902a1018501 0901a100 0509190129051500250195057501810295017503810105010930093116018026ff7f751095028106 09381581257f750895018106 050c0a380295018106 c0c0')
VENDOR = bytes.fromhex('0600ff0901a101 0902 1500 26ff00 7508 9540 8102 0903 9540 9102 c0')
PACKED = bytes.fromhex('05010902a1010901a10005091901290315002501950375018102 0501 0938 9501 7505 8103 0501 0930 0931 1601f8 26ff07 750c 9502 8106 0938 1581 257f 7508 9501 8106 c0c0') # two axes of 12 bits
NKRO = bytes.fromhex('05010906a1018501 0507 19e0 29e7 1500 2501 7501 9508 8102 1904 2977 9574 8102 9504 8103 c0 050c0901a1018502 1500 26ff03 1900 2aff03 7510 9501 8100 c0 0501 0980 a101 8503 1981 2983 2501 7501 9503 8102 9505 8101 c0')
PAD = bytes.fromhex('05010905a101 0930 0931 1500 26ff00 7508 9502 8102 0509 1901 2908 2501 7501 9508 8102 c0') # a game controller: not a mouse although it has axes and buttons
TABLET = bytes.fromhex('05010902a1010901a1000509190129031500250195037501810295017505810105010930093115 0026ff7f 35004 6ff7f 7510 9502 8102 05010938 1581 257f 3500 4500 7508 9501 8106 c0c0'.replace(' ', ''))

def keyboard(name='keyboard', speed=LOW, vid=0x1001, rep=KEYBOARD, **q): return Dev(name, speed, (0, vid, 1), *config((3, 1, 1, rep, [(0x81, 3, 8, 10)])), **q)
def mouse(name='mouse', speed=LOW, vid=0x1002, rep=MOUSE, mps=7, **q): return Dev(name, speed, (0, vid, 2), *config((3, 1, 2, rep, [(0x81, 3, mps, 10)])), **q)
def gaming_mouse(**q): return Dev('gaming mouse', FULL, (0, 0x1003, 3), *config((3, 1, 0, VENDOR, [(0x81, 3, 64, 4)]), (3, 0, 0, VENDOR, [(0x82, 3, 64, 4), (0x02, 3, 64, 4)]), (3, 0, 0, MOUSE_ID, [(0x85, 3, 64, 4)])), mps0=64, **q)
def radio(**q): return Dev('radio', FULL, (0xE0, 0x1004, 4), *config((0xE0, 1, 1, None, [(0x81, 3, 16, 1), (0x02, 2, 64, 1), (0x82, 2, 64, 1)]), (0xE0, 1, 1, None, [(0x03, 1, 0, 1), (0x83, 1, 0, 1)]), (0xE0, 1, 1, None, [(0x03, 1, 9, 1), (0x83, 1, 9, 1)], 1)), mps0=64, **q)
def hub(n=4, speed=HIGH, multi=True, **q):
    f = [(9, 0, 1 if multi and speed == HIGH else 0, None, [(0x81, 3, 1, 12 if speed == HIGH else 255)])] + ([(9, 0, 2, None, [(0x81, 3, 1, 12)], 1)] if multi and speed == HIGH else [])
    return Dev('hub', speed, (9, 0x1005, 5, 2 if multi and speed == HIGH else 0), config(*f)[0], hub=n, tt=1 if speed == HIGH else 0, mps0=64, **q)

def hub3(n=4, **q): return Dev('fast hub', SUPER, (9, 0x1006, 6, 3), config((9, 0, 0, None, [(0x81, 3, 2, 8, 0)]))[0], hub=n, **q)

class Lun:
    def __init__(s, size=4 << 20, block=512, removable=True, ro=False, seed=1):
        import random
        s.data = bytearray(random.Random(seed).randbytes(size)); s.block, s.removable, s.ro, s.there, s.sense, s.stopped, s.soon = block, removable, ro, True, (6, 0x29, 0), False, 0; s.wrote = 0; s.synced = 0
class Disk(Dev):
    """A stick, drive or card reader: SCSI in the wrapping of the bulk-only transport 1.0. script: number of the command -> what goes wrong with it"""
    def __init__(s, name='stick', speed=SUPER, luns=None, vid=0x1009, script=None, **q):
        m = {SUPER: 1024, HIGH: 512, FULL: 64}[speed]; more = (q.get('burst', 15),) if speed == SUPER else (); s.luns = luns or [Lun()]; s.script = script or {}; s.count = 0; s.ops = []
        super().__init__(name, speed, (0, vid, 9), *config((8, 6, 0x50, None, [(0x81, 2, m, 0, *more), (0x02, 2, m, 0, *more)])), mps0=None if speed != FULL else 64, serial=q.pop('serial', 'ABC123'), **q); s.idle_state()
    def idle_state(s): s.stage = 'cbw'; s.hang = False; s.locked = False
    def reset(s, now): super().reset(now); s.idle_state(); [setattr(l, 'sense', (6, 0x29, 0)) for l in s.luns]
    def fail(s, l, *sense): l.sense = sense; return None
    def scsi(s, m, l, c, n): # -> bytes for the computer, a number of bytes that are expected, or None: it is refused
        op = c[0]
        if op == 0x03: k, a, q = l.sense or (0, 0, 0); l.sense = None; return (bytes([0x70, 0, k, 0, 0, 0, 0, 10, 0, 0, 0, 0, a, q]) + bytes(4))[:c[4]]
        if op == 0x12: return (bytes([0, 0x80 * l.removable, 4, 2, 31, 0, 0, 0]) + b'ACME    ' + b'Model Stick     ' + b'1.00')[:c[4]]
        if l.sense and l.sense[0] == 6: return None # it wants to say something first
        if op == 0x1E: return b''
        if op == 0x1B:
            if c[4] & 1: l.stopped = False
            else: l.stopped = True; l.wrote and l.synced != l.wrote and not s.q.get('no_sync') and m.bad('%s is stopped before everything is written' % s.name)
            return b''
        if not l.there: return s.fail(l, 2, 0x3A, 0)
        if m.now < l.soon: return s.fail(l, 2, 4, 1)
        if l.stopped: return s.fail(l, 2, 4, 2)
        blocks = len(l.data) // l.block
        if op == 0x00: return b''
        if op == 0x25: return struct.pack('>II', min(s.q.get('blocks', blocks) - 1, 0xFFFFFFFF), l.block)
        if op == 0x9E and c[1] == 16: return struct.pack('>QI20x', s.q.get('blocks', blocks) - 1, l.block)[:c[13]]
        if op == 0x1A: return s.fail(l, 5, 0x24, 0) if s.q.get('no_mode') else bytes([3, 0, 0x80 * l.ro, 0])
        if op == 0x35: l.synced = l.wrote; return s.fail(l, 5, 0x20, 0) if s.q.get('no_sync') else b''
        if op in (0x28, 0x2A, 0x88, 0x8A):
            at, k = struct.unpack('>IBH', c[2:9]) [::2] if op < 0x80 else struct.unpack('>QI', c[2:14])
            if at >= 1 << 32: at -= s.q.get('blocks', blocks) - blocks # only the end of such a large drive exists
            if at + k > blocks or not k or k * l.block != n: m.bad('%s: %d blocks from %d on, for %d bytes' % (s.name, k, at, n)); return s.fail(l, 5, 0x21, 0)
            if at <= s.q.get('bad', -1) < at + k: return s.fail(l, 3, 0x11, 0)
            s.at = at * l.block
            if op & 2:
                if l.ro: return s.fail(l, 7, 0x27, 0)
                l.wrote += 1; return n
            return bytes(l.data[s.at:s.at + n])
        return s.fail(l, 5, 0x20, 0)
    def bulk_out(s, m, d): # OK, STALL, or None: not now
        if s.hang: return None
        if s.stage == 'cbw':
            if len(d) != 31 or d[:4] != b'USBC' or d[13] >= len(s.luns) or d[12] & 0x7F or not 0 < d[14] <= 16 or any(d[15 + d[14]:]): m.bad('%s: not a proper command: %s' % (s.name, d.hex())); s.locked = True; return STALL
            s.tag, s.want, s.into, l = d[4:8], struct.unpack_from('<I', d, 8)[0], d[12] >> 7, s.luns[d[13]]; c = d[15:15 + d[14]]; s.count += 1; s.trouble = s.script.get(s.count) or s.script.get('%02x' % c[0]); s.ops.append(c[0])
            if '%02x' % c[0] in s.script and s.script.pop('%02x' % c[0]) and 0: pass
            if s.trouble == 'dead': return NOANSWER
            if s.trouble == 'hang': s.hang = True; return OK
            s.lun = l; a = s.scsi(m, l, c, s.want); s.status = a is None; s.send = b''; s.left = s.want; s.stage = 'csw'
            if isinstance(a, bytes): s.send = a[:s.want]; s.stage = 'in' if s.want else 'csw'
            elif a is None: s.stage = ('in' if s.into else 'out') if s.want else 'csw'
            else: s.stage = 'out'; s.got = b''
            if s.want and isinstance(a, bytes) and not s.into: m.bad('%s: data in the wrong direction for %02x' % (s.name, c[0]))
            return OK
        if s.stage != 'out': m.bad('%s: data that nobody expects' % s.name); s.locked = True; return STALL
        if s.status or s.trouble == 'stall': s.status = 1; s.lun.sense = s.lun.sense or (0xB, 0, 0); s.stage = 'csw'; return STALL
        s.lun.data[s.at:s.at + len(d)] = d; s.left -= len(d); s.stage = 'csw' if not s.left else 'out'; return OK
    def bulk_in(s, m, n): # bytes, STALL or None
        if s.hang: return None
        if s.stage == 'in':
            s.stage = 'csw'
            if s.trouble == 'stall': s.status = 1; s.lun.sense = (0xB, 0, 0); return STALL
            if s.status: return STALL if s.q.get('stalls', True) else b''
            s.left -= len(s.send); return s.send
        if s.stage != 'csw': return None
        if s.trouble == 'stall csw': s.trouble = None; return STALL
        s.stage = 'cbw'; tag = bytes(4) if s.trouble == 'tag' else s.tag; r = b'USBS' + tag + struct.pack('<IB', s.left, 2 if s.trouble == 'phase' else s.status)
        if s.trouble in ('tag', 'phase', 'short'): s.locked = True
        return r[:7] if s.trouble == 'short' else r

class Unit:
    """DMA remapping hardware: section 11.4.4 of the VT-d specification."""
    def __init__(s, m, status, regions=0, stuck=0): s.m, s.status, s.regions, s.stuck, s.writes = m, status, regions, stuck, 0
    def read(s, o): return {0x1C: s.status, 0x64: s.regions}[o]
    def write(s, o, v):
        s.writes += 1
        if o == 0x64: s.m.bad('protected memory: %x' % v) if v else s.m.at(s.m.now + 5000, setattr, s, 'regions', 0); return
        diff = v ^ s.status & 0x96FFFFFF
        if o != 0x18 or diff not in (1 << 31, 1 << 25): s.m.bad('remapping unit: %x is written to register %x, its state is %x' % (v, o, s.status)); return
        s.m.at(s.m.now + 3000, setattr, s, 'status', s.status & ~(diff & ~s.stuck))

# ---------------------------------------------------------------- controller
class Model(Machine):
    def __init__(s, usb2=16, usb3=10, legacy=True, stubborn=False, msi=True, pads=34, power=True, slots=64):
        s.inputs = []
        super().__init__('usb', ('kernel/drivers/xhci.c', 'kernel/drivers/usb.c', 'kernel/drivers/usb_hid.c', 'kernel/drivers/usb_disk.c', 'kernel/arch/dmar.c'), (
            ((None, ctypes.c_int, ctypes.c_int), lambda c, d: s.inputs.append((c, d))), ((None, ctypes.POINTER(ctypes.c_int32 * 7)), lambda e: s.inputs.append(tuple(e.contents)))))
        s.number('shim_msi', msi); s.usb2, s.usb3, s.stubborn, s.pads, s.nslots, s.power = usb2, usb3, stubborn, pads, slots, power; s.nports = usb2 + usb3
        s.root = {}; s.events = 0; s.legacy = [0x00010001 | 0, 0x0000E011] if legacy else None; s.owned = legacy; s.cleared = 0
        s.portsc = {p: 0x2A0 if not power else 0xA0 for p in range(1, s.nports + 1)}; s.cmd = 0; s.halted = True; s.not_ready = 0; s.silent = 0; s.dead = False; s.hang = False; s.raises = 0; s.chip_reset()
    def finish(s, scene):
        if scene != 'silent': eq('every event came with an interrupt', s.said('no interrupts'), False)
    lenient = False
    def bad(s, what):
        if not s.lenient or any(w in what for w in ('memory', 'in use', 'freed', 'written behind', 'ring', 'reserved')): super().bad(what)
    # ---- registers
    def chip_reset(s):
        s.config = 0; s.dcbaap = s.crcr = 0; s.iman = s.imod = 0; s.erstsz = 0; s.erstba = s.erdp = 0; s.ehb = s.ip = False; s.sts = 0; s.running_cmd = False; s.cmd_cycle = 1; s.cmd_at = 0; s.er = None; s.er_at = 0; s.er_cycle = 1; s.slot = {}; s.last_irq = -10**9; s.stuck = None
        for p in s.portsc: s.portsc[p] = 0x2A0 if s.power else 0xA0
    units = {}
    def read(s, o):
        if o >= 1 << 20: return s.units[o >> 12].read(o & 4095)
        if o % 4: s.bad('unaligned register %x' % o)
        if o >= CAPLEN and o < EXT and s.now < s.silent: s.bad('register %x is used less than 1 ms after the reset' % o); return 0xFFFFFFFF
        if o < 0x20: return {0: 0x01200000 | CAPLEN, 4: s.nports << 24 | 8 << 8 | s.nslots, 8: (s.pads >> 5) << 21 | (s.pads & 31) << 27 | 1 << 26 | 0x54, 0xC: 0x00200A, 0x10: EXT // 4 << 16 | 1 | 1 << 2 | 1 << 3, 0x14: DB, 0x18: RT, 0x1C: 0}[o]
        if o >= EXT: return s.ext_read(o - EXT)
        if s.dead: return 0xFFFFFFFF
        if CAPLEN <= o < CAPLEN + 0x40:
            r = o - CAPLEN; busy = s.now < s.not_ready
            if r == 0: return s.cmd | (2 if s.now < s.reset_end else 0)
            if r == 4: return s.halted | s.sts | busy << 11
            if r == 8: return 1
            if r == 0x18: return s.running_cmd << 3
            if r == 0x38: return s.config
        if CAPLEN + 0x400 <= o < CAPLEN + 0x400 + 16 * s.nports: return s.portsc[(o - CAPLEN - 0x400) // 16 + 1] if o % 16 == 0 else 0
        if o == RT + 0x20: return s.iman | s.ip
        if o == RT + 0x28: return s.erstsz
        s.bad('read of register %x' % o); return 0
    reset_end = 0
    def write(s, o, v):
        if o >= 1 << 20: return s.units[o >> 12].write(o & 4095, v)
        if o % 4: s.bad('unaligned register %x' % o)
        if o >= EXT: return s.ext_write(o - EXT, v)
        if s.now < s.silent: return s.bad('register %x is written less than 1 ms after the reset' % o)
        if s.owned and not s.stubborn: s.bad('register %x is written while the firmware owns the controller' % o)
        if s.dead: return
        if o >= DB: return s.doorbell((o - DB) // 4, v)
        r = o - CAPLEN
        if s.now < s.not_ready and not (r == 0 and not v & 1): s.bad('register %x is written before the controller is ready' % r)
        if r == 0:
            if v & ~0x7: s.bad('unknown bits in USBCMD: %x' % v)
            if v & 2:
                if not s.halted: s.bad('reset while the controller runs')
                s.cmd = 0; s.silent = s.now + MS; s.reset_end = s.now + 3 * MS; s.not_ready = s.now + 5 * MS; s.chip_reset(); s.q = [e for e in s.q if e[2].__name__ not in ('commands', 'transfer', 'poll', 'port_done', 'bulk', 'bulk_done')]; heapq.heapify(s.q); [s.at(s.now + 4 * MS, s.show, p) for p in s.root]; return
            if v & 1 and not s.cmd & 1: s.begin()
            if not v & 1 and s.cmd & 1: s.at(s.now + 2 * MS, s.stop)
            s.cmd = v & 5
        elif r == 4:
            if v & ~0x41C: s.bad('unknown bits in USBSTS: %x' % v)
            s.sts &= ~(v & 0x418)
        elif r in (0x18, 0x1C, 0x30, 0x34, 0x38):
            if not s.halted and not (r in (0x18, 0x1C)): s.bad('register %x is changed while the controller runs' % r)
            if r == 0x18:
                if s.running_cmd:
                    if v & 4 and s.stuck: s.at(s.now + MS, s.abort)
                    elif not v & 6: s.bad('the command ring is moved while it is in use')
                else: s.crcr = s.crcr & ~0xFFFFFFFF | v & ~0x3F; s.cmd_cycle = v & 1; s.crcr_low = True; s.cmd_at = s.crcr
            elif r == 0x1C:
                if not s.running_cmd: s.crcr = s.crcr & 0xFFFFFFFF | v << 32; s.cmd_at = s.crcr
            elif r == 0x30: s.dcbaap = s.dcbaap & ~0xFFFFFFFF | v
            elif r == 0x34: s.dcbaap = s.dcbaap & 0xFFFFFFFF | v << 32
            else:
                if not 0 < v <= s.nslots: s.bad('%x device slots are asked for, there are %d' % (v, s.nslots))
                s.config = v
        elif 0x400 <= r < 0x400 + 16 * s.nports and r % 16 == 0: s.port_write((r - 0x400) // 16 + 1, v)
        elif o == RT + 0x20:
            if v & 1: s.ip = False
            s.iman = v & 2
        elif o == RT + 0x24: s.imod = v & 0xFFFF
        elif o == RT + 0x28: s.erstsz = v
        elif o == RT + 0x30: s.erstba = s.erstba & ~0xFFFFFFFF | v
        elif o == RT + 0x34:
            s.erstba = s.erstba & 0xFFFFFFFF | v << 32
            if s.erstsz != 1 or s.erstba % 64: s.bad('event ring table: %d entries at %x' % (s.erstsz, s.erstba))
            seg, size = struct.unpack('<QI', s.rb(s.erstba, 12, 'event ring table')); s.er = seg, size & 0xFFFF; s.er_at = 0; s.er_cycle = 1
            if seg % 64 or not 16 <= size <= 4096 or seg & 0xFFFF and (seg & 0xFFFF) + size * 16 > 0x10000: s.bad('event ring of %d blocks at %x' % (size, seg))
            if s.erdp & ~15 != seg: s.bad('the event ring does not start at its read position')
        elif o == RT + 0x38: s.erdp = s.erdp & ~0xFFFFFFFF | v & ~0xF; s.erdp_flag = v & 8
        elif o == RT + 0x3C:
            s.erdp = s.erdp & 0xFFFFFFFF | v << 32
            if s.er and not s.er[0] <= s.erdp < s.er[0] + s.er[1] * 16: s.bad('read position %x is outside of the event ring' % s.erdp)
            if s.erdp_flag:
                s.ehb = False
                if s.er and s.erdp != s.er[0] + s.er_at * 16: s.signal()
        else: s.bad('write to register %x' % o)
    def ext_read(s, o): # extended capabilities: USB 2, USB 3, something unknown, and the firmware's
        nxt = lambda n: (n // 4) << 8
        t = {0: 2 | nxt(0x20) | 2 << 24, 4: 0x20425355, 8: s.usb2 << 8 | 1 | 3 << 28, 0xC: 0, 0x10: 0x000C0021, 0x14: 0x05DC0012, 0x18: 0x01E00023,
             0x20: 2 | nxt(0x20) | 0x20 << 16 | 3 << 24, 0x24: 0x20425355, 0x28: s.usb3 << 8 | s.usb2 + 1, 0x2C: 0, 0x40: 0xC0 | (nxt(0x20) if s.legacy else 0)}
        if s.legacy: t[0x60] = s.legacy[0]; t[0x64] = s.legacy[1]
        if o in t: return t[o]
        s.bad('read of extended capability %x' % o); return 0
    def ext_write(s, o, v):
        if not s.legacy or o not in (0x60, 0x64): return s.bad('write to extended capability %x' % o)
        if o == 0x60:
            if v & 0xFFFF != 1: s.bad('the header of a capability is changed')
            asks = v >> 24 & 1 and not s.legacy[0] >> 24 & 1; s.legacy[0] = v & 0x01010000 | 1
            if asks and not s.stubborn: s.legacy[0] |= 1 << 16; s.at(s.now + 30 * MS, s.let_go)
            if not v >> 16 & 1: s.owned = False
        else:
            if s.owned and not s.stubborn: s.bad('the interrupts of the firmware are changed while it owns the controller')
            if v & 0xE011: s.bad('the firmware still gets interrupts: %x' % v)
            s.legacy[1] = v & 0x1FFFFFFF; s.cleared = 1
    def let_go(s): s.legacy[0] &= ~(1 << 16); s.owned = False
    # ---- ports of the controller
    def connect(s, p, dev): # p 1.. usb2: a USB 2 device; above: only the fast side of a socket
        s.root[p] = dev; dev.where = p; s.show(p)
    def show(s, p):
        if p > s.usb2 and p in s.root and s.portsc[p] >> 9 & 1 and not s.portsc[p] & 1 and s.root[p].q.get('stuck'): # the link has not come about
            kind = s.root[p].q['stuck']; s.portsc[p] = s.portsc[p] & ~0x3C1E0 | (kind == 6) | kind << 5; s.changed(p, 1 << 22 | (kind == 6) << 17); return
        if p in s.root and s.portsc[p] >> 9 & 1 and not s.portsc[p] & 1: old = s.portsc[p]; s.portsc[p] = old & ~0x3C1E0 | 1 | (4 if p > s.usb2 else {1: 1, 2: 2, 3: 3}[s.root[p].speed]) << 10 | (2 if p > s.usb2 else 7 << 5); s.changed(p, 1 << 17)
    def disconnect(s, p):
        d = s.root.pop(p); d.state = 'powered'; d.where = None; s.portsc[p] = s.portsc[p] & ~0x3DF3 | 5 << 5; s.changed(p, 1 << 17); return d
    def changed(s, p, bits):
        old = s.portsc[p] & 0xFE0000; s.portsc[p] |= bits
        if not old and not s.halted: s.event(p << 24, OK << 24, 34 << 10)
    def port_write(s, p, v):
        old = s.portsc[p]
        fast = p > s.usb2
        if fast and v & 2: s.bad('port %d of the USB 3 side is disabled' % p)
        if v & 2 and not v >> 4 & 1: s.portsc[p] &= ~2; s.disabled = getattr(s, 'disabled', []) + [p]
        if v & 1 << 16 or v & 1 << 31 and not fast: s.bad('port %d: link state or warm reset is written' % p)
        if v & 0xE000000: s.bad('port %d may wake the computer' % p)
        if old >> 9 & 1 and not v >> 9 & 1: s.bad('port %d is switched off' % p)
        if v & (old ^ 0xFE0000) & 0xFE0000: s.bad('port %d: a change is acknowledged that has not been reported' % p)
        s.portsc[p] &= ~(v & 0xFE0000)
        if v >> 9 & 1 and not old >> 9 & 1: s.portsc[p] |= 1 << 9; s.at(s.now + 20 * MS, s.show, p)
        if v >> 31 & 1:
            if p not in s.root: return s.bad('port %d gets a warm reset although nothing is there' % p)
            s.portsc[p] = s.portsc[p] & ~3 | 16; s.root[p].state = 'reset'; s.root[p].q['stuck'] = 0; s.warm = getattr(s, 'warm', 0) + 1; s.at(s.now + 100 * MS, s.port_done, p, 1 << 21 | 1 << 19); return
        if v >> 4 & 1:
            if not old & 1: return s.bad('port %d is reset although nothing is plugged in' % p)
            s.portsc[p] = s.portsc[p] & ~2 | 16; s.root[p].state = 'reset'; s.at(s.now + 50 * MS, s.port_done, p)
    def port_done(s, p, news=1 << 21):
        if not s.portsc[p] & 16: return
        s.portsc[p] &= ~16
        if p in s.root and s.root[p].q.get('stuck') != 6: s.portsc[p] = s.portsc[p] & ~0x1E0 | 3 | (4 << 10 if p > s.usb2 else 0); s.root[p].reset(s.now)
        s.changed(p, news)
    # ---- running
    def begin(s):
        if s.now < s.not_ready: s.bad('start before the controller is ready')
        if not s.config or not s.dcbaap or not s.er or not s.crcr: s.bad('start without %s' % ' '.join(n for n, x in (('slots', s.config), ('contexts', s.dcbaap), ('event ring', s.er), ('command ring', s.crcr)) if not x))
        if s.dcbaap % 64 or s.crcr % 64: s.bad('misaligned contexts or command ring')
        s.own(s.dcbaap, (s.nslots + 1) * 8, 'context table'); s.halted = False
        if s.pads: # the controller uses these pages as it likes
            a = s.r64(s.dcbaap); seen = set()
            if a % 64: s.bad('scratchpad list at %x' % a)
            for i in range(s.pads):
                p = s.r64(a + 8 * i, 'scratchpad list')
                if p % 4096 or p in seen: s.bad('scratchpad page %d at %x' % (i, p))
                seen.add(p); s.wb(p, b'\x5C' * 4096, 'scratchpad page')
        for p, v in s.portsc.items():
            if v & 0xFE0000: s.at(s.now + 10_000, s.event, p << 24, OK << 24, 34 << 10)
    def stop(s): s.halted = True; s.running_cmd = False
    def error(s): s.sts |= 1 << 2; s.halted = True; s.cmd &= ~1; s.signal() # host system error
    # ---- events
    def event(s, ptr, status, control):
        if s.halted or not s.er: return
        a, size = s.er; nxt = (s.er_at + 1) % size
        if a + nxt * 16 == s.erdp: return s.bad('the event ring is full')
        s.wb(a + s.er_at * 16, struct.pack('<QII', ptr, status, control | s.er_cycle), 'event ring'); s.er_at = nxt; s.events += 1
        if not nxt: s.er_cycle ^= 1
        s.signal()
    def signal(s):
        s.sts |= 8
        if s.ehb or not s.iman & 2 or not s.cmd & 4: return
        s.ehb = True; s.at(max(s.now, s.last_irq + s.imod * 250), s.interrupt)
    def interrupt(s): s.ip = True; s.last_irq = s.now; s.raises += 1; s.lib.shim_raise()
    # ---- blocks
    def trb(s, a, what):
        if a % 16: s.bad('%s: block at %x' % (what, a))
        return struct.unpack('<QII', s.rb(a, 16, what))
    def doorbell(s, slot, v):
        if s.halted: return s.bad('doorbell of a controller that stands still')
        if v >> 16 or v & 0xFF00: s.bad('doorbell value %x' % v)
        if not slot:
            if v: s.bad('command doorbell with %x' % v)
            s.running_cmd = True; s.at(s.now + 20_000, s.commands); return
        x = s.slot.get(slot); e = x and x['ep'].get(v)
        if not e: return s.bad('doorbell of slot %d, endpoint %d, which is not in use' % (slot, v))
        if e['state'] == 2: return s.bad('doorbell of an endpoint that has halted')
        e['state'] = 1; s.ep_state(slot, v, 1); s.at(s.now + 10_000, s.transfer if v == 1 else s.bulk if e['bulk'] else s.poll, slot, v, x)
    def commands(s):
        while not s.halted and s.running_cmd and not s.stuck:
            ptr, st, ctl = s.trb(s.cmd_at, 'command ring')
            if ctl & 1 != s.cmd_cycle: s.running_cmd = False; return
            kind = ctl >> 10 & 63; at = s.cmd_at; slot = ctl >> 24
            if kind == 6:
                if not ctl & 2: s.bad('the last block of the command ring does not turn the cycle bit over')
                s.cmd_at = ptr; s.cmd_cycle ^= 1; continue
            s.cmd_at += 16; code, slot = s.command(kind, ptr, st, ctl, slot)
            if code is None: s.stuck = at; return
            s.event(at, code << 24, 33 << 10 | slot << 24)
    def abort(s): at, s.stuck = s.stuck, None; s.event(at, ABORTED << 24, 33 << 10); s.event(s.cmd_at, RING_STOPPED << 24, 33 << 10); s.running_cmd = False
    def command(s, kind, ptr, st, ctl, slot):
        name = {9: 'Enable Slot', 10: 'Disable Slot', 11: 'Address Device', 12: 'Configure Endpoint', 13: 'Evaluate Context', 14: 'Reset Endpoint', 15: 'Stop Endpoint', 16: 'Set Dequeue Pointer', 23: 'No Operation'}.get(kind, 'command %d' % kind)
        allowed = {9: 0, 10: 0xFF << 24, 11: 0xFF << 24 | 1 << 9, 12: 0xFF << 24, 13: 0xFF << 24, 14: 0xFF1F0000, 15: 0xFF1F0000, 16: 0xFF1F0000, 23: 0}.get(kind)
        if allowed is None: s.bad(name); return TRB_ERROR, slot
        if ctl & ~(allowed | 0xFC01) or (st and kind != 16) or (ptr and kind not in (11, 12, 13, 16, 23)): s.bad('%s: reserved bits are set: %x %x %x' % (name, ptr, st, ctl))
        if kind == 23: return OK, 0
        if kind == 9:
            for n in range(1, s.config + 1):
                if n not in s.slot: s.slot[n] = {'state': 'enabled', 'ep': {}, 'dev': None}; return OK, n
            return 9, 0
        x = s.slot.get(slot)
        if not x: s.bad('%s for slot %d, which is not in use' % (name, slot)); return 11, slot
        if kind == 10: del s.slot[slot]; s.at(s.now + 40 * MS, s.forgotten, slot); return OK, slot
        if kind in (11, 12, 13):
            if ptr % 64: s.bad('%s: input context at %x' % (name, ptr))
            return s.contexts(name, kind, ptr, ctl, slot, x), slot
        dci = ctl >> 16 & 31; e = x['ep'].get(dci)
        if not e: s.bad('%s for endpoint %d, which is not in use' % (name, dci)); return NOT_ENABLED, slot
        if kind == 14:
            if e['state'] != 2: return STATE, slot
            e['state'] = 3; e['toggle'] = 0; e['busy'] = False
        elif kind == 15:
            if e['state'] != 1: return STATE, slot
            e['state'] = 3
            if e['busy']: s.event(e['at'], STOPPED << 24, 32 << 10 | dci << 16 | slot << 24); e['busy'] = False
        else:
            if e['state'] != 3: return STATE, slot
            if ptr & 14 or st: s.bad('Set Dequeue Pointer to %x' % ptr)
            e['at'] = ptr & ~15; e['cycle'] = ptr & 1
        s.ep_state(slot, dci, e['state']); return OK, slot
    def forgotten(s, slot):
        if slot not in s.slot and s.dcbaap and s.r64(s.dcbaap + slot * 8): s.bad('the context of slot %d is still announced' % slot)
    def out(s, slot): return s.r64(s.dcbaap + slot * 8, 'context table')
    def ep_state(s, slot, dci, n): a = s.out(slot) + dci * 64; s.wb(a, struct.pack('<I', s.r32(a) & ~7 | n), 'device context')
    # ---- contexts
    def find(s, root, route):
        """-> device, high-speed hub that translates for it, its port there"""
        d = s.root.get(root); tt = None, 0
        if not d or not s.portsc[root] & 2: return None, None, 0
        while route:
            p = d.ports.get(route & 15)
            if not p or not p.conn or not p.enable: return None, None, 0
            if d.speed == HIGH: tt = d, route & 15
            if d.speed == SUPER and d.depth is None: s.bad('%s has not been told where it is' % d.name)
            d = p.dev; route >>= 4
        return (d, None, 0) if d.speed >= HIGH else (d, *tt)
    def contexts(s, name, kind, a, ctl, slot, x):
        w = lambda i: struct.unpack('<16I', s.rb(a + i * 64, 64, 'input context')); c = w(0); drop, add = c[0], c[1]; o = s.out(slot)
        if any(c[2:]) or drop and (kind != 12 or drop & ~add): s.bad('%s: control context %s' % (name, c))
        if o % 64 or not o: s.bad('%s: device context at %x' % (name, o)); return 17
        sl = w(1); entries = sl[0] >> 27
        if add & 1:
            if any(sl[3:]) or sl[0] >> 24 & 1 or sl[1] & 0xFFFF or sl[2] >> 18: s.bad('%s: reserved bits in the slot context' % name)
            root, route, speed = sl[1] >> 16 & 255, sl[0] & 0xFFFFF, sl[0] >> 20 & 15; d, tt, tp = s.find(root, route)
        if kind == 11:
            bsr = ctl >> 9 & 1
            if add != 3 or entries != 1: s.bad('Address Device: %x is added, %d entries' % (add, entries))
            if x['state'] != 'enabled': s.bad('Address Device for a slot that is %s' % x['state']); return STATE
            if not d: return NOANSWER
            if speed != d.speed: s.bad('Address Device: speed %d, the device has %d' % (speed, d.speed))
            want = next((n for n, y in s.slot.items() if y['dev'] is tt), 0) if tt else 0
            if (sl[2] & 255, sl[2] >> 8 & 255) != (want, tp): s.bad('%s: the translator is slot %d port %d, not %d port %d' % (d.name, want, tp, sl[2] & 255, sl[2] >> 8 & 255))
            if sl[0] >> 25 & 3 or sl[1] >> 24 or sl[2] >> 16: s.bad('Address Device: a new device is called a hub')
            e = s.ep_context(name, w(2), 4, slot); m = e['mps']
            if m not in {LOW: (8,), FULL: (8, 16, 32, 64), HIGH: (64,), SUPER: (512,)}[d.speed]: s.bad('Address Device: packets of %d bytes' % m)
            if d.state != 'default': s.bad('%s gets an address although it is %s' % (d.name, d.state)); return NOANSWER
            if s.now < d.ready: s.bad('%s gets an address %.1f ms too soon after its reset' % (d.name, (d.ready - s.now) / 1e6))
            twins = [y for y in s.defaults(d) if y is not d]
            if twins: s.bad('%s and %s listen to address 0 at the same time' % (d.name, twins[0].name))
            x['dev'] = d; x['ep'] = {1: e}; x['state'] = 'default' if bsr else 'addressed'
            if d.q.get('mute') and not bsr: s.hung = d.name; return None
            if d.q.get('deaf') and not bsr or d.q.get('ask_first') and not bsr and not d.asked: x['ep'] = {}; x['state'] = 'enabled'; return NOANSWER
            if not bsr: s.n += 1; d.addr = 1 + s.n % 100; d.state = 'address'; d.ready = s.now + 2 * MS
            s.wb(o, struct.pack('<4I', sl[0], sl[1], sl[2], (d.addr | 2 << 27) if not bsr else 1 << 27) + bytes(48), 'device context'); s.wb(o + 64, struct.pack('<16I', w(2)[0] | 1, *w(2)[1:]), 'device context'); s.wb(o + 128, bytes(64 * 30)); return OK
        if x['state'] not in ('addressed', 'configured'): s.bad('%s for a slot that is %s' % (name, x['state'])); return STATE
        dev = x['dev']
        if kind == 13:
            if add != 2: s.bad('Evaluate Context: %x is added' % add)
            e = s.ep_context(name, w(2), 4, slot, False); x['ep'][1]['mps'] = e['mps']; s.wb(o + 68, struct.pack('<I', w(2)[1])); return OK
        if not add & 1 or add & 2: s.bad('Configure Endpoint: %x is added' % add); return TRB_ERROR
        if d is not None and d is not dev or speed != dev.speed: # None: just unplugged; the controller does not know that
            s.bad('Configure Endpoint describes another device')
        ishub = sl[0] >> 26 & 1; n = sl[1] >> 24; think = sl[2] >> 16 & 3
        if sl[0] >> 25 & 1: s.bad('Configure Endpoint: more than one translator, which has not been switched on')
        if ishub and (not dev.ports or n != len(dev.ports) or think != (dev.ttt if dev.speed == HIGH else 0)): s.bad('hub with %d ports, think time %d' % (n, think))
        if not ishub and (n or think): s.bad('ports of a device that is no hub')
        for i in range(2, 32):
            if not add >> i & 1: continue
            if drop >> i & 1:
                if i not in x['ep'] or x['ep'][i]['state'] not in (2, 3): s.bad('endpoint %d is made anew while it works' % i)
            elif i in x['ep']: s.bad('endpoint %d is added twice' % i)
            real = dev.eps.get((i >> 1) | 0x80 * (i & 1))
            if not real: s.bad('%s has no endpoint %d' % (dev.name, i)); continue
            e = x['ep'][i] = s.ep_context(name, w(i + 1), real.kind | 4 * (i & 1), slot, burst=real.burst); e['bulk'] = real.kind == 2
            if e['bulk']:
                if (e['mps'], e['interval']) != (real.mps, 0) or not w(i + 1)[4] or w(i + 1)[4] >> 16: s.bad('%s endpoint %d: %d bytes, interval %d, load %x' % (dev.name, i, e['mps'], e['interval'], w(i + 1)[4]))
                s.wb(o + i * 64, struct.pack('<16I', w(i + 1)[0] | 1, *w(i + 1)[1:]), 'device context'); continue
            iv = min(max(real.interval, 1), 16) - 1 if dev.speed >= HIGH else next(k for k in range(10, 2, -1) if 125 << k <= max(real.interval, 1) * 1000 or k == 3)
            if real.kind != 3 or (e['mps'], e['interval']) != (real.mps, iv): s.bad('%s endpoint %d: %d bytes, interval %d instead of %d, %d' % (dev.name, i, e['mps'], e['interval'], real.mps, iv))
            c4 = w(i + 1)[4]
            if c4 >> 16 != real.mps or not 0 < c4 & 0xFFFF <= real.mps: s.bad('%s endpoint %d: load %x' % (dev.name, i, c4))
            s.wb(o + i * 64, struct.pack('<16I', w(i + 1)[0] | 1, *w(i + 1)[1:]), 'device context')
        if entries != max(x['ep']): s.bad('Configure Endpoint: %d entries, the last endpoint is %d' % (entries, max(x['ep'])))
        x['state'] = 'configured'; x['hub'] = ishub; s.wb(o, struct.pack('<4I', sl[0], sl[1], sl[2], dev.addr | 3 << 27)); return OK
    def defaults(s, d): # devices that would answer to address 0 on the same wires
        def walk(h): return [y for p in h.ports.values() if p.conn and p.enable for y in ([p.dev] if p.dev.state == 'default' else []) + walk(p.dev)]
        r = next((v for v in s.root.values() if d is v or d in s.below(v)), None); return ([r] if r.state == 'default' else []) + walk(r) if r else []
    def below(s, h): return [y for p in h.ports.values() if p.dev for y in [p.dev] + s.below(p.dev)]
    def ep_context(s, name, c, kind, slot, ring=True, burst=0):
        if any(c[5:]) or c[0] & ~0xFF0000 or c[1] & 0x81 or c[1] >> 1 & 3 != 3 or c[1] >> 3 & 7 != kind or c[1] >> 8 & 255 != burst: s.bad('%s: endpoint context %s' % (name, ['%x' % v for v in c[:5]]))
        at = c[2] | c[3] << 32
        if not at & 1 or at & 14: s.bad('%s: ring at %x' % (name, at))
        s.own(at & ~15, 4096, 'transfer ring')
        if kind == 4 and c[4] != 8: s.bad('%s: average length %x' % (name, c[4]))
        return dict(mps=c[1] >> 16, interval=c[0] >> 16 & 255, at=at & ~15, cycle=1, state=1, toggle=0, busy=False, bulk=False)
    # ---- endpoint 0
    def transfer(s, slot, dci, x):
        e = x['ep'].get(1)
        if s.slot.get(slot) is not x or e['state'] != 1 or e['busy'] or s.halted: return
        td = []
        while True:
            ptr, st, ctl = s.trb(e['at'], 'control ring')
            if ctl & 1 != e['cycle']:
                if td: s.bad('half of a control transfer')
                return
            kind = ctl >> 10 & 63
            if kind == 6:
                if not ctl & 2 or ctl & 16: s.bad('link block %x' % ctl)
                e['at'] = ptr; e['cycle'] ^= 1; continue
            td.append((e['at'], ptr, st, ctl)); e['at'] += 16
            if kind != 2 + min(len(td) - 1, 1) and kind != 4: s.bad('control transfer with block type %d at place %d' % (kind, len(td)))
            if kind == 4: break
        a0, su, st0, c0 = td[0]; typ, req, val, idx, n = struct.unpack('<BBHHH', struct.pack('<Q', su)); into = typ >> 7; d = x['dev']
        if st0 != 8 or c0 & ~0x3FC41 or not c0 & 64 or c0 >> 16 & 3 != (0 if not n else 3 if into else 2): s.bad('setup block %x %x' % (st0, c0))
        if len(td) != (3 if n else 2): s.bad('%d blocks for a control transfer with %d bytes' % (len(td), n))
        if n:
            a1, buf, st1, c1 = td[1]
            if st1 != n or c1 & ~0x1FC05 or not c1 & 4 or c1 >> 16 & 1 != into: s.bad('data block %x %x' % (st1, c1))
            s.own(buf, n, 'data of a control transfer')
            if (buf & 0xFFFF) + n > 0x10000: s.bad('data across a 64 KB boundary')
        az, pz, stz, cz = td[-1]
        if pz or stz or cz & ~0x1FC21 or not cz & 32 or cz >> 16 & 1 != (0 if n and into else 1): s.bad('status block %x %x' % (stz, cz))
        if s.now < d.ready: s.bad('%s is asked %.1f ms too soon' % (d.name, (d.ready - s.now) / 1e6))
        here = d.where and d.state in ('default', 'address', 'configured') and (d.addr != 0) == (x['state'] != 'default')
        took = d.q.get('thinks', {LOW: 3, FULL: 1, HIGH: 0.3, SUPER: 0.1}[d.speed]) * MS; e['busy'] = True
        ans = s.answer(d, typ, req, val, idx, n, s.rb(buf, n) if n and not into else b'', x) if here else NOANSWER
        if here and d.q.get('flaky') and (s.n * 7 + s.events) % d.q['flaky'] == 0: ans = NOANSWER
        if ans == 'nak': return # it never comes to an end
        if d.mps0 != e['mps'] and isinstance(ans, bytes) and len(ans) > min(d.mps0, e['mps']): ans = BABBLE if d.mps0 > e['mps'] else ans[:d.mps0]
        s.at(s.now + int(took), s.transfer_done, slot, x, e, td, ans, into)
    def transfer_done(s, slot, x, e, td, ans, into):
        if s.slot.get(slot) is not x or e['state'] != 1 or not e['busy']: return
        ev = lambda a, left, code: s.event(a, left | code << 24, 32 << 10 | 1 << 16 | slot << 24); e['busy'] = False
        if not isinstance(ans, bytes): e['state'] = 2; s.ep_state(slot, 1, 2); ev(td[0][0] if ans == NOANSWER else td[-1 if len(td) == 2 else 1][0], 0, ans); return
        if into and len(td) == 3:
            n = td[1][2]; s.wb(td[1][1], ans[:n])
            if len(ans) < n: ev(td[1][0], n - len(ans), SHORT)
        ev(td[-1][0], 0, OK); s.at(s.now + 1000, s.transfer, slot, 1, x)
    # ---- what devices answer
    def answer(s, d, typ, req, val, idx, n, data, x):
        if typ == 0x80 and req == 6:
            what = val >> 8
            if what == 3 and d.q.get('serial') and val & 255 == 3: t = d.q['serial'].encode('utf-16-le'); return (bytes([len(t) + 2, 3]) + t)[:n]
            if what == 1: d.asked = True; return b'' + d.device[:n]
            if what == 2: return STALL if val & 255 else d.config[:n]
            return STALL
        if typ == 0 and req == 9:
            if val != d.config[5]: s.bad('%s: configuration %d' % (d.name, val)); return STALL
            if x['state'] != 'configured': s.bad('%s is configured before the controller knows its endpoints' % d.name)
            d.state = 'configured'; [e.clear() for e in d.eps.values()]; return b''
        if req == 5 and typ == 0: s.bad('the driver sends SET_ADDRESS itself'); return STALL
        if d.state != 'configured': s.bad('%s gets request %02x %02x before it is configured' % (d.name, typ, req)); return STALL
        if typ == 2 and req == 1 and val == 0:
            if idx not in d.eps: s.bad('halt of endpoint %x of %s' % (idx, d.name)); return STALL
            d.eps[idx].toggle = 0; d.eps[idx].halted = getattr(d, 'locked', False); return b''
        if isinstance(d, Disk) and (typ, req) == (0xA1, 0xFE): return bytes([len(d.luns) - 1])[:n] if len(d.luns) > 1 or not d.q.get('no_luns') else STALL
        if isinstance(d, Disk) and (typ, req, val, n) == (0x21, 0xFF, 0, 0): d.idle_state(); d.resets_asked = getattr(d, 'resets_asked', 0) + 1; return b''
        if typ in (0x81, 0x21) and idx in d.reports:
            if typ == 0x81 and req == 6 and val == 0x2200: return STALL if d.q.get('no_text') else d.reports[idx][:n]
            if req == 0x0A: d.idle[idx] = val; return STALL if d.q.get('no_idle') else b''
            if req == 0x0B and d.config[9 + 6] == 1:
                if val > 1: s.bad('protocol %d' % val)
                d.protocol[idx] = val; return STALL if d.q.get('no_protocol') else b''
            if req == 9 and val >> 8 == 2: d.leds = data; return b''
        if d.ports: return s.hub_answer(d, typ, req, val, idx, n)
        s.bad('%s gets an unknown request %02x %02x %04x %04x %d' % (d.name, typ, req, val, idx, n)); return STALL
    def hub_answer(s, d, typ, req, val, idx, n):
        if d.speed == SUPER:
            if (typ, req) == (0x20, 12): d.depth = val; return b''
            if (typ, req, val) == (0xA0, 6, 0x2A00): return struct.pack('<BBBHBBBHH', 12, 0x2A, len(d.ports), 9, 50, 100, 0, 0, 0)[:n]
            if (typ, req, val) == (0x23, 3, 28): val = 4
            if typ == 0x23 and req == 1 and val in (25, 26, 29) and idx in d.ports: d.ports[idx].change &= ~{25: 64, 26: 128, 29: 32}[val]; return b''
            if typ == 0xA0 and req == 6 or val == 1 and typ == 0x23: s.bad('a request for a slow hub'); return STALL
        if typ == 0xA0 and req == 6 and val == 0x2900: k = len(d.ports) // 8 + 1; return (struct.pack('<BBBHBB', 7 + 2 * k, 0x29, len(d.ports), 0x89 | d.ttt << 5, 0 if d.q.get('slow_power') is None else 60, 100) + bytes(k) + b'\xff' * k)[:n]
        if typ == 0xA0 and req == 0: return struct.pack('<HH', 0, d.q.get('hub_change', 0))
        if typ == 0x20 and req == 1 and val < 2: d.q['hub_change'] = d.q.get('hub_change', 0) & ~(1 << val); return b''
        if typ == 0x23 and req == 8:
            if d.speed != HIGH or idx != 1: s.bad('CLEAR_TT_BUFFER for translator %d' % idx)
            s.tt_clears = getattr(s, 'tt_clears', 0) + 1; return b''
        p = d.ports.get(idx)
        if not p: s.bad('port %d of a hub with %d' % (idx, len(d.ports))); return STALL
        if typ == 0xA3 and req == 0: return struct.pack('<HH', p.status(), p.change)
        if typ == 0x23 and req == 3 and val == 8:
            if not p.power: p.power = True; s.at(s.now + 40 * MS, s.hub_show, d, idx)
            return b''
        if typ == 0x23 and req == 3 and val == 4:
            if not p.conn: s.bad('port %d of a hub is reset although nothing is plugged in' % idx)
            else: p.reset = True; p.enable = False; p.dev.state = 'reset'; s.at(s.now + 15 * MS, s.hub_reset, d, idx)
            return b''
        if typ == 0x23 and req == 1 and 16 <= val <= 20:
            if not p.change >> (val - 16) & 1: s.bad('port %d of a hub: a change is acknowledged that has not been reported' % idx)
            p.change &= ~(1 << (val - 16)); return b''
        if typ == 0x23 and req == 1 and val == 1: p.enable = False; return b''
        s.bad('hub gets an unknown request %02x %02x %04x %04x' % (typ, req, val, idx)); return STALL
    def hub_show(s, d, i):
        p = d.ports[i]
        if p.dev and p.power and not p.conn: p.conn = True; p.dev.where = d; p.change |= 1; p.enable = d.speed == SUPER; s.wake(d)
    def hub_reset(s, d, i):
        p = d.ports[i]
        if p.reset and p.dev and p.conn: p.reset = False; p.enable = True; p.change |= 16; p.dev.reset(s.now); s.wake(d)
    def overcurrent(s, h, i): # the hub takes the power away from one port
        p = h.ports[i]; p.off(); p.change = 8 | 1; p.dev.where = None; p.dev.state = 'powered'; s.wake(h)
    def plug(s, h, i, dev): h.ports[i].dev = dev; s.hub_show(h, i) if h.where else None
    def pull(s, h, i):
        p = h.ports[i]; d = p.dev; p.dev = None; p.enable = p.reset = False; p.change |= 1; p.conn = False; d.where = None; d.state = 'powered'; s.wake(h); return d
    def wake(s, d): # somebody has something to tell
        for slot, x in s.slot.items():
            if x['dev'] is d: [s.at(s.now + 1000, s.poll, slot, i, x) for i in x['ep'] if i > 1]
    # ---- interrupt endpoints
    def send(s, d, ep, data): d.eps[ep].queue.append(bytes(data)); s.wake(d)
    def poll(s, slot, dci, x):
        e = x['ep'].get(dci); d = x['dev']
        if s.slot.get(slot) is not x or not e or e['state'] != 1 or s.halted or e.get('next', 0) > s.now: return
        real = d.eps.get((dci >> 1) | 0x80 * (dci & 1))
        if not real: return
        gone = not d.where or d.state != 'configured'; per = 125_000 << e['interval']
        if d.ports and not gone:
            m = sum(1 << i for i, p in d.ports.items() if p.change) | (d.q.get('hub_change', 0) != 0)
            if m and not real.queue: real.queue.append(m.to_bytes(len(d.ports) // 8 + 1, 'little'))
        if not real.queue and not gone and not real.errors: return
        ptr, st, ctl = s.trb(e['at'], 'interrupt ring')
        if ctl & 1 == e['cycle'] and ctl >> 10 & 63 == 6:
            if not ctl & 2: s.bad('link block %x' % ctl)
            e['at'] = ptr; e['cycle'] ^= 1; ptr, st, ctl = s.trb(e['at'], 'interrupt ring')
        if ctl & 1 != e['cycle']: return # nothing to put it into; the doorbell brings us back
        n = st & 0x1FFFF
        if ctl >> 10 & 63 != 1 or ctl & ~0xFC25 or not ctl & 32 or not ctl & 4 or st >> 17: s.bad('interrupt block %x %x' % (st, ctl))
        if n % real.mps: s.bad('%s: a transfer of %d bytes with packets of %d' % (d.name, n, real.mps))
        s.own(ptr, n, 'report'); code = OK; left = 0
        if gone or real.errors:
            real.errors = max(0, real.errors - 1); code = NOANSWER
            if not gone and d.q.get('stall'): code = STALL; real.halted = True
        elif real.halted: code = STALL
        else:
            data = real.queue.pop(0); k = max(1, (len(data) + real.mps - 1) // real.mps)
            if real.toggle != e['toggle']: s.lost = getattr(s, 'lost', 0) + 1; real.toggle = e['toggle']; s.at(s.now + per, s.poll, slot, dci, x); return
            real.toggle ^= k & 1; e['toggle'] ^= k & 1
            if len(data) > n: code = BABBLE
            else: s.wb(ptr, data, 'report'); left = n - len(data); code = SHORT if left else OK
        at = e['at']; e['at'] += 16
        if code not in (OK, SHORT): e['state'] = 2; s.ep_state(slot, dci, 2); e['at'] = at
        e['next'] = s.now + per; s.event(at, left | code << 24, 32 << 10 | dci << 16 | slot << 24); s.at(e['next'], s.poll, slot, dci, x)
    # ---- bulk endpoints
    def bulk(s, slot, dci, x, again=None):
        e = x['ep'].get(dci); d = x['dev']
        if s.slot.get(slot) is not x or not e or e['state'] != 1 or s.halted or (e['busy'] and e['busy'] is not again): return
        ptr, st, ctl = s.trb(e['at'], 'bulk ring')
        if ctl & 1 == e['cycle'] and ctl >> 10 & 63 == 6: e['at'] = ptr; e['cycle'] ^= 1; ptr, st, ctl = s.trb(e['at'], 'bulk ring')
        if ctl & 1 != e['cycle']: return
        n = st & 0x1FFFF; into = dci & 1; real = d.eps[(dci >> 1) | 0x80 * into]
        if again is None:
            if ctl >> 10 & 63 != 1 or ctl & ~0xFC25 or not ctl & 32 or bool(ctl & 4) != bool(into) or st >> 17 or n > 65536 or (ptr & 0xFFFF) + n > 0x10000: s.bad('bulk block %x %x %x' % (ptr, st, ctl))
            s.own(ptr, n, 'bulk data'); again = e['busy'] = object()
        if not d.where or d.state != 'configured': a = NOANSWER
        elif real.halted: a = STALL
        else:
            if real.toggle != e['toggle']: s.bad('%s endpoint %x: the packets are counted differently' % (d.name, dci))
            a = d.bulk_in(s, n) if into else d.bulk_out(s, s.rb(ptr, n))
            if a is None: s.at(s.now + MS, s.bulk, slot, dci, x, again); return
            if into and isinstance(a, bytes) and len(a) > n: a = BABBLE
            if a == STALL: real.halted = True
        size = len(a) if isinstance(a, bytes) else n; s.at(s.now + 5000 + size * {SUPER: 3, HIGH: 25, FULL: 900}[d.speed], s.bulk_done, slot, dci, x, e, again, a, ptr, n, real)
    def bulk_done(s, slot, dci, x, e, again, a, ptr, n, real):
        if s.slot.get(slot) is not x or e['state'] != 1 or e['busy'] is not again or x['ep'].get(dci) is not e: return
        e['busy'] = False; at = e['at']; left = 0
        if isinstance(a, bytes): s.wb(ptr, a, 'bulk data'); left = n - len(a); a = SHORT if left else OK
        elif a != OK: left = n
        if a in (OK, SHORT): k = max(1, -(-(n - left) // real.mps)); real.toggle ^= k & 1; e['toggle'] ^= k & 1; e['at'] += 16
        else: e['state'] = 2; s.ep_state(slot, dci, 2)
        s.event(at, left | a << 24, 32 << 10 | dci << 16 | slot << 24)
        if a in (OK, SHORT): s.at(s.now + 1000, s.bulk, slot, dci, x)
    # ---- the program that uses the disks
    class Job(ctypes.Structure): _fields_ = [('op', ctypes.c_int32), ('result', ctypes.c_int32), ('done', ctypes.c_int32), ('n', ctypes.c_uint32), ('lba', ctypes.c_uint64), ('name', ctypes.c_char * 16)]
    def job(s, op, name, lba=0, n=0, data=None):
        """op: read, write, flush, eject"""
        j = s.Job.in_dll(s.lib, 'shim_job'); j.lba, j.n, j.name = lba, n, name.encode(); b = (ctypes.c_ubyte * (1 << 20)).in_dll(s.lib, 'shim_data')
        if data is not None: ctypes.memmove(b, data, len(data))
        elif op == 'read': ctypes.memset(b, 0xEE, n * 512)
        j.op = {'read': 1, 'write': 2, 'flush': 3, 'eject': 4}[op]; s.lib.shim_post()
    def result(s, n=0): j = s.Job.in_dll(s.lib, 'shim_job'); return j.done, j.result, bytes((ctypes.c_ubyte * (n * 512)).in_dll(s.lib, 'shim_data')) if n else b''
