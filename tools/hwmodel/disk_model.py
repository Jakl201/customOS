"""Strict models of what lies between the kernel and a drive: the PCI bus, Intel's VMD controller, NVMe controllers, and AHCI
controllers with SATA drives.

QEMU has most of these as well, but it forgives nearly everything, answers at once and never loses anything. The models are made
from the same documents as the drivers (the NVMe base specification, AHCI 1.3.1, the ATA command set, PCI Express), so they show
where a driver breaks the rules written there. Whether these rules are complete only real hardware can tell."""
import random
import machine
from machine import *

NEVER = 1 << 62; US = 1000
bit = lambda *n: sum(1 << i for i in n)
ONES = 0xFFFFFFFF

class Store:
    """What is on a drive. Sectors that nobody has written differ from each other, so that a wrong place is noticed."""
    def __init__(s, sectors, block): s.n, s.block, s.safe, s.cache = sectors, block, {}, {}
    def fresh(s, l): return struct.pack('<QQ', l, l * 0x9E3779B97F4A7C15 & (1 << 64) - 1) * (s.block // 16)
    def get(s, l): return s.cache.get(l) or s.safe.get(l) or s.fresh(l)
    def put(s, l, d, cached): (s.cache if cached else s.safe)[l] = d; None if cached else s.cache.pop(l, None)
    def flush(s): s.safe.update(s.cache); s.cache = {}

# ---------------------------------------------------------------- PCI
class Dev:
    """A device with its configuration registers. bars: number -> (size, bits for its width); up: the bridge or VMD controller it lies behind"""
    PM, MSI, PCIE, MSIX = 0x40, 0x50, 0x70, 0xB0; stranger = False
    def __init__(s, id, cls, at=(0, 0), bars=None, port=None, msi=None, asleep=False, forgets=True, mps=0, multi=False, ghost=False, command=0, table=(0, 0), below=()):
        """port: None for a device, or the kind of bridge: 4 root port, 5 the upper side of a switch, 6 its lower side. msi: None, 'msi', 'msi32' or 'msix'.
        mps: length of packets. multi: there are more functions with this number. ghost: it does not care which function is asked for, and answers"""
        s.ghost = ghost
        s.at, s.bars, s.port, s.msi, s.forgets, s.where, s.below = at, bars or {}, port, msi, forgets, table, list(below); s.up = s.m = None; s.gone = False; s.awake_at = s.lost = s.sent = 0; s.last = None
        s.name = '%04x:%04x' % (id & 0xFFFF, id >> 16); s.table = [0, 0, 0, 1] * 8
        c = s.cfg = {0: id, 4: 0x00100000 | command, 8: cls << 8 | 1, 0xC: (port is not None) << 16 | multi << 23, 0x34: s.PM, 0x3C: 0x1FF}; w = s.rw = {4: 0x547, 0xC: 0xFFFF, 0x3C: 0xFF}; s.rwc = {4: 0xF9000000}
        for i, (size, kind) in s.bars.items(): c[0x10 + 4 * i] = kind; w[0x10 + 4 * i] = ONES & ~(size - 1); (c.update({0x14 + 4 * i: 0}), w.update({0x14 + 4 * i: ONES & ~(size - 1 >> 32)})) if kind & 6 == 4 else None
        caps = [(s.PM, 0x0003, 1)]; c[s.PM + 4] = (0 if forgets else 8) | (3 if asleep else 0); w[s.PM + 4] = 0x103; s.rwc[s.PM + 4] = 0x8000
        if msi in ('msi', 'msi32'):
            wide = msi == 'msi'; caps.append((s.MSI, 0x0080 * wide | 0x0100 | 3 << 1, 5)); w.update({s.MSI: 0x710000, s.MSI + 4: ONES & ~3, s.MSI + 8: ONES if wide else 0xFFFF, s.MSI + 12: 0xFFFF if wide else ONES, s.MSI + 16: ONES if wide else 0}); c[s.MSI + (16 if wide else 12)] = 0xF
        caps.append((s.PCIE, 2 | (port or 0) << 4, 0x10)); c[s.PCIE + 4] = 2; c[s.PCIE + 8] = 0x2000 | mps << 5; w[s.PCIE + 8] = 0xFFFF; s.rwc[s.PCIE + 8] = 0xF0000
        if msi == 'msix': caps.append((s.MSIX, 7, 0x11)); w[s.MSIX] = 3 << 30; c[s.MSIX + 4] = table[1] | table[0]; c[s.MSIX + 8] = table[1] + 0x800 | table[0]
        for (o, v, i), after in zip(caps, caps[1:] + [(0, 0, 0)]): c[o] = i | after[0] << 8 | v << 16
        if port is not None: [w.pop(o, None) for o in (0x18, 0x1C, 0x20, 0x24)]; w.update({0x18: ONES, 0x1C: 0xF0F0, 0x20: 0xFFF0FFF0, 0x24: 0xFFF0FFF0, 0x28: ONES, 0x2C: ONES, 0x30: ONES, 0x38: 0xFFFFF801, 0x3C: 0x0FFF00FF}); s.rwc[0x1C] = 0xF9000000; c.update({0x18: 0, 0x1C: 0x01F1, 0x24: 0x1FFF1})
        else: w[0x30] = 0xFFFF0001
        s.reset_cfg = dict(c)
    def join(s, m, up=None):
        s.m, s.up = m, up
        for x in s.below: x.join(m, s)
    def everything(s): return [s] + [y for x in s.below for y in x.everything()]
    # ---- configuration registers
    def there(s): return not s.gone and s.m.now >= s.awake_at
    def cfg_read(s, o):
        if o % 4: s.m.bad('%s: configuration register %x is read' % (s.name, o))
        if s.gone: return ONES
        if s.m.now < s.awake_at:
            if o != s.last: s.m.bad('%s: it is asked while it wakes up' % s.name)
            return ONES # reading a register again that has just been written only makes sure that it has arrived
        return s.cfg.get(o, 0)
    def cfg_write(s, o, v):
        if s.gone: return
        if s.stranger: s.m.bad('%s: a device that belongs to somebody else is changed (%x)' % (s.name, o))
        s.last = o
        if s.m.now < s.awake_at: return s.m.bad('%s: something is written while it wakes up' % s.name)
        old = s.cfg.get(o, 0); rw, rwc = s.rw.get(o, 0), s.rwc.get(o, 0); new = (old & ~rw | v & rw) & ~(v & rwc)
        if (v ^ old) & ~(rw | rwc | (0xFFFF0000 if o == 4 else 0)) and not 0x10 <= o < 0x3C: s.m.bad('%s: configuration register %x: %x cannot be changed' % (s.name, o, (v ^ old) & ~(rw | rwc)))
        if 0x10 <= o < 0x28 and (o - 0x10) // 4 in s.windows() and s.cfg[4] & 3: s.m.bad('%s: its address is changed while it listens there' % s.name)
        if o in (0x18, 0x20) and s.port is not None and s.cfg[4] & 2 and new != old and o == 0x20: s.m.bad('%s: the window is changed while it is open' % s.name)
        if o == s.PCIE + 8 and new >> 5 & 7 > s.cfg[s.PCIE + 4] & 7: s.m.bad('%s: packets of %d bytes are more than it can take' % (s.name, 128 << (new >> 5 & 7)))
        s.cfg[o] = new
        if o == s.PM + 4 and old & 3 and not v & 3:
            s.awake_at = s.m.now + 10 * MS
            if s.forgets: s.cfg = dict(s.reset_cfg); s.cfg[s.PM + 4] = 0; s.table = [0, 0, 0, 1] * 8
            s.woken()
    def windows(s): return {i + k for i, (_, kind) in s.bars.items() for k in range(2 if kind & 6 == 4 else 1)}
    def woken(s): pass
    def base(s, i): kind = s.bars[i][1]; return s.cfg[0x10 + 4 * i] & (~3 if kind & 1 else ~15) | (s.cfg[0x14 + 4 * i] << 32 if kind & 6 == 4 else 0)
    def set_base(s, i, a): s.cfg[0x10 + 4 * i] = a & ONES | s.bars[i][1]; s.cfg.update({0x14 + 4 * i: a >> 32} if s.bars[i][1] & 6 == 4 else {})
    # ---- memory
    def passes(s):
        """The memory a bridge passes on to what lies below it: two windows, each from ... to."""
        if s.port is None: return []
        c = s.cfg; a, b = c[0x20], c[0x24]; return [w for w in (((a & 0xFFF0) << 16, a & 0xFFF00000 | 0xFFFFF), ((b & 0xFFF0) << 16 | c.get(0x28, 0) << 32, b & 0xFFF00000 | 0xFFFFF | c.get(0x2C, 0) << 32)) if w[0] <= w[1]]
    def rom(s): v = s.cfg.get(0x30 if s.port is None else 0x38, 0); return (v & 0xFFFF0000, 0x10000) if v & 1 else None
    def answers(s, pa):
        """All that feel addressed by an access to memory."""
        out = []
        if s.gone or not s.cfg[4] & 2 or s.cfg[s.PM + 4] & 3: return out
        for i, (size, kind) in s.bars.items():
            if not kind & 1 and s.base(i) <= pa < s.base(i) + size: out += s.behind(pa, i) or [(s, i, pa - s.base(i))]
        if s.rom() and s.rom()[0] <= pa < sum(s.rom()): out.append((s, 'memory with a program', pa))
        for lo, hi in s.passes(): out += [a for x in s.below for a in x.answers(pa)] or [(s, 'nothing', pa)] if lo <= pa <= hi else []
        return out
    def behind(s, pa, i): return []
    def load(s, i, o):
        if s.msi == 'msix' and i == s.where[0] and s.where[1] <= o < s.where[1] + 128: return s.table[(o - s.where[1]) // 4]
        return s.get(i, o)
    def store(s, i, o, v):
        if s.msi == 'msix' and i == s.where[0] and s.where[1] <= o < s.where[1] + 128: s.table[(o - s.where[1]) // 4] = v
        else: s.set(i, o, v)
    def get(s, i, o): s.m.bad('%s: a register is read that means nothing here: %s, %x' % (s.name, i, o)); return 0
    def set(s, i, o, v): s.m.bad('%s: a register is written that means nothing here: %s, %x' % (s.name, i, o))
    def path(s): return [s] + (s.up.path() if s.up else [])
    def master(s, why):
        """May it use memory? All on the way have to pass it on, and to agree on the length of a packet."""
        way = s.path()
        if not all(x.cfg[4] & 4 for x in way): s.m.bad('%s: %s, but it may not use memory' % (s.name, why)); return False
        if len({x.cfg[s.PCIE + 8] >> 5 & 7 for x in way if not isinstance(x, Vmd)}) > 1: s.m.bad('%s: a packet is longer than somebody on the way accepts' % s.name); return False
        for x in way[1:]: # a bridge keeps what belongs to its own windows
            for lo, hi in x.passes():
                if any(lo < at + PAGES * 4096 and at <= hi for at in (machine.PHYS, machine.HEAP)): s.m.bad('%s: %s, but a bridge does not pass it on (%x to %x)' % (s.name, why, lo, hi)); return False
        return True
    def hidden(s): return any(isinstance(x, Vmd) for x in s.path()[1:])
    def signal(s):
        if s.gone: return
        on = s.cfg[s.MSIX] >> 31 if s.msi == 'msix' else s.cfg[s.MSI] >> 16 & 1 if s.msi else 0
        if not on: return # a wire to nobody
        if s.hidden(): return s.m.bad('%s: interrupts are switched on behind a VMD controller' % s.name)
        if s.msi == 'msix':
            lo, hi, data, off = s.table[:4]
            if off & 1 or s.cfg[s.MSIX] >> 30 & 1: return s.m.bad('%s: its interrupt is masked' % s.name)
        else:
            wide = s.msi == 'msi'; lo = s.cfg.get(s.MSI + 4, 0); hi = s.cfg.get(s.MSI + 8, 0) if wide else 0; data = s.cfg.get(s.MSI + (12 if wide else 8), 0)
            if s.cfg.get(s.MSI + (16 if wide else 12), 0) & 1: return s.m.bad('%s: its interrupt is masked' % s.name)
            if s.cfg[s.MSI] >> 20 & 7: s.m.bad('%s: it may use more interrupts than there are' % s.name)
        if not s.master('an interrupt'): return
        if (lo, hi) != (0xFEE05000, 0): return s.m.bad('%s: interrupts go to %x%08x' % (s.name, hi, lo))
        s.sent += 1
        if s.lost: s.lost -= 1; return
        s.m.lib.shim_vector(data)

M32, M64, P64, IO = 0, 4, 12, 1
def stranger(n, cls): d = Dev(0x00011AF4 + (n << 16), cls, at=(0x10 + n, 0), bars={0: (0x4000, M64), 5: (0x2000, M32)}); d.stranger = True; return d
class Port(Dev):
    """A bridge of PCI Express with what is below it."""
    def __init__(s, *below, kind=4, **k): super().__init__(0x7AB08086 if kind == 4 else 0x8233104C, 0x060400, port=kind, below=below, **k)

class Vmd(Dev):
    """Everything below it can only be reached through its three windows."""
    PM = 0x80 # its own two registers lie where the others have this
    def __init__(s, *below, id=0x467F, buses=32, setting=None, window=32 << 20, high=False, **k):
        super().__init__(id << 16 | 0x8086, 0x010400, bars={0: (buses << 20, M64), 2: (window, M64 if high else M32), 4: (1 << 20, M64)}, msi='msix', table=(4, 0), below=below, **k); s.first = {1: 128, 2: 224}.get(setting, 0)
        s.cfg.update({0x40: 0 if setting is None else 1, 0x44: 0 if setting is None else setting << 8}); s.reset_cfg = dict(s.cfg)
    def behind(s, pa, i): return [a for x in s.below for a in x.answers(pa)] or [(s, 2, pa)] if i == 2 else []
    def device(s, o): return find(s.below, s.first, s.first + (o >> 20), o >> 15 & 31, o >> 12 & 7)
    def get(s, i, o):
        if i == 0: d = s.device(o); return d.cfg_read(o & 0xFFF) if d else ONES
        if i == 2: s.m.bad('nobody answers at %x behind the VMD controller' % o); return ONES
        return super().get(i, o)
    def set(s, i, o, v):
        if i == 0: d = s.device(o); return d.cfg_write(o & 0xFFF, v) if d else s.m.bad('the configuration of something is written that does not exist: %x' % o)
        s.m.bad('nobody listens at %x behind the VMD controller' % o)
    def passes(s): return []
    def rom(s): return None
    def tidy(s, at=None):
        """Is everything that is switched on below it in a place of its own?"""
        devs = s.below if at is None else at.below; room = [(s.base(2), s.base(2) + s.bars[2][0] - 1)] if at is None else at.passes(); taken = []
        for x in devs:
            c = x.cfg
            if x.gone or not c[4] & 2: continue
            mine = [(x.base(i), x.base(i) + size - 1) for i, (size, kind) in x.bars.items() if not kind & 1] + x.passes(); taken += [(x, a, b) for a, b in mine]
            if c[4] & 1: s.m.bad('%s: it listens to ports, and there are none' % x.name)
            if x.rom(): s.m.bad('%s: the memory with its program is left switched on' % x.name)
            if x.port is None: continue
            if (c[0x1C] & 0xF0) << 8 | (c.get(0x30, 0) & 0xFFFF) << 16 <= c[0x1C] & 0xF000 | 0xFFF | c.get(0x30, 0) & 0xFFFF0000: s.m.bad('%s: the window for ports is open' % x.name)
            if len(x.passes()) > 1: s.m.bad('%s: both windows are open' % x.name)
            if c[0x3C] >> 16 & ~3: s.m.bad('%s: strange settings: %x' % (x.name, c[0x3C] >> 16))
            s.tidy(x)
        for x, a, b in taken:
            if not any(lo <= a and b <= hi for lo, hi in room): s.m.bad('%s: %x to %x cannot be reached' % (x.name, a, b))
            if any(a <= d and c <= b for y, c, d in taken if (y, c) != (x, a)): s.m.bad('%s: %x to %x belongs to somebody else as well' % (x.name, a, b))

def find(devs, bus, b, d, f, link=False):
    """The device with these numbers, through all bridges that lead there. link: there is one device at the end of a line"""
    if b == bus: return next((x for x in devs if x.at == (d, f)), None) or next((x for x in devs if x.ghost and (link or x.at[0] == d)), None)
    way = [x for x in devs if x.port is not None and x.cfg[0x18] >> 8 & 255 and x.cfg[0x18] >> 8 & 255 <= b <= x.cfg[0x18] >> 16 & 255 and not x.gone and not x.cfg[x.PM + 4] & 3]
    if len(way) > 1: way[0].m.bad('bus %x: two bridges lead there' % b)
    if way and way[0].cfg[0x18] & 255 != bus: way[0].m.bad('%s: it does not know its own bus' % way[0].name)
    return find(way[0].below, way[0].cfg[0x18] >> 8 & 255, b, d, f, way[0].port in (4, 6)) if way else None

class Trouble:
    """Faults of a drive: do(command, first block, how often, what). A number is the status it answers with; 'silent', 'fatal' and 'gone' are worse."""
    def __init__(s): s.list = []
    def do(s, op, lba, times, what): s.list.append([op, lba, times, what])
    def now(s, op, lba, n):
        for t in s.list:
            if t[0] in (op, None) and t[2] and (t[1] is None or lba <= t[1] < lba + max(n, 1)): t[2] -= 1; return t[3]

# ---------------------------------------------------------------- NVMe
class Queue:
    def __init__(s, base, size, **k): s.base, s.size, s.head, s.tail, s.phase = base, size, 0, 0, 1; s.__dict__.update(k)
class Nvme(Dev):
    """state: how the firmware has left it. spaces: number -> (blocks, power of two of their size, bytes beside them)"""
    def __init__(s, spaces=None, longest=5, stride=0, entries=1024, patience=20, ready=30 * MS, stops=8 * MS, state='off', msi='msix', cached=True, model='Model of an SSD', serial='S0001', answer=60 * US, page=0, css=1, off=80 * MS, off_said=0, ready_said=None, version=0x10400, formats=1, more={}, at=(0, 0), **k):
        super().__init__(0xA80A144D, 0x010802, at=at, bars={0: (0x4000 << max(0, stride - 2), M64), **more}, msi=msi, table=(0, 0x3000), **k)
        s.spaces = {n: Store(b, 1 << p) for n, (b, p, _) in (spaces or {1: (4_000_000, 9, 0)}).items()}; s.beside = {n: v[2] for n, v in (spaces or {1: (0, 0, 0)}).items()}; s.names = max(s.spaces) if s.spaces else 1; s.formats = formats; s.broken = ()
        s.longest, s.stride, s.ready_ns, s.stops, s.cached, s.model, s.serial, s.answer, s.off, s.off_said, s.version = longest, stride, ready, stops, cached, model, serial, answer, off, off_said, version
        s.cap = entries - 1 | 1 << 16 | patience << 24 | stride << 32 | css << 37 | page << 48 | 4 << 52 | (ready_said is not None) << 59; s.ready_said = ready_said or 0
        s.cc = s.shst = 0; s.rdy = s.cfs = False; s.aqa = 0; s.asq = 0x1234; s.acq = 0x5678; s.sq = {}; s.cq = {}; s.life = 0; s.open = {}; s.trouble = Trouble(); s.starts = s.resets = s.commands = 0; s.stubborn = None; s.state = state; s.log = []
        if state in ('running', 'starting', 'fatal'): s.cc = 0x460001; s.rdy = state == 'running'; s.cfs = state == 'fatal'; s.aqa = 0x1F001F; s.asq = 0x7F001000; s.acq = 0x7F002000; s.sq = {0: Queue(s.asq, 32)}; s.cq = {0: Queue(s.acq, 32, bell=0)}
    def join(s, m, up=None):
        super().join(m, up)
        if s.state == 'starting': m.at(m.now + s.ready_ns, s.up_now, s.life)
    def woken(s): s.cc = 0; s.rdy = s.cfs = False; s.sq = {}; s.cq = {}; s.life += 1
    # ---- registers
    def get(s, i, o):
        if o in (0xC, 0x10): s.m.bad('nvme: the masks of the interrupts are not for MSI-X') if s.msi == 'msix' else None; return 0
        if o >= 0x1000 or o not in (0, 4, 8, 0x14, 0x1C, 0x24, 0x28, 0x2C, 0x30, 0x34, 0x68): s.m.bad('nvme: register %x is read' % o); return 0
        return {0: s.cap & ONES, 4: s.cap >> 32, 8: s.version, 0x14: s.cc, 0x1C: s.rdy | s.cfs << 1 | s.shst << 2, 0x24: s.aqa, 0x28: s.asq & ONES, 0x2C: s.asq >> 32, 0x30: s.acq & ONES, 0x34: s.acq >> 32, 0x68: s.ready_said}[o]
    def set(s, i, o, v):
        if o >= 0x1000:
            step = 4 << s.stride; n, r = divmod(o - 0x1000, step); return s.m.bad('nvme: there is no doorbell at %x' % o) if r else s.bell(n >> 1, n & 1, v)
        if o == 0x14: return s.control(v)
        if o in (0x24, 0x28, 0x2C, 0x30, 0x34):
            if s.cc & 1 or s.rdy: s.m.bad('nvme: register %x is written while the controller runs' % o)
            if o == 0x24: s.aqa = v
            elif o < 0x30: s.asq = s.asq & ~(ONES << 8 * (o - 0x28)) | v << 8 * (o - 0x28)
            else: s.acq = s.acq & ~(ONES << 8 * (o - 0x30)) | v << 8 * (o - 0x30)
            return
        s.m.bad('nvme: register %x is written' % o)
    def control(s, v):
        old, s.cc = s.cc, v; diff = v ^ old
        if v & 0xFF00000E: s.m.bad('nvme: bits of CC are set that mean nothing')
        if old & 1:
            if diff & ~(1 | 3 << 14): s.m.bad('nvme: the settings are changed while the controller runs (%x)' % diff)
            if not v & 1:
                if not s.rdy and not s.cfs: s.m.bad('nvme: it is stopped before it has started')
                s.stop()
            elif v >> 14 & 3 and not old >> 14 & 3: s.goodbye(v >> 14 & 3)
        elif v & 1:
            if diff & ~1: s.m.bad('nvme: the settings come together with the switch')
            if s.rdy: s.m.bad('nvme: it is started before it has stopped')
            if v >> 4 & 7 or v >> 11 & 7 or v >> 14 & 3: s.m.bad('nvme: started with strange settings (%x)' % v)
            if not (s.cap >> 48 & 15) <= (v >> 7 & 15) <= (s.cap >> 52 & 15): s.m.bad('nvme: this size of a page is not possible')
            if (v >> 16 & 15, v >> 20 & 15) != (6, 4): s.m.bad('nvme: the size of the entries is wrong (%x)' % v)
            n = [(s.aqa >> k & 0xFFF) + 1 for k in (0, 16)]
            if min(n) < 2 or s.aqa & 0xF000F000: s.m.bad('nvme: the first queues are too small')
            if s.asq & 4095 or s.acq & 4095: s.m.bad('nvme: the first queues do not begin with a page')
            if s.m.own(s.asq, n[0] * 64, 'nvme: first queue') and s.m.own(s.acq, n[1] * 16, 'nvme: first answers') and any(s.m.rb(s.acq, n[1] * 16)): s.m.bad('nvme: the answers are not empty at the start')
            s.starts += 1; s.sq = {0: Queue(s.asq, n[0], cq=0)}; s.cq = {0: Queue(s.acq, n[1], bell=1)}; s.open = {}
            if s.stubborn == 'start': return
            if s.stubborn == 'broken': s.cfs = True; return
            s.m.at(s.m.now + s.ready_ns, s.up_now, s.life)
    def up_now(s, life):
        if life == s.life: s.rdy = True
    def stop(s):
        s.life += 1; s.resets += 1; s.cfs = False; s.shst = 0; s.sq = {}; s.cq = {}
        for data, _ in s.open.values(): [s.m.at(s.m.now + t, s.late, data) for t in (s.stops - 1, 6 * S, 40 * S) if t < s.stops or s.stubborn == 'stop'] # what is on the way still arrives
        s.open = {}
        if s.stubborn != 'stop': s.m.at(s.m.now + s.stops, s.down_now, s.life)
    def late(s, data): [s.m.wb(pa, b'\x5A' * n, 'nvme: what still arrives') for pa, n in data if s.path()[0].cfg[4] & 4]
    def down_now(s, life):
        if life == s.life: s.rdy = False
    def goodbye(s, how):
        if how != 1: s.m.bad('nvme: it is switched off without warning')
        if s.open: s.m.bad('nvme: it is told to end while it works')
        s.shst = 1; s.m.at(s.m.now + s.off, s.gone_now, s.life)
    def gone_now(s, life):
        if life == s.life: s.shst = 2; [d.flush() for d in s.spaces.values()]
    # ---- queues
    def bell(s, q, answers, v):
        if not s.cc & 1 or not s.rdy: return s.m.bad('nvme: a doorbell before the controller is ready')
        if s.shst: return s.m.bad('nvme: a doorbell after the end')
        Q = (s.cq if answers else s.sq).get(q)
        if not Q: return s.m.bad('nvme: a doorbell for queue %d, which does not exist' % q)
        have = (Q.tail - Q.head) % Q.size
        if answers:
            step = (v - Q.head) % Q.size
            if v >= Q.size or not 0 < step <= have: return s.m.bad('nvme: %d answers are taken from queue %d, there are %d' % (step, q, have))
            Q.head = v
        else:
            step = (v - Q.tail) % Q.size
            if v >= Q.size or not step or step > Q.size - 1 - have: return s.m.bad('nvme: queue %d gets %d commands, there is room for %d' % (q, step, Q.size - 1 - have))
            Q.tail = v; s.m.at(s.m.now + 700, s.fetch, q, s.life)
    def fetch(s, q, life):
        if life != s.life or s.cfs or s.gone: return
        Q = s.sq[q]
        while Q.head != Q.tail:
            if not s.master('a command is fetched'): return
            e = s.m.rb(Q.base + Q.head * 64, 64, 'nvme: command'); Q.head = (Q.head + 1) % Q.size; s.commands += 1; s.execute(q, struct.unpack('<16I', e))
    def pages(s, d, n):
        """The pieces of memory that a command names."""
        a, b = d[6] | d[7] << 32, d[8] | d[9] << 32; first = min(n, 4096 - a % 4096); out = [(a, first)]; n -= first
        if a & 3: s.m.bad('nvme: the memory of a command begins at %x' % a)
        if not n:
            if b: s.m.bad('nvme: a second address that is not needed')
        elif n <= 4096: out.append((b, n))
        else:
            if b & 7: s.m.bad('nvme: the list of pages begins at %x' % b)
            while n:
                if b % 4096 == 4088 and n > 4096: b = s.m.r64(b, 'nvme: list of pages')
                out.append((s.m.r64(b, 'nvme: list of pages'), min(n, 4096))); n -= min(n, 4096); b += 8
        if any(pa & 4095 for pa, _ in out[1:]): s.m.bad('nvme: a page of a command does not begin with a page')
        if len({pa for pa, _ in out}) < len(out): s.m.bad('nvme: a page is named twice')
        return out
    def execute(s, q, d):
        op, cid = d[0] & 255, d[0] >> 16
        if d[0] >> 8 & 255 or any(d[2:6]): s.m.bad('nvme: fields are set that mean nothing: %r' % (d[:6],))
        if (q, cid) in s.open: s.m.bad('nvme: two commands have the number %d' % cid)
        s.open[q, cid] = [], None; answer = lambda status=0, result=0, wait=s.answer, then=None: s.m.at(s.m.now + wait, s.finish, s.life, q, cid, status, result, then)
        s.log.append((q, op, d[10] | d[11] << 32, (d[12] & 0xFFFF) + 1))
        if q == 0:
            what = s.trouble.now('admin', op, 1)
            if what == 'silent': return
            if what: return answer(what)
            return s.admin(op, d, q, cid, answer)
        return s.data(op, d, q, cid, answer)
    def admin(s, op, d, q, cid, answer):
        rest = lambda n: s.m.bad('nvme: command %x: fields are set that mean nothing: %r' % (op, d[n:])) if any(d[n:]) else None
        if op == 6:
            rest(11); where = s.pages(d, 4096); s.open[q, cid] = where, None; what = d[10]; n = d[1]
            if what == 1: page = s.identity(); None if not n else s.m.bad('nvme: the controller has no number')
            elif what == 0:
                if not 0 < n <= s.names: return answer(0x400B)
                if n in s.broken: return answer(0x0006)
                page = s.space(n)
            else: s.m.bad('nvme: question %d' % what); return answer(0x4002)
            return answer(then=lambda: s.spread(where, page))
        if op == 9:
            rest(12); s.m.bad('nvme: setting %d' % d[10]) if d[10] != 7 else None
            if len(s.cq) > 1 or len(s.sq) > 1: s.m.bad('nvme: the number of queues comes too late'); return answer(0x4C)
            return answer(result=0x003F003F)
        if op in (1, 5):
            rest(12); n, size, base = d[10] & 0xFFFF, (d[10] >> 16) + 1, d[6] | d[7] << 32; mine = s.cq if op == 5 else s.sq
            if not n or n in mine or base & 4095 or not d[11] & 1 or size - 1 > s.cap & 0xFFFF or size < 2: s.m.bad('nvme: queue %d with %d entries at %x (%x)' % (n, size, base, d[11])); return answer(0x4101)
            s.m.own(base, size * (16 if op == 5 else 64), 'nvme: queue')
            if op == 5:
                if d[11] >> 16 or d[11] & 0xFFFC: s.m.bad('nvme: answers with interrupt %d' % (d[11] >> 16))
                if any(s.m.rb(base, size * 16)): s.m.bad('nvme: the answers are not empty at the start')
                s.cq[n] = Queue(base, size, bell=d[11] >> 1 & 1)
            else:
                if d[11] >> 16 not in s.cq or d[11] & 0xFFFE: s.m.bad('nvme: commands whose answers go nowhere (%x)' % d[11]); return answer(0x4100)
                s.sq[n] = Queue(base, size, cq=d[11] >> 16)
            return answer()
        s.m.bad('nvme: command %x for the controller' % op); answer(0x4001)
    def identity(s):
        b = bytearray(4096); struct.pack_into('<HH20s40s8s', b, 0, 0x144D, 0x144D, s.serial.encode().ljust(20), s.model.encode().ljust(40), b'1.0     '); b[77] = s.longest; struct.pack_into('<HI', b, 78, 1, s.version)
        struct.pack_into('<II', b, 84, 100_000, s.off_said); b[512] = 0x66; b[513] = 0x44; struct.pack_into('<I', b, 516, s.names); b[525] = s.cached; return bytes(b)
    def space(s, n):
        if n not in s.spaces: return bytes(4096)
        d = s.spaces[n]; b = bytearray(4096); struct.pack_into('<QQQ', b, 0, d.n, d.n, d.n // 3); f = s.formats - 1; b[25] = f; b[26] = f & 15 | f >> 4 << 5
        for i in range(s.formats): struct.pack_into('<I', b, 128 + 4 * i, (d.block.bit_length() - 1) << 16 | s.beside[n] if i == f else 7 << 16)
        return bytes(b)
    def spread(s, where, data):
        for pa, n in where: s.m.wb(pa, data[:n], 'nvme: data'); data = data[n:]
    def data(s, op, d, q, cid, answer):
        n, lba, count = d[1], d[10] | d[11] << 32, (d[12] & 0xFFFF) + 1; D = s.spaces.get(n)
        if not D: s.m.bad('nvme: there is no part %d' % n); return answer(0x400B)
        if op == 0:
            if any(d[6:]): s.m.bad('nvme: saving needs nothing else: %r' % (d[6:],))
            if not s.cached: s.m.bad('nvme: nothing has to be saved')
        elif op in (1, 2):
            if d[12] >> 16 or any(d[13:]): s.m.bad('nvme: fields are set that mean nothing: %r' % (d[12:],))
            if s.longest and count * D.block > 4096 << s.longest: s.m.bad('nvme: a command for %d bytes' % (count * D.block)); return answer(0x4002)
            if lba + count > D.n: s.m.bad('nvme: block %d is behind the end' % (lba + count)); return answer(0x4080)
        else: s.m.bad('nvme: command %x' % op); return answer(0x4001)
        what = s.trouble.now({0: 'flush', 1: 'write', 2: 'read'}[op], lba, count)
        if what == 'gone': s.gone = True; return
        if what == 'fatal': s.cfs = True; return
        where = s.pages(d, count * D.block) if op else []
        if op == 2: s.open[q, cid] = where, None; s.m.at(s.m.now + s.answer // 2, s.early, s.life, q, cid, where)
        if what == 'silent': return
        if what: return answer(what)
        def then():
            if op == 0: D.flush()
            elif op == 2: s.spread(where, b''.join(D.get(lba + i) for i in range(count)))
            else:
                b = b''.join(s.m.rb(pa, k, 'nvme: data') for pa, k in where)
                for i in range(count): D.put(lba + i, b[i * D.block:(i + 1) * D.block], s.cached)
        answer(then=then, wait=s.answer + count * 100)
    def early(s, life, q, cid, where):
        if life == s.life and (q, cid) in s.open: [s.m.wb(pa, b'\x69' * n, 'nvme: data') for pa, n in where]
    def finish(s, life, q, cid, status, result, then):
        if life != s.life or s.cfs or s.gone or not s.master('an answer'): return
        Q = s.sq[q]; A = s.cq[Q.cq]
        if (A.tail + 1) % A.size == A.head: return s.m.bad('nvme: nobody takes the answers')
        if then: then()
        s.open.pop((q, cid), None); at = A.base + 16 * A.tail; s.m.wb(at, struct.pack('<IIHH', result, 0x13579BDF, Q.head, q), 'nvme: answer'); s.m.wb(at + 12, struct.pack('<HH', cid, status << 1 | A.phase), 'nvme: answer')
        A.tail = (A.tail + 1) % A.size
        if not A.tail: A.phase ^= 1
        if A.bell: s.signal()
    def power_off(s): [d.cache.clear() for d in s.spaces.values()]

# ---------------------------------------------------------------- SATA
class Sata:
    """A drive at the end of a cable. boot: from when on it answers, after the start of the computer; rest: after a new link"""
    def __init__(s, sectors=6_000_000, block=512, physical=4096, model='Model of a hard disk', serial='WD-0001', boot=0, rest=30 * MS, answer=150 * US, cached=True, kind='disk', words=None, old=False):
        s.d = Store(sectors, block); s.block, s.physical, s.model, s.serial, s.boot, s.rest, s.answer, s.cached, s.kind, s.words, s.old = block, physical, model, serial, boot, rest, answer, cached, kind, words or {}, old
        s.trouble = Trouble(); s.standby = 0; s.log = []; s.spinning = True
    signature = property(lambda s: {'disk': 0x101, 'cd': 0xEB140101, 'multiplier': 0x96690101}[s.kind])
    def identity(s):
        w = [0] * 256; w[0] = 0x0040; text = lambda at, t, n: [w.__setitem__(at + i, t.ljust(n)[2 * i:2 * i + 2].encode()[0] << 8 | t.ljust(n)[2 * i:2 * i + 2].encode()[1]) for i in range(n // 2)]
        text(10, s.serial.rjust(20), 20); text(23, '01.01A01', 8); text(27, s.model, 40); w[49] = 0x2F00; w[53] = 7; small = min(s.d.n, 0xFFFFFFF); w[60], w[61] = small & 0xFFFF, small >> 16; w[75] = 31; w[76] = 0xE70E; w[80] = 0x07F0; w[82] = 0x346B; w[83] = 0x4123 | (not s.old) << 10 | 1 << 13; w[88] = 0x407F
        for i in range(4): w[100 + i] = s.d.n >> 16 * i & 0xFFFF
        ratio = s.physical // s.block; w[106] = 0x4000 | (ratio > 1) << 13 | (s.block > 512) << 12 | (ratio.bit_length() - 1); w[117], w[118] = (s.block // 2, 0) if s.block > 512 else (0, 0); w[217] = 7200
        for k, v in s.words.items(): w[k] = v
        b = struct.pack('<255H', *w[:255]) + b'\xA5'; return b + bytes([-sum(b) & 255])

X, N = 1 << 26, 1 << 16
class Link:
    """One port of the controller."""
    def __init__(s, c, n, drive):
        s.c, s.n, s.drive = c, n, drive; s.clb = s.fb = 0x7E000000 + n * 0x1000; s.is_ = s.ie = s.sctl = s.serr = s.ci = 0; s.cr = s.fr = False; s.waiting = s.halted = False; s.life = 0; s.stuck = None; s.resets = s.asked_at = s.since = 0
        up = not c.sss; s.cmd = 4 | up << 1; s.det = 3 if drive and up else 0; s.tfd = 0x50 if s.det and drive.boot <= 0 else 0x80 if s.det else 0x7F; s.sig = drive.signature if s.det and s.tfd == 0x50 else ONES
    m = property(lambda s: s.c.m)
    def begin(s): # the computer has just been started
        if s.det == 3 and s.drive.boot > 0: s.serr = X | N; s.m.at(s.drive.boot, s.message, s.life)
    def name(s): return 'ahci: port %d' % s.n
    def status(s): return s.is_ | (s.serr & X and 1 << 6) | (s.serr & N and 1 << 22)
    def get(s, r):
        if r in (0, 4): return s.clb >> 8 * r & ONES
        if r in (8, 12): return s.fb >> 8 * (r - 8) & ONES
        if r == 0x18: return s.cmd | s.fr << 14 | s.cr << 15
        v = {0x10: s.status, 0x14: lambda: s.ie, 0x20: lambda: s.tfd, 0x24: lambda: s.sig, 0x28: lambda: s.det | (0x130 if s.det == 3 else 0), 0x2C: lambda: s.sctl, 0x30: lambda: s.serr, 0x38: lambda: s.ci}.get(r)
        if v: return v()
        s.m.bad('%s: register %x is read' % (s.name(), r)); return 0
    def set(s, r, v):
        if r in (0, 4):
            if s.cmd & 1 or s.cr: s.m.bad('%s: the list of commands is moved while it is used' % s.name())
            s.clb = s.clb & ~(ONES << 8 * r) | v << 8 * r
        elif r in (8, 12):
            if s.cmd & 16 or s.fr: s.m.bad('%s: the area for messages is moved while it is used' % s.name())
            s.fb = s.fb & ~(ONES << 8 * (r - 8)) | v << 8 * (r - 8)
        elif r == 0x10: s.is_ &= ~v; s.c.look(s)
        elif r == 0x14:
            if v & ~0xFDC000FF: s.m.bad('%s: interrupts that do not exist: %x' % (s.name(), v & ~0xFDC000FF))
            s.ie = v; s.c.look(s)
        elif r == 0x18: s.command(v)
        elif r == 0x2C: s.reset(v)
        elif r == 0x30:
            s.serr &= ~v
            if s.waiting: s.message(s.life)
            s.c.look(s)
        elif r == 0x38: s.issue(v)
        else: s.m.bad('%s: register %x is written' % (s.name(), r))
    def command(s, v):
        old = s.cmd; now = s.m.now; allowed = bit(0, 1, 2, 3, 4, 17, 23, 24, 25, 26, 27, 28, 29, 30, 31)
        if not s.c.sss: v |= 2
        v = v & allowed | old & ~allowed | 4; s.cmd = v & ~(8 | 15 << 28)
        if v & 8: s.m.bad('%s: a waiting command is thrown away' % s.name())
        if v >> 28:
            if now < s.asked_at: s.m.bad('%s: the link is woken twice' % s.name())
            s.asked_at = now + 100 * US
        if v & bit(24, 25, 26, 27, 17): s.m.bad('%s: %x is switched on' % (s.name(), v & bit(24, 25, 26, 27, 17)))
        if old & 1 and not v & 1:
            s.ci = 0; s.life += 1; s.halted = False
            if s.stuck != 'commands': s.m.at(now + 40 * US, s.stopped, s.life)
        if old & 16 and not v & 16:
            if v & 1 or s.cr: s.m.bad('%s: messages are switched off while commands run' % s.name())
            if s.stuck != 'messages': s.m.at(now + 20 * US, s.silent)
        if v & 16 and not old & 16:
            if s.fb & 255: s.m.bad('%s: the area for messages begins at %x' % (s.name(), s.fb))
            if s.fr and s.stuck != 'messages': s.m.bad('%s: messages are switched on before they are off' % s.name())
            s.m.own(s.fb, 256, s.name() + ': area for messages'); s.fr = True
            if s.waiting: s.message(s.life)
        if v & 1 and not old & 1:
            if s.serr & 0xFFFF or s.is_ & 0x79000000: s.m.bad('%s: commands are switched on, but the last errors are still there (%x, %x)' % (s.name(), s.serr, s.is_))
            if s.cr: s.m.bad('%s: commands are switched on before they are off' % s.name())
            if not old & 16: s.m.bad('%s: commands without messages' % s.name())
            if s.det != 3 or s.tfd & 0x88: s.m.bad('%s: commands are switched on without a drive that waits for them (%d, %x)' % (s.name(), s.det, s.tfd))
            if s.clb & 1023: s.m.bad('%s: the list of commands begins at %x' % (s.name(), s.clb))
            s.m.own(s.clb, 32 * s.c.slots, s.name() + ': list of commands'); s.cr = True
        if v & 2 and not old & 2: s.connect()
    def stopped(s, life):
        if life == s.life or not s.cmd & 1: s.cr = False
    def silent(s):
        if not s.cmd & 16: s.fr = False
    def reset(s, v):
        old, s.sctl = s.sctl, v; now = s.m.now
        if v & 15 == old & 15: return
        if s.cmd & 1: s.m.bad('%s: a new link while commands run' % s.name())
        if v & 15 == 1: s.det = 0; s.tfd = 0x7F; s.sig = ONES; s.life += 1; s.waiting = s.halted = s.cr = False; s.since = now; s.stuck = None if s.stuck in ('busy', 'commands') else s.stuck
        elif v & 15 == 0:
            if now - s.since < MS: s.m.bad('%s: the request for a new link is too short (%.2f ms)' % (s.name(), (now - s.since) / MS))
            s.resets += 1; s.m.at(now + s.c.comes, s.connect)
        else: s.m.bad('%s: a strange request for the link: %x' % (s.name(), v))
    def connect(s):
        if not s.drive or not s.cmd & 2 or s.sctl & 15 or s.drive.kind == 'none': return
        s.life += 1; s.det = 3; s.serr |= X | N; s.tfd = 0x80; s.waiting = False; s.c.look(s)
        if s.stuck != 'busy for ever': s.m.at(max(s.m.now + s.drive.rest, s.drive.boot), s.message, s.life)
    def message(s, life):
        """The first message of the drive tells what it is. It is not accepted before the last one has been acknowledged."""
        if life != s.life or s.det != 3: return
        s.waiting = True
        if s.serr & X or not s.fr: return
        if not s.c.master('a message'): return
        s.waiting = False; s.tfd = 0x150; s.sig = s.drive.signature; s.m.wb(s.fb + 0x40, struct.pack('<20s', b'\x34\x00\x50\x01'), s.name() + ': message'); s.is_ |= 1; s.c.look(s)
    def unplug(s): s.life += 1; s.drive = None; s.det = 0; s.tfd = 0x7F; s.sig = ONES; s.serr |= N; s.waiting = False; s.c.look(s)
    def plug(s, drive): s.drive = drive; s.connect()
    # ---- commands
    def issue(s, v):
        if not s.cmd & 1 or not s.cr: return s.m.bad('%s: a command is given while none are taken' % s.name())
        if s.halted: s.m.bad('%s: a command is given after a failure that has not been acknowledged' % s.name())
        if v & s.ci: s.m.bad('%s: a command is given twice' % s.name())
        if v >> s.c.slots: s.m.bad('%s: there is no place %x' % (s.name(), v))
        if s.ci: s.m.bad('%s: two commands at the same time' % s.name())
        s.ci |= v; s.m.at(s.m.now + 500, s.start, (v & -v).bit_length() - 1, s.life)
    def start(s, slot, life):
        if life != s.life or s.det != 3 or s.tfd & 0x88 or not s.c.master('a command is fetched'): return
        h = struct.unpack('<HHIII4I', s.m.rb(s.clb + 32 * slot, 32, s.name() + ': command')); flags, pieces, done, at = h[0], h[1], h[2], h[3] | h[4] << 32
        if flags & ~0x40 != 5 or any(h[5:]) or done: s.m.bad('%s: the head of a command: %r' % (s.name(), h))
        if at & 127: s.m.bad('%s: a command lies at %x' % (s.name(), at))
        f = s.m.rb(at, 64, s.name() + ': command'); op, dev = f[2], f[7]; lba = int.from_bytes(f[4:7] + f[8:11], 'little'); count = f[12] | f[13] << 8; s.tfd = 0xD0; d = s.drive
        if f[0] != 0x27 or f[1] != 0x80 or f[3] or f[11] or any(f[14:]): s.m.bad('%s: message to the drive: %s' % (s.name(), f[:20].hex()))
        where = []
        for i in range(pieces):
            a, b, res, n = struct.unpack('<IIII', s.m.rb(at + 0x80 + 16 * i, 16, s.name() + ': list of pieces')); pa = a | b << 32
            if pa & 1 or res or n >> 22 or not n & 1: s.m.bad('%s: a piece of %x bytes at %x' % (s.name(), n + 1, pa))
            if not s.c.wide and pa + n >> 32: s.m.bad('%s: %x cannot be reached' % (s.name(), pa))
            where.append((pa, n + 1))
        if not s.c.wide and (at >> 32 or s.clb >> 32 or s.fb >> 32): s.m.bad('%s: a command that cannot be reached' % s.name())
        total = sum(n for _, n in where); d.log.append((op, lba, count)); need = 512 if op == 0xEC else count * d.block if op in (0x25, 0x35) else 0; what = d.trouble.now({0xEC: 'identify', 0x25: 'read', 0x35: 'write', 0xEA: 'flush', 0xE0: 'standby'}.get(op), lba, count)
        if op not in (0xEC, 0x25, 0x35, 0xEA, 0xE0) or op != 0xEC and dev != 0x40 or op not in (0x25, 0x35) and (lba or count): s.m.bad('%s: command %x (%x, %x, %x)' % (s.name(), op, dev, lba, count)); what = 0x0451
        if total != need: s.m.bad('%s: command %x moves %d bytes, there is room for %d' % (s.name(), op, need, total)); what = 0x0451
        if (flags >> 6 & 1) != (op == 0x35): s.m.bad('%s: command %x goes in the wrong direction' % (s.name(), op))
        if op in (0x25, 0x35) and lba + count > d.d.n: s.m.bad('%s: sector %d is behind the end' % (s.name(), lba + count)); what = 0x1051
        if op in (0x25, 0x35) and not count: s.m.bad('%s: nothing is to be moved' % s.name())
        if op == 0xEC and d.kind != 'disk': what = 0x0451
        if op in (0x25, 0xEC): s.m.at(s.m.now + d.answer // 2, s.early, life, where)
        if what == 'silent': return
        if what in ('busy', 'busy for ever'): s.stuck = what; return
        if what == 'gone': return s.unplug()
        s.m.at(s.m.now + d.answer + count * 200, s.finish, life, slot, op, lba, count, where, what, at)
    def early(s, life, where):
        if life == s.life: [s.m.wb(pa, b'\x69' * n, s.name() + ': data') for pa, n in where]
    def finish(s, life, slot, op, lba, count, where, what, at):
        if life != s.life or not s.c.master('data'): return
        d = s.drive
        if what == 'garbled': s.halted = True; s.serr |= 0x00200300; s.is_ |= 1 << 27; return s.c.look(s) # the cable has spoiled the data. The drive itself has not said anything
        if what == 'fault': s.tfd = 0x70; s.ci &= ~(1 << slot); s.is_ |= 1; s.m.wb(s.fb + 0x40, struct.pack('<BBBB16x', 0x34, 0x40, 0x70, 0), s.name() + ': message'); return s.c.look(s) # it says so in a bit that the controller does not look at
        if what: s.serr |= 0x00400100 if what >> 15 else 0; s.halted = True; s.tfd = what; s.is_ |= 1 << 30 | 1; s.m.wb(s.fb + 0x40, struct.pack('<BBBB16x', 0x34, 0x40, what & 255, what >> 8), s.name() + ': message'); return s.c.look(s) # everything stops here
        if op in (0x25, 0xEC):
            b = d.identity() if op == 0xEC else b''.join(d.d.get(lba + i) for i in range(count))
            for pa, n in where: s.m.wb(pa, b[:n], s.name() + ': data'); b = b[n:]
        elif op == 0x35:
            b = b''.join(s.m.rb(pa, n, s.name() + ': data') for pa, n in where)
            for i in range(count): d.d.put(lba + i, b[i * d.block:(i + 1) * d.block], d.cached)
        else:
            d.d.flush()
            if op == 0xE0: d.standby += 1
        s.m.wb(s.clb + 32 * slot + 4, struct.pack('<I', sum(n for _, n in where)), s.name() + ': length')
        s.tfd = 0x50; s.ci &= ~(1 << slot); s.is_ |= 2 if op == 0xEC else 1; s.m.wb(s.fb + (0x20 if op == 0xEC else 0x40), struct.pack('<BBBB16x', 0x5F if op == 0xEC else 0x34, 0x40, 0x50, 0), s.name() + ': message'); s.c.look(s)

class Ahci(Dev):
    """drives: port -> drive. state: 'off', 'running' (the firmware has left it running); handoff: None, or what happens when the firmware is asked to
    leave: 'quick', 'busy', 'never' or 'deaf'. comes: how long a new link takes. disabled: ports that the firmware has switched
    off (4) or has not finished to reset (1)"""
    def __init__(s, drives=None, ports=6, said=None, slots=32, wide=True, sss=False, state='off', handoff=None, msi='msi', at=(0x17, 0), size=0x2000, comes=5 * MS, disabled=(), old=False, **k):
        s.comes = comes; s.wide, s.sss, s.slots, s.ports, s.state, s.handoff = wide, sss, slots, ports, state, handoff
        super().__init__(0x7AE28086, 0x010601, at=at, bars={**({0: (0x2000, M32), 1: (0x100, M32), 2: (8, IO), 3: (4, IO), 4: (32, IO)} if old else {}), 5: (size, M32)}, msi=msi, **k); s.drives = drives or {}
        s.link = {n: Link(s, n, s.drives.get(n)) for n in range(ports)}; s.said = (1 << ports) - 1 if said is None else said; s.ghc = 0; s.his = 0; s.resetting = 0; s.stuck = False; s.resets = 0; s.storm = []; s.bohc = 1 if handoff else 0; s.asked = None
        if handoff: s.ghc = 2
        if state == 'running':
            s.ghc |= 1 << 31
            for l in s.link.values():
                l.cmd |= 16; l.fr = True
                if l.det and l.n not in disabled: l.cmd |= 1; l.cr = True
        for n, how in dict(disabled).items(): l = s.link[n]; l.sctl, l.det, l.tfd, l.sig = 0x300 | how, how & 4, 0x7F, ONES
    def join(s, m, up=None): super().join(m, up); [l.begin() for l in s.link.values()]
    def free(s, o):
        if s.bohc & 1 and o not in (0x24, 0x28, 4) and not (s.asked is not None and s.m.now - s.asked > (2 * S if s.bohc & 16 else 25 * MS)): s.m.bad('ahci: register %x while the firmware uses the controller' % o)
        if not s.ghc >> 31 and o != 4: s.m.bad('ahci: register %x before AHCI is switched on' % o)
        if s.resetting: s.m.bad('ahci: register %x during the reset' % o) if o != 4 else None
    def get(s, i, o):
        s.free(o)
        if o >= 0x100:
            l = s.link.get(o - 0x100 >> 7)
            if not l or not (s.said or (1 << s.ports) - 1) >> l.n & 1: s.m.bad('ahci: port %d does not exist' % (o - 0x100 >> 7)); return 0
            return l.get(o & 0x7F)
        if o == 0: return s.ports - 1 | s.slots - 1 << 8 | s.sss << 27 | 1 << 30 | s.wide << 31
        if o == 4: return s.ghc | bool(s.resetting)
        if o in (8, 0xC, 0x10, 0x24, 0x28): return {8: s.his, 0xC: s.said, 0x10: 0x10301, 0x24: bool(s.handoff), 0x28: s.bohc}[o]
        s.m.bad('ahci: register %x is read' % o); return 0
    def set(s, i, o, v):
        s.free(o)
        if o >= 0x100:
            l = s.link.get(o - 0x100 >> 7)
            return l.set(o & 0x7F, v) if l and (s.said or (1 << s.ports) - 1) >> l.n & 1 else s.m.bad('ahci: port %d does not exist' % (o - 0x100 >> 7))
        if o == 4:
            if v & 0x7FFFFFFC: s.m.bad('ahci: bits of GHC are set that mean nothing')
            if s.bohc & 1 and s.asked is None and (v ^ s.ghc) & 3: s.m.bad('ahci: the settings are changed while the firmware uses the controller')
            if v & 1: s.resetting = 1; s.resets += 1; s.m.at(s.m.now + 20 * MS, s.fresh) if s.stuck != 'for ever' else None; return
            on = v & ~s.ghc & 2; s.ghc = v & 0x80000002
            if on and s.his: s.ring()
        elif o == 8:
            s.his &= ~v; again = [l for l in s.link.values() if l.status() & l.ie]
            for l in again: s.his |= 1 << l.n
            if s.his and s.ghc & 2: s.ring()
        elif o == 0x28 and s.handoff:
            if v & ~3 & ~s.bohc: s.m.bad('ahci: strange request to the firmware: %x' % v)
            if v & 2 and s.asked is None: s.asked = s.m.now; s.bohc |= 2; s.m.at(s.m.now + 10 * MS, s.busy) if s.handoff in ('busy', 'never') else s.m.at(s.m.now + 5 * MS, s.leave) if s.handoff == 'quick' else None
        else: s.m.bad('ahci: register %x is written' % o)
    def busy(s): s.bohc |= 16; s.m.at(s.m.now + 900 * MS, s.leave) if s.handoff == 'busy' else None
    def leave(s): s.bohc = 2
    def fresh(s):
        s.resetting = 0; s.ghc = 0; s.his = 0; s.stuck = False
        for l in s.link.values():
            l.life += 1; l.is_ = l.ie = l.sctl = l.serr = l.ci = 0; l.cr = l.fr = False; l.cmd = 4 | (not s.sss) << 1; l.det = 0; l.tfd = 0x7F; l.sig = ONES; l.stuck = None; s.m.at(s.m.now + 5 * MS, l.connect)
    def look(s, l):
        if l.status() & l.ie and not s.his >> l.n & 1:
            s.his |= 1 << l.n
            if s.ghc & 2: s.ring()
    def ring(s):
        s.storm = [t for t in s.storm if t > s.m.now - MS] + [s.m.now]
        if len(s.storm) > 60: return s.m.bad('ahci: interrupts without end')
        s.signal()
    def woken(s): s.fresh(); s.bohc = 0

# ---------------------------------------------------------------- the computer
def in_use(d): return d.starts if isinstance(d, Nvme) else any(l.drive and l.drive.log for l in d.link.values() if isinstance(l.drive, Sata))
class Computer(Machine):
    """devices: what is on the bus, as a function that makes it. small: a computer whose whole memory lies below 4 GB"""
    def __init__(s, devices, small=False, msi=True, seed=1, fail=0):
        if small: machine.PHYS, machine.HEAP = 0x40000000, 0x30000000
        s.devs = devices() + [stranger(n, cls) for n, cls in enumerate((0x010801, 0x110802, 0x010602, 0x110601))]; s.msi_on, s.short = msi, fail; s.maps = []
        s.rng = random.Random(seed); s.want = {}; s.unsure = set(); s.play = None; s.mapped = set(); s.accesses = 0
        super().__init__('disk', ('kernel/drivers/ahci.c', 'kernel/drivers/nvme.c', 'kernel/drivers/vmd.c', 'kernel/drivers/pci.c'), (
            ((ctypes.c_uint32, ctypes.c_uint32), s.cfg_read), ((None, ctypes.c_uint32, ctypes.c_uint32), s.cfg_write), ((None, ctypes.c_uint64, ctypes.c_uint64), s.map), ((None,), lambda: s.play())))
        u32, u64, L = ctypes.c_uint32, ctypes.c_uint64, s.lib; L.shim_rw.argtypes = [ctypes.c_int, u64, u32, u64, ctypes.c_int]; L.shim_text.restype = ctypes.c_char_p; L.shim_number.restype = u64; L.shim_driver.restype = ctypes.c_char_p; L.shim_sleep.argtypes = [u64]
        s.virtual = (u64 * 1024).in_dll(L, 'shim_scattered'); u64.in_dll(L, 'shim_end').value = 1 << 31 if small else 16 << 30; u64.in_dll(L, 'shim_heap_phys').value = machine.HEAP; s.number('shim_msi', int(msi)); s.number('shim_fail', fail); low, high, bus = 0xA0000000, 0x6000000000, 1
        for d in s.devs: d.join(s)
        def place(devs, low, high, bus, top=True): # the firmware gives out addresses
            for d in devs:
                for i, (size, kind) in d.bars.items():
                    if kind & 1: continue
                    if kind & 6 == 4 and top: high = (high + size - 1) // size * size; d.set_base(i, high); high += size
                    else: low = (low + size - 1) // size * size; d.set_base(i, low); low += size
                if not isinstance(d, Vmd): d.cfg[4] |= 6 if d.port is not None or getattr(d, 'state', 'off') != 'off' else 2
                if d.port is not None: start = low = low + 0xFFFFF & ~0xFFFFF; sec = bus; bus += 1; low, high, bus = place(d.below, low, high, bus, False); low = low + 0xFFFFF & ~0xFFFFF; d.cfg[0x18] = bus - 1 << 16 | sec << 8; d.cfg[0x20] = (low - 1 & 0xFFF00000 | start >> 16) if low > start else 0xFFF0
                elif isinstance(d, Vmd): s.leave_behind(d.below, d.base(2))
            return low, high, bus
        place(s.devs, low, high, bus)
    def leave_behind(s, devs, at):
        """What the firmware has done behind a VMD controller is of no use, and in some computers it is worse than nothing."""
        any_of = s.rng.choice; high = at >> 16 & 0xFFF0
        for d in devs:
            for i, (size, kind) in d.bars.items(): d.set_base(i, any_of((0, at, at + size)) // size * size if not kind & 1 else any_of((0, 0x3000)))
            d.cfg[4] |= any_of((0, 2, 6, 7)); d.cfg[0x30 if d.port is None else 0x38] = any_of((0, at | 1, at + 0x100000 | 1))
            if d.port is not None:
                d.cfg[0x18] = any_of((0, 0x030100, 0x010100, 0xFF0100)); d.cfg[0x20] = any_of((0, high << 16 | high)); d.cfg[0x1C] = any_of((0x01F1, 0x3131, 0xF101)); d.cfg[0x30] = any_of((0, 0xFFFF0000))
                d.cfg[0x24], d.cfg[0x28], d.cfg[0x2C] = any_of(((0x1FFF1, 0, 0), (high + 0x100 << 16 | high | 0x10001, 0, 0), (0xFFF10001, 0, ONES))); d.cfg[0x3C] |= any_of((0, 0x180000, 0x040000)); s.leave_behind(d.below, at)
    def all(s, kind=Dev): return [x for d in s.devs for x in d.everything() if isinstance(x, kind)]
    # ---- the bus
    def spend(s, ns):
        end = s.now + ns
        while s.now < end: s.step(end)
    def cfg_read(s, a):
        s.spend(900); d = find(s.devs, 0, a >> 16 & 255, a >> 11 & 31, a >> 8 & 7)
        if not a >> 31 or a & 3: s.bad('PCI address %x' % a)
        return d.cfg_read(a & 0xFC) if d else ONES
    def cfg_write(s, a, v):
        s.spend(900); d = find(s.devs, 0, a >> 16 & 255, a >> 11 & 31, a >> 8 & 7)
        if not d: return s.bad('the configuration of something is written that does not exist: %x' % a)
        d.cfg_write(a & 0xFC, v)
    def map(s, pa, size): s.maps.append((pa, pa + size))
    def who(s, pa, how):
        if pa & 3: s.bad('%s of %x' % (how, pa)); return None
        if not any(a <= pa < b for a, b in s.maps): s.bad('%s of %x, which has not been mapped' % (how, pa)); return None
        a = [x for d in s.devs for x in d.answers(pa)]; s.accesses += 1
        if len(a) > 1: s.bad('%s of %x: %d devices answer' % (how, pa, len(a))); return None
        if not a: s.bad('%s of %x: nobody answers' % (how, pa)) if not any(d.gone for d in s.all()) else None; return None
        return a[0]
    def read(s, pa): s.spend(400); a = s.who(pa, 'read'); return a[0].load(a[1], a[2]) & ONES if a else ONES
    def write(s, pa, v):
        s.spend(80); a = s.who(pa, 'write')
        if a: a[0].store(a[1], a[2], v)
    # ---- what programs do
    def drives(s): return [(s.lib.shim_text(i, 0).decode(), s.lib.shim_text(i, 1).decode(), s.lib.shim_text(i, 2).decode(), s.lib.shim_number(i, 0), s.lib.shim_number(i, 1), s.lib.shim_number(i, 2)) for i in range(s.lib.shim_disks())]
    def buffer(s, n, off):
        """Pages from everywhere, a few of them beside each other."""
        pages = []; need = (off + n + 4095) // 4096
        while len(pages) < need:
            p = s.rng.randrange(PAGES); run = s.rng.choice((1, 1, 2, 5))
            for k in range(p, min(p + run, PAGES)):
                if s.used[k] or len(pages) == need: break
                s.used[k] = 1; pages.append(k); s.mem[k * 4096:k * 4096 + 4096] = b'\xC3' * 4096
        how = s.rng.randrange(4) # neighbours do not always come in their order
        if how == 1: pages = [p for i in range(0, len(pages), 4) for p in pages[i:i + 4:2] + pages[i + 1:i + 4:2]]
        if how == 2: pages.reverse()
        for i, p in enumerate(pages): s.virtual[i] = machine.PHYS + p * 4096
        return pages
    def move(s, i, lba, n, data=None, off=0, block=512):
        """Read or write n sectors -> error, data. Nothing beside them in memory may change."""
        size = n * 512; pages = s.buffer(size, off); view = lambda: b''.join(bytes(s.mem[p * 4096:p * 4096 + 4096]) for p in pages)
        if data is not None:
            whole = b'\xC3' * off + data + b'\xC3' * (len(pages) * 4096 - off - size)
            for k, p in enumerate(pages): s.mem[p * 4096:p * 4096 + 4096] = whole[k * 4096:k * 4096 + 4096]
        r = s.lib.shim_rw(i, lba, n, off, data is not None); v = view()
        if v[:off] + v[off + size:] != b'\xC3' * (len(pages) * 4096 - size): s.bad('memory beside the data has been changed')
        if data is not None and v[off:off + size] != data: s.bad('data that is written has been changed')
        for k, p in enumerate(pages): s.used[p] = 0; s.virtual[k] = 0; s.mem[p * 4096:p * 4096 + 4096] = b'\xDD' * 4096
        return r, v[off:off + size]
    def random(s, n): return s.rng.randbytes(n * 512)
    def put(s, i, lba, n, off=0):
        d = s.random(n); r, _ = s.move(i, lba, n, d, off); w = s.want.setdefault(i, {})
        for k in range(n): (w.__setitem__(lba + k, d[k * 512:k * 512 + 512]), s.unsure.discard((i, lba + k))) if not r else s.unsure.add((i, lba + k))
        return r
    def expected(s, i, lba, n, store):
        w = s.want.get(i, {}); per = store.block // 512
        return b''.join(w.get(l) or store.fresh(l // per)[l % per * 512:l % per * 512 + 512] for l in range(lba, lba + n))
    def right(s, i, store, lba, n, off=0): r, d = s.move(i, lba, n, off=off); return not r and d == s.expected(i, lba, n, store)
    def flush(s, i): return s.lib.shim_flush(i)
    def sleep(s, ns): s.lib.shim_sleep(int(ns))
    def kept(s, i, store):
        """Is on the drive what has been written, and nothing else?"""
        per = store.block // 512; w = s.want.get(i, {}); touched = {l * per + k for l in store.safe for k in range(per)}
        return all(l in w or (i, l) in s.unsure for l in touched) and all((store.safe.get(l // per) or b'')[l % per * 512:l % per * 512 + 512] == d for l, d in w.items() if (i, l) not in s.unsure)

    def finish(s, name):
        for d in s.devs:
            if isinstance(d, Vmd) and s.lib.shim_driver(*d.at) == b'vmd': d.tidy()
            if d.stranger or isinstance(d, (Nvme, Ahci)) and in_use(d): got = s.lib.shim_driver(*d.at).decode(); want = '' if d.stranger else 'nvme' if isinstance(d, Nvme) else 'ahci'; s.bad('%s: its driver is %r, not %r' % (d.name, got, want)) if got != want and not (s.short and got == 'nobody has seen it') else None
        if s.number('shim_dark', kind=ctypes.c_uint64) > 50 * US: s.bad('interrupts were off for %.2f ms' % (s.number('shim_dark', kind=ctypes.c_uint64) / MS))

def drives(name=None, **options):
    """A scene: a function that plays the part of the programs, on a computer with the given devices."""
    def deco(f):
        def begin(m): m.play = lambda: (f(m), m.over())
        SCENES[name or f.__name__] = begin, options; return f
    return deco
