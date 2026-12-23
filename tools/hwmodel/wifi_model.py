"""A strict model of Intel's Wi-Fi 6 AX200, with its program, and the air around it.

No virtual machine has this chip. The model follows what is known from the open drivers of Linux and OpenBSD and from the
program itself (the versions of the commands are written in its file). It shows where the driver breaks these rules; whether
they are complete only a real chip can tell. The access points are those of tools/accesspoint.py."""
from machine import *
sys.path.insert(0, os.path.join(ROOT, 'tools')); import accesspoint as ap
from accesspoint import AccessPoint

BAR = 0xA1400000; SIZE = 0x4000; FN = 1 << 16; ME = bytes.fromhex('0C0B0A090807'); PROGRAM = os.path.join(ROOT, 'third_party', 'iwlwifi', 'iwlwifi-cc-a0-77.ucode')
HW_IF, INT, MASK, FH, RESET, POWER, REV, INFO, NEXT, RXNEXT, APERM = 0, 8, 0xC, 0x10, 0x20, 0x24, 0x28, 0x40, 0x460, 0x1C80, 0x250
KNOWN = {0x3C: 0, 0x5C: 0, 0x88: 0, 0xA8: 0, 0xD4: 0, 0x100: 0, 0x240: 0, APERM: 0, 0x40C: 0}; I_RX, I_HW, I_SW, I_KILL, I_ALIVE = 1 << 31, 1 << 29, 1 << 25, 1 << 7, 1
OFF, IDLE, JOINING, JOINED = range(4); FINE, NOT_FOUND, NO_ANSWER, REFUSED, PASSWORD, LOST, UNSUPPORTED, SWITCH, BROKEN = range(9); GET, LIST, SCAN, JOIN, LEAVE, ON = range(6)
CHANNELS = [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14] + list(range(36, 148, 4)) + list(range(149, 185, 4))
u32s = lambda d: struct.unpack('<%dI' % (len(d) // 4), d)

def parts(image):
    """The pieces of the program, read independently of the driver: three groups of them"""
    out = [[]]; at = 88
    while at + 8 <= len(image):
        kind, n = struct.unpack_from('<II', image, at); d = image[at + 8:at + 8 + n]; at += 8 + (n + 3 & ~3)
        if kind == 19: out.append([]) if d[:4] in (b'\xCC\xCC\xFF\xFF', b'\xBB\xBB\xAA\xAA') else out[-1].append(d[4:])
    return out

class Chip(Machine):
    def __init__(s, radio_on=True, owned=False, strap=True, program=True, channels=None, country=True, usual=(), faulty=0, slow_answers=.2, keep_mic=False, dead=False, ltr=True, address=ME):
        s.owned, s.country, s.faulty, s.delay, s.keep_mic, s.dead = owned, country, faulty, slow_answers, keep_mic, dead; s.allowed = channels or [c for c in CHANNELS if c != 14 and c < 169]
        with open(PROGRAM, 'rb') as f: s.image = f.read()
        s.parts = parts(s.image); s.gone = False; s.power_bits = 1 << 27 if radio_on else 0; s.resets = s.starts = s.hidden_reads = 0; s.silence = 0; s.inner = {0xA03440: 1 << 12, 0xA04D00: 0}; s.aps = []; s.received = []; s.todo = []; s.commands = []; s.frames = []; s.air_log = []
        flip = lambda m: (int.from_bytes(m[:4], 'big'), int.from_bytes(m[4:], 'big')); a, b = flip(address); s.address = {0x388: a if strap else 0, 0x38C: b if strap else 0, 0x380: a if not strap else 0x11223344, 0x384: b if not strap else 0x5566}
        s.cfg = {0: 0x27238086, 4: 0x00100000, 8: 0x0280001A, 0xC: 0, 0x10: BAR | 4, 0x14: 0, 0x2C: 0x00848086, 0x34: 0xC8, 0xC8: 0xC823D001, 0xCC: 0, 0xD0: 0x00804005, 0xD4: 0, 0xD8: 0, 0xDC: 0, 0x40: 0x00020010, 0x68: 1 << 10 if ltr else 0}; s.cfg[0x40] |= 0x8000
        s.off(); s.lose = lambda f: False
        super().__init__('wifi', ('kernel/drivers/ax200.c', 'kernel/drivers/pci.c', 'kernel/net/wifi.c', 'kernel/net/crypt.c'), (
            ((ctypes.c_uint32, ctypes.c_uint32), s.cfg_read), ((None, ctypes.c_uint32, ctypes.c_uint32), s.cfg_write), ((None, ctypes.c_void_p, ctypes.c_uint64), lambda p, n: s.received.append(ctypes.string_at(p, n))), ((None,), s.work)))
        ctypes.c_uint64.in_dll(s.lib, 'shim_bar').value = BAR; s.lib.shim_send.argtypes = [ctypes.c_char_p, ctypes.c_uint64]; s.lib.shim_program.argtypes = [ctypes.c_char_p, ctypes.c_uint64]; s.lib.shim_call.argtypes = [ctypes.c_int, ctypes.c_uint64, ctypes.c_uint64]; s.lib.shim_call.restype = ctypes.c_int64; s.lib.shim_dropped.restype = ctypes.c_uint64
        s.lib.shim_dropped.argtypes = [ctypes.c_char_p]; s.set_program(s.image if program is True else program); [s.network(**dict(o)) for o in usual]
    def set_program(s, d): s.given = d; s.lib.shim_program(d or None, len(d) if d else 0)
    def off(s):
        """after a reset: nothing is known any more"""
        s.v = dict(KNOWN); s.hw_if = 0x40 if not s.owned else 0; s.power = 0; s.int = s.mask = s.fh = 0; s.reset = 0; s.info = 0; s.running = False; s.fatal = False; s.rx = None; s.boots = getattr(s, 'boots', 0) + 1; s.quiet = True; s.stage = 0; s.tuned = None; s.scan = None; s.packets = []; s.flush_at = None; s.cmd_at = s.frame_at = 0; s.queue = None
        s.phy = s.mac = s.binding = s.station = None; s.protected_until = 0; s.keys = {}; s.txpn = 0; s.rates_set = False; s.fifo = False; s.deaf = False; s.stopped_dma = False; s.closed = 0; s.asleep = False; s.fw_deaf = False; s.epoch = getattr(s, 'now_', None) and s.now or 0
    # ---- PCI configuration
    def cfg_read(s, a):
        fn, o = a & 0xFFFF00, a & 0xFC
        if fn == 0x1C << 11: return {0: 0x7AB88086, 8: 0x06040011, 0xC: 0x00010000, 0x18: 0x00010100}.get(o, 0) # the way to it
        return 0xFFFFFFFF if fn != FN or s.gone else s.cfg.get(o, 0)
    def cfg_write(s, a, v):
        fn, o = a & 0xFFFF00, a & 0xFC
        if fn != FN: return s.bad('something else on the PCI bus is changed: %x' % a)
        if o == 4: s.cfg[4] = s.cfg[4] & 0xFFFF0000 | v & 0x407
        elif o == 0x10: s.cfg[o] = v & ~(SIZE - 1) | 4
        elif o == 0x14 or o == 0x40 or 0xD0 < o <= 0xDC: s.cfg[o] = v if o != 0x40 else s.cfg[o]
        elif o == 0xD0: s.cfg[o] = s.cfg[o] & ~0x710000 | v & 0x710000
        elif s.cfg.get(o, 0) != v: s.bad('configuration register %x is written' % o)
    # ---- registers
    def spend(s, ns):
        end = s.now + ns
        while s.now < end: s.step(end)
    def awake(s): return s.power & 5 == 5 and (s.power & 8 or not s.asleep)
    def read(s, o):
        s.spend(500)
        if s.gone: return 0xFFFFFFFF
        if not s.cfg[4] & 2: s.bad('read of %x, but the chip does not listen' % o); return 0xFFFFFFFF
        if o == HW_IF: return s.hw_if
        if o == INT: return s.int
        if o == MASK: return s.mask
        if o == FH: return s.fh
        if o == RESET: return s.reset
        if o == POWER: return s.power | s.power_bits | (0x10 if s.asleep and not s.power & 8 else 0)
        if o == REV: return 0x340
        if o in s.address:
            if not s.awake(): s.bad('the address is read while the chip sleeps')
            return s.address[o]
        if o == 0x450: return s.inside(s.inner_at)
        if o == 0x41C:
            if not s.power & 8: s.bad('its memory is read without waking it')
            s.v[0x40C] += 4; return {0x800000: 1, 0x800004: 0x38}.get(s.v[0x40C] - 4, 0x1000 + s.v[0x40C] & 0xFFFF)
        if o in s.v: return s.v[o]
        s.bad('read of register %x' % o); return 0
    def inside(s, a):
        if a >> 24 != 3: s.bad('inner address %x' % a)
        full = 0xA00000 | a & 0xFFFFF
        if full not in (0xA03440, 0xA04D00) and not s.power & 8: s.bad('inner register %x is read without waking the chip' % full)
        if full == 0xA09808: return 1 << 31 if s.stopped_dma else 0
        if full in s.inner: return s.inner[full]
        s.bad('read of inner register %x' % full); return 0
    def write(s, o, v):
        s.spend(100)
        if s.gone: return
        if not s.cfg[4] & 2: return s.bad('write to %x, but the chip does not listen' % o)
        if o >> 31:
            o &= 0x7FFFFFFF
            if (o, v) not in ((4, 0x40), (5, 0), (5, 0xFF)): s.bad('a byte is written to %x: %x' % (o, v))
            return
        if s.now < s.silence and o != RESET: s.bad('register %x is written %.1f ms after the reset' % (o, (s.now - s.silence) / MS + 5))
        if o == HW_IF:
            if v & 1 << 27: s.owned = False
            if v & 1 << 22 and (s.owned or s.dead): v &= ~(1 << 22)
            s.hw_if = v & ~(1 << 27)
        elif o == INT: s.int &= ~v
        elif o == MASK: s.mask = v; s.fire()
        elif o == FH: s.fh &= ~v
        elif o == RESET:
            s.reset = v
            if v & 0x200: s.at(s.now + 20_000, lambda: setattr(s, 'reset', s.reset | 0x100)); s.quiet = True; s.running = False
            if v & 0x80:
                if s.running: s.bad('it is reset while it uses the memory')
                s.resets += 1; keep = s.hw_if & 1 << 22; s.off(); s.hw_if |= keep; s.silence = s.now + 5 * MS - 100_000
        elif o == POWER:
            if v & 4 and not s.power & 4: s.at(s.now + MS, lambda: setattr(s, 'power', s.power | (s.power >> 2 & 1)))
            s.power = v & 0xC | (s.power & 1 if v & 4 else 0)
        elif o in (INFO, INFO + 4): s.info = s.info & 0xFFFFFFFF << 32 | v if o == INFO else s.info & 0xFFFFFFFF | v << 32
        elif o == 0x448: s.inner_at = v
        elif o == 0x444: s.inner_to = v
        elif o == 0x44C: s.set_inside(0xA00000 | s.inner_to & 0xFFFFF, v)
        elif o == NEXT: s.ring(v >> 16, v & 0xFFFF)
        elif o == RXNEXT:
            if v % 8 or v >= 512: s.bad('the place in the ring for what arrives: %d' % v)
            if s.rx: s.rx['next'] = v; s.flush()
        elif o in s.v: s.v[o] = v
        else: s.bad('write to register %x' % o)
    def set_inside(s, a, v):
        if a == 0xA03440:
            if v & 1 << 12: s.bad('the bit is still set')
            s.inner[a] = v; return
        if not s.power & 8: s.bad('inner register %x is written without waking the chip' % a)
        if a == 0xA05C00: s.inner[a] = v
        elif a == 0xA09820: s.stopped_dma = v == 0; s.running = s.running and v != 0
        elif a == 0xA05C44: s.boot()
        else: s.bad('write to inner register %x' % a)
    def raise_(s, bits, fh=0): s.int |= bits; s.fh |= fh; s.fire()
    def fire(s):
        if s.int & s.mask and s.cfg[0xD0] & 1 << 16 and not s.gone: s.lib.shim_raise()
    # ---- its program
    def boot(s):
        s.starts += 1; n = s.boots
        if s.inner.get(0xA05C00) != 1 << 24: s.bad('it has not been told to use MSI')
        if not s.power_bits: s.bad('it is started although the radio is switched off')
        if not s.cfg[4] & 4: return s.bad('it may not use the memory')
        d = s.rb(s.info, 1792, 'start'); rev, version, dwords, _, control = struct.unpack_from('<4HI', d); free, used, state, commands, size = struct.unpack_from('<4QB', d, 24); at = 24 + 24 + 16 + 16 + 48 + 64; up, low, paged = ([a for a in struct.unpack_from('<64Q', d, at + 512 * i) if a] for i in range(3))
        eq('the description of the start', (rev, version, dwords, control, size), (0x340, 0, 448, 1 << 8 | 9 << 4 | 4 << 9, 5)); eq('which chip it is, in the first register', s.hw_if & 0xFF0F, 0 | 2 << 14 | 1 << 12)
        for name, got, want in (('lower', low, s.parts[0]), ('upper', up, s.parts[1]), ('paged', paged, s.parts[2])): ok('the %s part of its program' % name, len(got) == len(want) and all(a % 4096 == 0 and s.rb(a, len(w)) == w for a, w in zip(got, want)), (len(got), len(want)))
        for a in paged: s.wb(a, b'\x5A' * 64) # it writes there
        if any(a % 4096 for a in (free, used, commands)): s.bad('the rings are not aligned')
        s.rx = {'free': free, 'used': used, 'state': state, 'at': 0, 'next': 0}; s.commands_at = commands; s.running = True; s.epoch = s.now
        if s.faulty: s.faulty -= 1; return
        s.at(s.now + 20 * MS, lambda: s.boots == n and s.raise_(I_ALIVE)); s.at(s.now + 22 * MS, lambda: s.boots == n and s.alive())
    def alive(s):
        eq('places for messages when it begins', s.rx['next'], 8); s.stage = 1; lmac = lambda p: struct.pack('<2I4BI8I', 77, 1, 0, 0, 0, 0, 0, p, 0, 0, 0, 0, 0, 0, 0); s.tell(1, 0, struct.pack('<HH', 0xCAFE, 0) + lmac(0x800000) + lmac(0x810000) + struct.pack('<4I', 77, 1, 0x820000, 0) + bytes(12 + 28))
    def crash(s, bit=I_SW):
        s.fatal = True; s.stage = -1; s.raise_(bit)
    def fail(s, what): s.bad(what); s.crash()
    # ---- messages to the driver
    def tell(s, op, group, d, idx=0, qid=0x80, extra=0):
        if not s.running or s.fatal: return
        s.packets.append(struct.pack('<I4B', 4 + len(d) | extra, op, group, idx, qid) + d)
        if s.flush_at is None: s.flush_at = s.now + 30_000; n = s.boots; s.at(s.flush_at, lambda: s.boots == n and s.flush())
    def flush(s):
        s.flush_at = None
        while s.packets and s.running and not s.fatal:
            if s.rx['at'] == s.rx['next'] % 512: s.starved = getattr(s, 'starved', 0) + 1; return
            b = b''
            while s.packets and len(b) + len(s.packets[0]) <= 4096: b += s.packets.pop(0); b += bytes(-len(b) % 64)
            d = s.r64(s.rx['free'] + 8 * s.rx['at'], 'descriptor'); s.wb(d & ~0xFFF, (b + b'\0\0\x55\x55')[:4096], 'message'); s.wb(s.rx['used'] + 4 * s.rx['at'], struct.pack('<I', d & 0xFFF | 0x7000)); s.rx['at'] = (s.rx['at'] + 1) % 512; s.closed = s.closed + 1 & 0xFFF; s.wb(s.rx['state'], struct.pack('<H', s.closed)); s.raise_(I_RX, 1 << 16)
    # ---- the rings of the driver
    def pieces(s, base, i):
        d = s.rb(base + 256 * i, 256, 'descriptor'); n, = struct.unpack_from('<H', d)
        if not 1 <= n <= 25: s.bad('%d pieces' % n); return b'', 0
        tb = [struct.unpack_from('<HQ', d, 2 + 10 * k) for k in range(n)]
        if (n > 1 and tb[0][0] != 20) or any(not l or a >> 32 != a + l - 1 >> 32 for l, a in tb): s.bad('pieces: %s' % tb)
        return b''.join(s.rb(a, l, 'piece') for l, a in tb), n
    def ring(s, q, to):
        if not s.running or s.fatal: return
        if to > 255: return s.bad('place %d in a ring' % to)
        n = s.boots
        if q == 0:
            while s.cmd_at != to:
                i = s.cmd_at; s.cmd_at = (i + 1) % 256; d, _ = s.pieces(s.commands_at, i); op, group, idx, qid, size, _, version = struct.unpack_from('<4BHBB', d)
                if (idx, qid, size, version) != (i, 0, len(d) - 8, 0): s.bad('the head of a command: %s' % d[:8].hex())
                s.at(s.now + int(s.delay * MS), lambda d=d, op=op, group=group, i=i: s.boots == n and not s.fatal and not s.fw_deaf and s.command(op, group, d[8:], i))
        elif q == 1 and s.queue:
            while s.frame_at != to: i = s.frame_at; s.frame_at = (i + 1) % 256; s.to_send.append(i)
            s.pump()
        else: s.fail('ring %d is not in use' % q)
    def command(s, op, group, d, idx):
        if s.stage < 1: return s.fail('a command before the program runs')
        f = {(1, 0x08): s.c_phy, (1, 0x0C): s.c_scan_config, (1, 0x0D): s.c_scan, (1, 0x18): s.c_station, (1, 0x19): s.c_no_station, (1, 0x1E): s.c_flush, (1, 0x28): s.c_mac, (1, 0x2B): s.c_binding, (1, 0x77): 4, (1, 0x98): (3,), (1, 0x9B): (3, 0), (1, 0xA9): s.c_mac_power, (1, 0xC8): s.c_country,
             (1, 0xD0): s.c_groups, (1, 0xD1): s.c_fifo, (1, 0xD2): 60, (1, 0xEE): (1, 0, 0, 0, 0, 0, 0, 0), (2, 1): (1, 0), (2, 3): (2,), (3, 5): s.c_protect, (4, 4): 20, (5, 0): (0,), (5, 8): s.c_chains, (5, 0xF): s.c_rates, (5, 0x17): s.c_queue, (5, 0x18): s.c_key, (12, 0): s.c_nvm_done, (12, 2): s.c_nvm}.get((group, op))
        s.commands.append((s.now, op | (group << 8 if group > 1 else 0), d))
        if f is None: return s.fail('command %x:%02x' % (group, op))
        if s.stage == 1 and (group, op) not in ((2, 3), (12, 0)): return s.fail('command %x:%02x comes too early' % (group, op))
        if (group, op) == (1, 0xEE) and not s.cfg[0x68]: s.bad('LTR is not enabled')
        if isinstance(f, int): s.check(op, d, bytes(f)); r = b''
        elif isinstance(f, tuple): s.check(op, d, struct.pack('<%dI' % len(f), *f)); r = b''
        else: r = f(d)
        if s.fatal: return
        s.tell(op, group, r or struct.pack('<I', 0), idx, 0)
    def check(s, op, d, want): d == want or s.fail('command %02x: %s instead of %s' % (op, d.hex(), want.hex()))
    def c_nvm_done(s, d): s.check(0xC00, d, bytes(4)); n = s.boots; s.stage = 2; s.at(s.now + 10 * MS, lambda: s.boots == n and s.tell(4, 0, b''))
    def profile(s): return b''.join(struct.pack('<I', 0x0F09 if c in s.allowed else 0) for c in CHANNELS) + struct.pack('<I', 1) * (110 - len(CHANNELS))
    def c_nvm(s, d): return struct.pack('<IHBB5I', 0, 0x1234, 0, 1, 0xFF, 3, 3, int(s.country), 110) + s.profile()
    def c_country(s, d): s.check(0xC8, d, struct.pack('<HBB6I', 0x5A5A, 0x10, 0, 0, 0, 0, 0, 0, 0)); return struct.pack('<I4HB3xI', 0, 0x5A5A, 0, 0, 0, 0x10, 110) + s.profile()
    def c_scan_config(s, d): s.check(0xC, d, struct.pack('<4B2I', 0, 0, 0, 0, 3, 3))
    # contexts: they have to be made one after the other, and taken away in the opposite order
    def c_phy(s, d):
        if len(d) != 32: return s.fail('size of the PHY context: %d' % len(d))
        i, what, c, band, width, side, _, lmac, chains, dsp, _ = struct.unpack('<3I4B4I', d)
        if (i, width, side, lmac, chains, dsp) != (0,) * 6 or band != (c <= 14) or c not in s.allowed: s.fail('PHY context %s' % d.hex())
        if what == 1 and not s.phy: s.phy = c
        elif what == 3 and s.phy and not s.binding: s.phy = None
        else: s.fail('PHY context: action %d' % what)
    def c_chains(s, d): s.check(0x508, d, struct.pack('<8I', 0, 3 << 1 | 1 << 10 | 1 << 12, 0, 0, 0, 0, 0, 0)); s.phy or s.fail('chains without a PHY context')
    def c_mac(s, d):
        if len(d) != 148: return s.fail('size of the MAC context: %d' % len(d))
        i, what, kind, clock = struct.unpack_from('<4I', d); mac, bss = d[16:22], d[24:30]; cck, ofdm, prot, pre, slot, filt, qos = struct.unpack_from('<7I', d, 32); ac = [struct.unpack_from('<HHBBH', d, 60 + 8 * k) for k in range(5)]; joined, dtime, dtsf, bi, _, dtim, _, listen, aid, heard, _ = struct.unpack_from('<IIQ8I', d, 100)
        if what == 3: s.mac = None if s.mac and not s.binding else s.fail('the MAC context is taken away too early'); return
        if what != (2 if s.mac else 1) or not s.phy: return s.fail('MAC context: action %d' % what)
        a = s.ap(bss)
        if (i, kind, clock) != (0, 5, 0) or mac != s.me() or not a: return s.fail('MAC context %s' % d.hex())
        if ac != [(0, 0, 0, 0, 0), (15, 1023, 7, 2, 0), (15, 1023, 3, 4, 0), (7, 15, 2, 8, 0), (3, 7, 2, 16, 0)]: s.fail('the four kinds of traffic: %s' % ac)
        if not cck & 1 or not ofdm & 1 or (a.five and cck & ~1 not in (0, 14)) or (slot != 16) != (not a.five and not 1): s.bad('speeds %x %x %x' % (cck, ofdm, slot))
        if bi != a.interval or filt & ~0x40 != 4 or bool(filt & 0x40) == bool(joined): s.bad('interval %d, filter %x' % (bi, filt))
        if joined:
            if aid != 1 or listen != 10 or dtim != a.interval * a.dtim: s.bad('AID %d, %d, %d' % (aid, listen, dtim))
            skew = (dtsf - a.tsf()) - (dtime - s.clock()) # both clocks have to speak of the same moment
            if dtime - heard & 0xFFFFFFFF > a.dtim * a.interval * 1024 or abs((skew + (1 << 31)) % (1 << 32) - (1 << 31)) > 200: s.bad('the clocks are %d microseconds apart' % skew)
        s.mac = {'bss': bss, 'joined': bool(joined), 'beacons': bool(filt & 0x40)}
    def c_binding(s, d):
        i, what, mac, x, y, phy, lmac = u32s(d) if len(d) == 28 else (9,) * 7
        if (i, mac, x, y, phy, lmac) != (0, 0, 0xFFFFFFFF, 0xFFFFFFFF, 0, 0): return s.fail('binding %s' % d.hex())
        if what == 1 and s.mac and not s.binding: s.binding = True
        elif what == 3 and s.binding and not s.station: s.binding = None
        else: return s.fail('binding: action %d' % what)
    def c_station(s, d):
        if len(d) != 48: return s.fail('size of a station: %d' % len(d))
        modify, _, _, mac = struct.unpack_from('<BBHI', d); addr = d[8:14]; flags, mask = struct.unpack_from('<II', d, 20)
        if d[16:20] != bytes(4) or mac or any(d[28:]): return s.fail('station %s' % d.hex())
        if not modify:
            if s.station or not s.binding or addr != s.mac['bss'] or (flags, mask) != (0, 15 << 26): return s.fail('station %s' % d.hex())
            s.station = {'addr': addr, 'drain': False}
        elif not s.station: return s.fail('no station')
        elif mask == 1 << 12: s.station['drain'] = bool(flags)
        elif (flags, mask) != (0, 15 << 26): return s.fail('station %s' % d.hex())
        return struct.pack('<I', 1)
    def c_no_station(s, d): s.check(0x19, d, bytes(4)); s.station and not s.queue or s.fail('the station is taken away too early'); s.station = None; s.keys = {}; s.rates_set = False; s.fifo and s.bad('the FIFO has not been told about the end')
    def c_queue(s, d):
        if len(d) != 36: return s.fail('size of a queue: %d' % len(d))
        what, sta, tid, flags, size, sizes, at = struct.unpack('<IIB3xIIQQ', d)
        if (sta, tid, flags) != (1, 15, 0) or not s.station: return s.fail('queue %s' % d.hex())
        if what == 0 and not s.queue and size == 5 and at % 256 == 0: s.queue = at, sizes; s.frame_at = 0; s.to_send = []; s.busy = False; return struct.pack('<4H', 1, 0, 0, 0)
        if what == 1 and s.queue: s.queue = None; return struct.pack('<4H', 1, 0, 0, 0)
        s.fail('queue: action %d' % what)
    def c_flush(s, d): s.check(0x1E, d, struct.pack('<IHH', 0, 0xFFFF, 0)); s.station and s.station['drain'] or s.bad('flushed without stopping the station first'); s.to_send = []; return struct.pack('<HH', 0, 0) + bytes(16 * 8)
    def c_groups(s, d): s.check(0xD0, d, b'\1\0\0\1' + s.mac['bss'] + b'\0\0')
    def c_fifo(s, d): # state 1: connected, 3: not
        on = d[:1] == b'\1'; s.check(0xD1, d, struct.pack('<23I', 1 if on else 3, 4096, 4096 if on else 8192, *[1000000] * 10, *((2016, 320, 2016, 320, 10016, 2016, 2016, 320, 2016, 320) if on else (400, 160) * 5)))
        if on and not (s.mac and s.mac['joined']): s.fail('the FIFO is set up before the connection')
        s.fifo = on
    def c_mac_power(s, d): s.check(0xA9, d, struct.pack('<IHH8I', 0, 0, 25, *[0] * 8))
    def c_rates(s, d):
        a = s.ap(s.mac['bss']); order = (2, 4, 11, 22, 12, 18, 24, 36, 48, 72, 96, 108); s.check(0x50F, d, struct.pack('<B3xBBBBHH6HHH', 0, 0, 0, 1, 0, 0, sum(1 << order.index(r & 0x7F) for r in a.rates), *[0] * 6, 2346, 0)); s.rates_set = True; s.fifo or s.bad('nobody has told the FIFO about the connection')
    def c_protect(s, d):
        i, what, conf, tu, rep, gap = u32s(d) if len(d) == 24 else (9,) * 6
        if (i, conf, rep, gap) != (0,) * 4 or not s.binding or what not in (1, 3) or (what == 3) != (not tu): return s.fail('protection %s' % d.hex())
        n = s.boots
        if what == 1: s.protected_until = s.now + tu * ap.TU + 20 * MS; s.at(s.now + 20 * MS, lambda: s.boots == n and s.tell(0xFB, 3, struct.pack('<4I', 0, 1, 1, 0))); s.at(s.protected_until, lambda: s.boots == n and s.now >= s.protected_until > 0 and s.tell(0xFB, 3, struct.pack('<4I', 0, 1, 0, 0)))
        else: s.protected_until = 0
    def c_key(s, d):
        if len(d) != 80: return s.fail('size of a key: %d' % len(d))
        what, sta, kid, flags = struct.unpack_from('<4I', d); rx, tx = struct.unpack_from('<QQ', d, 64)
        if what != 1 or sta != 1 or flags not in (2, 0x42) or any(d[32:64]) or tx or rx or not s.station: return s.fail('key %s' % d.hex())
        s.keys['group', kid] = d[16:32]
        if flags == 2: s.keys['pair'] = d[16:32]; s.txpn = 0; kid and s.bad('the key for us has the number %d' % kid)
    # ---- searching
    def c_scan(s, d):
        if len(d) != 1940: return s.fail('size of a search: %d' % len(d))
        uid, urgent, flags, _, mac, a0, a1, n2, n5, social, _, budget, o0, o1, b0, b1, prio, p0, p1, f0, f1 = struct.unpack_from('<IIHBB6BH5I4B', d); cflags, count, few0, few1 = d[44:48]; ch = [struct.unpack_from('<I4B', d, 48 + 8 * i) for i in range(67)]
        plan = d[584:596]; probe = d[596:]; seg = [struct.unpack_from('<HH', probe, 4 * i) for i in range(5)]; buf = probe[20:532]; tail = probe[532:]; name = tail[4:38]; named = bool(name[1])
        away = 120 if s.mac and s.mac['joined'] else 0
        if (uid, urgent, flags, mac, a0, a1, n2, n5, social, prio, p0, p1, f0, f1, cflags, few0, few1) != (0, 6, 0x86 | (0 if named else 0x800), 0, 10, 10, 2, 8, 10, 6, 110, 110, 0, 0, 32, 10, 2) or {o0, o1, b0, b1} != {away}: s.fail('search %s' % d[:48].hex())
        if [c for _, c, *_ in ch[:count]] != s.allowed or any(c != (int(named), n, n <= 14, 1, 0) for c in ch[:count] for n in [c[1]]) or any(any(c) for c in ch[count:]): s.fail('channels: %s' % ch[:count])
        if plan != struct.pack('<HBBHBBHH', 0, 1, 0, 0, 0, 0, 0, 0) or seg != [(0, 26), (26, 19), (45, 10), (0, 0), (55, 0)]: s.fail('search: %s %s' % (plan.hex(), seg))
        if buf[:26] != b'\x40\0\0\0' + ap.ALL + s.me() + ap.ALL + b'\0\0\0\0' or not ap.elements(buf[26:45]) or not ap.elements(buf[45:55]) or any(buf[55:]): s.fail('the question in the search: %s' % buf[:60].hex())
        s.asks = bytes(name[2:2 + name[1]]); s.scan = object(); s.visit(s.scan, list(s.allowed), away)
    def visit(s, me, left, away):
        if s.scan is not me: return
        if not left:
            s.scan = None; s.tuned = None; s.scans = getattr(s, 'scans', 0) + 1; return s.tell(0xF, 0, struct.pack('<I4BII', 0, 0, 1, 1, 0, 0, 0))
        s.tuned = left[0]
        if s.asks: f = b'\x40\0\0\0' + ap.ALL + s.me() + ap.ALL + b'\0\0\0' + bytes([len(s.asks)]) + s.asks + bytes([1, 1, 0x82]); [a.receive(f) for a in s.aps if a.channel == s.tuned]
        def home(): s.tuned = None; s.at(s.now + away * MS, s.visit, me, left[1:], away)
        s.at(s.now + 110 * MS, home if away else lambda: s.visit(me, left[1:], away))
    # ---- the air
    def me(s): return s.address_used
    @property
    def address_used(s): a = 0x388 if s.address[0x388] else 0x380; return struct.pack('>IH', s.address[a], s.address[a + 4])
    def clock(s): return (s.now - s.epoch) // 1000 + 0xFFF00000 & 0xFFFFFFFF # soon it begins from zero
    def hears(s, c):
        if not s.running or s.fatal: return False
        if s.scan and s.tuned: return s.tuned == c
        return bool(s.binding and s.phy == c and (s.now < s.protected_until or s.mac['joined']))
    def later(s, ns, f): s.at(s.now + ns, f)
    def send(s, a, f):
        """from an access point"""
        if s.lose(f): return
        s.at(s.now + 50_000 + len(f) * 200, s.arrive, a, f)
    def ap(s, b): return next((a for a in s.aps if a.bssid == b), None)
    def network(s, *a, **k): x = AccessPoint(s, *a, **k); s.aps.append(x); return x
    def arrive(s, a, f, **how):
        if not s.hears(a.channel): return
        beacon = f[0] in (0x80, 0x50); mine = f[4:10] == s.me()
        if not (mine or f[4] & 1) or not (beacon and (s.scan or s.mac)) and not (s.mac and f[10:16] == s.mac['bss']): return
        n = ap.head_len(f); state = 3; pad = n % 4
        if f[1] & 0x40 and len(f) > n + 16:
            key = s.keys.get(('group', f[n + 3] >> 6) if f[4] & 1 else 'pair'); plain = ap.unseal(key, f); state |= 2 << 8 | 1 << 11 if key else 0
            if plain: state |= 1 << 6; f = plain + (f[-8:] if s.keep_mic else b''); n += 8
        state = how.get('state', state); flags = n // 2 & 0x1F | (0x20 if pad else 0); f = f[:n] + bytes(pad) + f[n:]
        energy = -a.signal; d = struct.pack('<HBBBHBHHII', len(f), 0, flags, 0, 0, 0, 0, 0, state, 0) + struct.pack('<IIIBBBBIQ', 0, 0, 0, energy + 7, how.get('energy', energy), a.channel, 0, s.clock(), 0) + f; s.tell(0xC1, 0, d)
    def pump(s):
        if s.busy or not s.to_send or not s.queue or s.fatal: return
        s.busy = True; n = s.boots; i = s.to_send.pop(0); d, pieces = s.pieces(s.queue[0], i); size = struct.unpack('<H', s.rb(s.queue[1] + 2 * i, 2))[0]
        length, offload, flags = struct.unpack_from('<HHI', d, 4); rate, = struct.unpack_from('<I', d, 20); f = d[24:]; a = s.ap(s.mac['bss'])
        if d[:4] != bytes([0x1C, 0, i, 1]) or length != len(f) or offload != 12 << 8 or any(d[12:20]) or size != (len(f) + 3) // 4 | (2 + 10 * pieces + 63) // 64 - 1 << 12 or flags & ~7: s.bad('a frame is described wrongly: %s, %d bytes' % (d[:24].hex(), len(f)))
        if s.station['drain']: s.bad('a frame while the station is stopped')
        if f[10:16] != s.me() or f[4:10] != s.mac['bss']: s.bad('addresses %s' % f[:24].hex())
        if flags & 1:
            speeds = (12, 18, 24, 36, 48, 72, 96, 108) if rate & 0x100 else (2, 4, 11, 22); v = speeds[rate & 7]
            if rate & ~0x107 != 1 << 14 or v != min(r & 0x7F for r in a.rates if r & 0x80): s.bad('speed %x' % rate)
        elif rate or not s.rates_set or f[0] != 8: s.bad('no speed for %s' % f[:24].hex())
        sealed = f[1] & 0x40
        if bool(flags & 2) == bool(sealed): s.bad('encrypted or not? %x' % flags)
        if sealed:
            if 'pair' not in s.keys: return s.fail('a frame is to be encrypted without a key')
            s.txpn += 1; f = ap.seal(s.keys['pair'], f, s.txpn)
        s.frames.append((s.now, f)); got = s.hears(a.channel) and not s.lose(f) and a.receive(f)
        def done():
            if s.boots != n or not s.queue: return
            s.busy = False
            if s.deaf: return
            s.tell(0x1C, 0, struct.pack('<BBBBI', 1, 0, 0, 0 if got else 15, rate) + bytes(32) + struct.pack('<HHI', 1 if got else 0x83, 0, (i + 1) % 256), i, 1); s.pump()
        s.at(s.now + (60_000 + len(f) * 150 if got else 6 * MS), done)
    # ---- the computer
    def work(s):
        t, s.todo = s.todo, []
        for f, a in t: f(*a)
    def net(s, f, *a): s.todo.append((f, a)); s.lib.shim_wake()
    def push(s, frames):
        """as the network stack does it: what is not taken is offered again a little later"""
        while frames:
            r = s.lib.shim_send(frames[0], len(frames[0]))
            if r < 0: return
            if not r: s.at(s.now + MS, s.net, s.push, frames); return
            frames.pop(0)
    def call(s, op, arg=0, n=0): return s.lib.shim_call(op, arg, n)
    def state(s):
        b = ctypes.create_string_buffer(80); r = s.call(GET, ctypes.addressof(b))
        if r: return {'error': r}
        v = struct.unpack_from('<4I33s6sBBB2xiQ', b.raw)
        return dict(state=v[0], why=v[1], changes=v[2], joins=v[3], ssid=v[4].split(b'\0')[0].decode(), bssid=v[5], security=v[6], channel=v[7], scanning=v[8], signal=v[9], scanned=v[10])
    def list(s):
        b = ctypes.create_string_buffer(48 * 64); n = s.call(LIST, ctypes.addressof(b), 64); out = []
        for i in range(max(n, 0)): name, bss, sec, c, used, sig = struct.unpack_from('<33s6sBBB2xi', b.raw, i * 48); out.append((name.split(b'\0')[0].decode(), sec, c, used, sig, bss))
        return out
    def join(s, ssid, password=None, security=None):
        b = ctypes.create_string_buffer(struct.pack('<33sB32s', ssid.encode(), (1 if password else 0) if security is None else security, ap.pmk(password, ssid) if password else bytes(32))); return s.call(JOIN, ctypes.addressof(b))
    def pull(s): s.gone = True; s.running = False
    def switch(s, on): s.power_bits = 1 << 27 if on else 0; s.raise_(I_KILL) if s.mask & I_KILL else None
    def finish(s, scene):
        ok('the file is closed', not s.number('shim_open')); ok('no interrupts are off for long', s.number('shim_dark', kind=ctypes.c_uint64) < MS, s.number('shim_dark', kind=ctypes.c_uint64))
        if not s.gone: ok('the thread does not keep the processor for long', s.number('shim_longest', kind=ctypes.c_uint64) < 12 * MS, s.number('shim_longest', kind=ctypes.c_uint64))
