"""Contents of drives for the tests: what other systems leave on a computer, and a look at what Xevyron OS has put on one."""
import binascii, os, struct, sys, uuid

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mkimage, novafs
MB = 1 << 20
MSR, BASIC, RECOVERY, LINUX = map(uuid.UUID, ('E3C9E316-0B5C-4DB8-817D-F92DF00215AE', 'EBD0A0A2-B9E5-4433-87C0-68B6B72699C7', 'DE94BBA4-06D1-4D40-A16A-BFD50179D6AC', '0FC63DAF-8483-4772-8E79-3D69D8477DE4'))

def ntfs(label, sectors):
    """The beginning of an NTFS volume, as far as it tells its name."""
    b = bytearray(128 << 10); b[:11] = b'\xEB\x52\x90NTFS    '; struct.pack_into('<HB', b, 11, 512, 8); b[21] = 0xF8; struct.pack_into('<QQQ', b, 40, sectors - 1, 4, 2); b[64] = 0xF6; b[68] = 1; b[510:512] = b'\x55\xAA'
    for n in range(8):
        r = bytearray(1024); r[:4] = b'FILE'; struct.pack_into('<HH', r, 4, 48, 3); struct.pack_into('<HHHH', r, 16, n or 1, 1, 56, 1); o = 56
        def attribute(kind, value):
            nonlocal o
            size = (24 + len(value) + 7) & ~7; struct.pack_into('<IIBBHHHIHH', r, o, kind, size, 0, 0, 24, 0, 0, len(value), 24, 0); r[o + 24:o + 24 + len(value)] = value; o += size
        attribute(0x10, bytes(48))
        if n == 3: attribute(0x60, label.encode('utf-16-le')); attribute(0x70, bytes(12))
        struct.pack_into('<I', r, o, 0xFFFFFFFF); struct.pack_into('<II', r, 24, o + 8, 1024); struct.pack_into('<H', r, 48, 7)
        for k in (1, 2): r[48 + 2 * k:50 + 2 * k] = r[512 * k - 2:512 * k]; r[512 * k - 2:512 * k] = struct.pack('<H', 7)
        b[4 * 4096 + n * 1024:4 * 4096 + (n + 1) * 1024] = r
    return bytes(b)
def ext4(label): b = bytearray(4096); struct.pack_into('<H', b, 1080, 0xEF53); b[1144:1160] = label.encode().ljust(16, b'\0'); return bytes(b)
def exfat(label):
    b = bytearray(64 << 10); b[:11] = b'\xEB\x76\x90EXFAT   '; struct.pack_into('<IIII', b, 80, 24, 8, 32, 100); struct.pack_into('<I', b, 96, 2); b[108], b[109] = 9, 3; b[510:512] = b'\x55\xAA'
    n = label.encode('utf-16-le'); b[32 * 512:32 * 512 + 2 + len(n)] = bytes((0x83, len(label))) + n; return bytes(b)
def fat(label, size, files={}):
    """A FAT32 volume with a name."""
    v = bytearray(mkimage.fat32(size, {'/A.TXT': b'a', **files})); resv, fatsz = struct.unpack_from('<H', v, 14)[0], struct.unpack_from('<I', v, 36)[0]; root = (resv + 2 * fatsz) * 512
    o = next(o for o in range(root, root + 512, 32) if not v[o]); v[o:o + 12] = label.encode().ljust(11) + b'\x08'; return bytes(v)
def btrfs(label): b = bytearray(68 << 10); b[0x10040:0x10048] = b'_BHRfS_M'; b[0x1012B:0x1012B + len(label)] = label.encode(); return bytes(b)
XFS, LUKS, APFS = b'XFSB' + bytes(104) + b'scratch' + bytes(397), b'LUKS\xba\xbe\0\2' + bytes(504), bytes(32) + b'NXSB' + bytes(476)
BITLOCKER = b'\xEB\x58\x90-FVE-FS-' + bytes(499) + b'\x55\xAA'

def sparse(path, size):
    """An empty drive that takes no space on the disk of this computer."""
    with open(path, 'wb') as f: pass
    if os.name == 'nt': # os.truncate would fill the file with real zeros there
        import subprocess; subprocess.run(['fsutil', 'sparse', 'setflag', path], capture_output=True, check=True)
        with open(path, 'r+b') as f: f.seek(size - 1); f.write(b'\0')
    else: os.truncate(path, size)
    return path
def windows(path, size, label='Windows'):
    """A drive as Windows 11 sets it up: its boot loader, a reserved partition, the system and the recovery environment."""
    sparse(path, size); n = size // 512; esp = 2048; msr = esp + 100 * 2048; c = msr + 16 * 2048; rec = n - 2048 - 700 * 2048 if size > 2000 * MB else n - 2048 - 60 * 2048
    with open(path, 'r+b') as f:
        mkimage.gpt(f, n, [(mkimage.ESP_GUID, 'EFI system partition', esp, msr - 1), (MSR, 'Microsoft reserved partition', msr, c - 1), (BASIC, 'Basic data partition', c, rec - 1), (RECOVERY, '', rec, n - 2048 - 1)], disk='windows' + label)
        f.seek(esp * 512); f.write(mkimage.fat32(100 * MB, {'/EFI/MICROS~1/BOOT/BOOTMGFW.EFI': b'MZ' + bytes(5000), '/EFI/BOOT/BOOTX64.EFI': b'MZ' + bytes(5000)}))
        f.seek(c * 512); f.write(ntfs(label, rec - c)); f.seek(rec * 512); f.write(ntfs('', 60 * 2048))
        for k in range(20): f.seek(c * 512 + (3 + 5 * k) * MB); f.write(os.urandom(4096))
    return path
def old(path, size, parts, chain=()):
    """A drive with a partition table of the old kind. parts: (kind, first sector, sectors, beginning of its contents); chain: those inside an extended partition."""
    sparse(path, size); m = bytearray(512); m[440:446] = b'\x12\x34\x56\x78\0\0'; m[510:512] = b'\x55\xAA'; entry = lambda kind, first, n: struct.pack('<B3sB3sII', 0, b'\0\0\0', kind, b'\0\0\0', first, n)
    with open(path, 'r+b') as f:
        for i, (kind, first, n, data) in enumerate(parts): m[446 + 16 * i:462 + 16 * i] = entry(kind, first, n); f.seek(first * 512); f.write(data)
        if chain:
            base = chain[0][1] - 2048; end = chain[-1][1] + chain[-1][2]; m[446 + 16 * len(parts):462 + 16 * len(parts)] = entry(5, base, end - base)
            for i, (kind, first, n, data) in enumerate(chain):
                e = bytearray(512); e[446:462] = entry(kind, 2048, n); e[510:512] = b'\x55\xAA'
                if i + 1 < len(chain): e[462:478] = entry(5, chain[i + 1][1] - 2048 - base, chain[i + 1][2] + 2048)
                f.seek((first - 2048) * 512); f.write(e); f.seek(first * 512); f.write(data)
        f.seek(0); f.write(m)
    return path

# ---------------------------------------------------------------- what the installer has written
def guid(b): return uuid.UUID(bytes_le=bytes(b))
def table(f, size, sec):
    """Both copies of a GPT, checked strictly as firmware does. -> [(type, guid, first byte, bytes, name)]"""
    n = size // sec; seen = []; rd = lambda at, k: (f.seek(at), f.read(k))[1]
    m = rd(0, 512); assert m[510:512] == b'\x55\xAA' and m[446:450] == b'\0\0\2\0' and m[450] == 0xEE and struct.unpack_from('<II', m, 454) == (1, min(n - 1, 0xFFFFFFFF)) and not any(m[462:510]), 'protective MBR'
    for me, other, where in ((1, n - 1, 2), (n - 1, 1, n - 1 - 16384 // sec)):
        h = rd(me * sec, sec); sig, rev, size_, crc, zero, my, alt, first, last, disk, tab, count, each, tcrc = struct.unpack_from('<8sIIIIQQQQ16sQIII', h)
        assert (sig, rev, size_, zero, my, alt, tab, count, each) == (b'EFI PART', 0x10000, 92, 0, me, other, where, 128, 128) and not any(h[92:]), 'header %d' % me
        assert (first, last) == (2 + 16384 // sec, n - 2 - 16384 // sec) and binascii.crc32(h[:16] + bytes(4) + h[20:92]) == crc, 'header %d' % me
        t = rd(tab * sec, 16384); assert binascii.crc32(t) == tcrc; seen.append((disk, t))
    assert seen[0] == seen[1]; out = []
    for i in range(128):
        e = seen[0][1][i * 128:i * 128 + 128]
        if not any(e): continue
        a, b, attr = struct.unpack_from('<QQQ', e, 32); assert first <= a <= b <= last and all(b * sec < o[2] or a * sec >= o[2] + o[3] for o in out) and attr == 0 and a * sec % MB == 0
        out.append((guid(e[:16]), guid(e[16:32]), a * sec, (b - a + 1) * sec, e[56:].decode('utf-16-le').rstrip('\0')))
    ids = [o[1] for o in out] + [guid(disk)]; assert len(set(ids)) == len(ids) and all(x.version == 4 for x in ids), ids
    return out
def fat32_files(v):
    """The files of a FAT32 volume. Everything that firmware could stumble over is checked."""
    sec, spc, resv, nfat, nroot, small, media, fat16 = struct.unpack_from('<HBHBHHBH', v, 11); hidden, total, fatsz, flags, ver, root, info, copy = struct.unpack_from('<IIIHHIHH', v, 28)
    assert (nfat, nroot, small, media, fat16, flags, ver, v[82:90], v[510:512]) == (2, 0, 0, 0xF8, 0, 0, 0, b'FAT32   ', b'\x55\xAA') and total * sec == len(v), 'boot sector'
    assert v[copy * sec:(copy + 1) * sec] == v[:sec], 'copy of the boot sector'; data = resv + 2 * fatsz; n = (total - data) // spc; assert 65525 <= n and (n + 2) * 4 <= fatsz * sec, n
    a, b = v[resv * sec:(resv + fatsz) * sec], v[(resv + fatsz) * sec:data * sec]; assert a == b; fat = [x & 0x0FFFFFFF for x in struct.unpack('<%dI' % (n + 2), a[:(n + 2) * 4])]; assert fat[0] == 0x0FFFFFF8 and fat[1] == 0x0FFFFFFF
    i = v[info * sec:(info + 1) * sec]; assert i[:4] == b'RRaA' and i[484:488] == b'rrAa' and i[508:512] == b'\0\0\x55\xAA'; free, nxt = struct.unpack_from('<II', i, 488); seen = set(); names = []
    def chain(c):
        out = []
        while c < 0x0FFFFFF8: assert 2 <= c < n + 2 and c not in seen, c; seen.add(c); o = (data + (c - 2) * spc) * sec; out.append(v[o:o + spc * sec]); c = fat[c]
        return b''.join(out)
    def walk(c, up, path):
        d = chain(c); out = {}
        for o in range(0, len(d), 32):
            e = d[o:o + 32]
            if not e[0]: assert not any(d[o:]); break
            lo, size = struct.unpack_from('<HI', e, 26); k = struct.unpack_from('<H', e, 20)[0] << 16 | lo; name = e[:8].decode().rstrip() + ('.' + e[8:11].decode().rstrip() if e[8:11] != b'   ' else '')
            if e[11] == 8: names.append(e[:11].decode().rstrip()); assert not path; continue
            if name in ('.', '..'): assert k == (c if name == '.' else up) and o == (0 if name == '.' else 32); continue
            assert name == name.upper() and e[11] in (0x10, 0x20)
            if e[11] == 0x10: assert size == 0; out.update(walk(k, c if path else 0, path + '/' + name))
            else: b = chain(k); assert 0 <= len(b) - size < spc * sec and not any(b[size:]); out[path + '/' + name] = b[:size]
        return out
    out = walk(root, 0, ''); assert free == n - len(seen) == sum(x == 0 for x in fat) and fat[nxt] == 0 and all(fat[c] == 0 for c in range(2, n + 2) if c not in seen), 'free clusters'; out['label'] = names; return out
def installed(path, sec=512):
    """Everything about a drive with Xevyron OS: (partitions, files of the EFI partition, the volume). Raises when something is wrong."""
    size = os.path.getsize(path)
    with open(path, 'rb') as f:
        t = table(f, size, sec); assert [(p[0], p[4]) for p in t] == [(mkimage.ESP_GUID, 'EFI'), (mkimage.XEV_GUID, 'Xevyron OS')], t
        f.seek(t[0][2]); files = fat32_files(f.read(t[0][3]))
    return t, files
