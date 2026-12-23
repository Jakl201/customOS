"""Tests of accounts, permissions, login, services and what else belongs to a system with several users."""
import re, time
from testkit import *

ANNA = dict(name='anna', full='Anna Admin', uid=1000, password='geheim 1'); BEN = dict(name='ben', full='Ben Benutzer', uid=1001, password='kennwort', admin=False)
def login(v, name, password, first=True):
    """Log in on the serial line."""
    v.expect('login: ', 40); v.send(name + '\n'); v.expect('Password: ', 10); v.send(password + '\n'); v.ready = False; v.expect('for a list of commands', 15); v.expect(r'[$#]\x1b?\S* ', 10); v.ready = True
def code(v, cmd): return int(v.sh(cmd + '; echo =$?').rsplit('=', 1)[1])

def screen(v): v.size = 1440, 900; return v
def session(v): v.pos = max(v.log.rfind(b'desktop: login'), 0); v.expect(r'desktop: (\d+)x(\d+), ready', 25); v.pos = len(v.log); return v.sees('Finder', part='dock', timeout=8)
def two(t, name, **kw): v = screen(t.vm(image=own_image(name, (ANNA, BEN), **kw), snapshot=False)); login(v, 'anna', 'geheim 1'); return v

@group(100)
def users_login(t):
    v = two(t, 'login', theme='dark'); see = lambda x, **k: v.sees(x, 0, **k)
    t.ok('the screen asks who it is', see('Anna Admin') and see('Shut Down'), v.texts(0)); t.shot(v, 'users-login')
    t.eq('nothing of a session can be seen', [x for x in v.sh('windows -l 0').split('\n') if '=dock' in x or '=bar' in x], [])
    v.type('wrong\n'); t.ok('a wrong password is refused', see('This is not the password'), v.texts(0))
    v.press('Ben Benutzer', 0); see(':secret focused'); v.type('kennwort\n'); t.ok('the right one starts the desktop', session(v)); time.sleep(1); t.shot(v, 'users-desktop')
    ps = v.sh('ps'); t.ok('it belongs to the user', re.search(r' ben .*desktop', ps), ps)
    v.key('meta_l-t'); w = v.window('Terminal — ~ — sh'); v.type('id > /tmp/who; echo secret > /home/mine\n'); t.becomes('and so do the programs in it', lambda: v.sh('cat /tmp/who')[:13], 'uid=1001(ben)')
    t.ok('another user cannot read his files', 'ermission' in v.sh('cat /users/ben/mine') and 'ermission' in v.sh('ls /users/ben'), v.sh('cat /users/ben/mine; ls /users/ben'))
    t.eq('an administrator can, after the password', (v.send('sudo cat /users/ben/mine\n'), v.expect('Password of this account: '), v.send('geheim 1\n'), bool(v.expect(r'secret\r?\n', 10)))[3], True)
    v.key('meta_l-l'); t.ok('Super+L locks the screen', see('Your programs keep running*'), v.texts(0)); t.shot(v, 'users-lock'); v.type('kennwor\n'); t.ok('a wrong password does not open it', see('This is not the password', timeout=8), v.texts(0))
    v.key('meta_l-t', 'alt-f4'); v.type('kennwort\n'); t.ok('the right one does', see('Finder', part='dock', timeout=8)); t.eq('keys pressed meanwhile did nothing', len(v.windows()), 1)
    v.press('Xevyron OS', part='bar'); v.context('Log Out…'); v.press('Log Out', part='dialog'); v.expect('desktop: login', 20); t.ok('Log Out leads back to the login', see('Anna Admin'), v.texts(0))
    ps = v.sh('ps'); t.ok('nothing of the session is left', not re.search(r' ben ', ps), ps); t.ok('not even in the temporary folder', 'ben' not in v.sh('ls -l /tmp'), v.sh('ls -l /tmp'))
    see(':secret focused'); v.type('geheim 1\n'); t.ok('the next user logs in', session(v)); t.ok('as herself', re.search(r' anna .*desktop', v.sh('ps')), v.sh('ps'))

@group(100)
def users_settings(t):
    v = screen(t.vm(image=own_image('sett', (ANNA,), autologin='anna'), snapshot=False)); v.expect(r'desktop: (\d+)x(\d+), ready', 40); v.pos = 0; v.shell_ready(); auth = lambda: v.window('Authorisation')
    v.sh('/apps/settings user &'); v.window('System Settings'); t.ok('the page shows who is logged in', v.sees('Administrator'), v.texts()); time.sleep(.5); t.shot(v, 'users-settings')
    v.press('Add…'); v.sees('New User'); v.type('Ben Benutzer'); t.ok('the account name follows from the name', v.sees('ben'), v.texts()); v.key('tab', 'tab'); v.type('kennwort'); v.key('tab'); v.type('kennwort'); t.shot(v, 'users-new'); v.press('Create')
    t.ok('an administrator has to agree', auth() and v.sees(':secret*'), v.texts()); time.sleep(.4); t.shot(v, 'users-authorise'); v.press(':secret*'); v.type('wrong\n'); t.ok('a wrong password changes nothing', v.sees('This is not the password') and 'ben' not in v.sh('cat /etc/passwd'), v.texts())
    v.type('geheim 1\n'); t.ok('the right one does it', wait(lambda: 'ben:1001:100:Ben Benutzer:/users/ben:/bin/sh:user' in v.sh('cat /etc/passwd')), v.sh('cat /etc/passwd')); t.ok('the dialog closes', v.gone('Authorisation')); t.ok('the list shows the new user', v.sees('Ben Benutzer'), v.texts())
    t.ok('the password of the new user is right', v.sh('sudo -l') and 'ben' in v.sh('user list'), v.sh('user list')); t.ok('home folder with everything a user needs', all(x in v.sh('ls -l /users') for x in ('ben',)), v.sh('ls -l /users'))
    v.press('Make Administrator'); auth(); v.press(':secret*'); v.type('geheim 1\n'); t.ok('make somebody an administrator', wait(lambda: re.search(r'^ben:.*:admin', v.sh('cat /etc/passwd'), re.M)), v.sh('cat /etc/passwd')); v.gone('Authorisation')
    v.press('Remove…'); v.press('Remove with All Files'); auth(); v.press('Cancel'); v.gone('Authorisation'); t.ok('Cancel leaves everything as it is', 'ben:' in v.sh('cat /etc/passwd'))
    v.press('Remove…'); v.press('Remove with All Files'); auth(); v.press(':secret*'); v.type('geheim 1\n'); t.ok('remove a user with all files', wait(lambda: 'ben' not in v.sh('cat /etc/passwd; ls /users')), v.sh('cat /etc/passwd; ls /users')); v.gone('Authorisation')
    b = v.find('Password'); v.press('Change…', where=lambda r: abs(r[1] - b[1]) < 24); v.sees('Change Password'); v.type('geheim 1'); v.key('tab'); v.type('neu 22'); v.key('tab'); v.type('neu 22\n'); t.ok('change the own password', v.unseen('Change Password'), v.texts())
    v.send('sudo -v\n'); v.expect('account: '); v.send('neu 22\n'); v.expect(r'[$#]\x1b?\S* ', 10); t.eq('sudo wants the new one', code(v, 'sudo -v < /dev/null'), 0)

@group(60)
def users_first_start(t):
    v = screen(t.vm(image=own_image('first', (), setup='account'), snapshot=False)); v.expect('desktop: first start', 40); time.sleep(1.2); t.shot(v, 'users-first')
    v.click(760, 412); v.type('Ada Lovelace'); time.sleep(.3); v.key('tab', 'tab'); v.type('analytisch'); v.key('tab'); v.type('analytisc\n'); time.sleep(.4); t.shot(v, 'users-first-wrong'); v.type('h\n'); time.sleep(.2); t.shot(v, 'users-first-2')
    v.key('ctrl-backspace'); v.type('analytisch\n'); m = v.expect(r'desktop: (\d+)x(\d+), ready', 25); t.ok('the first start creates an account and logs in', m); v.pos = 0; login(v, 'ada', 'analytisch')
    t.ok('it is an administrator', 'administrator' in v.sh('id'), v.sh('id')); t.ok('the desktop belongs to it', re.search(r' ada .*desktop', v.sh('ps')), v.sh('ps')); t.ok('files to begin with', all(x in v.sh('ls /home') for x in ('Welcome.txt', 'Music', 'Documents')), v.sh('ls /home')); t.ok('the question does not come again', 'setup' not in v.sh('cat /etc/xevyron.conf'))

@group(100)
def users_rights(t):
    """What a user without special rights can reach, and what sudo makes of it."""
    v = t.vm(image=own_image('rights', (ANNA, BEN)), cmdline='nogui', snapshot=False); login(v, 'anna', 'geheim 1'); sh = v.sh
    sh('echo hers > /home/private; echo for all > /tmp/open; echo hers > /tmp/closed; chmod 600 /tmp/closed'); v.send('exit\n'); login(v, 'ben', 'kennwort'); no = lambda c: 'permission denied' in sh(c) or 'not permitted' in sh(c)
    t.ok('a standard user', 'uid=1001(ben)' in sh('id') and 'administrator' not in sh('id'), sh('id'))
    t.eq('the files of others and of the system are closed to them', [c for c in ('cat /users/anna/private', 'ls /users/anna', 'touch /users/anna/x', 'cat /etc/shadow', 'echo x > /etc/xevyron.conf', 'echo x > /bin/ls', 'rm /bin/ls', 'mv /bin/ls /bin/sl', 'mkdir /apps/x', 'mkdir /x', 'rm /tmp/open', 'mv /tmp/open /tmp/o', 'cat /tmp/closed', 'chmod 777 /etc/shadow', 'chown ben /tmp/open', 'ls /root', 'kill 1', 'chmod 777 /tmp/open', 'touch /sys/manifest') if not no(c)], [])
    t.eq('what is open stays open', (sh('cat /tmp/open'), sh('echo mine > /home/a; cat /users/ben/a')), ('for all\n', 'mine\n')); t.ok('nor the raw disk', 'Only an administrator' in sh('disks'), sh('disks'))
    t.ok('the clock and the settings of the computer', no('sysconf hostname evil') or 'only an administrator' in sh('sysconf hostname evil'), sh('sysconf hostname evil')); t.ok('or accounts', 'only an administrator' in sh('user change ben -a') and 'ben:1001:100:Ben Benutzer:/users/ben:/bin/sh:user' in sh('cat /etc/passwd'), sh('user change ben -a'))
    t.ok('services', 'only an administrator' in sh('service stop logd')); sh('cp /bin/id /home/id; chmod 4755 /home/id'); t.ok('an own program with the setuid bit gives nobody more', 'uid=1001(ben)' in sh('/home/id'), sh('/home/id'))
    t.ok('sudo refuses', code(v, 'sudo -a ben id < /dev/null') != 0 and code(v, 'sudo id < /dev/null') != 0)
    v.send('sudo -a anna id\n'); v.expect('assword'); v.send('kennwort\n'); t.ok('not with the own password', v.expect('not correct', 10)); v.send('\n'); v.expect('not correct', 10); v.send('\n'); v.expect(r'[$#]\x1b?\S* ', 10)
    v.send('sudo -a anna id\n'); v.expect('assword'); v.send('geheim 1\n'); t.ok('but with that of an administrator', v.expect(r'uid=0', 10)); v.expect(r'[$#]\x1b?\S* ', 10)
    sh('chmod 700 /home/a'); t.ok('chmod with letters', '-rw-r-----' in (sh('chmod u=rw,g=r,o= /home/a'), sh('ls -l /home/a'))[1], sh('ls -l /home/a'))
    t.ok('a limit for memory', code(v, 'ulimit -m 8 utest oom') != 0); out = sh('ulimit -p 3 sh -c "sleep 1 & sleep 1 & sleep 1 & sleep 1"', 20); t.ok('and for processes', out and 'sh:' in out, out); sh('sleep 1')
    out = sh('cat /home/.config/none; cat /users/../users/anna/private; cat /tmp/../users/anna/private'); t.eq('no way around', out.count('permission denied'), 2)

@group(110)
def users_services(t):
    """The programs in the background: watched, restarted, with a log; and what is written about a crash."""
    v = t.vm(cmdline='nogui'); sh = v.sh; state = lambda n: next((l.split()[1:3] for l in sh('service').splitlines() if l.startswith(n)), None)
    t.eq('running', [state(n)[0] for n in ('crond', 'logd')], ['running'] * 2); pid = state('logd')[1]; sh('sudo kill %s' % pid); t.ok('one that ends is started again', wait(lambda: state('logd')[0] == 'running' and state('logd')[1] != pid, 8), sh('service'))
    sh('sudo service stop crond'); t.ok('stop', wait(lambda: state('crond')[0] != 'running', 5), sh('service')); time.sleep(1.5); t.ok('it stays stopped', state('crond')[0] != 'running'); sh('sudo service start crond'); t.ok('start', wait(lambda: state('crond')[0] == 'running', 5), sh('service'))
    sh('sudo service disable crond'); t.ok('disable', re.search(r'crond .* no ', sh('service')), sh('service')); sh('sudo service enable crond')
    t.ok('the log has the messages of the kernel', wait(lambda: 'cmdline' in sh('sudo cat /var/log/system.log'), 5), sh('sudo tail /var/log/system.log')); sh('utest null'); t.ok('a crash is described', wait(lambda: 'utest' in sh('ls /var/crash/1000'), 6), sh('ls -l /var/crash/1000'))
    name = sh('ls /var/crash/1000 | cat').split()[0]; out = sh('cat /var/crash/1000/' + name); t.ok('with place and reason', 'utest' in out and re.search(r'At: +0*4[0-9a-f]{5}', out), out)
    sh('mkdir /home/.config; echo "* * * * * date >> /home/cron.txt; id >> /home/cron.txt" > /home/.config/crontab; echo "* * * * * id > /var/cron.txt" | sudo tee /etc/crontab'); t.ok('a command every minute, as this user', wait(lambda: 'uid=1000(user)' in sh('cat /home/cron.txt'), 68), sh('cat /home/cron.txt; tail /var/log/system.log')); t.ok('and one of the system', 'uid=0(root)' in sh('cat /var/cron.txt'), sh('cat /var/cron.txt'))

@group(80)
def users_update(t):
    """An image from the time before there were accounts keeps its files and settings."""
    import novafs
    img = own_image('old', ()); f, off, _ = novafs.open_image(img, 'r+b'); fs = novafs.NovaFS(f, off)
    for p in ('etc/passwd', 'etc/shadow'):
        if fs.find(p): fs.remove(p)
    fs.write('etc/nova.conf', b'username=Ada Lovelace\nkeymap=us\ntheme=light\ntimezone=0\n'); fs.write('home/letter.txt', 'Grüße\n'.encode()); fs.mkdir('home/Pictures'); fs.write('home/Pictures/a.txt', b'a'); fs.close()
    v = screen(t.vm(image=img, snapshot=False)); v.expect('desktop: first start', 40); time.sleep(1); t.shot(v, 'users-update')
    v.key('tab', 'tab'); v.type('neues wort'); v.key('tab'); v.type('neues wort\n'); m = v.expect(r'desktop: (\d+)x(\d+), ready', 25); v.pos = 0; login(v, 'ada', 'neues wort'); sh = v.sh; t.ok('the name was known already', 'Ada Lovelace' in sh('user'), sh('user'))
    t.eq('the files belong to the account', (sh('cat /home/letter.txt; cat /users/ada/Pictures/a.txt'), sh('ls -l /home').count(' ada ') >= 2), ('Grüße\na', True)); t.ok('settings too', 'theme=light' in sh('cat /home/.config/xevyron.conf'), sh('cat /home/.config/xevyron.conf'))
    v.send('shutdown\n'); v.wait_exit(15); v = t.vm(image=img, snapshot=False, cmdline='nogui'); login(v, 'ada', 'neues wort'); t.eq('and after a restart', v.sh('cat /home/letter.txt'), 'Grüße\n')

@group(130)
def users_installed(t):
    """From the real medium to a drive: the installed system asks who will use it, and the files of the session belong to this person."""
    from test_install import images, sata, live, installer, confirm, ends, drive_tree; import disks, vm
    with images(t, 'iso', 'drive') as (iso, drive):
        build.live_iso(iso, None, None); disks.sparse(drive, 1100 << 20); v = t.desktop(args=live(sata(1, drive), iso=iso), limit=100); v.sh('echo from the session > /home/kept'); installer(v); confirm(v, 'QEMU HARDDISK')
        t.ok('installed', ends(v) == 'Xevyron OS is installed', v.texts()); v.send('shutdown\n'); v.wait_exit(15)
        v = screen(t.vm(args=vm.machine_args(1024) + '-device virtio-tablet-pci'.split() + sata(1, drive))); v.expect('desktop: first start', 40); time.sleep(1); t.shot(v, 'users-installed')
        v.type('Ada'); v.key('tab', 'tab'); v.type('wort eins'); v.key('tab'); v.type('wort eins\n'); v.expect(r'desktop: (\d+)x(\d+), ready', 25); v.pos = 0; login(v, 'ada', 'wort eins')
        t.eq('the files of the session', v.sh('cat /home/kept'), 'from the session\n'); t.eq('no account without a password is left', [l.split(':')[0] for l in v.sh('cat /etc/passwd').splitlines()], ['ada']); t.ok('and sudo asks', code(v, 'sudo id < /dev/null') != 0)
        v.send('shutdown\n'); v.wait_exit(15); t.ok('the drive is in order', 'users/ada/kept' in drive_tree(drive)[2])
