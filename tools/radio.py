"""The other side of kernel/drivers/radio.c: a wireless chip and access points for a virtual machine.

    r = Radio(uplink=True); r.network('Home', 'password')
    vm.VM(cmdline='radio=eth0', wire=r.port, extra=r.args())

The machine's network adapter is connected to `port`, and what goes over it are orders to the chip and frames as they are on the
air. With uplink the access points are connected to the network that QEMU provides for its machines, which leads to this computer."""
import heapq, itertools, os, queue, socket, struct, sys, threading, time, traceback
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import accesspoint as ap
from accesspoint import AccessPoint

PART = 1400; FRAME, SCAN, TUNE, KEY, QUIET, HEARD, SCANNED, TUNED = 1, 2, 3, 4, 5, 16, 17, 18; PLAIN = 1

class Wire:
    """a cable to a network adapter of QEMU: frames with their length in front"""
    def __init__(s, got):
        s.got = got; s.con = None; s.lock = threading.Lock(); s.srv = socket.socket(); s.srv.bind(('127.0.0.1', 0)); s.srv.listen(1); s.port = s.srv.getsockname()[1]; s.q = queue.SimpleQueue(); [threading.Thread(target=f, daemon=True).start() for f in (s.run, s.hand)]
    def hand(s): # apart from reading, which must never keep the sender waiting: QEMU's network does not go on by itself after that
        while True: s.got(s.q.get())
    def run(s):
        while True:
            try: con, _ = s.srv.accept()
            except OSError: return
            con.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1); s.con = con; f = con.makefile('rb')
            try:
                while len(h := f.read(4)) == 4: s.q.put(f.read(struct.unpack('>I', h)[0]))
            except OSError: pass
            s.con = None
    def send(s, d):
        with s.lock:
            try: s.con and s.con.sendall(struct.pack('>I', len(d)) + d)
            except OSError: pass
    def close(s): s.srv.close(); s.con and s.con.close()

class Radio:
    now = property(lambda s: time.monotonic_ns())
    def __init__(s, uplink=False):
        s.lock = threading.RLock(); s.q = []; s.n = itertools.count(); s.more = threading.Condition(s.lock); s.bugs = []; s.aps = []; s.me = None; s.scanning = s.asked = None; s.tuned = None; s.keys = {}; s.txpn = 0; s.parts = {}; s.id = 0; s.scans = 0; s.ended = False; s.joins = []
        s.wire = Wire(s.guest); s.port = s.wire.port; s.up = Wire(s.from_uplink) if uplink else None; threading.Thread(target=s.clock, daemon=True).start()
    def args(s): return ['-netdev', 'user,id=up', '-netdev', 'socket,id=upwire,connect=127.0.0.1:%d' % s.up.port, '-netdev', 'hubport,id=h1,hubid=1,netdev=up', '-netdev', 'hubport,id=h2,hubid=1,netdev=upwire'] if s.up else []
    def network(s, *a, **k):
        with s.lock:
            if s.up: k.setdefault('wire', s.up.send)
            x = AccessPoint(s, *a, **k); s.aps.append(x); return x
    def close(s): s.ended = True; s.wire.close(); s.up and s.up.close()
    # ---- what the access points need
    def bad(s, what): s.bugs.append(what)
    def later(s, ns, f):
        with s.lock: heapq.heappush(s.q, (s.now + ns, next(s.n), f)); s.more.notify()
    def clock(s):
        with s.lock:
            while not s.ended:
                if not s.q or s.q[0][0] > s.now: s.more.wait(min(1, (s.q[0][0] - s.now) / 1e9) if s.q else 1); continue
                f = heapq.heappop(s.q)[2]
                try: f()
                except Exception: s.bad(traceback.format_exc())
    def send(s, a, f):
        """from an access point into the air: does the chip hear it, and is it for this one?"""
        beacon = f[0] in (0x80, 0x50); here = s.tuned and s.tuned[0] == a.channel
        if not (s.scanning or here) or not s.me or not (f[4:10] == s.me or f[4] & 1) or not beacon and not (here and f[10:16] == s.tuned[1]): return
        n = ap.head_len(f); good = 0
        if f[1] & 0x40:
            plain = ap.unseal(s.keys.get(('group', f[n + 3] >> 6) if f[4] & 1 else 'pair'), f)
            if plain: f = plain; good = 1
        s.tell(HEARD, struct.pack('<bBBxI', a.signal, a.channel, good, s.now // 1000 & 0xFFFFFFFF) + f)
    def tell(s, kind, d=b''):
        s.id = s.id + 1 & 0xFFFF; n = 1 + (len(d) > PART)
        for i in range(n): s.wire.send((b'\xFF' * 6 + b'\x02\0\0\0\0\x01\x88\xB5' + struct.pack('<4BHH', kind, i, n, 0, s.id, len(d)) + d[i * PART:(i + 1) * PART]).ljust(60, b'\0'))
    # ---- orders of the driver
    def from_uplink(s, f):
        with s.lock: [a.from_wire(f) for a in s.aps]
    def guest(s, f):
        if f[12:14] != b'\x88\xB5': return
        with s.lock:
            try:
                kind, part, parts, _, i, total = struct.unpack_from('<4BHH', f, 14); d = f[22:22 + min(PART, total - part * PART)]; s.me = f[6:12]
                if parts == 2:
                    if not part: s.parts = {i: d}; return
                    d = s.parts.pop(i, b'') + d
                s.bad('a message of %d instead of %d bytes' % (len(d), total)) if len(d) != total else s.order(kind, d)
            except Exception: s.bad(traceback.format_exc())
    def order(s, kind, d):
        if kind == SCAN:
            s.scanning = True; s.scans += 1; probe = b'\x40\0\0\0' + ap.ALL + s.me + ap.ALL + b'\0\0' + bytes([0, len(d)]) + d + b'\x01\x08\x02\x04\x0B\x16\x0C\x12\x18\x24'
            if d: s.later(50 * ap.MS, lambda: [a.receive(probe) for a in s.aps])
            def end(): s.scanning = False; s.tell(SCANNED)
            s.later(500 * ap.MS, end)
        elif kind == TUNE: s.tuned = d[0], d[1:7]; s.keys = {}; s.txpn = 0; s.tell(TUNED)
        elif kind == QUIET: s.tuned = None; s.keys = {}
        elif kind == KEY: s.keys[('group', d[1]) if d[0] else 'pair'] = d[2:18]; s.txpn = s.txpn if d[0] else 0
        elif kind == FRAME:
            if not s.tuned: return s.bad('a frame without a channel')
            f = d[1:]
            if f[1] & 0x40:
                if d[0] & PLAIN or 'pair' not in s.keys: return s.bad('a frame is to be encrypted without a key')
                s.txpn += 1; f = ap.seal(s.keys['pair'], f, s.txpn)
            for a in s.aps:
                if a.channel == s.tuned[0]: a.receive(f)
        else: s.bad('order %d' % kind)
