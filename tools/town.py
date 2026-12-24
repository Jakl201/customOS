"""A small network for the tests of encrypted connections: a router that also answers for names and plays the servers behind them, down to TCP.
Nothing of it goes through the network of this computer, where a virus scanner may read encrypted connections and put its own certificate in place of ours."""
import queue, re, ssl, struct, threading, time
from testkit import Router

class Pipe:
    """One TCP connection as the server sees it."""
    def __init__(s, town, key, peer_mac, seq): s.town, s.key, s.mac = town, key, peer_mac; s.ack = (seq + 1) & 0xFFFFFFFF; s.una = s.nxt = 1000; s.win = 65535; s.got = queue.Queue(); s.lock = threading.Condition(); s.gone = False
    def segment(s, flags, data=b'', seq=None):
        (me, port, you, theirs) = s.key; h = struct.pack('>HHIIBBHHH', port, theirs, s.nxt if seq is None else seq, s.ack, 0x50, flags, 65000, 0, 0)
        s.town.packet_from(me, s.mac, you, h[:16] + s.town.sum(me + you + struct.pack('>BBH', 0, 6, 20 + len(data)) + h + data).to_bytes(2, 'big') + h[18:] + data)
    def heard(s, flags, seq, ack, win, data):
        with s.lock:
            if flags & 4: s.gone = True; s.got.put(b''); s.lock.notify_all(); return
            if flags & 16 and (ack - s.una) & 0xFFFFFFFF < 1 << 31: s.una = ack
            s.win = win; s.lock.notify_all()
            if data or flags & 1:
                if seq == s.ack:
                    s.ack = (s.ack + len(data) + (flags & 1)) & 0xFFFFFFFF
                    if data: s.got.put(data)
                    if flags & 1: s.got.put(b'')
                s.segment(16)
    def recv(s, n=None):
        d = s.got.get(timeout=30)
        if not d: s.got.put(b'')
        return d
    def sendall(s, data):
        base = s.nxt; at = 0
        while at < len(data) or s.una != s.nxt:
            with s.lock:
                if s.gone: raise ConnectionResetError
                room = min(s.win, 20000) - (s.nxt - s.una)
                if at < len(data) and room > 0: d = data[at:at + min(1400, room)]; s.segment(24, d); s.nxt += len(d); at += len(d); continue
                was = s.una
                if not s.lock.wait(1) and s.una == was: at = s.una - base; s.nxt = s.una # nothing was heard: once more from there
    def close(s):
        with s.lock:
            if not s.gone: s.segment(17); s.nxt += 1
    def reset(s): s.segment(20); s.gone = True

class Secret:
    """The same encrypted, for servers with a certificate."""
    def __init__(s, pipe, context): s.pipe, s.i, s.o = pipe, ssl.MemoryBIO(), ssl.MemoryBIO(); s.names = []; s.t = context.wrap_bio(s.i, s.o, server_side=True); s.do(s.t.do_handshake)
    def do(s, f, *a):
        while True:
            try: r = f(*a); s.flush(); return r
            except ssl.SSLWantReadError:
                s.flush(); d = s.pipe.recv(); s.i.write(d) if d else s.i.write_eof()
            except ssl.SSLError: s.flush(); raise
    def flush(s):
        d = s.o.read()
        if d: s.pipe.sendall(d)
    def recv(s, n=65536): return s.do(s.t.read, n)
    def sendall(s, d):
        for i in range(0, len(d), 16000): s.do(s.t.write, d[i:i + 16000])
    def bye(s):
        try: s.t.unwrap()
        except ssl.SSLError: pass
        s.flush()

class Town(Router):
    """names: name -> what answers there, a dict port -> function(pipe). Every name gets an address of its own."""
    def __init__(s, houses): s.houses = {n: (s_ip, h) for (n, h), s_ip in zip(houses.items(), range(40, 250))}; s.pipes = {}; s.faults = []; super().__init__(net='192.168.178.')
    def address(s, name): return s.net + str(s.houses[name][0])
    def packet_from(s, me, mac, dst, data): h = struct.pack('>BBHHHBBH4s4s', 0x45, 0, 20 + len(data), 7, 0, 64, 6, 0, me, dst); s.send(mac, b'\x08\x00', h[:10] + s.sum(h).to_bytes(2, 'big') + h[12:] + data)
    def send(s, *a):
        with s.__dict__.setdefault('gate', threading.Lock()): super().send(*a)
    def frame(s, d):
        me, kind, p = d[6:12], d[12:14], d[14:]; ours = {s.ip(n): h for n, h in s.houses.values()}
        if kind == b'\x08\x06' and p[7] == 1 and p[24:28] in ours: return s.send(me, kind, p[:7] + b'\2' + s.mac + p[24:28] + me + p[14:18])
        if kind == b'\x08\x00' and p[9] == 17 and p[16:20] in (s.ip(1), s.ip(2)) and p[22:24] == b'\0\x35': return s.name(me, p)
        if kind == b'\x08\x00' and p[9] == 6 and p[16:20] in ours: return s.tcp(me, p[:int.from_bytes(p[2:4], 'big')], ours[p[16:20]])
        super().frame(d)
    def name(s, me, p):
        q = p[28:]; o = 12; parts = []
        while q[o]: parts.append(q[o + 1:o + 1 + q[o]].decode()); o += 1 + q[o]
        h = s.houses.get('.'.join(parts).lower()); a = q[:2] + (b'\x81\x80\0\1\0\1\0\0\0\0' if h else b'\x81\x83\0\1\0\0\0\0\0\0') + q[12:o + 5] + (b'\xc0\x0c\0\1\0\1\0\0\0\x3c\0\4' + s.ip(h[0]) if h else b'')
        u = p[22:24] + p[20:22] + struct.pack('>HH', 8 + len(a), 0) + a; h = struct.pack('>BBHHHBBH4s4s', 0x45, 0, 20 + len(u), 7, 0, 64, 17, 0, p[16:20], p[12:16]); s.send(me, b'\x08\x00', h[:10] + s.sum(h).to_bytes(2, 'big') + h[12:] + u)
    def tcp(s, me, p, house):
        t = p[20:]; theirs, port, seq, ack, off, flags, win = struct.unpack('>HHIIBBH', t[:16]); key = (p[16:20], port, p[12:16], theirs); data = t[(off >> 4) * 4:]; c = s.pipes.get(key)
        if flags & 2:
            c = Pipe(s, key, me, seq)
            if port not in house: c.nxt = 0; c.segment(20); return
            s.pipes[key] = c; c.segment(18); c.nxt += 1; c.una = c.nxt; threading.Thread(target=s.serve, args=(house[port], c), daemon=True).start()
        elif c: c.heard(flags, seq, ack, win, data)
    def serve(s, what, c):
        try: what(c)
        except (OSError, queue.Empty) as e:
            s.faults.append(repr(e))
            try: c.close()
            except OSError: pass # the machine has been switched off

def context(pem, folder, oldest=None, newest=None, weak=False):
    import os, tempfile
    c = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); f = tempfile.NamedTemporaryFile('w', suffix='.pem', dir=folder, delete=False); f.write(pem); f.close()
    if weak: c.set_ciphers('DEFAULT:@SECLEVEL=0')
    c.load_cert_chain(f.name); os.remove(f.name)
    if oldest: c.minimum_version = oldest
    if newest: c.maximum_version = newest
    return c
def pages(answer, c=None):
    """A web server. answer(path, name of the host, what is spoken) -> (status, more headers, body), or a function that gets the connection itself."""
    def serve(pipe):
        w = Secret(pipe, c) if c else pipe; q = b''
        while b'\r\n\r\n' not in q:
            d = w.recv()
            if not d: return
            q += d
        host = re.search(rb'\r\nHost: ([^\r]*)', q)[1].decode(); r = answer(q.split()[1].decode(), host, w.t.version() if c else 'http')
        if callable(r): return r(w)
        w.sendall(('HTTP/1.1 %d X\r\nContent-Length: %d\r\n%s\r\n' % (r[0], len(r[2]), ''.join(h + '\r\n' for h in r[1]))).encode() + r[2])
        if c: w.bye()
        pipe.close()
    return serve
