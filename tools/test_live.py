"""Tests of the live system: its ISO image, the start from a CD and from a USB stick, keyboard and mouse over USB, and computers
that are built differently from the usual virtual machine."""
import binascii, hashlib, json, os, re, shutil, struct, subprocess, sys, time
from concurrent.futures import ThreadPoolExecutor
from testkit import *
import mkimage

BARE = 'q35,i8042=off'          # without a controller for old keyboards and mice, like most computers of today
def words(s): return s.split()
def digest(path):
    with open(path, 'rb') as f: return hashlib.file_digest(f, 'sha256').hexdigest()

# ---------------------------------------------------------------- drivers in models of strict hardware, the installer with modelled drives
def scenes(t, kind):
    script = os.path.join(ROOT, 'tools/hwmodel/%s_scenes.py' % kind); names = subprocess.run([sys.executable, script], capture_output=True, text=True).stdout.split()
    t.ok('scenes', len(names) > 10, names)
    def play(n): return subprocess.run([sys.executable, script, n], capture_output=True, text=True, encoding='utf-8')
    play(names[0]) # builds the driver
    with ThreadPoolExecutor(6) as ex:
        for n, r in zip(names, ex.map(play, names)):
            checks = [json.loads(l) for l in r.stdout.splitlines() if l.startswith('[')]
            t.ok('%s: the scene has been played' % n, checks and r.returncode == 0, r.stdout[-500:] + r.stderr[-1000:])
            for what, ok, detail in checks: t.ok('%s: %s' % (n, what), ok, detail)
@group()
def usb_model(t): scenes(t, 'usb')
@group()
def nic_model(t): scenes(t, 'nic')
@group()
def wifi_model(t): scenes(t, 'wifi')
@group()
def disk_model(t): scenes(t, 'disk')
@group()
def program_model(t): scenes(t, 'program')

# ---------------------------------------------------------------- the image
def iso_files(d, sector, size, path=''):
    """The files of an ISO 9660 volume, read from its directories."""
    out = {}; o = sector * 2048; end = o + size
    while o < end and d[o]:
        at, = struct.unpack_from('<I', d, o + 2); n, = struct.unpack_from('<I', d, o + 10); name = d[o + 33:o + 33 + d[o + 32]]
        assert struct.unpack_from('>I', d, o + 6)[0] == at and struct.unpack_from('>I', d, o + 14)[0] == n, 'the two byte orders differ'
        if name not in (b'\0', b'\1'):
            p = path + '/' + name.decode().split(';')[0]
            if d[o + 25] & 2: out.update(iso_files(d, at, n, p))
            else: out[p] = d[at * 2048:at * 2048 + n]
        o += d[o]
    return out
def fat_files(v):
    """The files of a FAT16 volume, following the chains of clusters."""
    sec, spc, resv, nfat, nroot, small, _, fatsz = struct.unpack_from('<HBHBHHBH', v, 11); total = small or struct.unpack_from('<I', v, 32)[0]
    fat = struct.unpack_from('<%dH' % (fatsz * sec // 2), v, resv * sec); root = (resv + nfat * fatsz) * sec; data = root + nroot * 32; k = (total * sec - data) // (sec * spc)
    assert 4085 <= k < 65525 and v[resv * sec:(resv + fatsz) * sec] == v[(resv + fatsz) * sec:(resv + 2 * fatsz) * sec]; seen = set()
    def chain(c):
        out = []
        while 2 <= c < 0xFFF0: assert c not in seen and c < k + 2; seen.add(c); out.append(v[data + (c - 2) * sec * spc:data + (c - 1) * sec * spc]); c = fat[c]
        return b''.join(out)
    def walk(d, path):
        out = {}
        for o in range(0, len(d), 32):
            if not d[o]: break
            name = d[o:o + 8].decode().strip(); ext = d[o + 8:o + 11].decode().strip(); attr = d[o + 11]; c, n = struct.unpack_from('<HI', d, o + 26)
            if attr & 8 or name[0] == '.': continue
            p = path + '/' + name + ('.' + ext if ext else '')
            if attr & 16: out.update(walk(chain(c), p))
            else: b = chain(c); assert 0 <= len(b) - n < sec * spc; out[p] = b[:n]
        return out
    return walk(v[root:data], '')
def stick(files, size=112 << 20):
    """A usual USB stick: one FAT32 partition in an old partition table, with copies of the files."""
    vol = mkimage.fat32(size, files); head = bytearray(1 << 20); head[446:462] = struct.pack('<B3sB3sII', 0x80, b'\0\2\0', 0x0C, b'\xff\xff\xff', 2048, size // 512); head[510:512] = b'\x55\xAA'; return bytes(head) + vol

@group()
def live_image(t):
    d = open(live_iso(), 'rb').read(); sectors = len(d) // 512; crc = binascii.crc32
    head = d[16 * 2048:17 * 2048]; t.ok('volume of a CD', head[:6] == b'\1CD001' and struct.unpack_from('<I', head, 80)[0] * 2048 == len(d), (head[:6], len(d)))
    files = iso_files(d, *struct.unpack_from('<I4xI', head, 158)); t.eq('its files', sorted(files), ['/EFI/BOOT/BOOTX64.EFI', '/README.TXT', '/XEVYRON/BOOT.CFG', '/XEVYRON/KERNEL.ELF', '/XEVYRON/ROOT.IMG'])
    cat = d[struct.unpack_from('<I', d, 17 * 2048 + 71)[0] * 2048:][:64]; boot, media, _, _, _, count, at = struct.unpack_from('<BBHBBHI', cat, 32)
    t.ok('start entry for UEFI', cat[0] == 1 and cat[1] == 0xEF and cat[30:32] == b'\x55\xAA' and not sum(struct.unpack('<16H', cat[:32])) & 0xFFFF and boot == 0x88 and not media, cat.hex())
    g = d[512:1024]; _, _, n, check, _, me, other, first, last, _, table, k, each, tcrc = struct.unpack_from('<8sIIIIQQQQ16sQIII', g); ents = d[table * 512:][:k * each]
    a, b = struct.unpack_from('<QQ', ents, 32); t.ok('partition table', g[:8] == b'EFI PART' and crc(g[:16] + bytes(4) + g[20:n]) == check and crc(ents) == tcrc and (me, other) == (1, sectors - 1) and first <= a < b <= last and d[450] == 0xEE and d[510:512] == b'\x55\xAA' and table * 512 + k * each <= 16 * 2048, (me, other, a, b, sectors))
    g2 = d[-512:]; at2, = struct.unpack_from('<Q', g2, 72); t.ok('its copy at the end', g2[:8] == b'EFI PART' and crc(g2[:16] + bytes(4) + g2[20:n]) == struct.unpack_from('<I', g2, 16)[0] and d[at2 * 512:][:k * each] == ents)
    t.ok('partition and start entry are the same volume', ents[:16] == mkimage.ESP_GUID.bytes_le and a * 512 == at * 2048, (a, at)); t.ok('it holds the same files', fat_files(d[a * 512:(b + 1) * 512]) == files)
    t.ok('programs are complete', all(files[p] == open(os.path.join(OUT, q), 'rb').read() for p, q in {'/EFI/BOOT/BOOTX64.EFI': 'loader.efi'}.items()) and files['/XEVYRON/KERNEL.ELF'][:4] == b'\x7fELF')
    p = os.path.join(TMP, 'disk-copy-%d.img' % os.getpid()) # what somebody gets who copies the files to a stick
    try:
        with open(p, 'wb') as f: f.write(stick(files))
        def starts(what): v = t.vm(args=vm.live_args(p, 'stick', machine=BARE), cmdline='nogui'); v.expect('live system: the disks of this computer are not touched', 30); v.shell_ready(); t.ok(what, 'Xevyron OS' in v.sh('uname')); v.close()
        starts('a stick with copies of the files starts')
        with open(p, 'wb') as f: f.write(d); f.truncate(400 << 20)
        starts('a larger stick that the image was written to starts')
        with open(p, 'wb') as f: f.write(stick({k_: x for k_, x in files.items() if 'KERNEL' not in k_}))
        v = t.vm(args=vm.live_args(p, 'stick')); v.expect(r'kernel\.elf not found', 30); t.ok('an incomplete copy is explained', True); n = len(v.log); time.sleep(.5); v.key('ret'); t.ok('and a key leads back to the firmware', wait(lambda: v.pump() or len(v.log) > n + 40 or v.p.poll() is not None, 10), v.log[-300:]); v.close()
    finally: discard(p)

# ---------------------------------------------------------------- the running system
@group()
def live_cd(t):
    """From a CD, on a computer that has two disks."""
    disk, nvme = (os.path.join(TMP, 'disk-%s-%d.img' % (n, os.getpid())) for n in 'ab'); shutil.copyfile(IMG, disk) # an installed Xevyron OS
    with open(nvme, 'wb') as f: f.write(random.Random(3).randbytes(32 << 20))
    before = digest(disk), digest(nvme)
    try:
        v = t.desktop(args=vm.live_args(live_iso(), mem=1024) + words('-device virtio-tablet-pci -netdev user,id=n -device e1000e,netdev=n') + ['-drive', 'if=none,id=d0,format=raw,file=' + disk, '-device', 'ide-hd,drive=d0,bus=ide.1', '-drive', 'if=none,id=d1,format=raw,file=' + nvme, '-device', 'nvme,drive=d1,serial=1']); sh = v.sh
        log = sh('dmesg'); t.ok('it runs from memory and leaves the disks alone', 'live system: files are kept in memory only' in log and 'the disks of this computer are not touched' in log and 'ahci' not in log, log[-1500:])
        t.ok('a notification tells what that means', v.sees('Xevyron OS is running from memory', part='note', timeout=8), v.texts(part='note')); t.shot(v, 'live')
        t.ok('files can be created', sh('mkdir /home/new; echo kept in memory > /home/new/a; sync; cat /home/new/a') == 'kept in memory\n')
        used = lambda: re.search(r'^/ .*', sh('df'), re.M)[0].split()[4]; a = used(); sh('yes 0123456789abcdef | head -n 3000000 > /home/big', 40); t.eq('a file of 51 MB', sh('wc -c /home/big').split()[0], '51000000'); t.ok('it takes space', used() != a, (a, used())); sh('rm /home/big; sync')
        v.sh('about &'); v.window('About Xevyron OS'); t.ok('About names the memory', any(x.startswith('In memory, ') for x in v.texts()), v.texts()); v.key('ctrl-w'); v.gone('About Xevyron OS')
        v.menu('Xevyron OS', 'Shut Down…'); t.ok('the question before switching off warns', any('running from memory' in x for x in v.texts(part='dialog')), v.texts(part='dialog')); t.shot(v, 'live-shutdown')
        v.press('Shut Down', part='dialog'); t.ok('it switches off', v.wait_exit(15), v.log[-500:]); t.ok('both disks are exactly as before', (digest(disk), digest(nvme)) == before)
    finally: discard(disk); discard(nvme)

@group()
def live_notice(t):
    """The notice that the system runs from memory can be clicked away, at its cross and anywhere else. Nothing else happens: opening the installer would start the drives of the computer."""
    def run(where, dx, dy):
        v = t.desktop(args=vm.live_args(live_iso()) + words('-device virtio-tablet-pci')); x, y, _, _, _ = v.find('Xevyron OS is running from memory', part='note', timeout=9); time.sleep(.5)
        v.click(x + dx, y + dy); t.ok(where + ': the notice goes at once', wait(lambda: not v.texts(part='note'), 2), v.texts(part='note')); time.sleep(1.5)
        t.eq(where + ': no window opens', [w['title'] for w in v.windows()], []); log = v.sh('dmesg'); t.ok(where + ': the drives are left alone', 'asks for the disks' not in log and 'ahci:' not in log, log[-900:])
        v.press('Install to Disk', part='desktop', dy=-30, n=2); t.ok(where + ': the icon on the desktop opens the installer', v.window('Install to Disk'))
    all_at_once(lambda: run('the cross', 258, 8), lambda: run('the text', 80, 25))

def usb_only(t, controller, speed):
    """Everything over USB: the stick it starts from, the keyboard behind a hub, the pointer."""
    v = t.desktop(args=vm.live_args(live_iso(mousespeed=str(speed)), 'stick', controller, machine=BARE) + words('-device usb-hub,bus=usb.0,port=3,id=hub -device usb-kbd,bus=usb.0,port=3.2,id=keys -device usb-tablet,bus=usb.0,port=2,id=tablet'))
    log = lambda: v.sh('dmesg | grep usb:'); lines = lambda: [l.strip() for l in v.texts()]; shows = lambda x: wait(lambda: x in lines(), 4)
    v.dock('Terminal'); v.window('Terminal'); wait(lambda: 'keyboard' in log()) # behind a hub it is found a moment after the desktop has appeared
    v.type('echo Hello-World_42 > /tmp/a; cat /tmp/a\n'); t.ok('typed text arrives', shows('Hello-World_42'), lines()[-12:])
    v.type('echo '); v.hold('x'); time.sleep(1.5); v.hold('x', False); v.type('\n'); n = wait(lambda: [len(l) for l in lines() if set(l) == {'x'}]); t.ok('a key that is held repeats', n and 15 <= n[-1] <= 45, (n, lines()[-6:]))
    v.type('echo '); v.hold('shift'); v.key('a'); v.hold('shift', False); v.key('b'); v.key('caps_lock'); v.key('c'); v.key('caps_lock'); v.key('d'); v.key('ret'); t.ok('Shift and Caps Lock', shows('AbCd'), lines()[-4:])
    v.qmp('device_del', id='keys'); t.ok('a keyboard is unplugged', wait(lambda: re.search(r'port \d\.2: unplugged', log())), log()); v.qmp('device_add', driver='usb-kbd', id='keys2', bus='usb.0', port='4')
    t.ok('and plugged in elsewhere', wait(lambda: re.search('0627:0001.*keyboard', log().split('unplugged')[-1])), log()); v.type('echo again\n'); t.ok('it works at once', shows('again'), lines()[-5:])
    v.qmp('device_del', id='boot-stick'); v.qmp('device_del', id='hub'); v.qmp('device_del', id='tablet'); t.ok('stick, hub and tablet are unplugged', wait(lambda: log().count('unplugged') == 4), log()); t.ok('the system goes on without the stick', 'Xevyron OS' in v.sh('uname; fastfetch'))
    v.qmp('device_add', driver='usb-mouse', id='mouse', bus='usb.0', port='2'); t.ok('a mouse is plugged in', wait(lambda: log().splitlines()[-1].endswith('mouse')), log())
    x, y, w, h, _ = v.find('Xevyron OS', part='bar'); v.rel(-4000, -4000); time.sleep(.5) # the corner, then in small steps to the menu
    for _ in range(4): v.rel((x + w // 2) * 25 // speed, (y + h // 2) * 25 // speed)
    time.sleep(.2); v.button(True); v.button(False); t.ok('it tells movements instead of places (speed %d %%)' % speed, v.sees('About This Xevyron OS', part='menu'), v.texts(part='menu')); t.shot(v, 'usb-' + controller); v.key('esc')

@group()
def live_usb(t): usb_only(t, 'qemu-xhci', 100)
@group()
def live_usb_old(t): usb_only(t, 'nec-usb-xhci', 50) # one of the first controllers: smaller tables, other registers

def boots(t, name, *want, cmdline='', how='cd', then=None, **kw):
    """Start to the shell; want: what the log has to say."""
    more = kw.pop('more', ''); v = t.vm(args=vm.live_args(live_iso(), how, **kw) + words(more), cmdline=('nogui ' + cmdline).strip()); v.shell_ready(); log = v.sh('dmesg'); t.ok(name, all(re.search(w, log) for w in want), (want, log[-1400:]))
    if then: then(v, log)
    v.close()
@group()
def clocks(t):
    """Not every computer has every clock: each must give the same time."""
    def keeps_time(v, log):
        sec = lambda: int(re.search(r':(\d\d) UTC', v.sh('date'))[1]); a = sec(); wait(lambda: sec() != a); a, t0 = sec(), time.time(); v.sh('sleep 3', 8); d = time.time() - t0; t.near('three seconds are three seconds (%s)' % re.search(r'via (.*?),', log)[1], (d, (sec() - a) % 60), (3, 3), .6)
    all_at_once(lambda: boots(t, 'HPET', 'via HPET', then=keeps_time), lambda: boots(t, 'without HPET: ACPI timer', 'via ACPI timer', machine='q35,hpet=off', then=keeps_time), lambda: boots(t, 'only the old PIT', 'via PIT', cmdline='timer=pit', then=keeps_time),
        lambda: boots(t, 'full emulation', 'via HPET', accel='tcg', then=keeps_time))

@group()
def computers(t):
    """Machines that are built differently."""
    all_at_once(lambda: boots(t, 'nothing but a CD and a screen', 'no network|live system', machine=BARE, usb='ich9-usb-uhci1'), lambda: boots(t, '6 GB of memory and 4 processors', r'pmm: reclaimed .* (5[6-9]|6\d)\d\d MiB free', '4 of 4 processors', mem=6144, more='-smp 4'),
        lambda: boots(t, 'a remapping unit for devices', 'tables.* DMAR', accel='tcg', more='-device intel-iommu'), lambda: boots(t, 'sound: a second controller has the speakers', 'hda: nothing to listen to', 'output: ', more='-device intel-hda -device ich9-intel-hda,id=h -audiodev none,id=n -device hda-output,audiodev=n,bus=h.0'),
        lambda: boots(t, 'a processor without newer features', 'smap=0', accel='tcg', cpu='Nehalem'),
        lambda: boots(t, 'an interrupt controller in its newer mode', 'apic: x2APIC', accel='tcg', cmdline='x2apic', more='-device usb-kbd,bus=usb.0', then=lambda v, log: t.ok('interrupts of USB arrive there too', wait(lambda: re.search(r'usb: port \d+: .* keyboard', v.sh('dmesg')), 5), log[-900:])))

@group()
def other_screens(t):
    from PIL import Image, ImageChops
    a, b = (t.desktop(args=vm.live_args(live_iso()) + words('-device virtio-tablet-pci'), cmdline=c) for c in ('', 'swap-colours')); [v.sees('Xevyron OS is running*', part='note', timeout=8) for v in (a, b)]
    for v in (a, b): v.sh('settings appearance &'); v.window('System Settings'); v.move(500, 500)
    time.sleep(.6); x, y = (picture(t.shot(v, 'colours-%d' % i)).crop((0, 100, 1200, 1000)) for i, v in enumerate((a, b))); r, g, b_ = y.split(); d = ImageChops.difference(x, Image.merge('RGB', (b_, g, r))); t.ok('red and blue the other way round', sum(d.convert('L').histogram()[8:]) < 3000 and x.tobytes() != y.tobytes(), sum(d.convert('L').histogram()[8:])); a.close(); b.close()
    args = vm.live_args(live_iso(), machine=BARE) + words('-device ramfb -device usb-kbd,bus=usb.0 -device usb-tablet,bus=usb.0'); i = args.index('-vga'); args[i + 1] = 'none'
    v = t.desktop(args=args); v.sh('settings display &'); v.window('System Settings'); t.ok('a screen whose size cannot be changed', v.sees('Set by the computer') and v.sees('%d × %d' % v.size) and not v.sees('1280 × 720', timeout=0), v.texts()); t.shot(v, 'fixed-size'); v.close()

@group()
def own_clock(t):
    """A computer that keeps local time, as Windows does."""
    args = lambda **c: vm.live_args(live_iso(**c), rtc='2026-07-01T12:00:00') + words('-device virtio-tablet-pci')
    v = t.desktop(args=args(timezone='CET', clock='local')); v.sees('Xevyron OS is running*', part='note'); body = v.texts(part='note')[1:]; t.ok('the notification is shown completely', 0 < len(body) < 3 and body[-1].endswith('keeps them.'), body); hour = lambda: v.sh('date')[:19]; t.ok('summer time, the clock is right', hour().startswith('Wed 2026-07-01 12:0') and 'UTC+2' in v.sh('date'), v.sh('date'))
    v.sh('settings time &'); v.window('System Settings'); v.press('New York'); t.ok('another zone: still the time of this computer', wait(lambda: 'UTC-4' in v.sh('date')) and hour().startswith('Wed 2026-07-01 12:0'), v.sh('date')); v.press('Berlin')
    v.wheel(False, 30); r = v.find(':switch*'); v.click(r[0] + r[2] // 2, r[1] + r[3] // 2); t.ok('switched to UTC: two hours later', wait(lambda: hour().startswith('Wed 2026-07-01 14:0')), v.sh('date')); t.shot(v, 'clock'); v.click(r[0] + r[2] // 2, r[1] + r[3] // 2); t.ok('and back', wait(lambda: hour().startswith('Wed 2026-07-01 12:0')), v.sh('date'))

@group()
def power_button(t):
    press = lambda v: v.qmp('system_powerdown'); usb = '-device usb-kbd,bus=usb.0 -device usb-tablet,bus=usb.0'
    def desktop():
        v = t.desktop(args=vm.live_args(live_iso(), machine=BARE) + words(usb)); press(v); t.ok('the desktop asks', v.sees('Shut Down', part='dialog'), v.texts(part='dialog')); v.press('Cancel', part='dialog'); t.ok('Cancel', v.unseen('Shut Down', part='dialog'))
        v.sh('terminal &'); v.window('Terminal'); press(v); v.find('Shut Down', part='dialog'); time.sleep(.3); press(v); t.ok('a second press means yes', v.wait_exit(15), v.log[-600:]); t.ok('files are written first', b'power: off' in v.log)
    def alone():
        v = t.desktop(args=vm.live_args(live_iso(), machine=BARE)); t.ok('a missing keyboard and mouse are reported', v.sees('No keyboard and no mouse were found', part='note', timeout=16), v.texts(part='note')); press(v); t.ok('without them there is no question', v.wait_exit(15), v.log[-600:])
    def text():
        v = t.vm(args=vm.live_args(live_iso()), cmdline='nogui'); v.shell_ready(); v.sh('echo x > /home/x'); press(v); t.ok('without a desktop it switches off', v.wait_exit(15), v.log[-600:])
    def installed():
        v = t.desktop(); press(v); t.ok('an installed system asks as well', v.sees('Shut down Xevyron OS?', part='dialog') and not any('memory' in x for x in v.texts(part='dialog')), v.texts(part='dialog'))
    all_at_once(desktop, alone, text, installed)

@group()
def messages(t):
    """When something goes wrong the kernel log has to be readable on the screen."""
    def bright(v, name): p = picture(t.shot(v, name)).convert('L'); w, h = p.size; return [sum(p.crop((0, h * k // 4, w, h * (k + 1) // 4)).histogram()[128:]) for k in range(4)]
    def slow():
        v = t.vm(args=vm.live_args(live_iso()), cmdline='nogui'); v.shell_ready(); a = bright(v, 'log-before'); time.sleep(21); b = bright(v, 'log-after'); t.ok('no desktop after 20 seconds: the log appears', sum(a) < 60000 and b[0] > 3000 and b[1] > 3000, (a, b))
    def verbose():
        v = t.vm(args=vm.live_args(live_iso()), cmdline='verbose nogui'); v.shell_ready(); a = bright(v, 'verbose'); t.ok('"verbose" shows it from the beginning', a[0] > 3000, a)
    def keys():
        """S and V while the loader reads its files."""
        v = t.vm(args=vm.live_args(live_iso()) + words('-device usb-kbd,bus=usb.0 -netdev user,id=n -device e1000e,netdev=n -device ich9-intel-hda -device hda-output')); end = time.time() + 30
        while b'cmdline:' not in v.log and time.time() < end: v.key('s', 'v', hold=.01); v.drain(.01)
        v.expect(r'desktop: \d+x\d+, ready', 40); v.pos = 0; v.shell_ready(); log = v.sh('dmesg'); words_ = re.search(r'cmdline: (.*)', log)[1].split(); t.ok('the keys S and V at the start', 'safe' in words_ and 'verbose' in words_, words_)
        t.ok('S: the drivers for network and sound are left out', 'safe start' in log and 'e1000e:' not in log and 'hda:' not in log and 'no network interface' in v.sh('ifconfig'), log[-900:]); v.sh('settings network &'); t.ok('System Settings says why', v.sees('Not available after a safe start'), v.texts())
    all_at_once(slow, verbose, keys)

@group(110)
def restarts(t):
    """Restarts again and again: the firmware has to begin once each time, on one core."""
    v = t.vm(args=vm.live_args(live_iso()), reboot=True); v.expect(r'desktop: (\d+)x(\d+), ready', 40); v.pos = 0; v.shell_ready(); n = 12; done = 0
    for _ in range(n):
        p = len(v.log); v.send('reboot\n'); v.ready = False
        try: v.expect(r'(?s)reboot.*desktop: (\d+)x(\d+), ready', 20)
        except AssertionError: break
        v.pos = p + 10; v.shell_ready(); done += 1
    f = open(v.fwlog, errors='replace').read(); t.eq('%d restarts' % n, done, n); t.eq('the firmware began once for each', f.count('SecCoreStartupWithStack('), done + 1); t.ok('and has nothing to complain about', 'ASSERT' not in f, f[-400:])
