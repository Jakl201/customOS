"""The installer and the recognition of what is on a drive, in the model: python tools/hwmodel/program_scenes.py NAME prints one line of JSON for each check."""
import binascii, functools, io, os, sys, time, uuid
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); sys.path.insert(1, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from program_model import *
import disks, mkimage, novafs

MB = 1 << 20; B = 4096; GB = 10 ** 9; ESP, ROOT = MB, 261 * MB
OLD, NEW = 900_000_000, 1_700_000_000               # times of files: on the medium, in the session
# ---------------------------------------------------------------- what the installer starts from
@functools.cache
def medium(seed, sizes=(0, 1, B - 1, B, B + 1, 12 * B, 12 * B + 1, 1036 * B, 1036 * B + 1)):
    """The volume on the medium, cut off behind its last block, and its files"""
    rng = random.Random(seed); files = {'sys/boot/BOOTX64.EFI': rng.randbytes(98_765), 'sys/boot/KERNEL.ELF': rng.randbytes(543_210), 'apps/desktop': rng.randbytes(70_000), 'apps/installer': b'not needed any more', 'bin/sh': rng.randbytes(5000), 'users/ada/Welcome.txt': b'as delivered', 'etc/xevyron.conf': b'theme=dark\n', 'sys/help/index.html': b'<p>', **{'sys/sizes/%d' % n: rng.randbytes(n) for n in sizes}}
    f = io.BytesIO(bytes(B)); fs = novafs.NovaFS(f, 0, 64 * MB, fmt=True)
    for d in ('tmp', 'dev', 'home', 'users/ada/Documents'): fs.mkdir(d)
    for p, d in files.items(): fs.write(p, d)
    fs.close(); return f.getvalue(), files, [p for p, k in fs.walk() if k == novafs.DIR]
def session(m, seed):
    """The running system: a copy of the medium in which somebody has worked."""
    rng = random.Random(seed + 1); m.original, files, dirs = medium(seed); m.files = {'/' + d: None for d in dirs}; m.files.update({'/' + p: (d, OLD) for p, d in files.items()}); m.cmdline = b'live resolution=auto sum=1234\n'
    def put(p, d): [m.files.setdefault(p[:i], None) for i, c in enumerate(p) if c == '/' and i]; m.files[p] = d, NEW
    put('/users/ada/mine.txt', b'mine'); put('/users/ada/Documents/a/b/c', rng.randbytes(9000)); put('/users/ada/Welcome.txt', b'changed'); put('/etc/xevyron.conf', b'theme=light\n'); put('/bin/extra', rng.randbytes(30000)); put('/bin/sh', b'broken by the user'); put('/tmp/gone', b'x'); put('/apps/tool/data', b'y'); m.files['/users/ada/empty'] = None
    return files, dirs
def expected(m, files, dirs, keep):
    out = {p: d for p, d in files.items() if not p.startswith('sys/boot/') and p != 'apps/installer'}; out.update({d: None for d in dirs if d != 'sys/boot'})
    if keep:
        out = {p: d for p, d in out.items() if p.split('/')[0] not in ('home', 'users', 'etc')}
        for p, f in m.files.items():
            p = p[1:]
            if p.split('/')[0] in ('tmp', 'dev') or p == 'apps/installer' or p.startswith('sys/boot'): continue
            if p not in out: out[p] = f and f[0]
    return out
def tables(D, chunks):
    """Would firmware find a partition table? Checked at both ends, without the sector that older programs look at."""
    n = D.size // D.block; out = []
    for me in (1, n - 1):
        h = D.read(me * D.block, 512, chunks)
        if h[:8] != b'EFI PART' or binascii.crc32(h[:16] + bytes(4) + h[20:92]) != struct.unpack_from('<I', h, 16)[0]: continue
        if binascii.crc32(D.read(struct.unpack_from('<Q', h, 72)[0] * D.block, 16384, chunks)) == struct.unpack_from('<I', h, 88)[0]: out.append(me)
    return out
def inner(D, c): return {o: d for o, d in c.items() if MB <= o < D.size - 2 * MB and d} # the volumes, without the partition tables
def everything(m, D, want, cfg=None, first=True):
    """The drive after an installation, down to the last byte."""
    v = View(D, D.safe); ok('nothing is left in the cache', not D.cache); parts = disks.table(v, D.size, D.block); eq('partitions', [(p[0], p[4]) for p in parts], [(mkimage.ESP_GUID, 'EFI'), (mkimage.XEV_GUID, 'Xevyron OS')])
    v.seek(parts[0][2]); boot = disks.fat32_files(v.read(parts[0][3])); label = boot.pop('label'); have = boot.pop('/XEVYRON/BOOT.CFG').decode(); eq('the partition for the firmware', (label, {k: len(d) for k, d in boot.items()}), (['XEVYRON OS'], {'/EFI/BOOT/BOOTX64.EFI': 98_765, '/EFI/XEVYRON/XEVX64.EFI': 98_765, '/XEVYRON/KERNEL.ELF': 543_210}))
    ok('boot loader and kernel are the ones from the medium', boot['/EFI/BOOT/BOOTX64.EFI'] == boot['/EFI/XEVYRON/XEVX64.EFI'] == m.boot[0] and boot['/XEVYRON/KERNEL.ELF'] == m.boot[1]); eq('settings of the kernel', have, 'root=%s%s\n' % (parts[1][1], cfg if cfg is not None else ' resolution=auto'))
    fs = novafs.NovaFS(v, parts[1][2]); eq('the volume fills the rest', fs.sb['blocks'] * B, parts[1][3])
    if D.size < 20 * GB: eq('the volume is in order', fs.check(), [])
    else: used = fs.sb['blocks'] - fs.sb['freeb']; bits = int.from_bytes(fs.bm, 'little'); ok('what is in use', bits == (1 << used) - 1 | ((1 << len(fs.bm) * 8) - (1 << fs.sb['blocks'])))
    got = {p: fs.read(fs.find(p)) if k == novafs.FILE else None for p, k in fs.walk()}; eq('all files, and no others', (sorted(set(want) - set(got)), sorted(set(got) - set(want)), [p for p in want if p in got and got[p] != want[p]]), ([], [], []))
    eq('the computer is told where to start from', m.startup, (parts[0][1].bytes_le, int(first))); return fs
def begin(m, seed=5): files, dirs = session(m, seed); m.boot = files['sys/boot/BOOTX64.EFI'], files['sys/boot/KERNEL.ELF']; return files, dirs

@program('install')
def install(m, size=GB, block=512, **k):
    files, dirs = begin(m); D = Disk(size, block); m.disks = [D]; dirt = random.Random(1); D.safe = {o: dirt.randbytes(CHUNK) for o in (0, CHUNK, D.size // CHUNK * CHUNK - CHUNK * 3, D.size // CHUNK * CHUNK, 262 * MB)}; D.safe[D.size // CHUNK * CHUNK] = dirt.randbytes(D.size % CHUNK).ljust(CHUNK, b'\0')
    j = m.install(D, **k); eq('it is installed', (WHY[j.why], j.entry, j.percent), ('NONE', 0, 100)); everything(m, D, expected(m, files, dirs, k.get('keep', True)), first=k.get('first', True))
for name, k in dict(install_sectors_of_4096=dict(size=1_000_001_536, block=4096), install_as_delivered=dict(keep=False, first=False), install_odd_size=dict(size=1_234_567_890), install_odd_size_4096=dict(size=7_654_321_987, block=4096), install_larger=dict(size=16 * GB), install_8_tb=dict(size=8001 * GB), install_12_tb_4096=dict(size=12_000 * GB, block=4096)).items(): program(name)(lambda m, k=k: install(m, **k))
@program()
def install_short_steps(m): m.short = True; install(m) # the kernel may do less than it is asked for
@program()
def install_settings(m):
    """What had to be set on the medium so that this computer works is needed on the drive as well, and nothing else."""
    for line, want in {b'': ' resolution=auto', b'live timer=hpet x2apic swap-colours sum=1 resolution=1024x768 verbose\n': ' timer=hpet x2apic swap-colours resolution=1024x768', b'  live  safe nogui selftest x2apicx root=1 timer=pit': ' timer=pit resolution=auto', b'live resolution=' + b'9' * 200: ' resolution=auto', b'live ' + b'timer=acpi ' * 60: None}.items():
        files, dirs = begin(m); m.cmdline = line; D = Disk(GB); m.disks = [D]; j = m.install(D); v = View(D, D.safe); v.seek(ESP); have = disks.fat32_files(v.read(260 * MB))['/XEVYRON/BOOT.CFG'].decode(); ok('%r' % line[:40], j.why == 0 and (have[41:] == want + '\n' if want else len(have) < 160 and have.endswith(' resolution=auto\n')), have); D.safe.clear()
@program()
def install_refused(m):
    """Everything that has to stop it before the drive is touched."""
    def case(what, why, change, **k):
        m.fresh(); begin(m); D = Disk(k.pop('size', GB)); m.disks = [D]; change(D); m.disks = m.disks or []; info = k.pop('info', None); before = D.writes; j = m.install(info or D, **k)
        eq(what, (WHY[j.why], j.drive, D.writes, m.startup), (why, UNTOUCHED, before, None))
    case('a drive that is too small', 'SMALL', lambda D: None, size=GB - 512); case('no medium', 'MEDIUM', lambda D: setattr(m, 'original', b'')); case('a damaged medium', 'MEDIUM', lambda D: setattr(m, 'live', 2)); case('a system that is not live', 'MEDIUM', lambda D: setattr(m, 'live', 0)); case('garbage as medium', 'MEDIUM', lambda D: setattr(m, 'original', bytes(100_000)))
    case('the drive has gone', 'GONE', lambda D: m.disks.clear()); case('another drive with the same name', 'GONE', lambda D: None, info=Disk(GB, serial='M-2')); case('the same kind, but another size', 'GONE', lambda D: None, info=Disk(GB + 512)); case('a drive that is in use', 'BUSY', lambda D: setattr(D, 'flags', 1)); case('the drive with the original', 'BUSY', lambda D: setattr(D, 'flags', 2))
    big = {'/users/ada/%d' % i: b'' for i in range(33_000)}; case('too many files', 'MANY', lambda D: m.files.update({p: (d, NEW) for p, d in big.items()}))
    class Long(bytes):
        def __len__(s): return 900 * MB
    case('too much for the drive', 'SMALL', lambda D: m.files.update({'/users/ada/long': (Long(b''), NEW)}))
@program()
def install_changing(m):
    """Files that change while they are copied."""
    def play(what, change, why, want=None):
        m.fresh(); files, dirs = begin(m); D = Disk(GB); m.disks = [D]; m.seen = 0; m.hook = change; j = m.install(D); m.hook = None; eq(what, WHY[j.why], why)
        if why == 'NONE': everything(m, D, expected(m, files, dirs, True))
        else: eq('nothing is left that looks like a system', tables(D, D.now), []); eq('it says what has become of the drive', j.drive, ERASED)
    def when(path, act, times=1):
        def hook(name, a, b, c):
            if name == 'read' and m.fds[a].get('path') == path and D_claimed() and m.seen < times: m.seen += 1; act()
        return hook
    D_claimed = lambda: m.disks[0].claimed; mine = '/users/ada/mine.txt'
    play('written once', when(mine, lambda: m.files.update({mine: (b'something longer', NEW + 1)})), 'NONE'); play('shorter now', when(mine, lambda: m.files.update({mine: (b'', NEW + 1)})), 'NONE'); play('deleted', when(mine, lambda: m.files.pop(mine, 0)), 'NONE'); play('a new folder', when(mine, lambda: m.files.update({'/users/ada/n': None, '/users/ada/n/f': (b'1' * 9999, NEW), mine: (b'mine', NEW + 5)})), 'NONE')
    play('four times', when(mine, lambda: m.files.update({mine: (b'x' * m.seen * 5000, NEW + m.seen)}), 4), 'NONE'); play('all the time', when(mine, lambda: m.files.update({mine: (b'x' * m.seen, NEW + m.seen)}), 99), 'CHANGING')
@program()
def install_forgetful(m):
    """Drives that take everything and give something else back."""
    for where in (0, MB + 5000, 2 * MB + 4096, ROOT, ROOT + 9 * MB):
        begin(m); D = Disk(GB); m.disks = [D]; D.forgets = lambda at, d, where=where: d[:where - at] + bytes([d[where - at] ^ 1]) + d[where - at + 1:] if at <= where < at + len(d) else d; j = m.install(D)
        eq('one wrong bit at %x' % where, (WHY[j.why], j.drive), ('FORGETS', ERASED)); D.forgets = None; eq('nothing is left that looks like a system', tables(D, D.now), [])

# ---------------------------------------------------------------- every step fails once
def good_run(m, seed=5):
    m.fresh(); m.rng = random.Random(1); begin(m, seed); D = Disk(GB); m.disks = [D]; m.trace = []; j = m.install(D); assert not j.why, WHY[j.why]; t, m.trace = m.trace, None; return t, D
def choose(rng, trace, part, of, every=16):
    """All steps of the rare kinds, and of the others the first, the last and some in between"""
    by = {}
    for i, (name, fd) in enumerate(trace, 1): by.setdefault((name, fd if name != 'disk' else None), []).append(i)
    pick = sorted({i for l in by.values() for i in (l if len(l) <= every else l[:3] + l[-5:] + rng.sample(l, every - 8))}); return pick[part::of]
def faults(m, part, of, lasting):
    trace, D = good_run(m); whole = inner(D, D.safe); wrong = []; n = 0; kinds = {}
    for at in choose(random.Random(part), trace, part, of):
        name = trace[at - 1][0]; m.fresh(); m.rng = random.Random(1); begin(m); D = Disk(GB); m.disks = [D]; before = {0: b'\x33' * CHUNK}; D.safe = dict(before); hit = []
        def hook(what, a, b, c):
            if m.count != at and not (lasting and hit and (what, m.fds.get(a, {}).get('path'), 'disk' in m.fds.get(a, {})) == hit[0][:3]): return None
            f = m.fds.get(a, {}); hit.append((what, f.get('path'), 'disk' in f, a))
            if what == 'close': return None
            if what == 'random': return None
            return {'open': -ENOMEM, 'disk': -EIO if a != 2 else -EBUSY, 'readdir': -EIO, 'stat': -EIO}.get(what, -EIO)
        m.hook = hook; j = m.install(D); m.hook = None; n += 1; why = WHY[j.why]; f = hit[0] if hit else (None,) * 4; kinds.setdefault(f[:3], set()).add(why)
        allowed = {'clock': {'NONE'}, 'random': {'NONE'}, 'close': {'NONE'}, 'hwinfo': {'MEDIUM'}, 'write': {'WRITE'}, 'stat': {'FILE', 'NONE'}, 'fstat': {'NONE'}, 'readdir': {'FILE'}}.get(f[0])
        if f[0] == 'disk': allowed = {2: {'BUSY'}, 3: {'WRITE'}, 4: {'NONE'}}[f[3]]
        if f[0] == 'open': allowed = {'MEDIUM' if f[3] is None else 'FILE', 'MEDIUM', 'NONE'}
        if f[0] == 'seek': allowed = {'MEDIUM'} if not f[2] else {'INTERNAL'}
        if f[0] == 'read': allowed = {'READ'} if f[2] else {'MEDIUM'} if f[1] == '/dev/original' else {'NONE'} if f[1] == '/dev/cmdline' else {'FILE'}
        if why not in allowed: wrong.append((at, f, why))
        if j.why and tables(D, D.now) and inner(D, D.now) != whole: wrong.append((at, f, why, 'something is left that looks like a system'))
        if j.drive != (ERASED if D.writes else TRIED if D.taken else UNTOUCHED): wrong.append((at, f, why, 'drive', j.drive, D.writes))
        if not D.writes and D.safe != before: wrong.append((at, f, 'the drive has changed'))
        if not j.why and (len(tables(D, D.safe)) != 2 or inner(D, D.safe) != whole and f[0] != 'clock'): wrong.append((at, f, 'the system is not complete'))
    ok('%d faults, one at a time: each is reported as what it is' % n, not wrong, wrong[:12]); ok('of every kind', n > 20, kinds)
for i in range(4): program('install_fault_%d' % i)(lambda m, i=i: faults(m, i, 4, False)); program('install_lasting_fault_%d' % i)(lambda m, i=i: faults(m, i, 4, True))
@program()
def install_little_memory(m):
    """Requests for memory that are not fulfilled, one at a time."""
    good_run(m); n = m.asked; wrong = []; runs = 0
    for k in range(1, n + 1):
        m.fresh(); begin(m); D = Disk(GB); m.disks = [D]; m.refuse = k; j = m.install(D); runs += 1
        if WHY[j.why] != 'MEMORY' and not (WHY[j.why] == 'NONE' and len(tables(D, D.safe)) == 2 and k > n - 12): wrong.append((k, WHY[j.why]))
        if j.why and (tables(D, D.now) or (j.drive == UNTOUCHED) != (not D.writes)): wrong.append((k, 'drive', j.drive, D.writes))
    ok('%d of %d requests' % (runs, n), not wrong, wrong[:10])
@program()
def install_power_cut(m):
    """The power goes off at every single step. What the drive has not saved may be there or not, in any combination. Whoever starts
    the computer then finds a complete system or none."""
    _, D = good_run(m); end = dict(D.safe); rng = random.Random(3); wrong = []; seen = {0: 0, 1: 0, 2: 0}; whole = inner(D, end); m.fresh(); m.rng = random.Random(1); begin(m); D = Disk(GB); m.disks = [D]
    def cut():
        for _ in range(3):
            c = dict(D.safe)
            for at, d in D.cache:
                how = rng.randrange(4)
                if how == 0: continue
                if how == 1: k = rng.randrange(len(d) // 512 + 1) * 512; D.apply(c, at, d[:k]) if k else None
                elif how == 2: k = rng.randrange(len(d) // 512) * 512; D.apply(c, at + k, d[k:])
                else: D.apply(c, at, d)
            t = tables(D, c); seen[len(t)] += 1
            if t and inner(D, c) != whole: wrong.append((m.count, t))
    m.hook = lambda name, a, b, c: cut() if name in ('write', 'disk') and D.claimed else None; j = m.install(D); m.hook = None; cut(); eq('the same installation once more', (j.why, inner(D, D.safe) == whole), (0, True)); ok('%d moments' % sum(seen.values()), not wrong, wrong[:9]); ok('with, without and with half a partition table', all(seen.values()), seen)

# ---------------------------------------------------------------- what is on a drive
def gpt(D, parts, disk='x'):
    """parts: (type, first MB, MB, contents)"""
    class F:
        def seek(s, p): s.p = p
        def write(s, d): D.apply(D.safe, s.p, d); s.p += len(d)
    f = F(); mkimage.gpt(f, D.size // 512, [(t, 'p%d' % i, a * 2048, (a + n) * 2048 - 1) for i, (t, a, n, _) in enumerate(parts)], disk)
    for t, a, n, d in parts: D.apply(D.safe, a * MB, d)
    return D
small = lambda d: d[:len(d.rstrip(b'\0'))]
FAT = small(disks.fat('BILDER', 34 * MB, {'/EFI/MICROS~1/BOOT/BOOTMGFW.EFI': b'MZ' + bytes(3000), '/EFI/BOOT/BOOTX64.EFI': b'MZ'}))
def fat16(label, files=1):
    b = bytearray(80 << 10); struct.pack_into('<3s8sHBHBHHBHHHII', b, 0, b'\xEB\x3C\x90', b'MSDOS5.0', 512, 4, 4, 2, 64, 40000, 0xF8, 40, 63, 255, 0, 0); b[38] = 0x29; b[43:62] = label.encode().ljust(11) + b'FAT16   '; b[510:512] = b'\x55\xAA'; at = 84 * 512
    b[2048:2056] = struct.pack('<4H', 0xFFF8, 0xFFFF, 0xFFFF, 0xFFFF); b[at:at + 12] = label.encode().ljust(11) + b'\x08'; b[at + 32:at + 64] = struct.pack('<11sB14xHI', b'EFI        ', 0x10, 2, 0); b[at + 2048:at + 2080] = struct.pack('<11sB14xHI', b'MICROS~1   ', 0x10, 3, 0); return bytes(b)
def seeds():
    """Drives as other systems leave them, and what Xevyron OS says about each."""
    out = []; U = uuid.UUID; add = lambda D, text, *vol: out.append((D, text, list(vol))); size = 400 * MB
    add(gpt(Disk(size), [(mkimage.ESP_GUID, 1, 34, FAT), (disks.MSR, 40, 16, b''), (disks.BASIC, 60, 100, small(disks.ntfs('Daten für Übung', 204800))), (disks.RECOVERY, 170, 50, small(disks.ntfs('', 102400)))]), 'Windows, 4 partitions', '“BILDER”, 34.0 MB, EFI System', 'Microsoft Reserved, 16.0 MB', '“Daten für Übung”, 100 MB, NTFS', 'Windows Recovery, 50.0 MB')
    add(gpt(Disk(size), [(disks.LINUX, 1, 40, disks.ext4('root')), (disks.LINUX, 50, 40, small(disks.btrfs('home of all'))), (disks.LINUX, 100, 40, disks.XFS), (disks.LINUX, 150, 40, disks.LUKS), (disks.BASIC, 200, 20, disks.BITLOCKER), (U(int=7), 230, 10, disks.APFS), (disks.BASIC, 250, 50, small(disks.exfat('Umzug äöü'))), (mkimage.XEV_GUID, 310, 20, b'NOVAFS01')]), 'Linux, Xevyron OS, 8 partitions', '“root”, 40.0 MB, ext4', '“home of all”, 40.0 MB, Btrfs')
    add(gpt(Disk(size), [(disks.BASIC, 1 + 3 * i, 2, disks.ext4('n%d' % i)) for i in range(40)]), 'Linux, 40 partitions', '“n0”, 2.0 MB, ext4')
    def whole(d, text, *vol): D = Disk(size); D.apply(D.safe, 0, small(d)); add(D, text, *vol)
    whole(disks.exfat('stick'), '1 partition', '“stick”, 400 MB, exFAT'); whole(disks.ntfs('x', 800000), '1 partition', '“x”, 400 MB, NTFS'); whole(FAT, 'Windows, 1 partition', '“BILDER”, 400 MB, FAT32'); whole(fat16('CAMERA'), 'Windows, 1 partition', '“CAMERA”, 400 MB, FAT'); whole(b'\x33\xC0' * 200, 'Unknown data'); add(Disk(size), 'Empty')
    D = Disk(size); t = bytearray(512); t[510:512] = b'\x55\xAA'; k = 2048
    for i, (kind, a, n) in enumerate(((7, 1, 20), (0x27, 30, 10), (0x82, 45, 10), (5, 60, 100))): struct.pack_into('<B3xB3xII', t, 446 + 16 * i, 0, kind, a * k, n * k)
    D.apply(D.safe, 0, bytes(t)); D.apply(D.safe, MB, small(disks.ntfs('old', 40960)))
    for i in range(3):
        e = bytearray(512); e[510:512] = b'\x55\xAA'; struct.pack_into('<B3xB3xII', e, 446, 0, 0x83, k, 8 * k); struct.pack_into('<B3xB3xII', e, 462, 0, 5, (i + 1) * 20 * k, 20 * k) if i < 2 else None; D.apply(D.safe, (60 + 20 * i) * MB, bytes(e)); D.apply(D.safe, (61 + 20 * i) * MB, disks.ext4('l%d' % i))
    add(D, 'Windows, Linux, 6 partitions', '“old”, 20.0 MB, NTFS', 'Windows Recovery, 10.0 MB', 'Linux Swap, 10.0 MB', '“l0”, 8.0 MB, ext4', '“l1”, 8.0 MB, ext4', '“l2”, 8.0 MB, ext4')
    D = Disk(size); D.apply(D.safe, D.size - 1024, b'Intel Raid ISM Cfg Sig. 1.3'); add(D, 'Belongs to a RAID volume')
    D = Disk(size, 4096); h = gpt(Disk(size // 8), []); D.apply(D.safe, 0, h.read(0, 512, h.safe)); t = bytearray(16384); struct.pack_into('<16s16sQQ', t, 0, disks.BASIC.bytes_le, b'g' * 16, 256, 256 + 5119); n = D.size // 4096
    for me, tab in ((1, 2), (n - 1, n - 5)): b = bytearray(struct.pack('<8sIIIIQQQQ16sQIII', b'EFI PART', 0x10000, 92, 0, 0, me, n - me, 6, n - 6, b'd' * 16, tab, 128, 128, binascii.crc32(t))); struct.pack_into('<I', b, 16, binascii.crc32(b)); D.apply(D.safe, me * 4096, bytes(b)); D.apply(D.safe, tab * 4096, bytes(t))
    D.apply(D.safe, MB, small(disks.ntfs('4K', 5120))); add(D, '1 partition', '“4K”, 20.0 MB, NTFS'); return out
def look(m, D, p, limit=1500):
    """Let the program find out what is on a drive -> what is wrong with the answer, struct drive"""
    ctypes.memset(p, 0, ctypes.sizeof(Drive)); d = Drive.from_address(p); d.d = D.info(); m.count = 0; fd = m.add(kind='disk', disk=D); m.lib.shim_look(p, fd); m.fds.pop(fd); bad = []
    if m.count > limit: bad.append('%d system calls' % m.count)
    if len(m.edge.used) != m.blocks: bad.append('memory'); [m.give(q) for q in list(m.edge.used)[m.blocks:]]
    if not 0 <= d.count <= 24 or not 0 <= d.more < 2000 or d.error: bad.append('count %d more %d error %d' % (d.count, d.more, d.error)); return bad, d
    for v in d.vol[:d.count]:
        if not v.sectors or v.start + v.sectors > D.size // 512: bad.append('a volume from %d with %d sectors' % (v.start, v.sectors))
        for name, room in (('kind', 24), ('name', 40)):
            raw = ctypes.string_at(ctypes.addressof(v) + getattr(Volume, name).offset, room)
            try: t = raw[:raw.index(0)].decode(); bad.append('%s %r' % (name, t)) if any(c < ' ' or c == '\x7f' for c in t) else None
            except ValueError: bad.append('%s %r' % (name, raw))
    return bad, d
def say(m, d, p, i, room=160): q = m.edge.take(room); m.lib.shim_say(p, i, q, room); t = ctypes.string_at(q, room); m.edge.give(q); return t[:t.index(0)].decode('utf-8', 'replace') if 0 in t else None
@program()
def recognise(m):
    p = m.edge.take(ctypes.sizeof(Drive)); m.blocks = 1
    for i, (D, text, vol) in enumerate(seeds()):
        D.now = D.safe; bad, d = look(m, D, p); eq('drive %d' % i, (bad, say(m, d, p, -1), [say(m, d, p, k) for k in range(min(d.count, len(vol)))]), ([], text, vol))
        for room in (1, 16, 32): ok('in little room', None not in [say(m, d, p, k, room) for k in range(-1, d.count)])
def damaged(m, part, seconds=8):
    """Damaged drives. Whatever is written there must not make the program read beyond its memory, run for ever or say nonsense. What
    leads to a way through the program that has not been seen yet is damaged further."""
    rng = random.Random(1000 + part); p = m.edge.take(ctypes.sizeof(Drive)); m.blocks = 1; pool = []; seen = 0; wrong = []; n = 0; ways = lambda: int.from_bytes(m.ways, 'little')
    def hot(D): return [o + k for o, c in D.safe.items() if c for k in range(0, CHUNK, 8) if any(c[k:k + 8])]
    def sums(D): # so that changes of a partition table are not simply taken for damage
        for me in (1, D.size // D.block - 1):
            h = bytearray(D.read(me * D.block, 512, D.safe)); tab, k = struct.unpack_from('<Q', h, 72)[0], min(struct.unpack_from('<I', h, 80)[0], 1024)
            if h[:8] == b'EFI PART' and tab * D.block < D.size: struct.pack_into('<I', h, 88, binascii.crc32(D.read(tab * D.block, k * 128, D.safe).ljust(k * 128, b'\0'))); size = struct.unpack_from('<I', h, 12)[0]; h[16:20] = bytes(4); struct.pack_into('<I', h, 16, binascii.crc32(h[:size if size <= 512 else 92])); D.apply(D.safe, me * D.block, bytes(h))
    for D, *_ in seeds(): D.hot = hot(D) or [0]; pool.append(D)
    odd = (0, 1, 2, 3, 7, 8, 0x7F, 0x80, 0xFF, 0x100, 0x1FF, 0x200, 0xFFF, 0x1000, 0x7FFF, 0x8000, 0xFFFF, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF, 1 << 32, 1 << 48, (1 << 63) - 1, 1 << 63, (1 << 64) - 1); end = time.time() + seconds; most = 0
    while time.time() < end and len(wrong) < 5:
        A = pool[rng.randrange(len(pool))] if rng.random() < .7 else pool[-1 - rng.randrange(min(20, len(pool)))]; D = Disk(A.size, A.block); D.safe = dict(A.safe); D.hot = A.hot
        for _ in range(rng.choice((1, 1, 1, 2, 3, 6))):
            at = min(max(0, rng.choice(D.hot) + rng.randrange(-4, 12)), D.size - 8); how = rng.randrange(8)
            if how < 3: d = bytes([rng.randrange(256)])
            elif how < 6: d = (rng.choice(odd) + rng.choice((0, 0, 0, -1, 1)) & (1 << 64) - 1).to_bytes(8, 'little')[:rng.choice((1, 2, 4, 8))]
            elif how == 6: k = rng.randrange(1, 64); d = D.read(min(max(0, rng.choice(D.hot)), D.size - 64), k, D.safe)
            else: d = bytes(rng.choice((4, 16, 64))) if rng.random() < .5 else rng.randbytes(16)
            D.apply(D.safe, at, d[:D.size - at])
        if rng.random() < .85: sums(D)
        if rng.random() < .03: D.size = max(D.block * 4, rng.choice((D.size // 2, D.size - 4096, 65536, 131072, 200_704)) // D.block * D.block)
        if rng.random() < .03: D.block = 4608 - D.block; D.size = D.size // 4096 * 4096
        D.now = D.safe; ctypes.memset(m.ways, 0, 65536)
        try: bad, d = look(m, D, p)
        except OSError as e: bad, d = [str(e)], None
        n += 1; most = max(most, m.count)
        if d and not bad: bad = [k for k in range(-1, d.count) if say(m, d, p, k, rng.choice((160, 160, 32, 16))) is None]
        if bad: wrong.append((n, bad[:3])); m.fds.clear(); [m.edge.give(q) for q in list(m.edge.used)[1:]]
        w = ways()
        if w & ~seen: seen |= w; pool.append(D)
    ok('%d damaged drives, %d ways through the program' % (n, bin(seen).count('1')), not wrong, wrong); ok('enough of them', n > 100 * seconds, n); ok('no way takes long', most < 1500, most)
for i in range(4): program('damaged_%d' % i)(lambda m, i=i: damaged(m, i))
@program()
def unreadable(m):
    """Drives that cannot be read, or only in part."""
    p = m.edge.take(ctypes.sizeof(Drive)); m.blocks = 1; wrong = []; n = 0
    for D, *_ in seeds():
        D.now = D.safe; look(m, D, p); steps = m.count
        for at in range(1, min(steps, 60) + 1):
            for r in (-EIO, 0):
                m.hook = lambda name, a, b, c: (r if name == 'read' else -EIO) if m.count == at else None; bad, d = look(m, D, p); m.hook = None; n += 1
                if [b for b in bad if 'error' not in b] or (d.error != -EIO) or say(m, d, p, -1) != 'Cannot be read': wrong.append((at, r, bad, d.error))
    ok('%d faults, one at a time' % n, not wrong, wrong[:5]); m.disks = [Disk(GB, name='sata%d' % i, serial=str(i)) for i in range(40)]; [setattr(d, 'now', d.safe) for d in m.disks]; m.disks[1].claimed = True
    q = m.edge.take(ctypes.sizeof(Drive) * 32); r = m.lib.shim_load(q, 32); l = (Drive * 32).from_address(q); eq('more drives than there is room for', (r, l[0].error, l[1].error, l[31].d.name), (32, 0, -EBUSY, b'sata31')); m.edge.give(q); eq('everything is closed', len(m.fds), 0)

if __name__ == '__main__': main(Program)
