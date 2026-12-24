"""Sticks for the tests: makes volumes with FAT12, FAT16, FAT32 and exFAT, and examines them afterwards without mercy.

Written from the descriptions of the formats and not from kernel/fs/fat.c, so that a mistake there does not go unnoticed here."""
import struct, time

SEC = 512
def upper_table():
    t = []
    for c in range(65536):
        u = chr(c).upper() if not 0xD800 <= c < 0xE000 else chr(c)
        t.append(ord(u) if len(u) == 1 and ord(u) < 65536 else c)
    return t
UPPER = upper_table()
def wide(name): return list(struct.unpack('<%dH' % (len(name.encode('utf-16-le')) // 2), name.encode('utf-16-le')))
def up(name): return tuple(UPPER[c] for c in wide(name))
def rol(x, bits, add): return ((x >> 1 | (x & 1) << (bits - 1)) + add) & ((1 << bits) - 1)
def summed(data, bits, skip=(), x=0):
    for i, b in enumerate(data):
        if i not in skip: x = rol(x, bits, b)
    return x
def short_sum(s): return summed(s, 8)
def stamp(t):
    g = time.gmtime(t); return ((g.tm_year - 1980) << 25 | g.tm_mon << 21 | g.tm_mday << 16 | g.tm_hour << 11 | g.tm_min << 5 | g.tm_sec // 2)
WHEN = 1766000000 # what files have that are made here
WHERE = [1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30]

class Volume:
    """files: path -> bytes, or None for a folder. gaps: every file is torn into pieces. label: at most 11 letters"""
    def __init__(s, kind, size, files={}, label='', cluster=None, gaps=False, fats=2, entries=512):
        s.kind, s.size, s.gaps, s.ex = kind, size, gaps, kind == 'exfat'; total = size // SEC; s.img = bytearray(size); s.fats = 1 if s.ex else fats
        s.cs = cluster or {'fat12': 2048, 'fat16': 2048 if size < 128 << 20 else 8192, 'fat32': 512 if size < 128 << 20 else 4096, 'exfat': 4096 if size < 256 << 20 else 32768}[kind]; spc = s.cs // SEC
        s.bits = {'fat12': 12, 'fat16': 16}.get(kind, 32); res = {'fat12': 1, 'fat16': 4, 'fat32': 32, 'exfat': 2048}[kind]; root = 0 if s.bits == 32 else entries // 16; fat = 1
        while (((total - res - s.fats * fat - root) // spc + 2) * s.bits + 7) // 8 > fat * SEC: fat += 1
        if s.ex: fat = -(-fat // 8) * 8
        s.res, s.fatn, s.rootn = res, fat, root; s.data = (res + s.fats * fat + root) * SEC; s.n = (size - s.data) // s.cs; s.fat = [0] * (s.n + 2); s.next = 2; s.label = label
        assert {'fat12': s.n < 4085, 'fat16': 4085 <= s.n < 65525, 'fat32': s.n >= 65525, 'exfat': True}[kind], (kind, s.n)
        s.fat[0] = {12: 0xFF8, 16: 0xFFF8, 32: 0xFFFFFFF8 if s.ex else 0x0FFFFFF8}[s.bits]; s.fat[1] = {12: 0xFFF, 16: 0xFFFF, 32: 0xFFFFFFFF if s.ex else 0x0FFFFFFF}[s.bits]; s.end = s.fat[1]; s.taken = set()
        tree = {}
        for p, d in files.items():
            at = tree; *way, name = p.split('/')
            for w in way: at = at.setdefault(w, {})
            if d is None: at.setdefault(name, {})
            else: at[name] = d
        extra = b''
        if s.ex:
            bm = s.put(bytes((s.n + 7) // 8), whole=True); t = b''; i = 0
            while i < 65536: # letters that are their own capital are left out
                k = i
                while k < 65536 and UPPER[k] == k: k += 1
                if k - i > 2: t += struct.pack('<HH', 0xFFFF, min(k - i, 0xFFFF)); i += min(k - i, 0xFFFF)
                else: t += struct.pack('<H', UPPER[i]); i += 1
            u = s.put(t); lab = wide(label); extra = struct.pack('<BB22s8x', 0x83, len(lab), struct.pack('<11H', *lab, *[0] * (11 - len(lab)))) if label else b''
            extra += struct.pack('<BB18xIQ', 0x81, 0, bm, (s.n + 7) // 8) + struct.pack('<B3xI12xIQ', 0x82, summed(t, 32), u, len(t))
        elif label: extra = label.upper().encode('cp850').ljust(11) + bytes([8]) + bytes(10) + struct.pack('<I6x', stamp(WHEN))
        s.root = s.folder(tree, extra, True)
        if s.ex:
            m = bytearray((s.n + 7) // 8)
            for c in s.taken: m[(c - 2) >> 3] |= 1 << (c - 2 & 7)
            at = s.data + (bm - 2) * s.cs; s.img[at:at + len(m)] = m
        s.write_fat(); s.boot()
    def alloc(s, n, whole=False):
        out = []
        while len(out) < n:
            if s.next - 2 >= s.n: raise ValueError('the volume is full')
            out.append(s.next); s.next += 1 + (s.gaps and not whole and len(out) % 3 == 0)
        s.taken |= set(out); return out
    def put(s, d, whole=False, chain=True, least=0):
        c = s.alloc(max(least, -(-len(d) // s.cs)), whole)
        for i, x in enumerate(c): at = s.data + (x - 2) * s.cs; part = d[i * s.cs:(i + 1) * s.cs]; s.img[at:at + len(part)] = part
        if chain:
            for a, b in zip(c, c[1:] + [s.end]): s.fat[a] = b
        s.last = c; return c[0] if c else 0
    def folder(s, tree, extra, top=False, parent=0):
        # The place comes first, because the folders in it have to know it.
        count = sum(20 + 1 for _ in tree) * 32 + len(extra) + 96
        own = None
        if not (top and s.bits < 32): own = s.alloc(-(-count // s.cs))
        body = bytearray(extra)
        if not top and not s.ex:
            for n, c in ((b'.', own[0]), (b'..', parent)): body += n.ljust(11) + struct.pack('<BBBIHHIHI', 16, 0, 0, stamp(WHEN), 0, c >> 16, stamp(WHEN), c & 65535, 0)
        used = set()
        for name, d in tree.items():
            isdir = isinstance(d, dict); flag = True; size = 0
            if isdir: first = s.folder(d, b'', False, 0 if top else own[0]); size = len(s.last) * s.cs; clusters = s.last
            else: first = s.put(d, chain=not s.ex or s.gaps); size = len(d); clusters = s.last
            flag = s.ex and bool(clusters) and not (s.gaps or isdir)
            body += s.entries_ex(name, isdir, first, size, flag) if s.ex else s.entries(name, isdir, first, size, used)
        if own is None: at = s.data - s.rootn * SEC; assert len(body) <= s.rootn * SEC; s.img[at:at + len(body)] = body; return 0
        for i, x in enumerate(own): at = s.data + (x - 2) * s.cs; part = body[i * s.cs:(i + 1) * s.cs]; s.img[at:at + len(part)] = part
        for a, b in zip(own, own[1:] + [s.end]): s.fat[a] = b
        s.last = own; return own[0]
    def entries(s, name, isdir, first, size, used):
        base, dot, ext = name.upper().rpartition('.') if '.' in name[1:] else (name.upper(), '', ''); clean = lambda t: ''.join(c if c.isascii() and (c.isalnum() or c in "$%'-_@~`!(){}^#&") else '_' for c in t if c not in ' .')
        exact = name == name.upper() and clean(base) == base and clean(ext) == ext and len(base) <= 8 and len(ext) <= 3 and name.isascii(); base, ext = clean(base), clean(ext)[:3]; sh = base[:8].ljust(8) + ext.ljust(3); i = 1
        if not exact or sh in used:
            while True:
                t = '~%d' % i; sh = (base[:8 - len(t)] + t).ljust(8) + ext.ljust(3); i += 1
                if sh not in used: break
        used.add(sh); sh = sh.encode(); out = b''
        if not exact:
            w = wide(name); n = -(-len(w) // 13); w = (w + [0] + [0xFFFF] * 13)[:n * 13]
            for k in range(n, 0, -1):
                e = bytearray(32); e[0] = k | (64 if k == n else 0); e[11] = 15; e[13] = short_sum(sh)
                for j, o in enumerate(WHERE): struct.pack_into('<H', e, o, w[(k - 1) * 13 + j])
                out += e
        return out + sh + struct.pack('<BBBIHHIHI', 16 if isdir else 32, 0, 0, stamp(WHEN), stamp(WHEN) >> 16, first >> 16, stamp(WHEN), first & 65535, 0 if isdir else size)
    def entries_ex(s, name, isdir, first, size, flag):
        w = wide(name); n = -(-len(w) // 15); h = summed(b''.join(struct.pack('<H', UPPER[c]) for c in w), 16)
        e = bytearray(struct.pack('<BBHH2xIII5B7x', 0x85, 1 + n, 0, 16 if isdir else 32, stamp(WHEN), stamp(WHEN), stamp(WHEN), 0, 0, 0x80, 0x80, 0x80)) + struct.pack('<BBxBH2xQ4xIQ', 0xC0, 1 | flag << 1, len(w), h, size, first, size)
        w += [0] * (n * 15 - len(w))
        for k in range(n): e += struct.pack('<BB15H', 0xC1, 0, *w[k * 15:k * 15 + 15])
        struct.pack_into('<H', e, 2, summed(e, 16, (2, 3))); return bytes(e)
    def write_fat(s):
        if s.bits == 12:
            raw = bytearray(len(s.fat) * 3 // 2 + 2)
            for i, v in enumerate(s.fat): o = i * 3 // 2; x = raw[o] | raw[o + 1] << 8; x |= v << 4 if i & 1 else v; raw[o:o + 2] = struct.pack('<H', x)
        else: raw = struct.pack('<%d%s' % (len(s.fat), 'H' if s.bits == 16 else 'I'), *s.fat)
        for k in range(s.fats): o = (s.res + k * s.fatn) * SEC; s.img[o:o + len(raw)] = raw
    def boot(s):
        total = s.size // SEC
        if s.ex:
            b = bytearray(12 * SEC); struct.pack_into('<3s8s53xQQIIIIIIHHBBBBB', b, 0, b'\xEB\x76\x90', b'EXFAT   ', 0, total, s.res, s.fatn, s.data // SEC, s.n, s.root, 0x12345678, 0x100, 0, 9, (s.cs // SEC).bit_length() - 1, 1, 0x80, 0xFF)
            for k in range(9): b[k * SEC + 510:k * SEC + 512] = b'\x55\xAA'
            x = summed(b[:11 * SEC], 32, (106, 107, 112)); b[11 * SEC:] = struct.pack('<I', x) * 128; s.img[:12 * SEC] = b; s.img[12 * SEC:24 * SEC] = b; return
        small = total < 65536 and s.bits != 32; b = struct.pack('<3s8sHBHBHHBHHHII', b'\xEB\x3C\x90', b'MSDOS5.0', SEC, s.cs // SEC, s.res, s.fats, s.rootn * 16, total if small else 0, 0xF8, 0 if s.bits == 32 else s.fatn, 63, 255, 0, 0 if small else total)
        if s.bits == 32: b += struct.pack('<IHHIHH12x', s.fatn, 0, 0, s.root, 1, 6)
        b += struct.pack('<BBBI11s8s', 0x80, 0, 0x29, 0x12345678, (s.label.upper() or 'NO NAME').encode('cp850').ljust(11), {12: b'FAT12   ', 16: b'FAT16   ', 32: b'FAT32   '}[s.bits]); s.img[:len(b)] = b; s.img[510:512] = b'\x55\xAA'
        if s.bits == 32: s.img[SEC:2 * SEC] = struct.pack('<I480xIII12xI', 0x41615252, 0x61417272, s.n - len(s.taken), s.next, 0xAA550000); s.img[6 * SEC:8 * SEC] = s.img[:2 * SEC]

def stick(*volumes, table=True):
    """A whole stick with these volumes: with a partition table, or one volume without. Returns the bytes and where each volume begins"""
    if not table: return bytes(volumes[0].img), [0]
    img = bytearray(1 << 20); at = []
    for i, v in enumerate(volumes):
        at.append(len(img)); struct.pack_into('<B3xB3xII', img, 446 + 16 * i, 0, {'fat12': 1, 'fat16': 6, 'fat32': 12, 'exfat': 7}[v.kind], len(img) // SEC, v.size // SEC); img += v.img
    img[510:512] = b'\x55\xAA'; return bytes(img), at

class Found:
    """What is on a volume. files: path -> bytes, None for a folder. wrong: everything that should not be. clean: it was ejected properly"""
    def __init__(s, img, at=0, look=True):
        s.i = memoryview(img)[at:]; s.files = {}; s.wrong = []; s.times = {}; s.readonly = set(); s.owner = {}; s.heads = {}; s.twice = []; b = s.i; s.ex = bytes(b[3:11]) == b'EXFAT   '; s.label = ''; s.contig = set()
        if s.ex:
            _, total, fo, fl, ho, s.n, s.root, _, _, fl2, ss, cs, _, _, _ = struct.unpack_from('<QQIIIIIIHHBBBBB', b, 64); s.bits = 32; s.cs = 1 << ss + cs; s.fo = fo << ss; s.data = ho << ss; s.fats = 1; s.fl = fl << ss; s.clean = not fl2 & 2
            if summed(b[:11 << ss], 32, (106, 107, 112)) != struct.unpack_from('<I', b, 11 << ss)[0]: s.bad('the checksum of the boot sectors')
        else:
            sec, spc, res, s.fats, ents, t16, _, f16, _, _, _, t32, f32 = struct.unpack_from('<HBHBHHBHHHIII', b, 11); s.cs = sec * spc; fs = f16 or f32; s.fo = res * sec; s.fl = fs * sec; s.rootat = (res + s.fats * fs) * sec; s.data = s.rootat + ents * 32; s.n = ((t16 or t32) * sec - s.data) // s.cs
            s.bits = 32 if not f16 else 12 if s.n < 4085 else 16; s.root = struct.unpack_from('<I', b, 44)[0] if s.bits == 32 else 0; copies = [bytes(b[s.fo + k * s.fl:s.fo + (k + 1) * s.fl]) for k in range(s.fats)]
            if len(set(copies)) != 1: s.bad('the copies of the FAT differ')
        raw = bytes(b[s.fo:s.fo + s.fl]); k = s.n + 2
        s.fat = [((raw[i * 3 // 2] | raw[i * 3 // 2 + 1] << 8) >> (4 if i & 1 else 0)) & 0xFFF for i in range(k)] if s.bits == 12 else list(struct.unpack_from('<%d%s' % (k, 'H' if s.bits == 16 else 'I'), raw))
        if s.bits == 32 and not s.ex: s.fat = [x & 0x0FFFFFFF for x in s.fat]
        s.eoc = {12: 0xFF8, 16: 0xFFF8, 32: 0xFFFFFFFF if s.ex else 0x0FFFFFF8}[s.bits]
        if not s.ex: s.clean = s.bits == 12 or bool(s.fat[1] & (0x8000 if s.bits == 16 else 0x08000000))
        if look: s.examine()
    def bad(s, what): s.wrong.append(what)
    def chain(s, first, name, count=None, contig=False):
        out = []
        if contig: out = list(range(first, first + count))
        else:
            c = first
            while True:
                if not 2 <= c < s.n + 2: s.bad('%s: cluster %x does not exist' % (name, c)); break
                if len(out) > s.n: s.bad('%s: its chain goes round in circles' % name); break
                out.append(c); c = s.fat[c]
                if c >= s.eoc: break
        if out and out[0] in s.heads: s.twice.append((s.heads[out[0]], name)); return out # one file with two names: pulled out while it got another one
        if out: s.heads[out[0]] = name
        for c in out:
            if c in s.owner: s.bad('%s: cluster %x belongs to %s' % (name, c, s.owner[c]))
            s.owner[c] = name
        return out
    def body(s, clusters): return b''.join(s.i[s.data + (c - 2) * s.cs:s.data + (c - 1) * s.cs] for c in clusters)
    def examine(s):
        d = s.body(s.chain(s.root, '/')) if s.bits == 32 else bytes(s.i[s.rootat:s.data]); s.folder(d, '', 0)
        if s.ex:
            c = s.chain(s.map[0], 'the bitmap'); m = s.body(c)[:(s.n + 7) // 8]; used = {i + 2 for i in range(s.n) if m[i >> 3] >> (i & 7) & 1}
            u = s.body(s.chain(s.upc[0], 'the table of letters'))[:s.upc[1]]
            if summed(u, 32) != s.upc[2]: s.bad('the checksum of the table of letters')
        else:
            used = {i for i in range(2, s.n + 2) if s.fat[i]}
            if s.bits == 32:
                f, = struct.unpack_from('<I', s.i, 512 + 488); s.freehint = f
                if s.clean and f not in (0xFFFFFFFF, s.n - len(used)): s.bad('the number of free clusters: %d, not %d' % (f, s.n - len(used)))
        own = set(s.owner); s.free = s.n - len(used)
        if used - own: s.bad('%d lost clusters, %s' % (len(used - own), sorted(used - own)[:5]))
        if own - used: s.bad('%d clusters are in use and marked as free, %s' % (len(own - used), [(c, s.owner[c]) for c in sorted(own - used)[:5]]))
    def content(s, name, clusters, size, isdir, valid=None):
        need = -(-size // s.cs)
        if len(clusters) != need and not (isdir and not s.ex): s.bad('%s: %d clusters for %d bytes' % (name, len(clusters), size))
        d = s.body(clusters)[:size]; return d if valid is None or valid == size else d[:valid] + bytes(size - valid)
    def add(s, path, name, seen):
        k = up(name)
        if k in seen: s.bad('%s/%s is there twice' % (path, name))
        seen.add(k)
        if name[-1] in ' .' or any(ord(c) < 32 or c in '"*/:<>?\\|' for c in name): s.bad('%r: not a proper name' % name)
        return (path + '/' + name).lstrip('/')
    def folder(s, d, path, own, parent=0):
        seen, shorts, longs, i = set(), set(), [], 0
        while i < len(d):
            e = d[i:i + 32]; i += 32
            if not e[0]:
                if any(d[k] for k in range(i, len(d), 32)): s.bad('/%s: something comes behind the end' % path)
                break
            if s.ex:
                if e[0] == 0x81: s.map = struct.unpack('<IQ', e[20:32]); continue
                if e[0] == 0x82: s.upc = (*struct.unpack('<IQ', e[20:32]), struct.unpack_from('<I', e, 4)[0]); continue
                if e[0] == 0x83: s.label = e[2:2 + 2 * e[1]].decode('utf-16-le'); continue
                if not e[0] & 0x80: continue
                if e[0] != 0x85: s.bad('/%s: an entry of the kind %x' % (path, e[0])); continue
                whole = d[i - 32:i + 32 * e[1]]; i += 32 * e[1]; st = whole[32:64]
                if st[0] != 0xC0 or any(whole[k] != 0xC1 for k in range(64, len(whole), 32)): s.bad('/%s: a name in disorder' % path); continue
                if summed(whole, 16, (2, 3)) != struct.unpack_from('<H', whole, 2)[0]: s.bad('/%s: the checksum of an entry' % path)
                w = b''.join(whole[k + 2:k + 32] for k in range(64, len(whole), 32)); name = w[:2 * st[3]].decode('utf-16-le')
                if len(whole) // 32 != 2 + -(-st[3] // 15): s.bad('%s: %d entries' % (name, len(whole) // 32))
                if summed(b''.join(struct.pack('<H', c) for c in up(name)), 16) != struct.unpack_from('<H', st, 4)[0]: s.bad('%s: the hash of the name' % name)
                valid, = struct.unpack_from('<Q', st, 8); first, size = struct.unpack_from('<IQ', st, 20); attr = struct.unpack_from('<H', whole, 4)[0]; isdir = bool(attr & 16); full = s.add(path, name, seen)
                if valid > size or (isdir and valid != size): s.bad('%s: %d of %d bytes are valid' % (full, valid, size))
                if not st[1] & 1: s.bad(full + ': no clusters possible')
                if bool(first) != bool(size): s.bad('%s: %d bytes from cluster %d on' % (full, size, first))
                if not first and st[1] & 2: s.bad(full + ': nothing in one piece')
                c = s.chain(first, full, -(-size // s.cs), bool(st[1] & 2)) if first else []; body = s.content(full, c, size, isdir, valid); t, z = struct.unpack_from('<I', whole, 12)[0], whole[23]; zone = ((z & 127) ^ 64) - 64 if z & 128 else 0
                if st[1] & 2: s.contig.add(full)
            else:
                if e[0] == 0xE5: longs = []; continue
                if e[11] & 63 == 15: longs.append(e); continue
                if e[11] & 8: s.label = e[:11].decode('cp850').rstrip(); longs = []; continue
                attr = e[11]; first = (struct.unpack_from('<H', e, 20)[0] if s.bits == 32 else 0) << 16 | struct.unpack_from('<H', e, 26)[0]; size, = struct.unpack_from('<I', e, 28); isdir = bool(attr & 16); sh = e[:8].decode('cp850').rstrip() + ('.' + e[8:11].decode('cp850').rstrip() if e[8:11].strip() else '')
                if s.bits != 32 and struct.unpack_from('<H', e, 20)[0]: s.bad('%s: a high half of the cluster' % sh)
                if e[0] == 46:
                    if first != (own if sh == '.' else parent) or i > 64 or not path: s.bad('/%s: “%s” leads to %x' % (path, sh, first))
                    continue
                if path and i <= 64: s.bad('/%s does not begin with . and ..' % path)
                if longs:
                    n = len(longs); w = []
                    if [x[0] for x in longs] != [n | 64] + list(range(n - 1, 0, -1)) or any(x[13] != short_sum(e[:11]) or x[12] or x[26] or x[27] for x in longs): s.bad('/%s: the long name of %s is in disorder' % (path, sh))
                    for x in reversed(longs): w += [struct.unpack_from('<H', x, o)[0] for o in WHERE]
                    if 0 in w:
                        if any(c != 0xFFFF for c in w[w.index(0) + 1:]): s.bad('/%s: %s: rubbish behind the name' % (path, sh))
                        w = w[:w.index(0)]
                    if len(w) <= 13 * (n - 1): s.bad('/%s: %s: too many entries' % (path, sh))
                    name = struct.pack('<%dH' % len(w), *w).decode('utf-16-le')
                else: name = sh
                if e[:11] in shorts: s.bad('/%s: the short name %s is there twice' % (path, sh))
                shorts.add(e[:11]); longs = []; full = s.add(path, name, seen)
                if isdir and size: s.bad(full + ': a folder with a size')
                if not isdir and bool(first) != bool(size): s.bad('%s: %d bytes from cluster %d on' % (full, size, first))
                if isdir and not first: s.bad(full + ': a folder without a place'); continue
                c = s.chain(first, full) if first else []; body = s.content(full, c, len(c) * s.cs if isdir else size, isdir); t, zone = struct.unpack_from('<I', e, 22)[0], 0
            try: s.times[full] = time.strptime('%d %d %d %d %d %d' % (1980 + (t >> 25), t >> 21 & 15, t >> 16 & 31, t >> 11 & 31, t >> 5 & 63, (t & 31) * 2), '%Y %m %d %H %M %S')[:6], zone
            except ValueError: s.bad('%s: the time %x' % (full, t))
            if attr & 1: s.readonly.add(full)
            s.files[full] = None if isdir else body
            if isdir: s.folder(body, full, first, 0 if not path else own)
        if longs: s.bad('/%s: a long name without a file' % path)

if __name__ == '__main__': # the two halves against each other
    import random
    rnd = random.Random(1); files = {'README.TXT': b'hello', 'Ein langer Name mit Ümläuten und 日本語.txt': b'x' * 5000, 'a/b/c/deep': rnd.randbytes(70000), 'empty': b'', 'folder': None, **{'many/file %03d' % i: b'%d' % i for i in range(200)}}
    for kind, size in (('fat12', 4 << 20), ('fat16', 32 << 20), ('fat32', 40 << 20), ('exfat', 16 << 20)):
        for gaps in (False, True):
            v = Volume(kind, size, files, 'STICK', gaps=gaps); img, at = stick(v); f = Found(img, at[0]); want = dict(files, a=None, many=None, **{'a/b': None, 'a/b/c': None}); print(kind, gaps, f.label, f.clean, f.wrong[:5], f.files == want)
