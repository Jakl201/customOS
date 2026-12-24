"""Sticks, cards and drives at USB, in virtual machines: FAT12, FAT16, FAT32 and exFAT. What the system leaves on them is examined by fatkit.py."""
import os, random, re, shutil, subprocess, sys, time, zlib
from concurrent.futures import ThreadPoolExecutor
import fatkit, vm
from testkit import *
from fatkit import Volume, Found

SIZE = {'fat12': 4 << 20, 'fat16': 32 << 20, 'fat32': 64 << 20, 'exfat': 64 << 20}
class Stick:
    """An image with these volumes, which can be plugged in and pulled out."""
    def __init__(s, name, *volumes, table=True, raw=None, readonly=False):
        d, s.at = (raw, [0]) if raw else fatkit.stick(*volumes, table=table); s.path = os.path.join(TMP, 'stick-%s-%d.img' % (name, os.getpid())); s.node = 'n' + name; s.name = name; s.readonly = readonly
        with open(s.path, 'wb') as f: f.write(d)
    def args(s): return ['-blockdev', 'raw,node-name=%s,read-only=%s,file.driver=file,file.filename=%s' % (s.node, 'on' if s.readonly else 'off', s.path.replace('\\', '/').replace(',', ',,'))]
    def plug(s, v, port=None, bus='xhci.0', **more):
        if not v.ready: v.shell_ready() # the firmware would try to start from it
        v.qmp('device_add', driver='usb-storage', id=s.name, drive=s.node, bus=bus, removable=True, **({'port': port} if port else {}), **more)
    def pull(s, v): v.qmp('device_del', id=s.name)
    def look(s, i=0): return Found(open(s.path, 'rb').read(), s.at[i])
def machine(t, *sticks, control='qemu-xhci,id=xhci', extra=(), desktop=False, **kw):
    a = ['-device', control, *(x for s in sticks for x in s.args()), *extra]
    return t.desktop(extra=a, **kw) if desktop else t.vm(cmdline='nogui', extra=a, **kw)
def there(v, *names, timeout=8): return wait(lambda: (lambda l: all(re.search(n, l) for n in names) and l)(v.sh('mount')), timeout)
def renew(s, data):
    with open(s.path, 'r+b') as f: f.write(data)
def intact(t, what, f, clean=True): t.ok(what + ': nothing is wrong with the volume', not f.wrong, f.wrong[:8]); t.eq(what + ': it was finished properly', f.clean, clean)

@group(60)
def usb_files(t):
    """The four formats: plugged in while the computer runs, read, changed, ejected."""
    rnd = random.Random(5)
    def one(k):
        files = {'README.TXT': b'hello\n', 'Ein langer Name mit Ümläuten und 日本語.txt': b'x' * 5000, 'a/b/deep.bin': rnd.randbytes(300000), 'empty': b'', 'a/Leer': None}; s = Stick(k, Volume(k, SIZE[k], files, 'STICK', gaps=k != 'exfat'), table=k != 'fat16'); v = machine(t, s); sh = v.sh
        t.ok(k + ': nothing is there', 'no sticks' in sh('mount')); s.plug(v); l = there(v, 'STICK'); t.ok(k + ': it is recognized', l and {'fat12': 'FAT12', 'fat16': 'FAT16', 'fat32': 'FAT32', 'exfat': 'exFAT'}[k] in l and 'not mounted' in l, l)
        t.eq(k + ': mounted', sh('mount STICK'), '/volumes/STICK\n'); t.eq(k + ': capital letters do not matter', sh('cat /volumes/STICK/readme.txt'), 'hello\n'); l = sh('ls -l /volumes/STICK'); t.ok(k + ': names, sizes and times', '日本語.txt' in l and re.search(r'user +5000  2025-12-17', l) and re.search(r' 0 .*empty', l), l)
        sh('cp /volumes/STICK/a/b/deep.bin /home/x; cp /home/x "/volumes/STICK/a/Kopie mit Ä.bin"; cp /home/x /volumes/STICK/empty; rm /volumes/STICK/README.TXT; mkdir "/volumes/STICK/Neuer Ordner"; mv /volumes/STICK/a "/volumes/STICK/Neuer Ordner/verschoben"; echo Grüße > /volumes/STICK/neu.txt; touch -d "2024-02-29 13:05:08" /volumes/STICK/empty "/volumes/STICK/Neuer Ordner"'); t.ok(k + ': another time for a file and a folder', sh('stat /volumes/STICK/empty "/volumes/STICK/Neuer Ordner"').count('modified 2024-02-29 13:05:08') == 2, sh('stat /volumes/STICK/empty'))
        t.ok(k + ': ejected', 'can be pulled out now' in sh('eject STICK') and 'STICK' not in sh('ls /volumes'), sh('ls /volumes')); t.ok(k + ': and not offered any more', 'STICK' not in sh('mount')); s.pull(v); time.sleep(.3); f = s.look(); intact(t, k, f); d = files['a/b/deep.bin']; o = 'Neuer Ordner/verschoben'
        t.eq(k + ': exactly this is on it', f.files, {'Ein langer Name mit Ümläuten und 日本語.txt': b'x' * 5000, 'empty': d, 'neu.txt': 'Grüße\n'.encode(), 'Neuer Ordner': None, o: None, o + '/b': None, o + '/b/deep.bin': d, o + '/Leer': None, o + '/Kopie mit Ä.bin': d})
        now = time.time(); c = time.mktime((*f.times['neu.txt'][0], 0, 0, 0)) - time.timezone; t.ok(k + ': the time of the new file', abs(c - now) < 90, (f.times['neu.txt'], time.gmtime(now))); t.ok(k + ': and the one that was given', tuple(f.times['empty'][0]) == (2024, 2, 29, 13, 5, 8), f.times['empty'])
        s.plug(v); there(v, 'STICK'); sh('mount STICK'); t.eq(k + ': plugged in again', sh('cat /volumes/STICK/neu.txt'), 'Grüße\n'); v.close(); discard(s.path)
    all_at_once(*[lambda k=k: one(k) for k in SIZE])

@group()
def stick_model(t):
    """Pulled out after every single write: the driver runs on this computer, and the volume is examined at each of these moments."""
    script = os.path.join(ROOT, 'tools/hwmodel/fat_model.py'); play = lambda a: subprocess.run([sys.executable, script, *map(str, a)], capture_output=True, text=True, encoding='utf-8', errors='replace', timeout=100)
    play(('fat12', 0, 5)) # builds the driver
    runs = [(k, random.randrange(1 << 30), 400, *more) for k, *more in (['exfat'], ['exfat'], ['exfat', 512], ['exfat', 4096, 1500000], ['fat32'], ['fat32'], ['fat16'], ['fat16'], ['fat12'], ['fat12', 4096, 1500000])]
    with ThreadPoolExecutor(3) as ex:
        for a, r in zip(runs, ex.map(play, runs)): t.ok('%s: no moment at which files share clusters or have free ones' % ', '.join(map(str, (a[0], *a[3:]))), r.returncode == 0 and re.search(r'\d\d+ writes', r.stdout), (a, r.returncode, r.stdout[-900:] + r.stderr[-500:]))

@group(60)
def usb_mapping(t):
    """Files on sticks that programs have in their memory."""
    import xevcc; from test_developer import with_files; from test_users import login
    elf = TMP + '/mapping-usb'; xevcc.compile_link(['-w', '-o', elf, 'tools/xcc/mapping.c']); want = bytes((i * 7 + i // 4096 * 13 + 1) & 255 for i in range(3 * 4096))
    def one(k):
        s = Stick('map' + k, Volume(k, SIZE[k], {}, 'STICK')); v = machine(t, s, image=with_files('map-' + k, {'mapping': elf})); sh = v.sh; login(v, 'user', 'secret'); s.plug(v); there(v, 'STICK'); sh('cp /home/src/mapping /tmp/m; chmod 755 /tmp/m; mount STICK')
        out = sh('/tmp/m /volumes/STICK file', 30); t.ok(k + ': all as on the own disk', re.search(r'checks, 0 failed', out), out); out = sh('/tmp/m leave /volumes/STICK/left'); out = sh('eject STICK'); t.ok(k + ': ejected', 'can be pulled out now' in out, out); s.pull(v); time.sleep(.3)
        f = s.look(); intact(t, k, f); t.ok(k + ': what a program changed in memory is on the stick', f.files == {'left': want}, {n: len(d or b'') for n, d in f.files.items()})
        s.plug(v); there(v, 'STICK'); sh('mount STICK; /tmp/m leave /volumes/STICK/kept wait &'); time.sleep(4); out = sh('eject STICK'); t.ok(k + ': not ejected while a program has a file of it in memory', 'can be pulled out now' not in out, out)
        s.pull(v); time.sleep(1); out = sh('ls /volumes; cat /home/src/mapping > /tmp/n; ls -l /tmp/n'); t.ok(k + ': pulled out all the same: the system goes on', 'STICK' not in out and str(os.path.getsize(elf)) in out, out); t.eq(k + ': and what was older than a few seconds is on it', s.look().files.get('kept'), want); v.close(); discard(s.path)
    all_at_once(*[lambda k=k: one(k) for k in SIZE])

@group(100)
def usb_random(t):
    """Random work on volumes of all kinds, compared with what should be there, also after another start."""
    kinds = [('fat12', 15 << 20, 4096, False), ('fat16', 32 << 20, 2048, True), ('fat32', 64 << 20, 512, True), ('exfat', 64 << 20, 4096, False), ('exfat', 32 << 20, 512, True), ('exfat', 128 << 20, 131072, False), ('fat32', 300 << 20, 4096, False), ('fat16', 200 << 20, 32768, False)]
    def one(i):
        k, size, cluster, gaps = kinds[i]; what = '%s, clusters of %d' % (k, cluster); before = {'x%d' % j: b'%d' % j * 999 for j in range(40)}; s = Stick('r%d' % i, Volume(k, size, before, 'STICK', cluster=cluster, gaps=gaps)); seed = random.randrange(1 << 30); run = 'utest volume /volumes/STICK/T %d 6000' % seed
        for turn in range(2):
            v = machine(t, s); s.plug(v); there(v, 'STICK'); v.sh('mount STICK; mkdir /volumes/STICK/T'); out = v.sh(run + ' check' * turn, 60); t.ok('%s: %s' % (what, 'the same after another start' if turn else 'all as it should be'), 'volume ok' in out, 'seed %d\n%s' % (seed, out[-900:])); v.sh('eject STICK'); v.close(); f = s.look(); intact(t, what, f)
        t.ok(what + ': the other files are untouched', all(f.files.get(n) == d for n, d in before.items())); discard(s.path)
    for n in (0, 4): all_at_once(*[lambda i=i: one(i) for i in range(n, n + 4)])

@group(60)
def usb_names(t):
    """What the formats do not allow, names that only differ in capital letters, and moving folders."""
    def one(k):
        s = Stick('n' + k, Volume(k, SIZE[k], {}, 'STICK')); v = machine(t, s); sh = v.sh; s.plug(v); there(v, 'STICK'); sh('mount STICK; cd /volumes/STICK'); names = lambda: sorted(x for x in re.sub(r'\x1b\[[\d;]*m', '', sh('ls -a')).split() if x not in '..')
        sh('echo 1 > Gross; echo 2 > gross'); t.eq(k + ': one file, not two', (names(), sh('cat GROSS')), (['Gross'], '2\n')); sh('mv Gross GROSS'); t.eq(k + ': only the letters are changed', (names(), sh('cat gross')), (['GROSS'], '2\n'))
        out = sh('echo a > "a:b"; echo a > "punkt."; echo a > "leer "; echo a > "fr?age"; echo a > "a|b"; mkdir "x*"'); t.eq(k + ': names other systems could not read', (out.count('invalid argument'), names()), (6, ['GROSS']))
        out = sh('mkdir Ordner; mkdir ordner/innen; mv Ordner ORDNER/innen/x'); t.ok(k + ': no folder ends up in itself', 'invalid argument' in out and names() == ['GROSS', 'Ordner'], out); sh('echo tief > ordner/innen/t; mkdir Ziel; mv ordner/INNEN ziel/neu'); t.eq(k + ': a folder is moved', sh('cat ziel/neu/T'), 'tief\n'); t.ok(k + ': only empty folders can go', 'not empty' in sh('rmdir ziel') and not sh('rmdir ordner'))
        [sh('; '.join('echo %d > "Ein Name wie viele andere %d.text"' % (i, i) for i in range(n, n + 6))) for n in range(0, 30, 6)]; t.eq(k + ': thirty names that begin the same', sh('cat "Ein Name wie viele andere 7.text" "ein name wie viele andere 29.TEXT"'), '7\n29\n')
        sh('echo a > ro; chmod 444 ro'); t.ok(k + ': a file that must not be changed', 'denied' in sh('echo b > ro') and sh('cat ro') == 'a\n'); t.ok(k + ': rights the format does not know', 'not permitted' in sh('chmod 700 GROSS')); long = 'n' * 240; sh('echo lang > %s; cd /' % long); sh('eject STICK'); v.close(); f = s.look(); intact(t, k, f)
        t.ok(k + ': the examiner sees the same', f.files.get(long) == b'lang\n' and f.files.get('Ziel/neu/t') == b'tief\n' and f.readonly == {'ro'} and len(f.files) == 36, (len(f.files), f.readonly)); discard(s.path)
    all_at_once(*[lambda k=k: one(k) for k in SIZE])

@group(60)
def usb_full(t):
    """Volumes without room, and with thousands of files."""
    def full(k, size, cluster):
        s = Stick('f' + k, Volume(k, size, {'keep': b'k' * 5000}, 'STICK', cluster=cluster)); v = machine(t, s); sh = v.sh; s.plug(v); there(v, 'STICK'); sh('mount STICK'); d = '/volumes/STICK'; out = sh('; '.join('cp /apps/desktop %s/%d' % (d, i) for i in range(12)), 30); t.ok(k + ': no room any more', 'no space' in out, out[-300:]); out = sh('mkdir %s/new; utest volume %s/new 3 900' % (d, d), 30)
        t.ok(k + ': that is an error and no accident', 'FAILED' in out or 'no space' in out, out[-300:]); sh('rm %s/0; rm %s/1' % (d, d)); sh('echo passt > %s/small' % d); t.eq(k + ': with some room again it goes on', sh('cat %s/small' % d), 'passt\n'); sh('eject STICK'); v.close(); f = s.look(); intact(t, k, f); t.eq(k + ': the first file is untouched', f.files.get('keep'), b'k' * 5000); discard(s.path)
    def many(k):
        s = Stick('m' + k, Volume(k, SIZE[k], {'d/File number %04d.txt' % i: b'%d' % i for i in range(3000)}, 'STICK')); v = machine(t, s); sh = v.sh; s.plug(v); there(v, 'STICK'); sh('mount STICK'); a = time.time(); t.eq(k + ': 3000 files in a folder', len(sh('ls -l /volumes/STICK/d', 30).splitlines()), 3000); t.eq(k + ': the last of them', sh('cat "/volumes/STICK/d/file number 2999.TXT"'), '2999')
        out = sh('utest volume /volumes/STICK/d 5 400', 40); t.ok(k + ': work in it', 'FAILED line' in out and out.count('FAILED line') == 1, out[-400:]); sh('eject STICK'); v.close(); intact(t, k + ', many', s.look()); discard(s.path) # the one failure: it counts files that were there before
    all_at_once(lambda: full('fat12', 2 << 20, 1024), lambda: full('exfat', 4 << 20, 4096), lambda: many('fat32'), lambda: many('exfat'))

@group(80)
def usb_pull(t):
    """Pulled out in the middle of the work."""
    def one(k):
        s = Stick('p' + k, Volume(k, SIZE[k], {'keep': b'k' * 90000}, 'STICK')); new = open(s.path, 'rb').read(); v = machine(t, s); sh = v.sh; rnd = random.Random(k)
        for turn in range(4):
            if turn and (k == 'fat12' or turn % 2 == 0): renew(s, new) # what was cut off stays taken, and at some time the stick is full
            s.plug(v); l = there(v, 'STICK'); d = '/volumes/STICK'; said = sh('mount STICK; echo %d > %s/safe%d; sync; mkdir %s/w%d; df' % (turn, d, turn, d, turn)); v.send('utest volume %s/w%d %d 100000\n' % (d, turn, turn + 1)); time.sleep(.3 + rnd.random()); s.pull(v); v.expect(r'volume FAILED', 30); v.expect(r'\$\x1b?\S* ', 10)
            t.ok(k + ': the folder has gone, the computer runs', wait(lambda: 'STICK' not in sh('ls /volumes; mount'), 6), sh('ls /volumes; mount')); f = s.look(); bad = [w for w in f.wrong if 'belongs to' in w or 'circles' in w or 'marked as free' in w]; t.ok(k + ': no file has parts of another one', not bad, (bad[:5], bad and shutil.copy(s.path, s.path + '.bad'))); t.ok(k + ': what was finished before is there', (f.files.get('keep'), f.files.get('safe%d' % turn)) == (b'k' * 90000, b'%d\n' % turn), (l, said, f.files.get('safe%d' % turn), sorted(f.files)[:20], f.wrong[:5])); t.eq(k + ': other systems are told', f.clean, k == 'fat12')
        v.close(); discard(s.path)
    all_at_once(*[lambda k=k: one(k) for k in SIZE])

@group(90)
def usb_damaged(t):
    """Volumes full of errors: nothing hangs, nothing falls over."""
    def one(k):
        rnd = random.Random(k + '1'); base = Volume(k, 5 << 20 if k == 'fat12' else 16 << 20 if k == 'fat16' else SIZE[k] // 4 * (4 if k == 'fat32' else 1), {'a/b/c%d' % i: b'z' * 3000 * i for i in range(12)}, 'STICK', gaps=True); sticks = []
        for i in range(8):
            v = bytearray(base.img); boot = i < 2; end = 512 if boot else base.data + 40 * base.cs; start = 11 if boot else 12 * 512 if k == 'exfat' else 512 * base.res
            spots = [rnd.randrange(start, end) for _ in range(3 if boot else 2000)] if i % 2 else [base.data - (0 if k in ('fat32', 'exfat') else base.rootn * 512) + rnd.randrange(12 * base.cs) for _ in range(300)] + [512 * base.res + rnd.randrange(200) for _ in range(30)]
            for p in spots: v[p] = rnd.randrange(256)
            sticks.append(Stick('d%s%d' % (k, i), raw=bytes(v)))
        v = machine(t, *sticks); sh = v.sh
        for s in sticks:
            s.plug(v); wait(lambda: 'no sticks' not in sh('mount'), 3); v.qmp('query-status'); p = sh('mount usb0', 20).strip()
            if p.startswith('/volumes/'): sh('cd "%s"; ls -l; ls -l a; ls -l a/b; cat a/b/c5 a/b/c11 > /dev/null; echo x > neu; mkdir w; utest volume "%s/w" 1 200 > /dev/null; rm a/b/c3; rm a/b/c9; cd /; df > /dev/null; eject usb0' % (p, p), 40)
            s.pull(v); wait(lambda: 'no sticks' in sh('mount'), 5)
        t.eq(k + ': the computer has survived it all', sh('echo ja; ls /volumes'), 'ja\n'); v.close(); [discard(s.path) for s in sticks]
    all_at_once(*[lambda k=k: one(k) for k in SIZE])

@group(60)
def usb_ports(t):
    """Other controllers, slow ports, hubs, card readers with two slots, drives with blocks of 4 KB, write protection and foreign formats."""
    data = {'A.TXT': b'inhalt\n'}; V = lambda k='fat32', l='STICK', **kw: Volume(k, SIZE[k], data, l, **kw)
    def plain(what, control, port=None, hub=False, speed=''):
        s = Stick('q' + re.sub(r'\W', '', what), V()); v = machine(t, s, control=control, extra=['-device', 'usb-hub,id=hub,bus=xhci.0,port=1'] if hub else []); s.plug(v, port); t.ok(what + ': found', there(v, 'STICK'), v.log[-600:]); v.sh('mount STICK; cp /apps/desktop /volumes/STICK/d; eject STICK', 40); l = v.log.decode(errors='replace'); v.close(); f = s.look(); intact(t, what, f); t.ok(what + ': the speed', speed in l, re.findall(r'usb.*', l)[-5:]); discard(s.path); return f
    def reader(): # two slots, one of them with blocks of 4 KB
        a, b = Stick('la', V('fat16', 'KARTE A')), Stick('lb', V('exfat', 'KARTE B'), table=False); v = machine(t, a, b); v.shell_ready(); v.qmp('device_add', driver='usb-bot', id='bot', bus='xhci.0'); [v.qmp('device_add', driver='scsi-hd', id=x.name, bus='bot.0', **{'scsi-id': 0}, lun=n, drive=x.node, removable=True, vendor='ACME', product='Reader', logical_block_size=512 << 3 * n, physical_block_size=512 << 3 * n) for n, x in enumerate((a, b))]; v.qmp('qom-set', path='/machine/peripheral/bot', property='attached', value=True); l = there(v, 'KARTE A', 'KARTE B'); t.ok('a card reader with two cards', l, v.sh('mount'))
        v.sh('mount "KARTE A"; mount "KARTE B"; cp "/volumes/KARTE A/A.TXT" "/volumes/KARTE B/von A"'); t.eq('one ejected, the other stays', ('ACME Reader' in v.sh('eject "KARTE A"'), v.sh('cat "/volumes/KARTE B/von A"')), (True, 'inhalt\n')); v.sh('eject "KARTE B"'); v.close(); intact(t, 'card reader', b.look()); discard(a.path); discard(b.path)
    def protected(): s = Stick('ro', V('exfat'), readonly=True); v = machine(t, s); s.plug(v); l = there(v, 'STICK'); v.sh('mount STICK'); out = v.sh('cat /volumes/STICK/A.TXT; echo x > /volumes/STICK/n; rm /volumes/STICK/A.TXT; mkdir /volumes/STICK/q; mv /volumes/STICK/A.TXT /volumes/STICK/b'); t.ok('write protection', 'read-only' in l and out.startswith('inhalt') and out.count('read-only') == 4, (l, out)); t.ok('it can be ejected', 'can be pulled' in v.sh('eject STICK')); v.close(); discard(s.path)
    def foreign():
        n = bytearray(2 << 20); n[3:11] = b'NTFS    '; n[510:512] = b'\x55\xAA'; e = bytearray(2 << 20); e[1080:1082] = b'\x53\xEF'; a, b, c = Stick('ntfs', raw=bytes(n)), Stick('ext', raw=bytes(e)), Stick('none', raw=bytes(1 << 20)); v = machine(t, a, b, c); [s.plug(v) for s in (a, b, c)]; l = there(v, 'NTFS', 'ext4'); t.ok('formats that cannot be read are named', l and l.count('cannot be read here') == 2, v.sh('mount')); t.ok('and refused', 'cannot be read' in v.sh('mount usb0'), v.sh('mount usb0')); t.ok('the drives are listed', wait(lambda: v.sh('disks').count(', USB') == 3), v.sh('disks')); v.close(); [discard(s.path) for s in (a, b, c)]
    def two(): s = Stick('two', V(), V('exfat')); v = machine(t, s); s.plug(v); there(v, 'usb0p1', 'usb0p2'); v.sh('mount usb0p1; mount usb0p2'); v.sh('echo 1 > /volumes/STICK/1; echo 2 > "/volumes/STICK 2/2"'); t.ok('two volumes with the same name', v.sh('df').count('/volumes/') == 2, v.sh('df')); v.sh('eject usb0p1'); t.eq('ejecting is for the whole stick', v.sh('ls /volumes'), ''); v.close(); t.eq('each file in its place', (s.look(0).files, s.look(1).files), ({'A.TXT': b'inhalt\n', '1': b'1\n'}, {'A.TXT': b'inhalt\n', '2': b'2\n'})); discard(s.path)
    def busy():
        s = Stick('busy', V()); v = machine(t, s); s.plug(v); there(v, 'STICK'); v.sh('mount STICK'); v.sh('sleep 60 < /volumes/STICK/A.TXT &'); t.ok('files are open: not now', 'are open' in v.sh('eject STICK') and v.sh('cat /volumes/STICK/A.TXT') == 'inhalt\n'); t.ok('unless it has to be', 'can be pulled' in v.sh('eject -f STICK')); s.pull(v); v.sh('sudo user add ben; sleep 1'); s.plug(v); there(v, 'STICK'); v.sh('mount STICK'); out = v.sh('sudo -u ben id; sudo -u ben cat /volumes/STICK/A.TXT; sudo -u ben eject STICK'); t.ok('nobody else looks into it', '(ben)' in out and 'inhalt' not in out and out.count('denied') + out.count('not permitted') == 2, out); v.close(); intact(t, 'busy', s.look()); discard(s.path)
    all_at_once(lambda: plain('USB 3', 'qemu-xhci,id=xhci,p2=1,p3=4', speed='super'), lambda: plain('USB 2 only', 'qemu-xhci,id=xhci,p3=0,p2=4', speed='high'), lambda: plain('behind a slow hub', 'qemu-xhci,id=xhci', '1.2', True, 'full'), lambda: plain('another controller', 'nec-usb-xhci,id=xhci'))
    all_at_once(reader, protected, foreign, two); busy()

@group(100)
def usb_desktop(t):
    """What somebody sees who plugs in a stick: an icon, the Finder, the question before something is deleted, ejecting."""
    ntfs = bytearray(8 << 20); ntfs[:11] = b'\xeb\x52\x90NTFS    '; ntfs[510:512] = b'\x55\xaa'
    a = Stick('da', Volume('fat32', 64 << 20, {'Fotos/Haus.txt': b'x' * 3000, 'Brief.txt': b'hallo\n', 'Alt.txt': b'alt\n', 'System Volume Information/x': b'1'}, 'STICK')); b = Stick('db', raw=bytes(ntfs)); c = Stick('dc', Volume('exfat', 32 << 20, {'c.txt': b'c\n'}, 'KARTE'), table=False)
    v = machine(t, a, b, c, desktop=True); sh = v.sh; icons = lambda: v.texts(part='desktop'); note = lambda s, n=8: v.sees(s, part='note', timeout=n)
    a.plug(v); t.ok('an icon appears by itself', v.sees('STICK', part='desktop', timeout=10), icons()); v.press('STICK', part='desktop', n=2); t.ok('a double click opens it', v.window('STICK')); v.still('STICK'); t.ok('its files, without those of Windows', v.sees('Brief.txt') and v.sees('Fotos') and 'System Volume Information' not in v.texts(), v.texts()); t.ok('it is in the sidebar, with a button', v.sees(':eject'), v.texts()); t.shot(v, 'usb-finder')
    x, y, w, h, _ = v.find('Brief.txt'); v.drag(x + w // 2, y - 40, 700, 760); t.ok('dragged to the Desktop it is copied', wait(lambda: sh('cat /home/Desktop/Brief.txt; cat /volumes/STICK/Brief.txt') == 'hallo\nhallo\n'), sh('ls /home/Desktop /volumes/STICK'))
    sh('echo neu > /home/Desktop/Neu.txt'); v.sees('Neu.txt', part='desktop'); x, y, w, h, _ = v.find('Neu.txt', part='desktop'); v.drag(x + w // 2, y + h // 2 - 15, 900, 560); t.ok('and the other way round', wait(lambda: sh('cat /volumes/STICK/Neu.txt; cat /home/Desktop/Neu.txt') == 'neu\nneu\n'), sh('ls /home/Desktop /volumes/STICK'))
    v.press('Alt.txt', timeout=8, dy=-50); v.key('delete'); t.ok('deleting asks first', v.sees('Delete this item for good?'), v.texts()); t.shot(v, 'usb-delete'); v.press('Cancel'); t.ok('Cancel keeps it', 'Alt.txt' in sh('ls /volumes/STICK')); v.key('delete'); v.press('Delete'); t.ok('Delete deletes it', wait(lambda: 'Alt.txt' not in sh('ls /volumes/STICK')) and 'Alt.txt' not in sh('ls -a /home/.Trash'), sh('ls /volumes/STICK'))
    b.plug(v); t.ok('a format that is not known is explained', note('This drive cannot be read') and any('NTFS' in x for x in v.texts(part='note')), v.texts(part='note')); t.ok('and gets no icon', len([x for x in icons() if '.' not in x]) == 2, icons())
    c.plug(v); t.ok('a second stick', v.sees('KARTE', part='desktop', timeout=10) and v.sees('KARTE'), icons()); sh('sleep 100 < /volumes/STICK/Brief.txt &'); v.press(':eject', nth=0); t.ok('ejecting while a file is open: a question', v.sees('“STICK” is in use', timeout=8), v.texts()); t.shot(v, 'usb-busy'); v.press('Cancel'); t.ok('Cancel leaves it as it is', 'STICK' in sh('ls /volumes'))
    v.press(':eject', nth=0); v.press('Eject Anyway', timeout=8); t.ok('Eject Anyway', note('“STICK” can be pulled out') and v.unseen('STICK', part='desktop'), (icons(), v.texts(part='note'))); t.ok('the window goes to Home', v.window('Home')); a.pull(v)
    wait(lambda: not v.texts(part='note'), 12); v.press('KARTE', part='desktop', b='right'); v.context('Eject'); t.ok('ejected from the Desktop', note('“KARTE” can be pulled out') and v.unseen('KARTE', part='desktop'), icons()); c.pull(v); f = a.look(); intact(t, 'the first stick', f); t.eq('exactly this is on it', {n: d for n, d in f.files.items() if n[0] != 'S'}, {'Fotos': None, 'Fotos/Haus.txt': b'x' * 3000, 'Brief.txt': b'hallo\n', 'Neu.txt': b'neu\n'}); intact(t, 'the second stick', c.look())
    time.sleep(.5); a.plug(v); t.ok('plugged in again', v.sees('STICK', part='desktop', timeout=10)); sh('/apps/editor &'); v.window('Untitled*'[:-1]); v.key('ctrl-o'); t.ok('the dialog for files offers it', v.sees('STICK'), v.texts()); v.press('STICK'); v.press('Brief.txt', n=2); t.ok('and opens a file from it', v.window('Brief.txt'), v.windows()); v.key('ctrl-end'); v.type('mehr'); v.key('ctrl-s'); t.ok('saved on the stick', wait(lambda: sh('cat /volumes/STICK/Brief.txt') == 'hallo\nmehr'), sh('cat /volumes/STICK/Brief.txt')); v.key('alt-f4')
    a.pull(v); t.ok('pulled out without ejecting: that is said', note('“STICK” was pulled out') and v.unseen('STICK', part='desktop'), v.texts(part='note')); t.shot(v, 'usb-pulled'); v.close(); [discard(s.path) for s in (a, b, c)]

@group(90)
def usb_live(t):
    """The system started from a stick: that one is left alone, another one can be used, and nothing is installed on either."""
    s = Stick('live', Volume('fat32', 64 << 20, {'hier.txt': b'da\n'}, 'DATEN')); usb = live_iso(); v = t.desktop(args=[*vm.live_args(usb, 'stick'), '-device', 'usb-tablet,bus=usb.0', '-device', 'usb-kbd,bus=usb.0', *s.args()]); sh = v.sh; time.sleep(3); before = sh('mount')
    t.eq('the stick it was started from is not on the Desktop', v.texts(part='desktop'), ['Xevyron OS', 'Install to Disk']); s.plug(v, bus='usb.0'); t.ok('another one is', v.sees('DATEN', part='desktop', timeout=10), v.texts(part='desktop')); t.eq('and can be read', sh('cat /volumes/DATEN/hier.txt'), 'da\n'); t.ok('the first one cannot be mounted by accident', 'DATEN' in sh('ls /volumes') and len(sh('ls /volumes').split()) == 1, before)
    wait(lambda: not v.texts(part='note'), 12); v.press('Install to Disk', part='desktop', n=2); ok = v.window('Install to Disk', timeout=15) and v.sees('Xevyron OS needs a built-in drive', timeout=20); t.ok('the installer does not offer it', ok, v.texts()); t.shot(v, 'usb-installer'); v.close(); discard(s.path)
