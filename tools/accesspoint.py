"""Access points for the tests: WPA2 with a password or open, as strict as the standard allows.

The keys are exchanged for real (PBKDF2, HMAC-SHA1, AES key wrap). Only the encryption of the data is replaced by something
quicker: the contents stay readable, and a checksum made with the key shows whether both sides have the same one. In a real
adapter that part is done by the chip and not by the driver, so it is not what is tested here."""
import hashlib, hmac, random, struct

TU = 1_024_000; MS = 1_000_000; ALL = b'\xFF' * 6; SNAP = b'\xAA\xAA\x03\0\0\0'; ETH_KEY = b'\x88\x8E'
ASK, ANSWER, PROBE, PROBED, BEACON, OUT, AUTH, BYE = 0, 1, 4, 5, 8, 10, 11, 12
WPA2 = bytes.fromhex('30 14 0100 000FAC04 0100 000FAC04 0100 000FAC02 0000'); WPA3 = bytes.fromhex('30 14 0100 000FAC04 0100 000FAC04 0100 000FAC08 C000'); MIXED = bytes.fromhex('30 18 0100 000FAC04 0100 000FAC04 0200 000FAC02 000FAC08 8000')
COMPANY = bytes.fromhex('30 14 0100 000FAC04 0100 000FAC04 0100 000FAC01 0000'); TKIP = bytes.fromhex('30 14 0100 000FAC02 0100 000FAC02 0100 000FAC02 0000'); WPA1 = bytes.fromhex('DD 16 0050F201 0100 0050F202 0100 0050F202 0100 0050F202')

# ---------------------------------------------------------------- AES, only as much as is needed to wrap a key
def _tables():
    p = q = 1; box = [0] * 256
    while True:
        p = p ^ (p << 1 & 255) ^ (0x1B if p & 128 else 0); q ^= q << 1; q ^= q << 2; q ^= q << 4; q &= 255; q ^= 9 if q & 128 else 0
        x = q ^ (q << 1 | q >> 7) & 255 ^ (q << 2 | q >> 6) & 255 ^ (q << 3 | q >> 5) & 255 ^ (q << 4 | q >> 4) & 255; box[p] = x ^ 0x63
        if p == 1: break
    box[0] = 0x63; return box
BOX = _tables()
def aes(key, block):
    w = [list(key[i:i + 4]) for i in range(0, 16, 4)]; rcon = 1
    for i in range(4, 44):
        t = list(w[i - 1])
        if i % 4 == 0: t = [BOX[t[1]] ^ rcon, BOX[t[2]], BOX[t[3]], BOX[t[0]]]; rcon = rcon << 1 ^ (0x11B if rcon & 128 else 0)
        w.append([a ^ b for a, b in zip(w[i - 4], t)])
    s = [a ^ b for a, b in zip(block, sum(w[:4], []))]; x2 = lambda a: a << 1 & 255 ^ (0x1B if a & 128 else 0)
    for r in range(1, 11):
        s = [BOX[s[(i + 4 * (i % 4)) % 16]] for i in range(16)]
        if r < 10: s = sum(([x2(a) ^ x2(b) ^ b ^ c ^ d, a ^ x2(b) ^ x2(c) ^ c ^ d, a ^ b ^ x2(c) ^ x2(d) ^ d, x2(a) ^ a ^ b ^ c ^ x2(d)] for a, b, c, d in (s[i:i + 4] for i in range(0, 16, 4))), [])
        s = [a ^ b for a, b in zip(s, sum(w[4 * r:4 * r + 4], []))]
    return bytes(s)
def wrap(kek, d):
    a = b'\xA6' * 8; r = [d[i:i + 8] for i in range(0, len(d), 8)]
    for j in range(6):
        for i in range(len(r)): x = aes(kek, a + r[i]); a = (int.from_bytes(x[:8], 'big') ^ (len(r) * j + i + 1)).to_bytes(8, 'big'); r[i] = x[8:]
    return a + b''.join(r)
def pmk(password, ssid): return hashlib.pbkdf2_hmac('sha1', password.encode(), ssid.encode(), 4096, 32)
def prf(key, label, data, n): return b''.join(hmac.new(key, label + b'\0' + data + bytes([i]), 'sha1').digest() for i in range(n // 20 + 1))[:n]
assert aes(bytes(range(16)), bytes.fromhex('00112233445566778899aabbccddeeff')).hex() == '69c4e0d86a7b0430d8cdb78070b4c55a'
assert wrap(bytes(range(16)), bytes.fromhex('00112233445566778899AABBCCDDEEFF')).hex().upper() == '1FA68B0A8112B447AEF34BD8FB5A7B829D3E862371D2CFE5'

# ---------------------------------------------------------------- frames
def head_len(f): return 24 + (6 if f[1] & 3 == 3 else 0) + (2 if f[0] & 0x8C == 0x88 else 0)
def _sum(key, f, n): return hmac.new(key, bytes([f[0], f[1] & ~8]) + f[4:22] + f[24:n], 'sha1').digest()[:8]
def seal(key, f, pn, kid=0):
    n = head_len(f); p = pn.to_bytes(6, 'little'); f = f[:n] + bytes([p[0], p[1], 0, 0x20 | kid << 6]) + p[2:] + f[n:]
    return f + _sum(key, f, len(f))
def unseal(key, f):
    """The frame without the checksum, the number in it still there. None: made with another key"""
    return f[:-8] if key and len(f) >= head_len(f) + 16 and _sum(key, f, len(f) - 8) == f[-8:] else None
def number(f): n = head_len(f); return int.from_bytes(f[n:n + 2] + f[n + 4:n + 8], 'little')
def elements(b):
    out = {}; at = 0
    while at + 2 <= len(b): n = b[at + 1]; out.setdefault(b[at], b[at + 2:at + 2 + n]); at += 2 + n
    return out if at == len(b) else None

class AccessPoint:
    """air: now and later(ns, f), send(ap, frame), bad(text) for what the station should not have done. wire(frame): where Ethernet frames go"""
    def __init__(s, air, ssid, password=None, channel=6, bssid=None, signal=-50, protection=WPA2, hidden=False, qos=False, basic=None, interval=100, dtim=3, wire=lambda f: None, seed=1, **how):
        s.air, s.ssid, s.password, s.channel, s.signal, s.qos, s.interval, s.dtim, s.wire = air, ssid, password, channel, signal, qos, interval, dtim, wire; s.rnd = random.Random(seed + channel)
        s.bssid = bssid or bytes([0x02, 0x1A, 0x11, channel, sum(ssid.encode()) & 255, seed]); s.hidden = hidden; s.rsn = protection if password else b''; s.five = channel > 14; s.pmk = pmk(password, ssid) if password and protection in (WPA2, MIXED) else None
        s.rates = [0x8C, 18, 0x98, 36, 0xB0, 72, 96, 108] if s.five else [0x82, 0x84, 0x8B, 0x96, 12, 18, 24, 36, 48, 72, 96, 108]
        if basic: s.rates = [r & 0x7F | (0x80 if r & 0x7F in basic else 0) for r in s.rates]
        s.on = True; s.seq = 0; s.beacons = 0; s.epoch = air.now; s.log = []; s.lose = how.pop('lose', None) or (lambda kind, f: False); s.how = how; s.bye = 0; s.forget(); s.replay = 0; s.joins = 0; s.group_n = 0; s.new_group(); s.beat()
    def forget(s): s.sta = None; s.state = 0; s.ptk = s.next = None; s.open = False; s.pn = 0; s.seen = 0; s.phase = 0; s.tries = 0; s.nonce = None; s.last_seq = None
    def new_group(s): s.gtk = s.rnd.randbytes(16); s.kid = 1 + s.group_n % 2; s.group_n += 1; s.gpn = s.how.get('group_pn', 0)
    def note(s, what): s.log.append((s.air.now, what))
    def said(s, what): return sum(w == what for _, w in s.log)
    # ---- sending
    def send(s, f):
        if s.on: s.seq = s.seq + 1 & 4095; s.air.send(s, f[:22] + struct.pack('<H', s.seq << 4) + f[24:])
    def manage(s, kind, to, body): s.send(bytes([kind << 4, 0, 0, 0]) + to + s.bssid * 2 + b'\0\0' + body)
    def tsf(s): return (s.air.now - s.epoch) // 1000 + s.how.get('tsf', 0x1122334455)
    def describe(s, named=True, tim=False):
        name = b'' if s.hidden and not named else s.ssid.encode(); r = s.rates; caps = 1 | (0x10 if s.password else 0) | (0 if s.five else 0x420)
        return struct.pack('<QHH', s.tsf(), s.interval, caps) + bytes([0, len(name)]) + name + bytes([1, min(8, len(r))]) + bytes(r[:8]) + (b'' if s.five else bytes([3, 1, s.channel])) + (bytes([5, 4, -s.beacons % s.dtim, s.dtim, 0, 0]) if tim else b'') + (bytes([50, len(r) - 8]) + bytes(r[8:]) if len(r) > 8 else b'') + s.rsn + s.how.get('more', b'')
    def beat(s):
        s.air.later(s.interval * TU, s.beat); s.beacons += 1
        if s.on: s.manage(BEACON, ALL, s.describe(False, True))
    def data(s, to, src, kind, body, plain=False):
        """to the station, or to all of them: then with the key of the group"""
        group = to[0] & 1; f = bytes([0x88 if s.qos and not group else 8, 2, 0, 0]) + to + s.bssid + src + b'\0\0' + (b'\0\0' if s.qos and not group else b'') + SNAP + kind + body
        if s.password and not plain:
            f = bytes([f[0], 0x42]) + f[2:]
            if group: s.gpn += 1; f = seal(s.gtk, f, s.gpn, s.kid)
            else: s.pn += 1; f = seal(s.ptk[32:48], f, s.pn)
        s.send(f)
    def from_wire(s, f):
        if s.open and s.sta and (f[:6] == s.sta or f[0] & 1) and f[6:12] != s.sta: s.data(f[:6], f[6:12], f[12:14], f[14:])
    # ---- keys
    def key_message(s, info, nonce=bytes(32), rsc=bytes(8), content=b'', ptk=None, plain=True):
        s.replay += 1; m = bytes([2, 3]) + struct.pack('>HBHHQ', 95 + len(content), 2, info, 16 if info & 8 else 0, s.replay) + nonce + bytes(16) + rsc + bytes(8) + bytes(16) + struct.pack('>H', len(content)) + content
        if info & 0x100: m = m[:81] + hmac.new(ptk[:16], m, 'sha1').digest()[:16] + m[97:]
        s.data(s.sta, s.bssid, ETH_KEY, m, plain)
    def kde(s): return b'\xDD\x16\x00\x0F\xAC\x01' + bytes([s.kid, 0]) + s.gtk
    def packed(s, ptk, d): d += b'\xDD' if len(d) % 8 or len(d) < 16 else b''; return wrap(ptk[16:32], d + bytes(-len(d) % 8))
    def begin_keys(s): s.nonce = s.rnd.randbytes(32); s.phase = 1; s.tries = 0; s.next_message(s.phase)
    def next_message(s, phase):
        """the first or the third of the four, again and again until the answer comes"""
        if s.phase != phase or not s.sta or not s.on: return
        if s.tries == 4: s.note('no answer'); s.manage(BYE, s.sta, b'\x0F\0'); s.forget(); return
        s.tries += 1; plain = not s.open
        if phase == 1: s.key_message(0x8A, s.nonce, plain=plain)
        elif phase == 3: s.key_message(0x13CA, s.nonce, s.gpn.to_bytes(8, 'little'), s.packed(s.next, s.how.get('told', s.rsn) + s.kde()), s.next, plain)
        else: s.key_message(0x1382, bytes(32), s.gpn.to_bytes(8, 'little'), s.packed(s.ptk, s.kde()), s.ptk, False)
        s.air.later(s.how.get('patience', 1000) * MS, lambda t=s.tries: s.phase == phase and s.tries == t and s.next_message(phase))
    def rekey(s): s.begin_keys()
    def rekey_group(s): s.new_group(); s.phase = 5; s.tries = 0; s.next_message(5)
    def key_answer(s, m, sealed):
        if len(m) < 99 or m[0] not in (1, 2) or m[1] != 3 or m[4] != 2: return s.air.bad('a strange message about keys: %s' % m[:8].hex())
        n, = struct.unpack('>H', m[2:4]); info, _, replay = struct.unpack('>HHQ', m[5:17]); m = m[:n + 4]; nonce = m[17:49]; content = m[99:]
        if struct.unpack('>H', m[97:99])[0] != len(content): return s.air.bad('the length of a message about keys')
        if s.open != sealed: s.air.bad('a message about keys that is%s encrypted' % ('' if sealed else ' not'))
        if replay > s.replay or replay <= s.replay - s.tries: return s.note('old')
        good = lambda ptk: hmac.compare_digest(hmac.new(ptk[:16], m[:81] + bytes(16) + m[97:], 'sha1').digest()[:16], m[81:97])
        if s.phase == 1 and info == 0x10A:
            a, b = sorted((s.bssid, s.sta)); c, d = sorted((s.nonce, nonce)); ptk = prf(s.pmk, b'Pairwise key expansion', a + b + c + d, 48)
            if not good(ptk): return s.note('wrong password')
            if content != s.asked_rsn: s.air.bad('the protection is another one than when it joined')
            s.next = ptk; s.phase = 3; s.tries = 0; s.next_message(3)
        elif s.phase == 3 and info == 0x30A:
            if not good(s.next): return s.air.bad('the last message is not made with the new key')
            s.ptk = s.next; s.next = None; s.phase = 0; s.pn = s.seen = 0; s.note('keys'); s.begin()
        elif s.phase == 5 and info == 0x302:
            if not good(s.ptk): return s.air.bad('the answer to the group key is not made with the key')
            s.phase = 0; s.note('group')
        elif s.phase == 3 and info == 0x10A: s.note('again')
        else: s.air.bad('a message about keys that nobody has asked for: %x in phase %d' % (info, s.phase))
    def begin(s):
        if not s.open: s.open = True; s.joins += 1; s.note('joined')
    # ---- receiving
    def receive(s, f, rate=None):
        """a frame as it is on the air. True: it is acknowledged"""
        if not s.on or f[4:10] not in (s.bssid, ALL): return False
        kind = f[0] >> 4; src = f[10:16]; body = f[24:]
        if s.lose(kind if f[0] & 0xC == 0 else 'data', f): return False
        if f[0] & 3 or f[0] & 0xC not in (0, 8): s.air.bad('a frame of the kind %02x' % f[0]); return True
        if f[0] & 0xC == 8: s.receive_data(f, src); return True
        if f[1]: s.air.bad('flags %02x' % f[1])
        if kind == PROBE:
            e = elements(body) or s.air.bad('elements') or {}
            if e.get(0) in (b'', s.ssid.encode()) and not (s.hidden and not e.get(0)): s.air.later(MS, lambda: s.manage(PROBED, src, s.describe()))
        elif f[16:22] != s.bssid: s.air.bad('another network in the third address')
        elif kind == AUTH:
            if body != b'\0\0\1\0\0\0': s.air.bad('authentication %s' % body.hex())
            s.note('asks'); s.forget(); s.sta = src; s.state = 1
            if not s.how.get('mute'): s.air.later(MS, lambda: s.manage(AUTH, src, struct.pack('<HHH', 0, 2, s.how.get('no', 0))))
        elif kind == ASK:
            if s.state < 1 or src != s.sta: s.manage(BYE, src, b'\x06\0'); return True
            e = elements(body[4:]) or s.air.bad('elements') or {}; caps, listen = struct.unpack('<HH', body[:4]); rates = e.get(1, b'') + e.get(50, b''); s.asked_rsn = b'\x30' + bytes([len(e[48])]) + e[48] if 48 in e else b''
            if e.get(0) != s.ssid.encode(): s.air.bad('it asks for %r' % e.get(0))
            if bool(caps & 0x10) != bool(s.password) or not caps & 1: s.air.bad('capabilities %x' % caps)
            if {r & 0x7F for r in s.rates if r & 0x80} - {r & 0x7F for r in rates}: s.air.bad('it does not know all the speeds that are demanded')
            if {r & 0x7F for r in rates} - {r & 0x7F for r in s.rates}: s.air.bad('speeds that are not possible here')
            if (s.asked_rsn != WPA2) if s.password else s.asked_rsn: s.air.bad('protection %s' % s.asked_rsn.hex())
            no = s.how.get('refuse', 0); s.state = 2 if not no else 0; aid = 0 if no else 1
            def answer():
                s.manage(ANSWER, src, struct.pack('<HHH', caps & 0x431, no, aid | 0xC000) + bytes([1, min(8, len(s.rates))]) + bytes(s.rates[:8]))
                if not no and s.password and not s.how.get('no_keys'): s.begin_keys()
                elif not no and not s.password: s.begin()
            s.air.later(MS, answer)
        elif kind in (BYE, OUT):
            if src == s.sta: s.note('leaves'); s.forget()
        else: s.air.bad('a frame of the kind %02x' % f[0])
        return True
    def receive_data(s, f, src):
        n = head_len(f); dst = f[16:22]
        if src != s.sta or s.state < 2: return s.manage(BYE, src, b'\x07\0')
        if f[1] & 0xBF != 1: s.air.bad('flags %02x of a data frame' % f[1])
        if f[0] & 0x40: return
        sealed = bool(f[1] & 0x40)
        if sealed:
            plain = s.ptk and unseal(s.ptk[32:48], f)
            if not plain and s.phase == 3 and s.next and unseal(s.next[32:48], f): s.air.bad('the new key is used before the last message has been sent')
            if not plain: s.note('undecryptable'); return
            pn = number(f)
            if pn <= s.seen: s.air.bad('number %d after %d' % (pn, s.seen))
            s.seen = pn; f = plain; n += 8
        if f[n:n + 6] != SNAP: return s.air.bad('no SNAP: %s' % f[n:n + 8].hex())
        kind = f[n + 6:n + 8]; d = f[n + 8:]
        if kind == ETH_KEY: return s.key_answer(d, sealed)
        if s.password and not sealed: return s.air.bad('data without encryption')
        if not s.open: return s.note('too early')
        if dst[0] & 1: s.data(dst, src, kind, d) # everybody else in the network hears it, and so does the one who has sent it
        s.wire(dst + src + kind + d)
