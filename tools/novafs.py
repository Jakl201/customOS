#!/usr/bin/env python3
"""Host-side NovaFS implementation: format, read, write and check volumes. Layout: include/xevyron/novafs.h

  python tools/novafs.py IMAGE ls [PATH] | cat PATH | check | tree
"""
import struct, sys, time

B = 4096; MAGIC = b'NOVAFS01'; JMAGIC = b'NOVAJRNL'; NDIR = 12; PTRS = 1024; FILE, DIR = 1, 2
SB = struct.Struct('<8s2I2I2I3I3I2I2I'); INO = struct.Struct('<2IQ2q2I14I3I20x'); MODE = 0x10000 # set as soon as an inode knows its owner
SBF = 'magic version bsize blocks inodes jstart jblocks ibm bbm bbmn itab itabn data freeb freei state mounts'.split()

class Inode:
    def __init__(s, ino, raw): s.ino = ino; v = INO.unpack(raw); s.type, s.nlink, s.size, s.mtime, s.ctime, s.blocks, _ = v[:7]; s.ptr = list(v[7:21]); s.uid, s.gid, s.mode = v[21:]
    def pack(s): return INO.pack(s.type, s.nlink, s.size, s.mtime, s.ctime, s.blocks, 0, *s.ptr, s.uid, s.gid, s.mode)

class NovaFS:
    """Works on an open binary file at a byte offset. Writes are direct: only use on unmounted images."""
    def __init__(self, f, off, size=None, fmt=False):
        self.f, self.off = f, off
        if fmt: self.format(size // B)
        v = SB.unpack(self.rb(0)[:SB.size]); self.sb = dict(zip(SBF, v))
        if self.sb['magic'] != MAGIC: raise ValueError('not a NovaFS volume')
        self.replayed = self.replay()
        self.bm = bytearray(b''.join(self.rb(self.sb['bbm'] + i) for i in range(self.sb['bbmn'])))
        self.im = bytearray(self.rb(self.sb['ibm'])); self.hint = self.sb['data']

    def rb(self, n): self.f.seek(self.off + n*B); return self.f.read(B)
    def wb(self, n, d): self.f.seek(self.off + n*B); self.f.write(d.ljust(B, b'\0'))

    def format(self, blocks):
        inodes = min(32768, max(1024, blocks // 6) + 31 & ~31); bbmn = (blocks + B*8 - 1) // (B*8); jb = 505
        ibm = 1 + jb; bbm = ibm + 1; itab = bbm + bbmn; itabn = inodes // 32; data = itab + itabn
        for i in range(data): self.wb(i, b'')
        bm = bytearray(bbmn * B); im = bytearray(B)
        for i in range(data): bm[i >> 3] |= 1 << (i & 7)
        for i in range(blocks, bbmn*B*8): bm[i >> 3] |= 1 << (i & 7)
        im[0] = 3
        for i in range(inodes, B*8): im[i >> 3] |= 1 << (i & 7)
        for i in range(bbmn): self.wb(bbm + i, bytes(bm[i*B:(i+1)*B]))
        self.wb(ibm, bytes(im)); self.wb(1, struct.pack('<8sQII', JMAGIC, 0, 0, 0))
        root = Inode(1, bytes(128)); root.type = DIR; root.nlink = 1; root.mode = MODE | 0o755; root.mtime = root.ctime = int(time.time())
        self.wb(itab, bytes(128) + root.pack())
        self.wb(0, SB.pack(MAGIC, 1, B, blocks, inodes, 1, jb, ibm, bbm, bbmn, itab, itabn, data, blocks - data, inodes - 2, 1, 0))

    def replay(self):
        h = self.rb(self.sb['jstart']); magic, seq, n, csum = struct.unpack_from('<8sQII', h)
        if magic != JMAGIC or not 0 < n <= 504: return 0
        imgs = [self.rb(self.sb['jstart'] + 1 + i) for i in range(n)]; s = 2166136261
        for d in imgs:
            for w in struct.unpack('<1024I', d): s = ((s ^ w) * 16777619) & 0xFFFFFFFF
        if s != csum: return 0
        for t, d in zip(struct.unpack_from('<%dI' % n, h, 24), imgs): self.wb(t, d)
        self.wb(self.sb['jstart'], struct.pack('<8sQII', JMAGIC, seq, 0, 0))
        self.sb = dict(zip(SBF, SB.unpack(self.rb(0)[:SB.size]))); return n

    def close(self):
        self.sb['state'] = 1
        for i in range(self.sb['bbmn']): self.wb(self.sb['bbm'] + i, bytes(self.bm[i*B:(i+1)*B]))
        self.wb(self.sb['ibm'], bytes(self.im)); self.wb(0, SB.pack(*[self.sb[k] for k in SBF])); self.f.flush()

    def inode(self, n): d = self.rb(self.sb['itab'] + n//32); return Inode(n, d[n%32*128:n%32*128+128])
    def put(self, i):
        b = self.sb['itab'] + i.ino//32; d = bytearray(self.rb(b)); d[i.ino%32*128:i.ino%32*128+128] = i.pack(); self.wb(b, bytes(d))

    def balloc(self):
        for i in range(self.hint, self.sb['blocks']):
            if not self.bm[i >> 3] >> (i & 7) & 1:
                self.bm[i >> 3] |= 1 << (i & 7); self.hint = i + 1; self.sb['freeb'] -= 1; return i
        raise OSError('volume full')
    def bfree(self, i): self.bm[i >> 3] &= ~(1 << (i & 7)); self.sb['freeb'] += 1; self.hint = min(self.hint, i)

    def layout(self, i):
        """-> (list of data blocks (0 = hole), list of index blocks)"""
        n = (i.size + B - 1) // B; out = list(i.ptr[:NDIR]); idx = []
        if i.ptr[12]: idx.append(i.ptr[12]); out += struct.unpack('<1024I', self.rb(i.ptr[12]))
        else: out += [0]*PTRS
        if i.ptr[13]:
            idx.append(i.ptr[13])
            for t in struct.unpack('<1024I', self.rb(i.ptr[13])):
                if t: idx.append(t); out += struct.unpack('<1024I', self.rb(t))
                else: out += [0]*PTRS
        return (out + [0]*max(0, n - len(out)))[:n], idx, out[n:]

    def read(self, i):
        blocks = self.layout(i)[0]; return b''.join(self.rb(b) if b else bytes(B) for b in blocks)[:i.size]
    def store(self, i, data):
        """Replace the contents of an inode."""
        old, idx, _ = self.layout(i)
        for b in [b for b in old if b] + idx: self.bfree(b)
        n = (len(data) + B - 1) // B; bl = [self.balloc() for _ in range(n)]; i.ptr = (bl[:NDIR] + [0]*14)[:14] if n < NDIR else bl[:NDIR] + [0, 0]; i.blocks = n
        for k, b in enumerate(bl): self.wb(b, data[k*B:(k+1)*B])
        def table(ps): t = self.balloc(); self.wb(t, struct.pack('<%dI' % len(ps), *ps)); i.blocks += 1; return t
        rest = bl[NDIR:]
        if rest: i.ptr[12] = table(rest[:PTRS])
        rest = rest[PTRS:]
        if rest: i.ptr[13] = table([table(rest[k:k+PTRS]) for k in range(0, len(rest), PTRS)])
        i.size = len(data); i.mtime = int(time.time()); self.put(i)

    def entries(self, d):
        raw = self.read(d); out = []
        for o in range(0, len(raw), 256):
            ino, t, l = struct.unpack_from('<IBB', raw, o)
            if ino: out.append((raw[o+8:o+8+l].decode('utf-8', 'replace'), ino, t))
        return out
    def find(self, path):
        i = self.inode(1)
        for p in [p for p in path.split('/') if p]:
            m = [e for e in self.entries(i) if e[0] == p]
            if not m: return None
            i = self.inode(m[0][1])
        return i
    def create(self, path, typ):
        head, _, name = path.strip('/').rpartition('/'); d = self.find(head)
        if not d: d = self.mkdir(head)
        n = next(k for k in range(2, self.sb['inodes']) if not self.im[k >> 3] >> (k & 7) & 1)
        self.im[n >> 3] |= 1 << (n & 7); self.sb['freei'] -= 1
        i = Inode(n, bytes(128)); i.type = typ; i.nlink = 1; i.uid, i.gid, i.mode = d.uid, d.gid, MODE | (0o755 if typ == DIR else 0o644); i.mtime = i.ctime = int(time.time()); self.put(i)
        raw = bytearray(self.read(d)); nb = name.encode(); rec = (struct.pack('<IBBH', n, typ, len(nb), 0) + nb).ljust(256, b'\0')
        for o in range(0, len(raw), 256):
            if raw[o:o+4] == b'\0\0\0\0': raw[o:o+256] = rec; break
        else: raw += rec
        self.store(d, bytes(raw)); return i
    def own(self, path, uid, gid, mode):
        """Whose a file is and who may do what with it."""
        i = self.find(path)
        if (i.uid, i.gid, i.mode) != (uid, gid, MODE | mode): i.uid, i.gid, i.mode = uid, gid, MODE | mode; self.put(i)
    def mkdir(self, path): return self.find(path) or self.create(path, DIR)
    def write(self, path, data):
        i = self.find(path)
        if i and i.size == len(data) and self.read(i) == data: return False
        self.store(i or self.create(path, FILE), data); return True
    def remove(self, path):
        """Delete a file or an empty directory. -> True if it was there"""
        i = self.find(path); head, _, name = path.strip('/').rpartition('/')
        if not i or not name or (i.type == DIR and self.entries(i)): return False
        d = self.find(head); raw = bytearray(self.read(d))
        for o in range(0, len(raw), 256):
            ino, _, l = struct.unpack_from('<IBB', raw, o)
            if ino == i.ino and raw[o+8:o+8+l].decode('utf-8', 'replace') == name: raw[o:o+4] = bytes(4)
        self.store(d, bytes(raw)); data, idx, _ = self.layout(i)
        for b in [b for b in data if b] + idx: self.bfree(b)
        self.im[i.ino >> 3] &= ~(1 << (i.ino & 7)); self.sb['freei'] += 1; self.put(Inode(i.ino, bytes(128))); return True
    def walk(self, path=''):
        """-> all files and directories below path"""
        for name, ino, t in sorted(self.entries(self.find(path))):
            p = (path + '/' + name).lstrip('/'); yield p, t
            if t == DIR: yield from self.walk(p)

    def check(self):
        """Full consistency check -> list of problems."""
        bad = []; used = {}; seen = set(); sb = self.sb
        def claim(b, who):
            if not sb['data'] <= b < sb['blocks']: bad.append('%s: block %d out of range' % (who, b))
            elif b in used: bad.append('block %d shared by %s and %s' % (b, used[b], who))
            else: used[b] = who
            if b < sb['blocks'] and not self.bm[b >> 3] >> (b & 7) & 1: bad.append('%s: block %d marked free' % (who, b))
        def visit(n, path):
            if n in seen: bad.append('inode %d linked twice (%s)' % (n, path)); return
            seen.add(n); i = self.inode(n)
            if i.type not in (FILE, DIR) or i.nlink != 1: bad.append('%s: bad inode %d type %d nlink %d' % (path, n, i.type, i.nlink)); return
            if not self.im[n >> 3] >> (n & 7) & 1: bad.append('%s: inode %d marked free' % (path, n))
            data, idx, beyond = self.layout(i); cnt = 0
            for b in data + idx:
                if b: claim(b, path); cnt += 1
            if any(beyond): bad.append('%s: blocks beyond end of file' % path)
            if cnt != i.blocks: bad.append('%s: block count %d, found %d' % (path, i.blocks, cnt))
            if i.type == DIR:
                names = set()
                for name, ino, t in self.entries(i):
                    if name in names: bad.append('%s: duplicate entry %s' % (path, name))
                    names.add(name); visit(ino, path.rstrip('/') + '/' + name)
        visit(1, '/')
        for n in range(2, sb['inodes']):
            if self.im[n >> 3] >> (n & 7) & 1 and n not in seen: bad.append('orphan inode %d' % n)
        nused = sum(bin(x).count('1') for x in self.bm); leaked = [b for b in range(sb['data'], sb['blocks']) if self.bm[b >> 3] >> (b & 7) & 1 and b not in used]
        if leaked: bad.append('%d leaked blocks' % len(leaked))
        free = len(self.bm)*8 - nused
        if free != sb['freeb']: bad.append('superblock says %d free blocks, bitmap %d' % (sb['freeb'], free))
        return bad

def open_image(path, mode='rb'):
    """Locate the NovaFS partition of a GPT disk image."""
    f = open(path, mode); f.seek(1024)
    for _ in range(128):
        e = f.read(128); first, last = struct.unpack_from('<QQ', e, 32)
        if first:
            p = f.tell(); f.seek(first*512)
            if f.read(8) == MAGIC: return f, first*512, (last-first+1)*512
            f.seek(p)
    raise ValueError('no NovaFS partition')

class _Overlay:
    """Read-only view: journal replay writes stay in memory."""
    def __init__(s, f): s.f = f; s.w = {}; s.p = 0
    def seek(s, p): s.p = p
    def read(s, n): 
        if s.p in s.w: return s.w[s.p][:n]
        s.f.seek(s.p); return s.f.read(n)
    def write(s, d): s.w[s.p] = bytes(d)
    def flush(s): pass
    def close(s): s.f.close()

def view(path):
    f, off, _ = open_image(path); return NovaFS(_Overlay(f), off)

if __name__ == '__main__':
    fs = view(sys.argv[1]); cmd = sys.argv[2]
    if cmd == 'ls':
        for n, i, t in sorted(fs.entries(fs.find(sys.argv[3] if len(sys.argv) > 3 else '/'))): print('%s %9d %s' % ('d' if t == DIR else '-', fs.inode(i).size, n))
    elif cmd == 'cat': sys.stdout.buffer.write(fs.read(fs.find(sys.argv[3])))
    elif cmd == 'tree':
        for p, t in fs.walk(): print(p + ('/' if t == DIR else ''))
    elif cmd == 'check':
        p = fs.check(); print('\n'.join(p) or 'clean'); sys.exit(bool(p))
