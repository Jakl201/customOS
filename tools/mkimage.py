"""Assemble the bootable disk image: GPT, FAT32 EFI system partition, NovaFS root partition."""
import binascii, os, struct, time, uuid
import novafs

SEC = 512; MB = 1024*1024
ESP_MB, ROOT_MB = 40, 256
FOLDERS = 'bin', 'apps', 'etc', 'home', 'home/Documents', 'sys', 'tmp', 'dev'
MANIFEST = 'sys/manifest'       # the files that were installed, with their checksums
LEGACY = dict.fromkeys(['apps/launcher', 'bin/sysfetch'] + ['sys/fonts/%s.nf' % f for f in 'bold huge large mono monobold small title ui'.split()], '-') # images from before there was a list
LEGACY['home/Welcome.txt'] = '9ece7021'
ESP_GUID = uuid.UUID('C12A7328-F81F-11D2-BA4B-00A0C93EC93B'); NOVA_GUID = uuid.UUID('4E4F5641-0001-4653-8000-4E6F76614F53')

def fat32(size, files):
    """Build a FAT32 volume holding `files` {'/PATH/NAME.EXT': bytes} (8.3 names only)."""
    total = size // SEC; resv = 32; spc = 1
    fatsz = (total - resv + 2*127) // 129 + 1       # sectors per FAT for one-sector clusters
    first = resv + 2*fatsz; clusters = (total - first) // spc
    assert clusters >= 65525, 'too small for FAT32'
    img = bytearray(size); fat = [0x0FFFFFF8, 0x0FFFFFFF]
    def alloc(data):
        n = max(1, (len(data) + SEC - 1) // SEC); start = len(fat)
        for k in range(n): fat.append(start + k + 1 if k < n-1 else 0x0FFFFFFF)
        off = (first + start - 2) * SEC; img[off:off+len(data)] = data
        return start
    tree = {}
    for path, data in files.items():
        d = tree; parts = path.strip('/').split('/')
        for p in parts[:-1]: d = d.setdefault(p, {})
        d[parts[-1]] = data
    def name83(n):
        b, _, e = n.upper().partition('.'); assert len(b) <= 8 and len(e) <= 3, n
        return b.ljust(8).encode() + e.ljust(3).encode()
    def ent(n, attr, clus, size): return struct.pack('<11sBBBHHHHHHHI', n, attr, 0, 0, 0, 0x5C21, 0x5C21, clus >> 16, 0, 0x5C21, clus & 0xFFFF, size)
    def emit(d, parent, root=False):
        n = len(d) + (0 if root else 2); start = alloc(bytes(max(n, 1)*32)); out = b''
        if not root: out = ent(b'.          ', 0x10, start, 0) + ent(b'..         ', 0x10, parent, 0)
        for name, v in d.items():
            if isinstance(v, dict): out += ent(name83(name), 0x10, emit(v, 0 if root else start), 0)
            else: out += ent(name83(name), 0x20, alloc(v), len(v))
        off = (first + start - 2) * SEC; img[off:off+len(out)] = out
        return start
    rootc = emit(tree, 0, True)
    bpb = struct.pack('<3s8sHBHBHHBHHHIIIHHIHH12xBBBI11s8s', b'\xEB\x58\x90', b'NOVAOS  ', SEC, spc, resv, 2, 0, 0, 0xF8, 0, 63, 255, 0, total, fatsz, 0, 0, rootc, 1, 6, 0x80, 0, 0x29, 0x4E4F5641, b'NOVA ESP   ', b'FAT32   ')
    for base in (0, 6*SEC): img[base:base+len(bpb)] = bpb; img[base+510:base+512] = b'\x55\xAA'
    for base in (SEC, 7*SEC): img[base:base+4] = b'RRaA'; img[base+484:base+492] = b'rrAa' + b'\xff'*4; img[base+492:base+496] = b'\xff'*4; img[base+510:base+512] = b'\x55\xAA'
    raw = struct.pack('<%dI' % len(fat), *fat); assert len(raw) <= fatsz*SEC
    for k in (0, 1): o = (resv + k*fatsz)*SEC; img[o:o+len(raw)] = raw
    return bytes(img)

def gpt(f, sectors, parts, disk='disk.novaos'):
    ents = b''.join(struct.pack('<16s16sQQQ72s', t.bytes_le, uuid.uuid5(uuid.NAMESPACE_DNS, n + '.novaos').bytes_le, a, b, 0, n.encode('utf-16le')) for t, n, a, b in parts).ljust(128*128, b'\0')
    def hdr(me, other, table):
        h = struct.pack('<8sIIIIQQQQ16sQIII', b'EFI PART', 0x10000, 92, 0, 0, me, other, 34, sectors-34, uuid.uuid5(uuid.NAMESPACE_DNS, disk).bytes_le, table, 128, 128, binascii.crc32(ents))
        return h[:16] + struct.pack('<I', binascii.crc32(h)) + h[20:]
    mbr = bytearray(512); mbr[446:462] = struct.pack('<B3sB3sII', 0, b'\0\2\0', 0xEE, b'\xff\xff\xff', 1, sectors-1); mbr[510:] = b'\x55\xAA'
    f.seek(0); f.write(mbr + hdr(1, sectors-1, 2).ljust(512, b'\0') + ents)
    f.seek((sectors-33)*SEC); f.write(ents + hdr(sectors-1, 1, sectors-33).ljust(512, b'\0'))

def host_keymap():
    try:
        import ctypes
        return 'de' if ctypes.windll.user32.GetKeyboardLayout(0) & 0x3FF == 7 else 'us'
    except Exception: return 'us'

def host_timezone():
    """One of the names NovaOS knows (summer time included), or minutes from UTC."""
    m = -time.timezone // 60
    return {0: 'GMT', 60: 'CET', 120: 'EET', -300: 'EST', -360: 'CST', -420: 'MST', -480: 'PST'}.get(m, str(m)) if time.daylight else str(m)

def host_clock():
    """Windows keeps the clock of the computer in local time unless it has been told otherwise."""
    if os.name != 'nt': return 'utc'
    import winreg
    try:
        with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, r'SYSTEM\CurrentControlSet\Control\TimeZoneInformation') as k: return 'utc' if winreg.QueryValueEx(k, 'RealTimeIsUniversal')[0] else 'local'
    except OSError: return 'local'

def build(out, efi, kern, root, fresh=False, image=None, conf=None):
    """conf: settings for a new image, instead of those of this computer."""
    image = image or os.path.join(out, 'novaos.img'); read = lambda p: open(p, 'rb').read()
    esp0, root0 = 2048, 2048 + ESP_MB*2048; sectors = root0 + ROOT_MB*2048 + 2048
    new = fresh or not os.path.exists(image) or os.path.getsize(image) != sectors*SEC
    if new:
        with open(image, 'wb') as f:
            f.truncate(sectors*SEC)
            gpt(f, sectors, [(ESP_GUID, 'EFI', esp0, root0-1), (NOVA_GUID, 'NovaOS', root0, root0 + ROOT_MB*2048 - 1)])
    with open(image, 'r+b') as f:
        cfg = read('boot/boot.cfg')
        f.seek(esp0*SEC); f.write(fat32(ESP_MB*MB, {'/EFI/BOOT/BOOTX64.EFI': read(efi), '/NOVA/KERNEL.ELF': stripped(kern), '/NOVA/BOOT.CFG': cfg}))
        fs = novafs.NovaFS(f, root0*SEC, ROOT_MB*MB, fmt=new); n = 0
        old = fs.find(MANIFEST); mine = {}
        before = {} if new else dict(l.rsplit(' ', 1) for l in fs.read(old).decode().split('\n') if l) if old else LEGACY
        for d in FOLDERS: fs.mkdir(d)
        for base in (root, 'rootfs'):
            for dp, _, fn in os.walk(base):
                for x in fn:
                    p = os.path.join(dp, x); rel = os.path.relpath(p, base).replace('\\', '/')
                    data = read(p); have = fs.find(rel); mine[rel] = '%08x' % binascii.crc32(data)
                    if rel.startswith(('home/', 'etc/')):
                        # User data is never overwritten: only what is still exactly as an earlier build installed it is brought up to date,
                        # and what the user deleted does not come back.
                        if ('%08x' % binascii.crc32(fs.read(have)) if have else None) != before.get(rel): mine[rel] = before.get(rel, '-'); continue
                    n += fs.write(rel, data)
        # Remove the system files that an earlier build installed and this one no longer has. Nothing else is touched.
        gone = sum(fs.remove(p) for p in sorted(set(before) - set(mine)) if p.startswith(('bin/', 'apps/', 'sys/')))
        fs.write(MANIFEST, ''.join('%s %s\n' % x for x in sorted(mine.items())).encode())
        # Settings that were never made start out like those of this computer.
        cur = fs.find('etc/nova.conf'); text = fs.read(cur).decode() if cur else ''; have = [l.split('=')[0] for l in text.split('\n')]
        for key, value in (conf or {'keymap': host_keymap(), 'timezone': host_timezone()}).items():
            if key not in have: text += ('' if not text or text.endswith('\n') else '\n') + '%s=%s\n' % (key, value)
        fs.write('etc/nova.conf', text.encode())
        fs.close()
        if not conf: print('image: %s, %d file(s) updated%s%s' % ('created' if new else 'updated', n, ', %d old file(s) removed' % gone if gone else '', ', replayed journal' if fs.replayed else ''))

def stripped(kern):
    """The kernel without debug sections: keep only what the program headers describe."""
    d = open(kern, 'rb').read(); phoff, = struct.unpack_from('<Q', d, 32); pn, = struct.unpack_from('<H', d, 56)
    end = max(struct.unpack_from('<Q', d, phoff + i*56 + 8)[0] + struct.unpack_from('<Q', d, phoff + i*56 + 32)[0] for i in range(pn))
    return d[:40] + bytes(8) + d[48:58] + bytes(6) + d[64:end]
