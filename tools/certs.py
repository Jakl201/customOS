"""Certificates for the tests, made on the spot: an authority of our own and servers it vouches for, also wrong ones on purpose.
Elliptic curve P-256 in plain Python, slow and not protected against anybody watching: never use this for anything real."""
import base64, datetime, hashlib, secrets

P = 2 ** 256 - 2 ** 224 + 2 ** 192 + 2 ** 96 - 1
N = 0xFFFFFFFF00000000FFFFFFFFFFFFFFFFBCE6FAADA7179E84F3B9CAC2FC632551
G = (0x6B17D1F2E12C4247F8BCE6E563A440F277037D812DEB33A0F4A13945D898C296, 0x4FE342E2FE1A7F9B8EE7EB4A7C0F9E162BCE33576B315ECECBB6406837BF51F5)
def add(a, b):
    if not a or not b: return a or b
    if a[0] == b[0] and (a[1] + b[1]) % P == 0: return None
    m = (3 * a[0] * a[0] - 3) * pow(2 * a[1], -1, P) if a == b else (b[1] - a[1]) * pow(b[0] - a[0], -1, P)
    x = (m * m - a[0] - b[0]) % P; return x, (m * (a[0] - x) - a[1]) % P
def times(k, p):
    r = None
    while k: r = add(r, p) if k & 1 else r; p = add(p, p); k >>= 1
    return r

def tlv(tag, *parts):
    d = b''.join(parts); n = len(d); return bytes([tag]) + (bytes([n]) if n < 128 else (lambda l: bytes([128 | len(l)]) + l)(n.to_bytes((n.bit_length() + 7) // 8, 'big'))) + d
seq = lambda *p: tlv(0x30, *p)
num = lambda n: tlv(2, n.to_bytes(n.bit_length() // 8 + 1, 'big'))
def oid(text):
    a = [int(x) for x in text.split('.')]; out = bytes([a[0] * 40 + a[1]])
    for n in a[2:]:
        b = [n & 127]
        while n := n >> 7: b.append(n & 127 | 128)
        out += bytes(reversed(b))
    return tlv(6, out)
name = lambda cn: seq(tlv(0x31, seq(oid('2.5.4.3'), tlv(12, cn.encode()))))
date = lambda t: tlv(0x18 if t.year >= 2050 else 0x17, t.strftime('%Y%m%d%H%M%SZ' if t.year >= 2050 else '%y%m%d%H%M%SZ').encode())
pem = lambda kind, d: '-----BEGIN %s-----\n%s-----END %s-----\n' % (kind, base64.encodebytes(d).decode(), kind)
HASHES = {'sha256': '1.2.840.10045.4.3.2', 'sha1': '1.2.840.10045.4.1'}
CURVE = '1.2.840.10045.3.1.7'

class Key:
    def __init__(s): s.d = secrets.randbelow(N - 1) + 1; s.q = times(s.d, G); s.point = b'\4' + s.q[0].to_bytes(32, 'big') + s.q[1].to_bytes(32, 'big')
    def public(s): return seq(seq(oid('1.2.840.10045.2.1'), oid(CURVE)), tlv(3, b'\0', s.point))
    def pem(s): return pem('EC PRIVATE KEY', seq(num(1), tlv(4, s.d.to_bytes(32, 'big')), tlv(0xA0, oid(CURVE)), tlv(0xA1, tlv(3, b'\0', s.point))))
    def sign(s, data, how='sha256'):
        z = int.from_bytes(hashlib.new(how, data).digest(), 'big')
        while True:
            k = secrets.randbelow(N - 1) + 1; r = times(k, G)[0] % N; v = pow(k, -1, N) * (z + r * s.d) % N
            if r and v: return seq(num(r), num(v))

class Authority:
    def __init__(s, cn='Test Authority of Xevyron OS', above=None):
        s.cn, s.key, s.above = cn, Key(), above; s.der = s.make(cn, s.key, days=(-400, 4000), ca=True) if not above else above.make(cn, s.key, days=(-400, 4000), ca=True); s.pem = pem('CERTIFICATE', s.der)
    def make(s, cn, key, hosts=(), ips=(), days=(-1, 90), ca=False, how='sha256', use='1.3.6.1.5.5.7.3.1'):
        now = datetime.datetime.now(datetime.timezone.utc); algo = seq(oid(HASHES[how])); yes = tlv(1, b'\xff')
        ext = lambda o, v, hard=False: seq(oid(o), yes if hard else b'', tlv(4, v))
        more = [ext('2.5.29.19', seq(yes) if ca else seq(), True), ext('2.5.29.15', tlv(3, b'\1\6' if ca else b'\7\x80'), True)]
        if not ca: more += [ext('2.5.29.37', seq(oid(use))), ext('2.5.29.17', seq(*[tlv(0x82, h.encode()) for h in hosts], *[tlv(0x87, bytes(map(int, i.split('.')))) for i in ips]))]
        body = seq(tlv(0xA0, num(2)), num(secrets.randbits(100)), algo, name(s.cn), seq(*[date(now + datetime.timedelta(days=d)) for d in days]), name(cn), key.public(), tlv(0xA3, seq(*more)))
        return seq(body, algo, tlv(3, b'\0', s.key.sign(body, how)))
    def server(s, cn, **kw):
        """-> the text for a file with certificate, those of the authorities on the way, and key"""
        k = Key(); c = pem('CERTIFICATE', s.make(cn, k, **kw)); a = s
        while a.above: c += a.pem; a = a.above
        return c + k.pem()
