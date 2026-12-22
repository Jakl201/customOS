"""A strict model of an xHCI controller with USB devices, made to find mistakes that virtual machines forgive.

The kernel's own driver files are compiled for this computer (see shim.c) and work with this model instead of hardware. The
model follows the xHCI 1.2 and USB 2.0 specifications and writes down everything the driver should not have done: wrong or
reserved bits, commands in the wrong state, too little time after a reset, memory that is not its own, and so on."""
import ctypes, heapq, os, struct, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(os.path.dirname(HERE))
PHYS = 0x4_8000_0000; PAGES = 4096; CAPLEN, RT, DB, EXT = 0x80, 0x2000, 0x3000, 0x8000; MS = 1_000_000
FULL, LOW, HIGH = 1, 2, 3
OK, BABBLE, NOANSWER, TRB_ERROR, STALL, SHORT, NOT_ENABLED, STATE, RING_STOPPED, ABORTED, STOPPED = 1, 3, 4, 5, 6, 13, 12, 19, 24, 25, 26

def library(build_dir):
    """Compile the driver together with the stand-in kernel."""
    sys.path.insert(0, ROOT); import build
    os.makedirs(build_dir, exist_ok=True); out = os.path.join(build_dir, 'usbmodel' + ('.dll' if os.name == 'nt' else '.so'))
    src = [os.path.join(ROOT, *p.split('/')) for p in ('kernel/drivers/xhci.c', 'kernel/drivers/usb.c', 'kernel/drivers/usb_hid.c', 'kernel/arch/dmar.c', 'lib/string.c', 'tools/usbmodel/shim.c')]
    dep = src + [__file__] + [os.path.join(d, f) for d in (HERE, os.path.join(ROOT, 'kernel', 'include'), os.path.join(ROOT, 'include', 'nova')) for f in os.listdir(d) if f.endswith('.h')]
    if os.path.exists(out) and all(os.path.getmtime(d) < os.path.getmtime(out) for d in dep): return out
    cc = [build.tool('clang'), '-std=gnu17', '-O1', '-g', '-ffreestanding', '-fno-builtin', '-fno-stack-protector', '-fno-strict-aliasing', '-fsanitize=undefined', '-fno-sanitize=alignment', '-fsanitize-trap=undefined', '-Wall', '-Wno-unused-parameter', '-I' + HERE, '-I' + os.path.join(ROOT, 'kernel', 'include'), '-I' + os.path.join(ROOT, 'include'), '-I' + os.path.join(ROOT, 'lib')]
    if os.name == 'nt':
        obj = [os.path.join(build_dir, 'usbmodel-' + os.path.basename(s) + '.obj') for s in src]
        for s, o in zip(src, obj): subprocess.run(cc + ['-target', 'x86_64-pc-windows-msvc', '-mno-stack-arg-probe', '-c', s, '-o', o], check=True)
        subprocess.run([build.tool('lld-link'), '/dll', '/noentry', '/nodefaultlib', '/debug', '/ignore:4217', '/out:' + out] + obj, check=True)
    else: subprocess.run(cc + ['-fPIC', '-shared', '-nostdlib', *src, '-o', out], check=True)
    return out

# ---------------------------------------------------------------- devices
class Dev:
    """A device with descriptors; `quirks` make it behave like the less well made ones."""
    def __init__(s, name, speed, device, config, reports=None, hub=0, tt=0, mps0=None, **quirks):
        s.name, s.speed, s.config, s.reports, s.q = name, speed, config, reports or {}, quirks; s.mps0 = mps0 or (64 if speed == HIGH else 8)
        s.device = struct.pack('<BBHBBBBHHHBBBB', 18, 1, 0x200 if speed == HIGH else 0x110, device[0], 0, device[3] if len(device) > 3 else 0, s.mps0, device[1], device[2], 0x100, 0, 0, 0, 1)
        s.state = 'powered'; s.addr = 0; s.ready = 0; s.eps = {}; s.leds = None; s.protocol = {}; s.idle = {}; s.asked = False; s.resets = 0; s.where = None
        s.ports = {p: Port() for p in range(1, hub + 1)}; s.ttt = tt
        i = 0
        while i < len(config):
            if config[i + 1] == 4: iface = config[i + 2]; alt = config[i + 3]
            if config[i + 1] == 5 and not alt: s.eps[config[i + 2]] = Ep(iface, struct.unpack_from('<H', config, i + 4)[0], config[i + 6], config[i + 3] & 3)
            i += config[i]
    def reset(s, now): s.state = 'default'; s.addr = 0; s.ready = now + 10 * MS; s.resets += 1; [e.clear() for e in s.eps.values()]; [p.off() for p in s.ports.values()]
class Ep:
    def __init__(s, iface, mps, interval, kind): s.iface, s.mps, s.interval, s.kind = iface, mps, interval, kind; s.clear()
    def clear(s): s.toggle = 0; s.queue = []; s.errors = 0; s.halted = False
class Port:
    """A port of a hub."""
    def __init__(s): s.dev = None; s.off()
    def off(s): s.power = s.conn = s.enable = s.reset = False; s.change = 0
    def status(s): return s.conn | s.enable << 1 | s.reset << 4 | s.power << 8 | (s.conn and s.dev.speed == LOW) << 9 | (s.conn and s.dev.speed == HIGH) << 10

def config(*ifaces, value=1):
    """ifaces: (class, sub, proto, report descriptor or None, [(address, kind, mps, interval)...]) with optional alternate setting number at the end"""
    b = b''; n = -1; reps = {}
    for f in ifaces:
        alt = f[5] if len(f) > 5 else 0; n += not alt; b += struct.pack('<9B', 9, 4, n, alt, len(f[4]), f[0], f[1], f[2], 0)
        if f[3] is not None: b += struct.pack('<BBHBBBH', 9, 0x21, 0x111, 0, 1, 0x22, len(f[3])); reps[n] = f[3]
        for a, k, m, i in f[4]: b += struct.pack('<BBBBHB', 7, 5, a, k, m, i)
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
class Model:
    def __init__(s, usb2=16, usb3=10, legacy=True, stubborn=False, msi=True, pads=34, power=True, slots=64):
        s.lib = ctypes.CDLL(library(os.environ.get('USB_MODEL_DIR') or os.path.join(os.environ.get('LOCALAPPDATA', '/tmp'), 'NovaOS', 'usbmodel')))
        s.raw = (ctypes.c_ubyte * (PAGES * 4096 + 4096))(); at = ctypes.addressof(s.raw); s.shift = -at % 4096; s.mem = memoryview(s.raw).cast('B')[s.shift:]
        s.now_ = ctypes.c_uint64.in_dll(s.lib, 'shim_now'); s.used = memoryview((ctypes.c_ubyte * 8192).in_dll(s.lib, 'shim_used')).cast('B'); ctypes.c_int.in_dll(s.lib, 'shim_msi').value = msi
        s.usb2, s.usb3, s.stubborn, s.pads, s.nslots, s.power = usb2, usb3, stubborn, pads, slots, power; s.nports = usb2 + usb3
        s.root = {}; s.bugs = []; s.lines = []; s.inputs = []; s.q = []; s.n = 0; s.events = 0; s.legacy = [0x00010001 | 0, 0x0000E011] if legacy else None; s.owned = legacy; s.cleared = 0
        s.portsc = {p: 0x2A0 if not power else 0xA0 for p in range(1, s.nports + 1)}; s.cmd = 0; s.halted = True; s.not_ready = 0; s.silent = 0; s.dead = False; s.hang = False; s.raises = 0; s.chip_reset()
        C = ctypes.CFUNCTYPE; kinds = [C(ctypes.c_uint32, ctypes.c_uint64), C(None, ctypes.c_uint64, ctypes.c_uint32), C(None, ctypes.c_uint64), C(None, ctypes.c_char_p), C(None, ctypes.c_int, ctypes.c_int), C(None, ctypes.POINTER(ctypes.c_int32 * 7)), C(None, ctypes.c_char_p)]
        fn = [s.guard(f, d) for f, d in ((s.read, 0), (s.write, None), (s.step, None), (lambda t: s.log(t.decode()), None), (lambda c, d: s.inputs.append((c, d)), None), (lambda e: s.inputs.append(tuple(e.contents)), None), (lambda t: s.bad(t.decode()), None))]
        s.keep = [k(f) for k, f in zip(kinds, fn)]; tab = (ctypes.c_void_p * 7)(*[ctypes.cast(f, ctypes.c_void_p).value for f in s.keep])
        s.lib.shim_setup.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_uint64, ctypes.c_uint64]; s.lib.shim_setup(tab, at + s.shift, PHYS, PAGES)
    def guard(s, f, default):
        def g(*a):
            try: r = f(*a); return default if r is None else r
            except BaseException as e:
                import traceback; print('MODEL ERROR', traceback.format_exc(), flush=True); os._exit(3)
        return g
    now = property(lambda s: s.now_.value)
    lenient = False
    def bad(s, what):
        if s.lenient and not any(w in what for w in ('memory', 'in use', 'freed', 'written behind', 'ring', 'reserved')): return
        if len(s.bugs) < 40 and (not s.bugs or s.bugs[-1][1] != what): s.bugs.append((s.now / 1e9, what))
    def log(s, t): s.lines.append((s.now / 1e9, t))
    def at(s, ns, f, *a): s.n += 1; heapq.heappush(s.q, (max(int(ns), s.now), s.n, f, a))
    def step(s, until):
        if s.q and s.q[0][0] <= until: t, _, f, a = heapq.heappop(s.q); s.now_.value = max(t, s.now); f(*a)
        else: s.now_.value = until
    # ---- memory: only pages that the driver has allocated
    def own(s, pa, n, what):
        if pa < PHYS or pa + n > PHYS + PAGES * 4096: s.bad('%s: address %x is no memory' % (what, pa)); return False
        if not all(s.used[p] for p in range((pa - PHYS) >> 12, (pa - PHYS + n + 4095) >> 12)): s.bad('%s: address %x is not in use' % (what, pa)); return False
        return True
    def rb(s, pa, n, what='memory'): return bytes(s.mem[pa - PHYS:pa - PHYS + n]) if s.own(pa, n, what) else bytes(n)
    def wb(s, pa, d, what='memory'):
        if s.own(pa, len(d), what): s.mem[pa - PHYS:pa - PHYS + len(d)] = d
    def r32(s, pa, what='memory'): return struct.unpack('<I', s.rb(pa, 4, what))[0]
    def r64(s, pa, what='memory'): return struct.unpack('<Q', s.rb(pa, 8, what))[0]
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
                s.cmd = 0; s.silent = s.now + MS; s.reset_end = s.now + 3 * MS; s.not_ready = s.now + 5 * MS; s.chip_reset(); s.q = [e for e in s.q if e[2].__name__ not in ('commands', 'transfer', 'poll', 'port_done')]; heapq.heapify(s.q); [s.at(s.now + 4 * MS, s.show, p) for p in s.root]; return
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
        if p in s.root and s.portsc[p] >> 9 & 1 and not s.portsc[p] & 1: old = s.portsc[p]; s.portsc[p] = old & ~0x3C1E0 | 1 | (4 if p > s.usb2 else {1: 1, 2: 2, 3: 3}[s.root[p].speed]) << 10 | 7 << 5 | (2 if p > s.usb2 else 0); s.changed(p, 1 << 17)
    def disconnect(s, p):
        d = s.root.pop(p); d.state = 'powered'; d.where = None; s.portsc[p] = s.portsc[p] & ~0x3DF3 | 5 << 5; s.changed(p, 1 << 17); return d
    def changed(s, p, bits):
        old = s.portsc[p] & 0xFE0000; s.portsc[p] |= bits
        if not old and not s.halted: s.event(p << 24, OK << 24, 34 << 10)
    def port_write(s, p, v):
        old = s.portsc[p]
        if p > s.usb2: s.bad('port %d belongs to the USB 3 side' % p)
        if v & 2 and not v >> 4 & 1: s.portsc[p] &= ~2; s.disabled = getattr(s, 'disabled', []) + [p]
        if v & 1 << 16 or v & 1 << 31: s.bad('port %d: link state or warm reset is written' % p)
        if v & 0xE000000: s.bad('port %d may wake the computer' % p)
        if old >> 9 & 1 and not v >> 9 & 1: s.bad('port %d is switched off' % p)
        if v & (old ^ 0xFE0000) & 0xFE0000: s.bad('port %d: a change is acknowledged that has not been reported' % p)
        s.portsc[p] &= ~(v & 0xFE0000)
        if v >> 9 & 1 and not old >> 9 & 1: s.portsc[p] |= 1 << 9; s.at(s.now + 20 * MS, s.show, p)
        if v >> 4 & 1:
            if not old & 1: return s.bad('port %d is reset although nothing is plugged in' % p)
            s.portsc[p] = s.portsc[p] & ~2 | 16; s.root[p].state = 'reset'; s.at(s.now + 50 * MS, s.port_done, p)
    def port_done(s, p):
        if not s.portsc[p] & 16: return
        s.portsc[p] &= ~16
        if p in s.root: s.portsc[p] = s.portsc[p] & ~0x1E0 | 2; s.root[p].reset(s.now)
        s.changed(p, 1 << 21)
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
        e['state'] = 1; s.ep_state(slot, v, 1); s.at(s.now + 10_000, s.transfer if v == 1 else s.poll, slot, v, x)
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
            e['state'] = 3; e['toggle'] = 0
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
        if root > s.usb2: return None, None, 0
        if not d or not s.portsc[root] & 2: return None, None, 0
        while route:
            p = d.ports.get(route & 15)
            if not p or not p.conn or not p.enable: return None, None, 0
            if d.speed == HIGH: tt = d, route & 15
            d = p.dev; route >>= 4
        return (d, None, 0) if d.speed == HIGH else (d, *tt)
    def contexts(s, name, kind, a, ctl, slot, x):
        w = lambda i: struct.unpack('<16I', s.rb(a + i * 64, 64, 'input context')); c = w(0); drop, add = c[0], c[1]; o = s.out(slot)
        if any(c[2:]) or drop: s.bad('%s: control context %s' % (name, c))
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
            if m not in {LOW: (8,), FULL: (8, 16, 32, 64), HIGH: (64,)}[d.speed]: s.bad('Address Device: packets of %d bytes' % m)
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
            if i in x['ep']: s.bad('endpoint %d is added twice' % i)
            e = x['ep'][i] = s.ep_context(name, w(i + 1), 7, slot); real = dev.eps.get((i >> 1) | 0x80 * (i & 1))
            if not real: s.bad('%s has no endpoint %d' % (dev.name, i)); continue
            iv = min(max(real.interval, 1), 16) - 1 if dev.speed == HIGH else next(k for k in range(10, 2, -1) if 125 << k <= max(real.interval, 1) * 1000 or k == 3)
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
    def ep_context(s, name, c, kind, slot, ring=True):
        if any(c[5:]) or c[0] & ~0xFF0000 or c[1] & 0x81 or c[1] >> 1 & 3 != 3 or c[1] >> 3 & 7 != kind or c[1] >> 8 & 255: s.bad('%s: endpoint context %s' % (name, ['%x' % v for v in c[:5]]))
        at = c[2] | c[3] << 32
        if not at & 1 or at & 14: s.bad('%s: ring at %x' % (name, at))
        s.own(at & ~15, 4096, 'transfer ring')
        if kind == 4 and c[4] != 8: s.bad('%s: average length %x' % (name, c[4]))
        return dict(mps=c[1] >> 16, interval=c[0] >> 16 & 255, at=at & ~15, cycle=1, state=1, toggle=0, busy=False)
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
        took = d.q.get('thinks', {LOW: 3, FULL: 1, HIGH: 0.3}[d.speed]) * MS; e['busy'] = True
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
            d.eps[idx].toggle = 0; d.eps[idx].halted = False; return b''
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
        if p.dev and p.power and not p.conn: p.conn = True; p.dev.where = d; p.change |= 1; s.wake(d)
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
