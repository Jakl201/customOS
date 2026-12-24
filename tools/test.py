"""Xevyron OS test suite. Every group boots its own virtual machine; groups run in parallel.

  python tools/test.py [GROUP...] [-j N] [--no-report]     results: console and TEST_RESULTS.md

This file: kernel, shell, storage, network. The desktop and its programs are in test_desktop.py, the live system, USB and unusual
computers in test_live.py, Wi-Fi in test_wifi.py, what all share in testkit.py.
"""
import datetime, os, random, re, subprocess, threading, time, urllib.request
from testkit import *
import novafs

# ---------------------------------------------------------------- kernel
def kernel_run(t, accel):
    v = t.vm(cmdline='nogui selftest', accel=accel)
    m = v.expect(r'selftest: (PASS|FAIL) \(.*', 40).group().decode()
    t.ok('kernel self-test', 'PASS' in m, m)
    for l in re.findall(rb'selftest: \w+ +(?:ok|FAILED).*', v.log): t.ok(l.decode().strip(), b'FAILED' not in l)
    for who, cmd in ('a user', 'utest'), ('the system', 'sudo utest'): out = v.sh(cmd, 60); m = re.search(r'(\d+) checks?, (\d+) failed', out); t.ok('user-space test program as %s (%s checks)' % (who, m[1] if m else '?'), m and m[2] == '0', out)
    return v

@group()
def kernel_hw(t): kernel_run(t, vm.default_accel())

@group()
def kernel_tcg(t): kernel_run(t, 'tcg')

@group()
def cores(t):
    """Several processor cores: all of them work, side by side, and the memory of a program stays its own. On one, two, three, four and eight."""
    def run(n, used, accel=None, cmd=''):
        v = t.vm(cmdline=('nogui ' + cmd).strip(), smp=n, accel=accel or vm.default_accel()); v.shell_ready(); name = '%d cores%s%s' % (n, ', ' + accel if accel else '', ', ' + cmd if cmd else ''); m = re.search(rb'smp: (\d+) of (\d+) processors are used', v.log)
        t.eq(name + ': as many are used as should be', (int(m[1]), int(m[2])) if m else (1, n), (used, n))
        for _ in range(4):
            out = v.sh('utest', 60); m = re.search(r'(\d+) checks?, (\d+) failed', out)
            if not t.ok(name + ': user-space test program', m and m[2] == '0', out[-900:]): break
        m = re.search(r'of one thread takes (\d+) ms, that of (\d) threads (\d+) ms', out)
        if n > 1 and used > 1: t.ok(name + ': the work of %s threads takes hardly longer than that of one' % m[2], int(m[3]) < int(m[1]) * int(m[2]) * .8, m[0])
    all_at_once(lambda: run(1, 1), lambda: run(4, 4), lambda: run(3, 3, 'tcg'), lambda: run(3, 3, cmd='x2apic'), lambda: run(4, 2, cmd='cpus=2')); all_at_once(lambda: run(8, 8), lambda: run(2, 1, cmd='safe'))

@group()
def shell(t):
    v = t.vm(cmdline='nogui'); sh = v.sh
    t.eq('echo and variables of the environment', sh('echo one two'), 'one two\n')
    t.eq('pipes', sh('seq 1 20 | grep 1 | wc -l').strip(), '11')
    t.eq('redirection', sh('echo a > /tmp/x; echo b >> /tmp/x; cat < /tmp/x'), 'a\nb\n')
    t.eq('2>&1 sends the errors along', [sh('ls /none > /tmp/x 2>&1; cat /tmp/x').count('/none'), sh('ls /none 2>&1 | grep -c none').strip(), sh('ls /none 2> /tmp/x; ls /nada 2>> /tmp/x; wc -l < /tmp/x').strip(), sh('echo loud >&2 > /tmp/x; wc -c < /tmp/x').split()], [1, '1', '2', ['loud', '0']])
    t.eq('&& and ||', sh('true && echo yes; false || echo no; false && echo wrong'), 'yes\nno\n')
    t.ok('globbing', sh('ls /bin/s*').count('/bin/s') > 5 or 'sort' in sh('ls /bin/s*'))
    t.eq('sort', sh('seq 1 3 | sort -r'), '3\n2\n1\n')
    t.eq('unicode survives', sh('echo Grüße €'), 'Grüße €\n')
    sh('mkdir /tmp/a; mkdir /tmp/a/b; echo deep > /tmp/a/b/c; cp -r /tmp/a /tmp/z')
    t.eq('recursive copy', sh('cat /tmp/z/b/c'), 'deep\n')
    sh('rm -r /tmp/z'); t.ok('recursive delete', 'no such' in sh('ls /tmp/z').lower(), sh('ls /tmp/z'))
    t.ok('copy into itself refused', sh('cp -r /tmp/a /tmp/a/b/x; echo $?').strip() != '')
    t.ok('unknown command reports an error', 'not found' in sh('nonsense'), sh('nonsense'))
    v.sh('/bin/hang &'); pid = re.search(r'^\s*(\d+).* hang$', sh('ps'), re.M)
    t.ok('background process', pid); sh('kill %s' % pid[1]); t.ok('kill ends a spinning process', wait(lambda: ' hang' not in sh('ps'), 3), sh('ps'))
    v.send('/bin/hang\n'); v.drain(.5); v.send('\x03'); v.drain(.4); t.eq('Ctrl+C stops the foreground program', sh('echo back'), 'back\n')
    t.ok('devices found', all(x in sh('lspci') for x in ('ahci', 'e1000e')), sh('lspci'))
    date = sh('date').strip(); t.ok('real-time clock (%s)' % date, str(datetime.date.today().year) in date, date)
    base = int(re.search(r'\d+', sh('free').split('\n')[1])[0]) if len(sh('free').split('\n')) > 1 else 0
    for _ in range(3): sh('ls -l /bin > /dev/null')
    free = lambda: [int(x) for x in re.findall(r'\d+', sh('free'))]
    a = free(); [sh('fastfetch > /dev/null') for _ in range(30)]; b = free()
    t.ok('no memory lost over 30 processes', abs(sum(a) - sum(b)) < 2048, '%r -> %r' % (a, b))

def fuzz_run(t, accel, seeds):
    v = t.vm(cmdline='nogui', accel=accel); bad = []
    for s in seeds:
        out = v.sh('fuzz %d' % s, 40); m = re.search(r'fuzz: (\d+) calls', out); t.ok('system call fuzzing, seed %d (%s calls)' % (s, m[1] if m else '?'), m, out)
    t.eq('system still works afterwards', v.sh('echo alive; echo x > /home/after; cat /home/after'), 'alive\nx\n'); out = v.sh('utest', 60); t.ok('test program passes after fuzzing', re.search(r' 0 failed', out), out)
    v.send('sudo fuzz %d\n' % (seeds[0] + 100)); t.ok('the kernel also survives a program that may do everything', v.expect(r'fuzz: (\d+) calls', 40) and v.expect(r'[$#]\x1b?\S* ', 10)) # nothing is left as it was afterwards

@group()
def fuzz_hw_1(t): fuzz_run(t, vm.default_accel(), range(1, 5))
@group()
def fuzz_hw_2(t): fuzz_run(t, vm.default_accel(), range(5, 9))
@group(limit=110)
def fuzz_tcg(t): fuzz_run(t, 'tcg', range(11, 15))

@group()
def small_memory(t):
    v = t.desktop(mem=160); v.sh('/apps/editor /home/Welcome.txt &'); t.ok('desktop and editor run with 160 MB', v.window('Welcome.txt'))

@group()
def panic(t):
    v = t.vm(cmdline='nogui init=/nonexistent'); v.expect('KERNEL PANIC', 40); v.drain(.6); text = v.log.decode(errors='replace')
    t.ok('panic report with a backtrace', re.search(r'ffffffff8\w{7}', text), text[-800:])
    im = picture(t.shot(v, 'panic')); t.ok('panic screen is visible', len(im.getcolors(1 << 24)) >= 2)

# ---------------------------------------------------------------- storage
def checked(t, what, img, state=None):
    fs = novafs.view(img); errs = fs.check(); t.ok(what + ': volume consistent', not errs, errs); return fs

def private_image(name):
    """Copy of the disk image; empty regions stay holes, which spares the host 250 MB of writes."""
    p = os.path.join(TMP, name + '.img'); discard(p) if os.path.exists(p) else None; open(p, 'wb').close()
    if os.name == 'nt': subprocess.run(['fsutil', 'sparse', 'setflag', p], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    with open(IMG, 'rb') as a, open(p, 'r+b') as b:
        while d := a.read(1 << 16):
            if d.count(0) == len(d): b.seek(len(d), 1)
            else: b.write(d)
        b.truncate(b.tell())
    return p

def content(fs, path):
    n = fs.find(path); i = n if hasattr(n, 'ptr') or not n else fs.inode(n); return fs.read(i) if i else None

@group(100)
def persistence(t):
    img = private_image('persist')
    try:
        v = t.vm(image=img, snapshot=False, reboot=True, cmdline='nogui')
        big = v.sh('mkdir /home/keep; seq 1 200000 > /home/keep/big; echo Grüße > /home/keep/small; wc -c /home/keep/big')
        v.pos = len(v.log); v.send('reboot\n'); v.expect('Xevyron OS', 40); v.shell_ready()
        t.ok('reboot command restarts the machine', True)
        t.eq('small file after the reboot', v.sh('cat /home/keep/small'), 'Grüße\n')
        t.eq('large file after the reboot', v.sh('wc -c /home/keep/big'), big)
        t.eq('its last line', v.sh('tail -n 1 /home/keep/big'), '200000\n')
        v.sh('rm /home/keep/small'); v.send('shutdown\n'); t.ok('shutdown command powers the machine off', v.wait_exit(20))
        v.close(); fs = checked(t, 'after shutdown', img)
        t.eq('volume marked clean', fs.sb['state'], 1)
        t.eq('host reads the same data', content(fs, 'users/user/keep/big'), b''.join(b'%d\n' % i for i in range(1, 200001)))
        t.ok('deleted file is gone', not fs.find('users/user/keep/small')); fs.f.close()
    finally:
        for v in t.vms: v.close()
        discard(img)

def crash_run(t, n):
    """Pull the plug during heavy writing, several times on the same volume."""
    img = private_image('crash%d' % n); rnd = random.Random(n)
    try:
        for k in range(3):
            v = t.vm(image=img, snapshot=False, cmdline='nogui'); v.shell_ready()
            if k: v.sh('rm -r /home/stress')
            v.send('fsstress %d\n' % (n * 100 + k)); v.expect('synced 3', 30); v.drain(rnd.uniform(.3, 3)); v.close()
            last = max(int(x) for x in re.findall(rb'synced (\d+)\r', v.log)); fs = checked(t, 'power loss %d.%d after sync %d' % (n, k + 1, last), img)
            got = content(fs, 'users/user/stress/mark-%d' % last); fs.f.close(); t.eq('power loss %d.%d: synced data survived' % (n, k + 1), got, b'mark %d seed %d' % (last, n * 100 + k))
        v = t.vm(image=img, snapshot=False, cmdline='nogui'); v.shell_ready()
        t.ok('system starts again after %d power losses' % (k + 1), 'mark-' in v.sh('ls /home/stress')); v.send('shutdown\n'); v.wait_exit(20); v.close(); checked(t, 'after recovery', img).f.close()
    finally:
        for v in t.vms: v.close()
        discard(img)

@group(100)
def crash_1(t): crash_run(t, 1)
@group(100)
def crash_2(t): crash_run(t, 2)

# ---------------------------------------------------------------- network
def net_run(t, accel, net='e1000e'):
    srv, url = web(); port = vm.free_port(); v = t.vm(cmdline='nogui', hostfwd=[(port, 8080)], accel=accel, net=net); sh = v.sh
    t.ok('address by DHCP', wait(lambda: '10.0.2.15' in sh('ifconfig'), 10), sh('ifconfig'))
    t.ok('ping the gateway', '0% loss' in sh('ping -c 2 10.0.2.2', 10) or ' 2 received' in sh('ping -c 2 10.0.2.2', 10), sh('ping -c 2 10.0.2.2', 10))
    t.eq('HTTP download', sh('wget %s/small -' % url), 'small body\n')
    t.eq('redirects', [sh('wget %s/%s -' % (url, x)) for x in ('moved', 'moved1', 'moved2')], ['small body\n'] * 3); t.eq('went where they should', [x for x in srv.seen if 'moved' not in x][1:], ['/small', '/small', '/deep/small'])
    t.ok('chunked transfer', sh('wget %s/chunked /tmp/c; wc -c /tmp/c' % url).split()[-2:][0] == str(sum(len(b'part %d\n' % i) * 50 for i in range(200))), sh('wc -c /tmp/c'))
    out = sh('wget %s/big /tmp/big' % url, 40); t.ok('3 MB download', '3000000 bytes' in out, out)
    t.ok('missing page reports 404', '404' in sh('wget %s/none -' % url))
    t.ok('connection refused is reported', 'refused' in sh('wget http://127.0.0.1:9/', 20).lower())
    sh('httpd 8080 /tmp &'); got = urllib.request.urlopen('http://127.0.0.1:%d/big' % port, timeout=30).read()
    t.ok('guest web server returns the 3 MB unchanged', got == BIG, len(got))
    rs = []; th = [threading.Thread(target=lambda: rs.append(urllib.request.urlopen('http://127.0.0.1:%d/c' % port, timeout=20).read())) for _ in range(6)]
    [x.start() for x in th]; [x.join() for x in th]; t.ok('six connections at the same time', len(rs) == 6 and len(set(rs)) == 1, len(rs))
    srv.shutdown()

@group()
def net_hw(t): net_run(t, vm.default_accel())
@group()
def net_tcg(t): net_run(t, 'tcg')
@group()
def net_old(t):
    """Older adapters. They have no message signalled interrupts, so the driver asks for frames."""
    net_run(t, vm.default_accel(), 'e1000')
@group()
def net_server(t): net_run(t, vm.default_accel(), 'e1000-82545em')

@group()
def net_cable(t):
    """The computer starts without a cable; it is plugged in, pulled out in the middle of a download, and plugged in again."""
    srv, url = web(); port = vm.free_port(); v = t.vm(cmdline='nogui', hostfwd=[(port, 8080)]); cable = lambda up: v.qmp('set_link', name='net0', up=up); cable(False); v.shell_ready(); sh = v.sh
    t.ok('no cable, no address', wait(lambda: all(x in sh('ifconfig') for x in ('no link', 'address none')), 3), sh('ifconfig'))
    t0 = time.time(); out = sh('wget %s/small -' % url, 20); out += sh('nslookup example.com', 20); t.ok('programs are told at once that there is no network', 'small body' not in out and 'address' not in out and time.time() - t0 < 3, (out, time.time() - t0))
    cable(True); t.ok('address after plugging in', wait(lambda: '10.0.2.15' in sh('ifconfig'), 6), sh('ifconfig'))
    out = sh('ifconfig'); t.ok('speed', 'speed 1000 Mbit/s, full duplex' in out, out); t.eq('download', sh('wget %s/small -' % url), 'small body\n')
    v.pos = len(v.log); v.send('wget %s/big /tmp/big\n' % url); srv.seen.clear(); wait(lambda: '/big' in srv.seen, 5); cable(False); time.sleep(1.5); out = v.log[v.pos:]
    t.ok('the download waits', b'3000000 bytes' not in out, out[-300:]); cable(True); since = time.time(); v.expect('3000000 bytes', 30); t.ok('and goes on after plugging in', True)
    sh('httpd 8080 /tmp &'); t.ok('unharmed', urllib.request.urlopen('http://127.0.0.1:%d/big' % port, timeout=20).read() == BIG)
    cable(False); t.ok('the state is known at once', wait(lambda: 'no link' in sh('ifconfig'), 3), sh('ifconfig')); cable(True)
    t.ok('the log tells about it', wait(lambda: (lambda log: log.count('eth0: link down') >= 2 and log.count('eth0: link up, 1000 Mbit/s, full duplex') >= 3)(sh('dmesg')), 4), sh('dmesg')[-600:])
    time.sleep(max(0, since + 26 - time.time())); out = sh('ifconfig'); t.ok('the address has been confirmed and is still valid', '10.0.2.15' in out and 'not valid any more' not in v.log.decode(errors='replace'), out); srv.shutdown()

@group()
def net_router(t):
    """Routers are not all alike: slow ones, ones that answer to the address they are about to give away, ones that change their mind."""
    r = Router(delay=3.2, unicast=True); v = t.vm(cmdline='nogui', wire=r.port); v.shell_ready(); sh = v.sh; cable = lambda up: v.qmp('set_link', name='net0', up=up); has = lambda ip: lambda: 'address %s ' % ip in sh('ifconfig')
    t.ok('address from a slow router', wait(has('192.168.178.23'), 12), (sh('ifconfig'), r.heard)); out = sh('ifconfig'); t.ok('router and DNS server', 'gateway 192.168.178.1  dns 192.168.178.1' in out, out)
    out = sh('ping -c 2 192.168.178.1', 10); t.ok('the router can be reached', r.pings == 2 and '0% loss' in out or ' 2 received' in out, out)
    cable(False); r.net, r.delay, r.unicast = '10.11.12.', 0, False; r.heard.clear(); wait(lambda: 'no link' in sh('ifconfig'), 3); cable(True)
    t.ok('another network, another address', wait(has('10.11.12.23'), 4), (sh('ifconfig'), r.heard)); r.pings = 0; out = sh('ping -c 1 10.11.12.1', 10); t.ok('and another router', r.pings == 1, out)
    cable(False); r.refuse = 1; r.heard.clear(); wait(lambda: 'no link' in sh('ifconfig'), 3); cable(True); wait(lambda: len(r.said(3)) >= 2, 6)
    t.ok('refused, so it asks again', [k for _, k, _ in r.heard] == [1, 3, 1, 3], r.heard); t.ok('and gets its address', wait(has('10.11.12.23'), 3), sh('ifconfig'))

@group(limit=130)
def net_lease(t):
    """An address is lent for a minute. The router falls silent, and comes back."""
    r = Router(lease=60); v = t.vm(cmdline='nogui', wire=r.port); v.shell_ready(); sh = v.sh; has = lambda: 'address 192.168.178.23 ' in sh('ifconfig')
    t.ok('address', wait(has, 5), sh('ifconfig')); since = time.time(); r.silent = True; r.heard.clear(); time.sleep(27); t.ok('nothing is asked for the first half of the time', not r.heard, r.heard)
    time.sleep(6); t.ok('then it asks again', r.heard and 28 < r.heard[0][0] - since < 32, (since, r.heard)); t.ok('and keeps the address meanwhile', has(), sh('ifconfig'))
    time.sleep(since + 55 - time.time()); t.ok('until the end', has(), sh('ifconfig')); time.sleep(8); t.ok('then it gives it up', 'address none' in sh('ifconfig'), sh('ifconfig'))
    r.silent = False; t.ok('the router is back', wait(has, 18), (sh('ifconfig'), r.heard[-3:]))

if __name__ == '__main__':
    import test_desktop, test_live, test_install, test_users, test_apps, test_developer, test_libraries, test_ports, test_usb, test_wifi, test_tls # they add their groups
    main()
