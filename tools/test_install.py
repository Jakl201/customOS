"""Tests of the disks of a computer in the live system: recognising them, leaving them alone, and installing Xevyron OS on one."""
import contextlib, io, json, os, random, re, shutil, struct, time, uuid
from testkit import *
from test_live import BARE, all_at_once, digest, iso_files, stick, words
import disks, mkimage, mkiso, novafs

MB = 1 << 20
@contextlib.contextmanager
def images(t, *names):
    """Files for drives. They are deleted when the group is done with them."""
    p = [os.path.join(TMP, 'disk-%s-%s-%d.img' % (t.name, n, os.getpid())) for n in names]
    try: yield p
    finally: [v.close() for v in t.vms]; [discard(x) for x in p if os.path.exists(x)]
def sata(port, path, model=None, drive='', **more):
    """Arguments for a drive at one of the ports 1 to 5; the live system's CD is at port 0."""
    return ['-drive', 'if=none,id=s%d,format=raw,cache=unsafe,file=%s%s' % (port, path, drive), '-device', 'ide-hd,drive=s%d,bus=ide.%d' % (port, port) + (',model=' + model if model else '') + ''.join(',%s=%s' % x for x in more.items())]
def nvme(n, path, drive='', **more): return ['-drive', 'if=none,id=n%d,format=raw,cache=unsafe,file=%s%s' % (n, path, drive), '-device', 'nvme,drive=n%d,serial=NV%d' % (n, n) + ''.join(',%s=%s' % x for x in more.items())]
BIG4K = {'logical_block_size': 4096, 'physical_block_size': 4096}
def live(*drives, iso=None, how='cd', more='-device virtio-tablet-pci', **kw): return vm.live_args(iso or live_iso(), how, **kw) + words(more) + [x for d in drives for x in d]
def blocks(out):
    """What `disks` prints -> {name: lines about it}"""
    d = {}
    for l in out.splitlines():
        if l[:1] not in ' ': k = l.split()[0]; d[k] = [l.split(None, 1)[1]]
        elif l.strip(): d[k].append(l.strip())
    return d

@group()
def drives(t):
    """What is on a drive is recognised, whoever has written it, and nothing on it changes."""
    with images(t, 'windows', 'old', 'nova', 'whole', 'raid', 'linux', 'backup', 'empty', 'noise') as (win, old, nova, whole, raid, linux, backup, empty, noise):
        disks.windows(win, 1200 * MB); k = 2048
        disks.old(old, 1100 * MB, [(7, k, 100 * k, disks.ntfs('Daten für Übung', 100 * k)), (0x27, 101 * k, 50 * k, disks.ntfs('', 50 * k))], [(0x0B, 160 * k, 60 * k, disks.fat('BILDER 2025', 60 * MB)), (0x83, 230 * k, 300 * k, disks.ext4('linuxroot')), (0x82, 540 * k, 100 * k, b'')])
        shutil.copyfile(IMG, nova); disks.sparse(whole, 200 * MB); f = open(whole, 'r+b'); f.write(disks.exfat('Umzug äöü')); f.close()
        disks.sparse(raid, 300 * MB); f = open(raid, 'r+b'); f.write(b'\x33\xC0' + bytes(508) + b'\x55\xAA'); f.seek(-1024, 2); f.write(b'Intel Raid ISM Cfg Sig. 1.3.00'); f.close()
        disks.sparse(linux, 700 * MB); parts = [(mkimage.ESP_GUID, 'boot', 60, disks.fat('', 60 * MB)[:1 << 20], 'EFI System'), (disks.LINUX, 'a', 40, disks.btrfs('home of all'), ''), (disks.LINUX, 'b', 40, disks.XFS, ''), (disks.LINUX, 'c', 40, disks.LUKS, ''), (uuid.UUID('0657FD6D-A4AB-43C4-84E5-0933C84B4F4F'), 'd', 40, b'', ''), (uuid.UUID('7C3457EF-0000-11AA-AA11-00306543ECAC'), 'e', 40, disks.APFS, ''), (disks.LINUX, 'f', 40, bytes(512), ''), (uuid.UUID(int=5), 'g', 40, bytes(512), ''), (disks.BASIC, 'h', 40, disks.BITLOCKER, '')]
        with open(linux, 'r+b') as f:
            at = 2048; tab = []
            for kind, name, n, data, _ in parts: tab.append((kind, name, at, at + n * k - 1)); f.seek(at * 512); f.write(data); at += n * k
            mkimage.gpt(f, 700 * k, tab, disk='linux')
        shutil.copyfile(linux, backup); f = open(backup, 'r+b'); f.seek(512 + 40); f.write(b'\7'); f.close() # the first copy of its table is damaged
        disks.sparse(empty, 1100 * MB); disks.sparse(noise, 120 * MB); f = open(noise, 'r+b'); f.write(random.Random(9).randbytes(MB)); f.close()
        every = win, old, nova, whole, raid, linux, backup, empty, noise; before = [digest(p) for p in every]
        v = t.vm(args=live(sata(1, win, 'WINDOWS DRIVE'), sata(2, old, 'OLD DRIVE'), sata(3, nova), sata(4, whole, ' Leading and trailing '), sata(5, raid), nvme(0, linux), nvme(1, backup), nvme(2, empty), nvme(3, noise, **BIG4K)), cmdline='nogui'); v.shell_ready()
        log = v.sh('dmesg'); t.ok('the drivers for disks have not even been started', not re.search(r'\] (ahci|nvme|disk):', log), log[-900:]); out = v.sh('sudo disks', 30); d = blocks(out)
        def shows(what, name, *lines): t.eq(what, d.get(name), list(lines))
        shows('Windows', 'sata0', 'WINDOWS DRIVE, 1.1 GB, SATA', 'Windows, 4 partitions', '1: EFI System, 100 MB', '2: Microsoft Reserved, 16.0 MB', '3: “Windows”, 1022 MB, NTFS', '4: Windows Recovery, 60.0 MB')
        shows('an old partition table', 'sata1', 'OLD DRIVE, 1.0 GB, SATA', 'Windows, Linux, 5 partitions', '1: “Daten für Übung”, 100 MB, NTFS', '2: Windows Recovery, 50.0 MB', '3: “BILDER 2025”, 60.0 MB, FAT32', '4: “linuxroot”, 300 MB, ext4', '5: Linux Swap, 100 MB')
        shows('Xevyron OS', 'sata2', 'QEMU HARDDISK, 298 MB, SATA', 'Xevyron OS, 2 partitions', '1: EFI System, 40.0 MB', '2: Xevyron OS, 256 MB'); shows('a drive without partitions', 'sata3', 'Leading and trailing, 200 MB, SATA', '1 partition', '1: “Umzug äöü”, 200 MB, exFAT')
        shows('a part of a RAID volume', 'sata4', 'QEMU HARDDISK, 300 MB, SATA', 'Belongs to a RAID volume')
        many = 'Linux, 9 partitions', '1: EFI System, 60.0 MB', '2: “home of all”, 40.0 MB, Btrfs', '3: “scratch”, 40.0 MB, XFS', '4: LUKS, encrypted, 40.0 MB', '5: Linux Swap, 40.0 MB', '6: APFS, 40.0 MB', '7: Linux, 40.0 MB', '8: Unknown partition, 40.0 MB', '9: BitLocker, encrypted, 40.0 MB'
        shows('all kinds of volumes', 'nvme0', 'QEMU NVMe Ctrl, 700 MB, NVMe', *many); shows('only the copy of the table is in order', 'nvme1', 'QEMU NVMe Ctrl, 700 MB, NVMe', *many)
        shows('an empty drive', 'nvme2', 'QEMU NVMe Ctrl, 1.0 GB, NVMe', 'Empty'); shows('a drive full of something else, with sectors of 4096 bytes', 'nvme3', 'QEMU NVMe Ctrl, 120 MB, NVMe', 'Unknown data'); t.eq('no others', len(d), 9)
        t.ok('the same again', v.sh('sudo disks', 30) == out); log = v.sh('dmesg'); t.ok('nothing was allowed to write', 'may be written to' not in log and 'a program asks for the disks' in log, log[-900:])
        v.send('shutdown\n'); t.ok('it switches off', v.wait_exit(20), v.log[-400:]); t.eq('all drives are exactly as before', [os.path.basename(p) for p, b in zip(every, before) if digest(p) != b], [])

def medium_files(): d = open(live_iso(), 'rb').read(); return iso_files(d, *struct.unpack_from('<I4xI', d, 16 * 2048 + 158))
def copied(path):
    """A USB stick as most people make it: formatted with FAT32, and the files copied to it."""
    with open(path, 'wb') as f: f.write(stick(medium_files()))
    return path
def original():
    """The volume on the medium, as it was built."""
    return novafs.NovaFS(io.BytesIO(medium_files()['/XEVYRON/ROOT.IMG']), 0)
def tree(fs): return {p: fs.read(fs.find(p)) if kind == novafs.FILE else None for p, kind in fs.walk()}
def drive_tree(path, sec=512):
    """A drive after the installation, checked in every detail. -> partitions, files of the EFI partition, files of the system"""
    parts, boot = disks.installed(path, sec); f = open(path, 'rb')
    with f: fs = novafs.NovaFS(novafs._Overlay(f), parts[1][2]); bad = fs.check(); assert not bad, bad; assert fs.sb['blocks'] * 4096 == parts[1][3]; return parts, boot, tree(fs)
def shows(v, *texts): t = ' '.join(v.texts()); return all(x in t for x in texts) # a sentence may go on in the next line
def installer(v):
    """Open it from the desktop, as the user does, and wait until it has looked for drives."""
    wait(lambda: not v.texts(part='note'), 9); v.press('Install to Disk', part='desktop', dy=-30, n=2); v.still('Install to Disk'); return v.unseen('Looking for drives…', timeout=20)
def confirm(v, drive, word='ERASE'):
    """From the list of drives to the beginning of the installation."""
    v.press(drive); v.press('Continue…'); v.find('To confirm, type ERASE here:'); time.sleep(.15); v.type(word); time.sleep(.1); v.press('Erase and Install')
def ends(v, timeout=60): return wait(lambda: next((x for x in v.texts() if x in ('Xevyron OS is installed', 'Xevyron OS was not installed')), None), timeout)
def installed_vm(t, *drives, **kw): return t.desktop(args=vm.machine_args(1024) + words('-device virtio-tablet-pci') + [x for d in drives for x in d], **kw)

@group(limit=130)
def install(t):
    """The whole way: from the icon on the desktop to a system that starts from the drive and keeps what is saved in it."""
    with images(t, 'target', 'other', 'stick') as (target, other, medium):
        copied(medium); disks.windows(target, 1200 * MB); disks.windows(other, 1100 * MB, 'Photos'); before = digest(target), digest(other), digest(medium)
        v = t.desktop(args=live(sata(1, target, 'TARGET DRIVE', ',throttling.bps-write=2500000'), sata(2, other, 'OTHER DRIVE'), iso=medium, how='stick'), reboot=True, limit=100); sh = v.sh; same = lambda: (digest(target), digest(other)) == before[:2]
        sh('mkdir /home/Projects; mkdir /home/Projects/empty; echo "Grüße aus der Sitzung" > "/home/Projects/Brief an Zoë.txt"; touch /home/Projects/nothing; yes 0123456789abcdef | head -n 400000 > /home/Projects/large; sudo cp /bin/echo /bin/mytool; sudo mkdir /apps/extra; sudo cp /bin/true /apps/extra/tool; echo "Home 1 00ff" > /tmp/w; sudo cp /tmp/w /etc/wifi.networks; sudo chmod 600 /etc/wifi.networks; rm /tmp/w; sudo mkdir /volumes/STICK; sudo cp /bin/true /volumes/STICK/not-ours; rm /home/Welcome.txt; echo changed > /sys/help/index.html; echo x > /tmp/scratch')
        v.sh('settings appearance &'); v.window('System Settings'); v.press('Light'); t.ok('a setting is changed', wait(lambda: 'theme=light' in sh('cat /home/.config/xevyron.conf')), sh('cat /etc/xevyron.conf')); v.key('ctrl-w'); v.gone('System Settings')
        t.ok('the icon is on the desktop', v.texts(part='desktop') == ['Xevyron OS', 'Install to Disk'], v.texts(part='desktop')); t.ok('its window opens and finds the drives', installer(v) and shows(v, 'TARGET DRIVE', 'OTHER DRIVE', 'Windows, 4 partitions'), v.texts()); t.shot(v, 'install-drives')
        v.press('Continue…'); time.sleep(.3); t.ok('no drive is chosen beforehand', shows(v, 'Which drive?'), v.texts()); v.press('Cancel'); t.ok('Cancel', v.gone('Install to Disk')); installer(v)
        v.press('TARGET DRIVE'); v.press('Continue…'); t.ok('the warning', v.sees('All data on this drive will be deleted!') and shows(v, '“TARGET DRIVE” (1.1 GB, SATA)', 'cannot be brought back', 'Windows on', 'Other drives are not changed.', '“Windows”, 1022 MB, NTFS', 'Windows Recovery, 60.0 MB'), v.texts()); t.shot(v, 'install-warning')
        here = lambda: v.sees('To confirm, type ERASE here:', timeout=0); v.press('Erase and Install'); time.sleep(.3); t.ok('without the word the button does nothing', here(), v.texts()); v.type('ERAS'); v.press('Erase and Install'); v.key('ret'); time.sleep(.3); t.ok('nor with a wrong one', here(), v.texts())
        v.type('E'); v.key('ret'); time.sleep(.3); t.ok('the Enter key does not start it', here(), v.texts()); v.key('esc'); t.ok('Esc leads back', v.sees('Which drive?')); v.press('OTHER DRIVE'); v.press('Continue…'); v.find('To confirm, type ERASE here:'); t.ok('the next time the word has to be typed again', shows(v, '“OTHER DRIVE”', '“Photos”') and 'ERASE' not in v.texts(), v.texts())
        v.press('Go Back'); t.ok('until here not a single byte has changed', v.sees('Which drive?') and same()); log = sh('dmesg'); t.ok('and nothing was allowed to write', 'may be written to' not in log, log[-600:])
        confirm(v, 'TARGET DRIVE', 'erase'); t.ok('it begins', v.sees('Installing Xevyron OS') and shows(v, 'on “TARGET DRIVE”', 'Copying Xevyron OS', 'Do not switch the computer off.'), v.texts()); v.key('ctrl-w'); t.ok('the window cannot be closed now', v.sees('Xevyron OS is being installed', part='note') and v.window('Install to Disk'), v.texts(part='note')); t.shot(v, 'installing')
        t.ok('commands cannot switch the computer off', all('a program is writing to a drive' in sh(x) for x in ('reboot', 'shutdown'))); v.menu('Xevyron OS', 'Shut Down…'); time.sleep(.3); t.ok('nor can the menu', not v.texts(part='dialog') and v.texts(part='note'), (v.texts(part='dialog'), v.texts(part='note')))
        v.press('Xevyron OS', part='desktop', dy=-30, n=2); v.window('Xevyron OS'); v.key('ctrl-w'); v.gone('Xevyron OS'); v.press('Install to Disk', part='desktop', dy=-30, n=2); time.sleep(.4); t.eq('a second installer does not open', len([w for w in v.windows() if w['title'] == 'Install to Disk']), 1)
        t.ok('installed', ends(v) == 'Xevyron OS is installed' and shows(v, 'Xevyron OS then starts from', '“TARGET DRIVE”', 'Your files and settings have been copied.'), v.texts()); t.shot(v, 'installed'); log = sh('dmesg'); t.ok('only this drive was released, and it is protected again', re.findall(r'disk: (\w+) .*(may be written to|protected again)', log) == [('sata0', 'may be written to'), ('sata0', 'protected again')], log[-900:])
        v.menu('Xevyron OS', 'Shut Down…'); t.ok('the question before switching off knows it', any('Xevyron OS is on a drive now.' in x for x in v.texts(part='dialog')), v.texts(part='dialog')); v.press('Cancel', part='dialog'); sh('echo late > /home/late'); v.press('Restart'); n = len(v.log)
        t.ok('the button restarts the computer', wait(lambda: v.pump() and False or b'cmdline:' in v.log[n:], 20), v.log[-300:]); v.close(); t.eq('the other drive and the stick are untouched', (digest(other), digest(medium)), before[1:])
        parts, boot, have = drive_tree(target); t.ok('both volumes on the drive are in order', len(parts) == 2); o = original(); want = {p: d for p, d in tree(o).items() if p.split('/')[0] not in ('users', 'etc', 'var') and not p.startswith(('sys/boot', 'apps/installer'))}
        t.eq('the boot loader, under both names', [boot[x] for x in ('/EFI/BOOT/BOOTX64.EFI', '/EFI/XEVYRON/XEVX64.EFI')], [open(os.path.join(OUT, 'loader.efi'), 'rb').read()] * 2) if boot['/EFI/BOOT/BOOTX64.EFI'] != open(os.path.join(OUT, 'loader.efi'), 'rb').read() else t.ok('the boot loader, under both names', boot['/EFI/BOOT/BOOTX64.EFI'] == boot['/EFI/XEVYRON/XEVX64.EFI'])
        t.ok('the kernel', boot['/XEVYRON/KERNEL.ELF'] == o.read(o.find('sys/boot/KERNEL.ELF'))); t.eq('its settings', boot['/XEVYRON/BOOT.CFG'].decode(), 'root=%s resolution=auto\n' % parts[1][1])
        t.eq('all system files, exactly as delivered', [p for p, d in want.items() if p not in have or have[p] != d], []); extra = {p: d for p, d in have.items() if p not in want}; home = {p for p in tree(o) if p.split('/')[0] in ('users', 'etc')} - {'users/user/Welcome.txt'}
        t.eq('and besides them only what belongs to the user', sorted(p for p in set(extra) - home - {'etc/wifi.networks'} if p.split('/')[0] != 'var'), sorted(['apps/extra', 'apps/extra/tool', 'bin/mytool', 'users/user/.config/xevyron.conf', 'users/user/Projects', 'users/user/Projects/empty', 'users/user/Projects/nothing', 'users/user/Projects/large', 'users/user/Projects/Brief an Zoë.txt'])); fs = novafs.NovaFS(novafs._Overlay(open(target, 'rb')), parts[1][2]); own = lambda p: (lambda i: (i.uid, i.gid, oct(i.mode & 0o7777)))(fs.find(p)); t.eq('owners and permissions too', [own(p) for p in ('users/user', 'users/user/Projects/large', 'bin/sudo', 'etc/shadow', 'bin/ls')], [(1000, 100, '0o700'), (1000, 100, '0o644'), (0, 0, '0o4755'), (0, 0, '0o600'), (0, 0, '0o755')]); t.eq('Wi-Fi networks, for the system only', (have.get('etc/wifi.networks'), own('etc/wifi.networks')), (b'Home 1 00ff\n', (0, 0, '0o600'))); fs.f.close(); t.eq('the files of the user are complete', (have['users/user/Projects/large'], have['users/user/Projects/nothing'], have['users/user/Projects/Brief an Zoë.txt'].decode(), have['bin/mytool'] == have['bin/echo']), (b'0123456789abcdef\n' * 400000, b'', 'Grüße aus der Sitzung\n', True))

        v = installed_vm(t, sata(1, target)); sh = v.sh; log = sh('dmesg'); t.ok('Xevyron OS starts from the drive', 'root filesystem on sata0p2' in log and 'live system' not in log and 'ramdisk' not in log, log[-900:]); t.eq('there is no icon for installing any more', v.texts(part='desktop'), ['Xevyron OS']); time.sleep(.5); t.eq('and no notice', v.texts(part='note'), [])
        t.ok('settings, files and the added program are there', 'theme=light' in sh('cat /home/.config/xevyron.conf') and sh('/bin/mytool works') == 'works\n' and sh('cat "/home/Projects/Brief an Zoë.txt"') == 'Grüße aus der Sitzung\n' and sh('wc -c /home/Projects/large').split()[0] == '6800000', sh('ls -l /home/Projects')); t.shot(v, 'installed-desktop')
        v.dock('Applications'); v.find('Calculator', part='panel'); t.ok('nor is it among the applications', 'Install to Disk' not in v.texts(part='panel'), v.texts(part='panel')); v.key('esc'); out = sh('sudo disks'); t.ok('the drive is in use', 'sata0  QEMU HARDDISK, 1.1 GB, SATA, in use' in out and 'Xevyron OS, 2 partitions' in out, out)
        sh('/apps/installer &'); t.ok('the program is not installed', 'not found' in sh('/apps/installer') or 'no such' in sh('/apps/installer').lower(), sh('/apps/installer')); sh('echo stays > /home/new; rm /home/Projects/large'); v.menu('Xevyron OS', 'Shut Down…'); d = v.texts(part='dialog'); t.ok('the usual question', d and not any('memory' in x for x in d), d); v.press('Shut Down', part='dialog'); t.ok('it switches off', v.wait_exit(20), v.log[-400:])
        t.ok('the volume is in order', 'users/user/new' in drive_tree(target)[2]); v = installed_vm(t, sata(1, target)); t.eq('what has been changed is still there after the restart', (v.sh('cat /home/new'), 'large' in v.sh('ls /home/Projects')), ('stays\n', False))

def variables(path):
    """What the firmware remembers: {name: data}"""
    d = open(path, 'rb').read(); o = struct.unpack_from('<H', d, 48)[0] + 28; out = {}
    while struct.unpack_from('<H', d, o)[0] == 0x55AA:
        n, size = struct.unpack_from('<II', d, o + 36); at = o + 60
        if d[o + 2] == 0x3F: out[d[at:at + n].decode('utf-16-le').rstrip('\0')] = d[at + n:at + n + size]
        o = (at + n + size + 3) & ~3
    return out
def systems(var):
    """The list of what the computer can start, in its order: [(number, name, description of the place)]"""
    out = []
    for k in struct.unpack('<%dH' % (len(var['BootOrder']) // 2), var['BootOrder']):
        e = var['Boot%04X' % k]; n = next(i for i in range(6, len(e), 2) if e[i:i + 2] == b'\0\0'); out.append((k, e[6:n].decode('utf-16-le'), e[n + 2:]))
    return out

@group(limit=110)
def install_nvme(t):
    """On a drive with sectors of 4096 bytes, without the files of the session. The firmware keeps its memory from one start to the next."""
    with images(t, 'nvme', 'sata', 'vars') as (big, small, keep):
        disks.sparse(big, 1300 * MB); shutil.copyfile(IMG, small); before = digest(small); plain = {p: d for p, d in tree(original()).items() if not p.startswith(('sys/boot', 'apps/installer'))}
        def remembers(args): p = next(x.split('file=')[1].split(',')[0] for x in args if 'uefi-vars' in x); os.path.exists(keep) and shutil.copyfile(keep, p); return p
        def install(**switches):
            args = live(sata(1, small), nvme(0, big, **BIG4K)); mem = remembers(args); v = t.desktop(args=args, limit=60); v.sh('echo mine > /home/mine'); installer(v); w = v.still('Install to Disk'); return v, mem
        def switch(v, label): x, y, w, h, _ = v.find(label); sw = v.find(':switch*', where=lambda r: abs(r[1] - y) < 40); v.click(sw[0] + sw[2] // 2, sw[1] + sw[3] // 2)
        v, mem = install(); t.ok('the installer shows the drives', shows(v, 'QEMU NVMe Ctrl', 'QEMU HARDDISK'), v.texts()); t.ok('a drive that is too small is not offered', shows(v, 'Too small, Xevyron OS needs 1 GB'), v.texts())
        switch(v, 'Copy my files and settings'); v.key('down'); v.key('ret'); t.ok('the arrow keys skip a drive that is too small', v.sees('To confirm, type ERASE here:') and shows(v, '“QEMU NVMe Ctrl”', 'Xevyron OS has found nothing on this drive.'), v.texts()); time.sleep(.2); v.type('ERASE'); v.press('Erase and Install')
        t.ok('installed', ends(v) == 'Xevyron OS is installed' and shows(v, 'What you have saved in this session was not copied'), v.texts()); v.send('shutdown\n'); t.ok('it switches off', v.wait_exit(15)); shutil.copyfile(mem, keep); v.close()
        parts, boot, have = drive_tree(big, 4096); t.eq('exactly the delivered system', ([p for p in plain if p not in have or have[p] != plain[p]], [p for p in have if p not in plain]), ([], [])); s = systems(variables(keep)); t.ok('it is the first on the list of systems', s[0][1] == 'Xevyron OS' and len(s) > 1 and [x[1] for x in s].count('Xevyron OS') == 1, s)
        t.eq('the entry names partition and file', s[0][2], struct.pack('<BBHIQQ16sBB', 4, 1, 42, 1, parts[0][2] // 4096, parts[0][3] // 4096, parts[0][1].bytes_le, 2, 2) + struct.pack('<BBH', 4, 4, 4 + 48) + '\\EFI\\XEVYRON\\XEVX64.EFI\0'.encode('utf-16-le') + b'\x7f\xff\4\0')
        args = vm.machine_args(1024) + words('-device virtio-tablet-pci') + sata(1, small, drive=',snapshot=on') + nvme(0, big, **BIG4K); mem = remembers(args); v = t.desktop(args=args, limit=60); log = v.sh('dmesg'); said = v.log.split(b'cmdline:')[0].decode(errors='replace')
        t.ok('the firmware starts it, although there is another system', re.search(r'starting Boot%04X "Xevyron OS" from HD\(1,GPT,%s' % (s[0][0], str(parts[0][1]).upper()), said) and 'root filesystem on nvme0p2' in log, said[-700:] + log[-400:]); t.ok('nothing of the session is on it', 'Welcome.txt' in v.sh('ls /home') and 'mine' not in v.sh('ls /home'), v.sh('ls /home')); v.sh('echo kept > /home/kept'); v.send('shutdown\n'); v.wait_exit(15); shutil.copyfile(mem, keep); v.close(); t.ok('what it writes is in order, too', drive_tree(big, 4096)[2]['users/user/kept'] == b'kept\n')
        v, mem = install(); t.ok('the new system is recognised', sum('Xevyron OS, 2 partitions' in x for x in v.texts()) == 1 and shows(v, 'QEMU NVMe Ctrl'), v.texts()); switch(v, 'Start Xevyron OS when the computer is switched on'); confirm(v, 'QEMU NVMe Ctrl'); t.ok('installed once more', ends(v) == 'Xevyron OS is installed' and shows(v, 'Xevyron OS is on its list of systems.', 'F12'), v.texts()); t.shot(v, 'installed-second'); v.send('shutdown\n'); v.wait_exit(15); shutil.copyfile(mem, keep); v.close()
        new = systems(variables(keep)); t.ok('its old entry is used again, now as the last one', [x[1] for x in new].count('Xevyron OS') == 1 and new[-1][1] == 'Xevyron OS' and new[-1][0] == s[0][0] and new[-1][2] != s[0][2], new); t.ok('the session has been copied this time', drive_tree(big, 4096)[2]['users/user/mine'] == b'mine\n'); t.eq('the other drive has not been changed', digest(small), before)

def faulty(node, path, iotype, sector=None):
    """A drive that reports an error whenever it is read or written, everywhere or at one place."""
    rule = {'event': 'none', 'iotype': iotype, 'errno': 5, 'once': False}
    if sector is not None: rule['sector'] = sector
    return ['-blockdev', json.dumps({'driver': 'raw', 'node-name': node, 'file': {'driver': 'blkdebug', 'image': {'driver': 'file', 'filename': path}, 'inject-error': [rule]}})]
@group(limit=110)
def install_faults(t):
    """Drives that do not do what they are told. Whatever happens, the program says so, and says what has become of the drive."""
    root = (1 + 260) * MB // 512
    with images(t, 'locked', 'broken', 'unreadable', 'good') as (locked, broken, unreadable, good):
        for p in (locked, broken, unreadable): disks.windows(p, 1100 * MB)
        disks.sparse(good, 1100 * MB); before = digest(locked)
        dev = lambda i, node, model: ['-device', 'ide-hd,drive=%s,bus=ide.%d,model=%s' % (node, i, model)]
        v = t.desktop(args=live(faulty('b1', locked, 'write') + dev(1, 'b1', 'LOCKED'), faulty('b2', broken, 'write', root + 8000) + dev(2, 'b2', 'BROKEN'), faulty('b3', unreadable, 'read', root + 7000) + dev(3, 'b3', 'UNREADABLE'),
            ['-blockdev', json.dumps({'driver': 'null-co', 'node-name': 'b4', 'size': 1100 * MB, 'read-zeroes': True})] + dev(4, 'b4', 'FORGETFUL'), sata(5, good, 'GOOD'))); installer(v); t.ok('four fit into the window', shows(v, 'LOCKED', 'BROKEN', 'UNREADABLE', 'FORGETFUL') and not shows(v, 'GOOD'), v.texts())
        def scroll(): x, y, w, h, _ = v.find('UNREADABLE'); v.move(x, y); v.wheel(False, 6); return v.sees('GOOD')
        t.shot(v, 'five-drives'); t.ok('the fifth is reached with the wheel', scroll(), v.texts()); v.wheel(True, 9); v.sees('LOCKED')
        def fails(drive, *texts):
            confirm(v, drive); r = ends(v); t.ok('%s: %s' % (drive, texts[0]), r == 'Xevyron OS was not installed' and all(any(x in ' '.join(v.texts()) for x in [y]) for y in texts), v.texts()); t.shot(v, 'fault-' + drive.lower()); v.press('Choose a Drive…'); v.unseen('Looking for drives…')
        fails('LOCKED', 'The drive reports an error when it is written to.', '“LOCKED” could not be erased. What was on it may be damaged.'); t.ok('nothing at all has been changed on it', digest(locked) == before and shows(v, 'Windows, 4 partitions'), v.texts())
        fails('BROKEN', 'The drive reports an error when it is written to.', '“BROKEN” has already been erased.'); fails('UNREADABLE', 'The drive reports an error when it is read.', 'has already been erased'); fails('FORGETFUL', 'The drive does not return what was written to it.', 'has already been erased')
        for p in (broken, unreadable):
            with open(p, 'rb') as f: a = f.read(MB); f.seek(-MB, 2); b = f.read(MB)
            t.ok('no half finished system is left on %s' % os.path.basename(p).split('-')[2], not any(a) and not any(b))
        # files that are changed all the time, then once, while they are being copied
        v.sh("echo '#include <xev.h>' > /tmp/grow.c; echo 'int main(void) { int fd = open(\"/home/growing\", O_WRONLY | O_CREAT); for (;;) { write(fd, \"x\", 1); sleep_ms(5); } }' >> /tmp/grow.c; xcc /tmp/grow.c -o /tmp/grow"); v.sh('/tmp/grow &'); pid = re.search(r'^\s*(\d+).* grow$', v.sh('ps'), re.M)[1]; scroll(); confirm(v, 'GOOD'); r = ends(v); v.sh('kill ' + pid); t.ok('files that are being changed all the time', r == 'Xevyron OS was not installed' and shows(v, 'Your files are being changed all the time.', 'has already been erased'), v.texts()); v.press('Choose a Drive…'); v.unseen('Looking for drives…')
        v.sh('rm /home/growing; yes 0123456789 | head -n 3000000 > /home/a; echo one > /home/z'); v.qmp('block_set_io_throttle', device='s5', bps=0, bps_rd=0, bps_wr=15000000, iops=0, iops_rd=0, iops_wr=0); scroll(); confirm(v, 'GOOD'); v.find('Installing Xevyron OS'); wait(lambda: 'may be written to' in v.sh('dmesg | tail -n 3'), 5); time.sleep(.5); v.sh('echo two >> /home/z')
        t.ok('a file that is changed once', ends(v) == 'Xevyron OS is installed', v.texts()); v.press('Later'); t.ok('Later closes the window', v.gone('Install to Disk')); v.send('shutdown\n'); v.wait_exit(15); have = drive_tree(good)[2]; t.eq('is copied as it is in the end', (have['users/user/z'], len(have['users/user/a'])), (b'one\ntwo\n', 33000000))

@group(limit=90)
def live_reset(t):
    """Everything that happens in a session is gone after a restart, and the stick is the same as before. It could be written to here."""
    with images(t, 'stick', 'disk') as (stick, disk):
        shutil.copyfile(live_iso(), stick); os.truncate(stick, 200 * MB); disks.windows(disk, 1100 * MB); before = digest(stick), digest(disk); args = live(sata(1, disk), iso=stick, how='stick', machine=BARE, more='-device usb-tablet,bus=usb.0 -device usb-kbd,bus=usb.0'); args = [x.replace(',readonly=on,format=raw,file=' + stick, ',format=raw,file=' + stick) for x in args]; assert not any('readonly' in x and stick in x for x in args)
        v = t.desktop(args=args, reboot=True, limit=80); sh = v.sh; names = lambda: sh('find /'); conf = sh('cat /etc/xevyron.conf'); time.sleep(1); first = names(); t.ok('the image can be read and not written', 'original unchanged' in sh('sudo utest original'), sh('sudo utest original'))
        sh('sudo cp /bin/echo /bin/added; sudo mkdir /apps/new; sudo cp /bin/ls /apps/new/program; echo hello > /home/mine; rm /home/Welcome.txt; echo broken | sudo tee /bin/ls; sudo rm /apps/snake; echo x | sudo tee /sys/apps.list; yes 0123456789abcdef | head -n 2000000 > /home/big'); v.sh('settings appearance &'); v.window('System Settings'); v.press('Light'); wait(lambda: 'theme=light' in sh('cat /home/.config/xevyron.conf')); v.key('ctrl-w')
        t.ok('the session works with what it has changed', sh('/bin/added yes') == 'yes\n' and 'Welcome' not in sh('/apps/new/program /home') and 'theme=light' in sh('cat /home/.config/xevyron.conf')); t.ok('the image has not changed', 'original unchanged' in sh('sudo utest original'), sh('sudo utest original')); sh('disks; sync')
        v.menu('Xevyron OS', 'Restart…'); d = ' '.join(v.texts(part='dialog')); t.ok('the question before a restart says what is lost', 'Every file and program you have added is lost, unless you install Xevyron OS on a drive first.' in d, d); n = len(v.log); v.press('Restart', part='dialog'); v.pos = n; v.ready = False
        v.expect(r'desktop: (\d+)x(\d+), ready', 40); t.ok('it starts again', True); v.pos = n; v.shell_ready(); time.sleep(1); again = names(); t.eq('exactly the files from before', (sorted(set(first.split('\n')) ^ set(again.split('\n'))), sh('cat /etc/xevyron.conf')), ([], conf)); t.ok('also in their contents', 'original unchanged' in sh('sudo utest original') and 'Welcome' in sh('ls /home') and 'recent' not in sh('cat /etc/xevyron.conf'), sh('ls /home'))
        v.send('shutdown\n'); v.wait_exit(15); t.eq('stick and disk are exactly as before', (digest(stick), digest(disk)), before)

@group()
def live_damaged(t):
    """The medium has errors."""
    d = bytearray(open(live_iso(), 'rb').read()); at = d.index(original().rb(0)); fs = original(); font = fs.find('sys/fonts/' + next(n for n, _, _ in fs.entries(fs.find('sys/fonts')))); d[at + font.ptr[9] * 4096 + 77] ^= 16
    with images(t, 'a', 'b', 'target') as (a, b, target):
        disks.sparse(target, 1100 * MB); f = open(a, 'wb'); f.write(d); f.close(); d[at:at + 4096] = bytes(4096); f = open(b, 'wb'); f.write(d); f.close()
        def one_bit():
            v = t.desktop(args=live(sata(1, target), iso=a)); t.ok('a single wrong bit is noticed', 'the image of the live system is damaged' in v.sh('dmesg')); t.ok('and reported', v.sees('This copy of Xevyron OS is damaged', part='note', timeout=9), v.texts(part='note')); t.shot(v, 'damaged')
            v.press('Install to Disk', part='desktop', dy=-30, n=2) if wait(lambda: not v.texts(part='note'), 9) else None; v.still('Install to Disk'); t.ok('it is not installed like that', v.sees('This copy of Xevyron OS is damaged') and shows(v, 'It is not installed like this.') and 'Continue…' not in v.texts(), v.texts()); v.press('Close'); t.ok('Close', v.gone('Install to Disk')); t.ok('drives have not even been looked for', 'a program asks' not in v.sh('dmesg'))
        def useless():
            v = t.vm(args=live(iso=b)); v.expect('KERNEL PANIC', 30); v.drain(.6); t.ok('an image that is no volume is explained on the screen', b'the copy of Xevyron OS on this USB stick or disc cannot be used. Write XevyronOS.iso to it again' in v.log and sum(picture(t.shot(v, 'useless')).convert('L').histogram()[128:]) > 1500); v.log = v.log.replace(b'KERNEL PANIC', b'(as expected)')
        all_at_once(one_bit, useless)

@group()
def install_source(t):
    """Started from a drive inside the computer: that one cannot be chosen. All others can, even if they look alike."""
    with images(t, 'other', 'stick', 'twin') as (other, medium, twin):
        disks.sparse(other, 1100 * MB); v = t.desktop(args=vm.machine_args(1024) + words('-device virtio-tablet-pci') + ['-drive', 'if=none,id=boot,format=raw,snapshot=on,file=' + live_iso(), '-device', 'nvme,drive=boot,serial=B,bootindex=0'] + sata(1, other)); installer(v)
        t.ok('nobody writes to a drive by accident', 'PASS' in v.sh('utest', 60), v.sh('dmesg')[-500:]); t.ok('the drive it was started from is known', 'nvme0  QEMU NVMe Ctrl, ' in v.sh('sudo disks') and 'this system was started from it' in v.sh('sudo disks'), v.sh('sudo disks')); t.ok('and cannot be chosen', shows(v, 'Xevyron OS was started from this drive'), v.texts()); v.press('QEMU NVMe Ctrl'); v.press('Continue…'); time.sleep(.3); t.ok('not even with a click', shows(v, 'Which drive?'), v.texts())
        confirm(v, 'QEMU HARDDISK'); t.ok('another one can', ends(v) == 'Xevyron OS is installed', v.texts()); v.send('shutdown\n'); v.wait_exit(15); drive_tree(other); t.ok('and is in order', True); v.close()
        from_here = lambda v: [d for d, l in blocks(v.sh('sudo disks')).items() if 'this system was started from it' in l[0]]; boot = lambda path, *a: ['-drive', 'if=none,id=boot,format=raw,snapshot=on,file=' + path, '-device', ','.join(a) + ',drive=boot,bootindex=0']; copied(medium)
        disks.old(twin, 1100 * MB, [(0x0C, 2048, 100 * 2048, b'')]); f = open(twin, 'r+b'); f.seek(440); f.write(bytes(4)); f.close() # its number is 0 as well, and there is nothing that tells them apart but the size of the partition
        v = t.desktop(args=vm.machine_args(1024) + words('-device virtio-tablet-pci') + boot(medium, 'ide-hd', 'bus=ide.0') + sata(1, other) + sata(2, twin)); t.eq('a drive without a number of its own is recognised, and no other is taken for it', from_here(v), ['sata0']); v.close()
        shutil.copyfile(live_iso(), twin)
        v = t.desktop(args=live(sata(1, other), sata(2, twin), how='stick')); t.eq('after a start from a stick only the stick is taken for it, not a drive with an exact copy', wait(lambda: from_here(v)), ['usb0']); v.close()
        v = t.desktop(args=live(sata(1, other), iso=medium, how='stick')); t.eq('a stick the files were copied to is recognised as well', wait(lambda: from_here(v)), ['usb0']); at = v.sh('mount usb0').strip(); t.ok('nobody can change it, and it is not offered', at.startswith('/volumes/') and 'read-only' in v.sh('echo x > "%s/x"' % at) and v.texts(part='desktop') == ['Xevyron OS', 'Install to Disk'], (at, v.sh('mount'), v.texts(part='desktop')))

@group(limit=110)
def install_files(t):
    """Files of every size and many of them, in deep folders and with long names, from the medium and from the session."""
    rnd = random.Random(11); B = 4096; more = {}; name = lambda n: ''.join(rnd.choice('abcdefghijklmnopqrstuvwxyz ÄÖü€') for _ in range(n)).strip() or 'x'
    for n in (0, 1, B - 1, B, B + 1, 12 * B, 12 * B + 1, (12 + 1024) * B - 1, (12 + 1024) * B, (12 + 1024) * B + 1, (12 + 2048) * B, (12 + 2048) * B + 1, 9_000_001): more['users/user/sizes/%d' % n] = rnd.randbytes(n)
    for k in range(700): more['users/user/many/%d/%s %d' % (k % 7, name(12), k)] = rnd.randbytes(rnd.randrange(300))
    more['users/user/' + '/'.join('d%d' % i for i in range(30)) + '/deepest'] = b'down here'; long = ('ä' * 119 + 'end')[:200]; more['users/user/' + long] = b'long name'; more['etc/own.conf'] = b'a=b\n'; more['bin/extra'] = rnd.randbytes(70000); more['users/user/zero'] = bytes(300000)
    root = os.path.join(TMP, 'root-%d' % os.getpid()); shutil.copytree(os.path.join(OUT, 'root'), root)
    try:
        for p, d in more.items(): q = os.path.join(root, p); os.makedirs(os.path.dirname(q), exist_ok=True); open(q, 'wb').write(d)
        with images(t, 'iso', 'a', 'b') as (iso, a, b):
            mkiso.build(iso, OUT + '/loader.efi', OUT + '/kernel.elf', root, {'keymap': 'us', 'timezone': '0', 'theme': 'dark', 'timesync': 'off', 'autologin': 'user', 'sudo': 'nopassword'}); disks.sparse(a, 1100 * MB); disks.sparse(b, 1100 * MB)
            def run(keep, drive):
                v = t.desktop(args=live(sata(1, drive), iso=iso), limit=100); v.sh('echo in this session > /home/new'); installer(v)
                if not keep: x, y, w, h, _ = v.find(':switch*', nth=0); v.click(x + w // 2, y + h // 2)
                confirm(v, 'QEMU HARDDISK'); t.ok('installed (%s)' % ('session' if keep else 'medium'), ends(v) == 'Xevyron OS is installed', v.texts()); v.send('shutdown\n'); v.wait_exit(15); have = drive_tree(drive)[2]
                t.eq('every file has arrived (%s)' % ('session' if keep else 'medium'), [p for p, d in more.items() if have.get(p) != d], []); t.eq('the new one only from the session', have.get('users/user/new'), b'in this session\n' if keep else None)
                v = installed_vm(t, sata(1, drive), limit=60); t.ok('Xevyron OS can read and write all of it', len(v.sh('find /home/many').split('\n')) > 700 and v.sh('cat /home/%sdeepest' % ''.join('d%d/' % i for i in range(30))) == 'down here' and not v.sh('cp /home/sizes/9000001 /home/copy; echo more >> /home/copy; rm -r /home/many; sync'), v.sh('ls /home')); v.send('shutdown\n'); v.wait_exit(15)
                have = drive_tree(drive)[2]; t.ok('and what it has written is in order', have['users/user/copy'] == more['users/user/sizes/9000001'] + b'more\n' and 'users/user/many' not in have)
            all_at_once(lambda: run(True, a), lambda: run(False, b))
    finally: shutil.rmtree(root, ignore_errors=True)

@group(limit=100)
def hidden_bus(t):
    """Drives that the computer hides from the PCI bus, as Intel's VMD controller does. QEMU has no such controller; a bus that nobody else has set up takes its place."""
    bus = words('-device pxb-pcie,id=pxb,bus_nr=224,bus=pcie.0,addr=0x10 -device pcie-root-port,id=rp0,bus=pxb,addr=1,chassis=1 -device pcie-root-port,id=rp1,bus=pxb,addr=2,chassis=2 -device x3130-upstream,id=up,bus=rp1 -device xio3130-downstream,id=dn0,bus=up,chassis=3,slot=0 -device xio3130-downstream,id=dn1,bus=up,chassis=4,slot=1 -device pcie-root-port,id=rp2,bus=pxb,addr=3,chassis=5 -device ich9-ahci,id=ah,bus=rp2')
    with images(t, 'sata', 'nvme') as (a, b):
        disks.windows(a, 1200 * MB); disks.sparse(b, 1200 * MB); before = digest(a); hide = 'hidden=EE000000,E0,D0000000'
        more = ['-drive', 'if=none,id=h0,format=raw,cache=unsafe,file=' + a, '-device', 'ide-hd,drive=h0,bus=ah.2,model=HIDDEN SATA', '-drive', 'if=none,id=h1,format=raw,cache=unsafe,file=' + b, '-device', 'nvme,drive=h1,serial=H1,bus=dn1']
        v = t.desktop(args=live(bus, more), cmdline=hide, limit=60); pci = v.sh('lspci'); t.ok('at first there is no trace of them', '010802' not in pci and pci.count('010601') == 1, pci); v.sh('echo hello > /home/hello'); installer(v); log = v.sh('dmesg'); t.ok('the drives behind it are found, one of them at the end of a switch', shows(v, 'HIDDEN SATA', 'QEMU NVMe Ctrl', 'Windows, 4 partitions'), log[-1200:])
        t.ok('without interrupts', 'vmd: a hidden bus for testing, buses e0 to e7' in log and re.search(r'e5:00\.0 1b36:0010', log), log[-1200:]); confirm(v, 'QEMU NVMe Ctrl'); t.ok('installed', ends(v) == 'Xevyron OS is installed', v.texts()); v.send('shutdown\n'); t.ok('it switches off', v.wait_exit(20), v.log[-300:]); t.ok('the volumes are in order', drive_tree(b)[2]['users/user/hello'] == b'hello\n'); t.eq('the other drive is untouched', digest(a), before)
        v = installed_vm(t, bus, more, cmdline=hide, limit=60); sh = v.sh; t.ok('Xevyron OS starts from there', 'root filesystem on nvme0p2' in sh('dmesg') and sh('cat /home/hello') == 'hello\n', sh('dmesg')[-900:]); t0 = time.time(); sh('yes 0123456789abcdef | head -n 2000000 > /home/big; sync', 40); t.ok('34 MB are written in %.1f s' % (time.time() - t0), sh('wc -c /home/big').split()[0] == '34000000')
        v.send('shutdown\n'); t.ok('and it ends properly', v.wait_exit(20), v.log[-300:]); t.ok('what has been written is in order', len(drive_tree(b)[2]['users/user/big']) == 34000000)

@group()
def drive_test(t):
    """The key D: every step of the drivers for disks is announced, and nothing is written."""
    bus = words('-device pxb-pcie,id=pxb,bus_nr=224,bus=pcie.0,addr=0x10 -device pcie-root-port,id=rp0,bus=pxb,addr=1,chassis=1 -device pcie-root-port,id=rp1,bus=pxb,addr=2,chassis=2 -device ich9-ahci,id=ah,bus=rp1')
    with images(t, 'sata', 'nvme') as (a, b):
        disks.windows(a, 1200 * MB); disks.sparse(b, 1200 * MB); before = digest(a), digest(b)
        more = ['-drive', 'if=none,id=h0,format=raw,cache=unsafe,file=' + a, '-device', 'ide-hd,drive=h0,bus=ah.2,model=HIDDEN SATA', '-drive', 'if=none,id=h1,format=raw,cache=unsafe,file=' + b, '-device', 'nvme,drive=h1,serial=H1,bus=rp0']
        v = t.vm(args=live(bus, more, words('-device usb-kbd,bus=usb.0')), cmdline='hidden=EE000000,E0,D0000000'); end = time.time() + 20
        while b'cmdline:' not in v.log and time.time() < end: v.key('d', hold=.01); v.drain(.01)
        v.expect('DRIVE TEST: finished', 40); log = v.log.decode(errors='replace'); t.ok('the key D', re.search(r'cmdline: .*drivetest', log), log[:900]); t.shot(v, 'drive-test')
        steps = ['is there a device 1f', 'is switched off', 'and woken up', 'lies bus e1 now', 'length of packets', 'gets address d0', 'the bridge e0:', 'ahci: its registers', 'ahci: port 2, waiting', 'HIDDEN SATA', 'sata0: its partitions', 'nvme: it is started', 'QEMU NVMe Ctrl', 'nvme0: its partitions']
        t.eq('every step is announced', [s for s in steps if s not in log], []); t.ok('no program was started', 'init:' not in log and 'desktop:' not in log, log[-600:]); v.close(); t.eq('nothing was written', (digest(a), digest(b)), before)

@group(limit=80)
def installer_window(t):
    """There is one installer, wherever it is opened from, and it fits on a small screen."""
    with images(t, 'small') as (img,):
        disks.windows(img, 1200 * MB); v = t.desktop(args=live(sata(1, img, 'TARGET'), iso=live_iso('resolution=800x600 live'))); t.eq('a small screen', v.size, (800, 600)); installer(v); all_ = lambda: [x['state'] for x in v.windows() if x['title'] == 'Install to Disk']; front = lambda: wait(lambda: all_() == [['focused']])
        inside = lambda: [r for r in v.read() if r[0] < 0 or r[1] < 0 or r[0] + r[2] > 800 or r[1] + r[3] > 600]; t.eq('all of it is on the screen', inside(), []); v.press('TARGET')
        v.sh('settings storage &'); v.still('System Settings'); t.ok('System Settings offers it', v.sees('Install Xevyron OS on a drive'), v.texts()); t.shot(v, 'settings-storage-live'); v.press('Install…'); t.ok('and brings the open window to the front', front(), v.windows()); t.ok('where nothing has changed', shows(v, 'Which drive?', 'TARGET'), v.texts())
        v.menu('Window', 'Minimise'); t.ok('minimised', wait(lambda: all_() and 'focused' not in all_()[0]), v.windows()); v.still('System Settings'); v.key('alt-f4'); v.gone('System Settings'); v.press('Install to Disk', part='desktop', dy=-30, n=2); t.ok('the icon brings it back', front(), v.windows()); v.press('Continue…'); v.find('To confirm, type ERASE here:'); t.eq('the warning is on the screen', inside(), []); t.shot(v, 'installer-small')
        v.press('Go Back'); t.ok('there is a way back', v.sees('Which drive?')); confirm(v, 'TARGET'); v.sh('/apps/installer'); t.ok('while it works there is no second one either', len(all_()) == 1, v.windows()); t.ok('Xevyron OS is installed', ends(v) == 'Xevyron OS is installed', v.texts()); t.eq('the end is on the screen', inside(), []); v.press('Later'); t.ok('Later', v.gone('Install to Disk')); v.send('shutdown\n'); v.wait_exit(15); drive_tree(img); t.ok('the drive is in order', True)

@group(limit=60)
def no_drives(t):
    """Nothing to install on, and a program that asks for what it must not have."""
    v = t.desktop(args=live(machine=BARE, usb='nec-usb-xhci', more='-device usb-kbd,bus=usb.0 -device usb-tablet,bus=usb.0')); installer(v); t.ok('no drive', shows(v, 'No drive was found.', 'Xevyron OS can use SATA and NVMe drives. USB drives are not supported.'), v.texts()); v.press('Continue…'); v.key('down'); v.key('ret'); time.sleep(.3); t.ok('there is no way on', shows(v, 'Which drive?'), v.texts()); t.shot(v, 'no-drives'); v.press('Cancel'); t.ok('Cancel', v.gone('Install to Disk'))
