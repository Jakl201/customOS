"""The live system: an ISO image that starts from a CD, from a USB stick it was written to, or from a stick with a copy of its files.

Everything lies in one FAT volume that UEFI firmware can read. It is there once and described three times: as the El Torito boot
image of a CD, as a partition in the GPT at the beginning of the image, and as files of an ISO 9660 volume, whose directory
points into the FAT volume. The root volume of Xevyron OS is a file that the boot loader copies to memory.
"""
import binascii, io, os, struct, time
import mkimage, novafs

LIVE_MB = 1024                  # size of the root volume in memory; only what is used takes memory
SEC, CD = 512, 2048
README = b"""Xevyron OS live system\r
\r
1. Format a USB stick with FAT32.\r
2. Copy the folders EFI and XEVYRON to the top level of the stick.\r
3. Restart the computer, open its boot menu and choose the stick.\r
\r
The computer needs UEFI, and Secure Boot must be off.\r
Xevyron OS then runs from memory. It does not touch the disks of the computer,\r
and everything you save or install in it is gone when you switch it off.\r
The stick itself is never changed.\r
\r
To keep Xevyron OS, open "Install to Disk" on the desktop. It puts the system\r
on a drive of the computer. ALL DATA ON THAT DRIVE IS DELETED. The program\r
shows what is on the drive and asks before it begins.\r
\r
Keys to press several times right after choosing the stick, if something\r
goes wrong:\r
  V  shows the messages of the kernel\r
  S  starts without the drivers for network and sound\r
"""

def live_volume(root, conf, boot={}):
    """The root volume, cut off behind its last used block. boot: what the installer has to put where the firmware finds it."""
    f = io.BytesIO(); fs = novafs.NovaFS(f, 0, LIVE_MB << 20, fmt=True)
    for d in mkimage.FOLDERS: fs.mkdir(d)
    for base in (root, 'rootfs'):
        for dp, _, fn in sorted(os.walk(base)):
            for x in sorted(fn): p = os.path.join(dp, x); fs.write(os.path.relpath(p, base).replace('\\', '/'), open(p, 'rb').read())
    for name, data in boot.items(): fs.write('sys/boot/' + name, data)
    have = fs.find('etc/xevyron.conf'); text = fs.read(have).decode() if have else ''
    fs.write('etc/xevyron.conf', (text + ''.join('%s=%s\n' % x for x in conf.items())).encode()); mkimage.protect(fs); mkimage.person(fs); fs.close()
    used = next(i for i in range(fs.sb['blocks'] - 1, 0, -1) if fs.bm[i >> 3] >> (i & 7) & 1) + 1
    return f.getvalue()[:used * novafs.B]

def fat16(files, label=b'XEVYRON OS '):
    """A FAT16 volume with clusters of 2 KB that lie on CD sectors. -> image, {path: offset of the data}"""
    spc = CD // SEC; need = lambda n: max(1, (n + CD - 1) // CD)
    dirs = {''}; [dirs.add('/'.join(p.strip('/').split('/')[:k])) for p in files for k in range(p.count('/'))]
    n = max(4200, sum(need(len(d)) for d in files.values()) + len(dirs) + 64); assert n < 65525, 'too large for FAT16'
    fatsz = ((n + 2) * 2 + SEC - 1) // SEC; rootsec = 32; resv = 1 + (-(1 + 2*fatsz + rootsec)) % spc; first = resv + 2*fatsz + rootsec
    img = bytearray((first + n*spc) * SEC); fat = [0xFFF8, 0xFFFF]; at = {}
    def alloc(data):
        k = need(len(data)); start = len(fat); fat.extend([start + i + 1 for i in range(k - 1)] + [0xFFFF])
        off = (first + (start - 2)*spc) * SEC; img[off:off+len(data)] = data; return start, off
    def name83(x): b, _, e = x.upper().partition('.'); assert len(b) <= 8 and len(e) <= 3, x; return b.ljust(8).encode() + e.ljust(3).encode()
    t = time.localtime(); day = (t.tm_year - 1980) << 9 | t.tm_mon << 5 | t.tm_mday; clock = t.tm_hour << 11 | t.tm_min << 5 | t.tm_sec // 2
    def ent(name, attr, clus, size): return struct.pack('<11sBBBHHHHHHHI', name, attr, 0, 0, clock, day, day, 0, clock, day, clus, size)
    def emit(path, parent):
        here = [p for p in files if p.strip('/').rpartition('/')[0] == path]; subs = sorted(d for d in dirs if d and d.rpartition('/')[0] == path)
        start, off = alloc(bytes(CD)) if path else (0, (first - rootsec) * SEC)
        out = ent(b'.          ', 0x10, start, 0) + ent(b'..         ', 0x10, parent, 0) if path else ent(label, 8, 0, 0)
        for d in subs: out += ent(name83(d.rpartition('/')[2]), 0x10, emit(d, start), 0)
        for p in here: c, at[p] = alloc(files[p]); out += ent(name83(p.rpartition('/')[2]), 0x20, c, len(files[p]))
        assert len(out) <= CD; img[off:off+len(out)] = out; return start
    emit('', 0); total = len(img) // SEC; assert len(fat) - 2 <= n
    bpb = struct.pack('<3s8sHBHBHHBHHHIIBBBI11s8s', b'\xEB\x3C\x90', b'XEVYRON ', SEC, spc, resv, 2, rootsec*16, total if total < 65536 else 0, 0xF8, fatsz, 63, 255, 0, 0 if total < 65536 else total, 0x80, 0, 0x29, int(time.time()) & 0xFFFFFFFF, label, b'FAT16   ')
    img[:len(bpb)] = bpb; img[510:512] = b'\x55\xAA'; raw = struct.pack('<%dH' % len(fat), *fat)
    for k in (0, 1): o = (resv + k*fatsz)*SEC; img[o:o+len(raw)] = raw
    return bytes(img), at

def iso9660(fat, at, sizes, label='XEVYRON'):
    """Describe the files inside the FAT volume as a CD, make it bootable as CD and as disk."""
    both = lambda v: struct.pack('<I', v) + struct.pack('>I', v); both2 = lambda v: struct.pack('<H', v) + struct.pack('>H', v); t = time.gmtime()
    dirs = ['']; [dirs.append(d) for d in sorted({'/'.join(p.strip('/').split('/')[:k]) for p in at for k in range(1, p.count('/'))}, key=lambda d: (d.count('/'), d))]
    CATALOG, PATH_L, PATH_M, DIR = 19, 20, 21, 22; base = 512; where = {d: DIR + i for i, d in enumerate(dirs)}; assert DIR + len(dirs) <= base # the volume starts at 1 MB
    total = (base*CD + len(fat) + 34*SEC + CD - 1) // CD
    img = bytearray(total * CD); img[base*CD:base*CD+len(fat)] = fat
    def put(sector, data): img[sector*CD:sector*CD+len(data)] = data
    def record(name, lba, size, flags):
        r = b'\0' + both(lba) + both(size) + bytes((t.tm_year - 1900, t.tm_mon, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec, 0)) + bytes((flags, 0, 0)) + both2(1) + bytes((len(name),)) + name
        r += b'\0' * (len(r) & 1 ^ 1); return bytes((len(r) + 1,)) + r
    for d in dirs:
        up = d.rpartition('/')[0]; out = record(b'\0', where[d], CD, 2) + record(b'\1', where[up], CD, 2); items = [(s.rpartition('/')[2], where[s], CD, 2) for s in dirs if s and s.rpartition('/')[0] == d]
        items += [(p.rpartition('/')[2].upper() + ';1', base + at[p]//CD, sizes[p], 0) for p in at if p.strip('/').rpartition('/')[0] == d]
        for n, lba, size, fl in sorted(items): out += record(n.encode(), lba, size, fl)
        assert len(out) <= CD; put(where[d], out)
    for sector, e in ((PATH_L, '<'), (PATH_M, '>')):
        out = b''
        for d in dirs: n = d.rpartition('/')[2].encode() or b'\0'; out += bytes((len(n), 0)) + struct.pack(e + 'IH', where[d], dirs.index(d.rpartition('/')[0]) + 1) + n + b'\0' * (len(n) & 1)
        put(sector, out); size = len(out)
    text = lambda s, n: s.encode().ljust(n); stamp = time.strftime('%Y%m%d%H%M%S00', t).encode() + b'\0'; none = b'0' * 16 + b'\0'
    pvd = b'\1CD001\1\0' + text('', 32) + text(label, 32) + bytes(8) + both(total) + bytes(32) + both2(1) + both2(1) + both2(CD) + both(size) + struct.pack('<II', PATH_L, 0) + struct.pack('>II', PATH_M, 0) + record(b'\0', where[''], CD, 2)
    pvd += text('', 128) + text('XEVYRON', 128) + text('XEVYRON', 128) + text('XEVYRON', 128) + text('', 37) * 3 + stamp * 2 + none * 2 + b'\1\0'
    put(16, pvd); put(17, b'\0CD001\1' + b'EL TORITO SPECIFICATION'.ljust(32, b'\0') + bytes(32) + struct.pack('<I', CATALOG)); put(18, b'\xffCD001\1')
    v = bytearray(b'\1\xEF\0\0' + b'XEVYRON'.ljust(24, b'\0') + b'\0\0\x55\xAA'); struct.pack_into('<H', v, 28, -sum(struct.unpack('<16H', v)) & 0xFFFF)
    count = len(fat) // SEC; put(CATALOG, bytes(v) + struct.pack('<BBHBBHI', 0x88, 0, 0, 0, 0, count if count < 65536 else 0, base).ljust(32, b'\0')) # 0: firmware takes the rest of the CD
    f = io.BytesIO(bytes(img)); first = base * CD // SEC
    mkimage.gpt(f, total * CD // SEC, [(mkimage.ESP_GUID, 'Xevyron OS Live', first, first + count - 1)], disk='live.xevyron'); return f.getvalue()

LIVE = 'resolution=auto live'
USER = ' autologin=user sudo=nopassword' # whoever has started it from their stick owns it. An installed system asks for an account instead
def build(path, efi, kern, root, conf, words=LIVE):
    words += USER
    loader = open(efi, 'rb').read(); kernel = mkimage.stripped(kern); vol = live_volume(root, conf, {'BOOTX64.EFI': loader, 'KERNEL.ELF': kernel}); cfg = ('%s sum=%08x\n' % (words, binascii.crc32(vol))).encode() # so that a damaged stick is noticed
    files = {'/EFI/BOOT/BOOTX64.EFI': loader, '/XEVYRON/KERNEL.ELF': kernel, '/XEVYRON/BOOT.CFG': cfg, '/XEVYRON/ROOT.IMG': vol, '/README.TXT': README}
    fat, at = fat16(files); data = iso9660(fat, at, {p: len(d) for p, d in files.items()}); tmp = path + '.new'
    with open(tmp, 'wb') as f: f.write(data)
    os.replace(tmp, path); return files
