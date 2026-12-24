"""Tests of the application system: folders and packages, permissions, the installer window, and what happens after a crash."""
import re, time
from testkit import *

def make(v, id, program, conf='', name=None):
    """The folder of an application in /tmp/ID, with a program of the system as its program."""
    v.sh('mkdir /tmp/%s; cp %s /tmp/%s/run' % (id, program, id))
    v.sh("echo 'id=%s' > /tmp/%s/app.conf" % (id, id))
    for line in ['name=' + (name or id), 'version=1.2', 'author=Ada', 'exec=run', 'description=An example for the tests.'] + [c for c in conf.split('\n') if c]: v.sh("echo '%s' >> /tmp/%s/app.conf" % (line, id))

@group(80)
def apps_packages(t):
    """On the command line: build, check, install, update, remove, and damaged packages."""
    v = t.vm(cmdline='nogui'); sh = v.sh; make(v, 'org.test.one', '/bin/cat', 'permissions=network,sound\ntypes=one', 'One'); sh('mkdir /tmp/org.test.one/data; echo inside > /tmp/org.test.one/data/text')
    out = sh('cd /tmp; xpkg build org.test.one'); t.ok('build', 'org.test.one-1.2.xvapp' in out, out); P = '/tmp/org.test.one-1.2.xvapp'
    out = sh('xpkg check ' + P); t.ok('check says what it may do', 'Use the network' in out and 'Play sounds' in out and 'all your files' not in out and 'The checksum is right' in out, out)
    out = sh('xpkg install ' + P); t.ok('install', 'is installed for this user' in out, out); t.ok('it is in the list', re.search(r'org\.test\.one +1\.2 +One +this user', sh('xpkg list')), sh('xpkg list')); t.eq('with all its files', sh('cat /home/Applications/org.test.one/data/text'), 'inside\n')
    out = sh('xpkg install -s ' + P); t.ok('for all users only as an administrator', 'only an administrator' in out, out); out = sh('sudo xpkg install -s ' + P); t.ok('with sudo it works', 'for all users' in out, out); t.ok('then it belongs to the system', ' root ' in sh('ls -l /apps/org.test.one'), sh('ls -l /apps/org.test.one'))
    out = sh('xpkg remove org.test.one'); t.ok('and only an administrator removes it', 'only an administrator' in out, out); out = sh('sudo xpkg remove org.test.one'); t.ok('remove', 'has been removed' in out and 'this user' in sh('xpkg list'), out + sh('xpkg list'))
    sh("echo 'version=2.0' >> /tmp/org.test.one/app.conf; rm /tmp/org.test.one/data/text; xpkg build /tmp/org.test.one /tmp/new.xvapp; xpkg install /tmp/new.xvapp"); t.ok('an update replaces everything', ' 2.0 ' in sh('xpkg list') and 'text' not in sh('ls /home/Applications/org.test.one/data'), sh('xpkg list; ls /home/Applications/org.test.one/data'))
    sh('xpkg remove org.test.one'); t.ok('gone', 'No applications' in sh('xpkg list'), sh('xpkg list')); t.eq('nothing is left behind', sh('ls -a /home/Applications').split(), sh('ls -a /home/Applications').split() if 'org' not in sh('ls -a /home/Applications') else [])
    sh('cp %s /tmp/bad.xvapp; echo x >> /tmp/bad.xvapp; echo nonsense > /tmp/none.xvapp' % P); t.eq('damaged ones are refused', ['damaged' in sh('xpkg install /tmp/bad.xvapp'), 'not a package' in sh('xpkg install /tmp/none.xvapp')], [True] * 2)
    wrong = {}
    for what, line in (('no such permission', 'permissions=everything'), ('a program outside', 'exec=../../bin/sh'), ('an id that is a path', 'id=../x'), ('too new', 'requires=99.0'), ('no program', 'exec=none'), ('no such symbol', 'icon=tile:nothing:000000')): sh("cp /tmp/org.test.one/app.conf /tmp/keep; echo '%s' >> /tmp/org.test.one/app.conf" % line); wrong[what] = sh('xpkg build /tmp/org.test.one /tmp/w.xvapp'); sh('cp /tmp/keep /tmp/org.test.one/app.conf')
    t.eq('mistakes in app.conf are found', [w for w, o in wrong.items() if not o.startswith('xpkg:')], [])

@group(80)
def apps_rights(t):
    """What an application did not ask for, the kernel denies it."""
    srv, url = web(); v = t.vm(cmdline='nogui'); sh = v.sh; sh('echo my letter > /home/letter; mkdir /home/.config; echo theme=dark > /home/.config/xevyron.conf')
    for id, prog, conf in (('t.cat', '/bin/cat', ''), ('t.cat2', '/bin/cat', 'permissions=files'), ('t.get', '/bin/wget', ''), ('t.get2', '/bin/wget', 'permissions=network'), ('t.sh', '/bin/sh', ''), ('t.sh2', '/bin/sh', 'permissions=programs')): make(v, id, prog, conf); out = sh('xpkg build /tmp/%s /tmp/p.xvapp; xpkg install /tmp/p.xvapp' % id); t.ok('installed ' + id, 'is installed' in out, out)
    no = lambda s: 'permission denied' in s or 'not permitted' in s
    sh('echo my diary > /home/diary'); out = sh('xpkg run t.cat /home/letter'); t.ok('a file that is opened with it can be read', 'my letter' in out, out); out = sh('cd /home; xpkg run t.cat ./letter diary'); t.ok('but only this one: without "files" the others stay closed', 'my letter' in out and no(out) and 'my diary' not in out, out); out = sh('xpkg run t.cat2 /home/letter /home/diary'); t.ok('with it, they open', 'my diary' in out, out)
    out = sh('xpkg run t.cat /home/letter /home/.config/xevyron.conf'); t.ok('it can read how the desktop looks', 'theme=dark' in out, out); out = sh('echo x > /home/.config/other; xpkg run t.cat /home/letter /home/.config/other'); t.ok('but no other settings', no(out), out)
    out = sh('xpkg run t.get %s/small' % url); t.ok('without "network" nothing goes out', 'small body' not in out and not srv.seen, out); out = sh('xpkg run t.get2 %s/small /home/.apps/t.get2/f; cat /home/.apps/t.get2/f' % url); t.ok('with it, it does', 'small body' in out, out)
    sh("echo 'ls /bin' > /tmp/s; echo 'echo $APP_ID; echo data > $APP_DATA/x; echo x > /home/y; cat < /home/letter' > /tmp/s1; echo 'cat /home/letter; echo changed > /home/letter; rm /home/.config/other; cat /home/diary' > /home/s2; chmod 644 /tmp/s /tmp/s1")
    out = sh('xpkg run t.sh /tmp/s'); t.ok('without "programs" it starts none', 'xpkg' not in out, out); out = sh('xpkg run t.sh2 /tmp/s'); t.ok('with it, it may', 'xpkg' in out, out)
    out = sh('xpkg run t.sh2 /tmp/s1'); t.ok('it knows who it is', 't.sh2' in out, out); t.eq('and writes in its own folder', sh('cat /home/.apps/t.sh2/x'), 'data\n'); t.ok('nowhere else, and neither do programs that it starts', 'my letter' not in out and no(sh('cat /home/y')) or 'no such file' in sh('cat /home/y').lower(), out + sh('cat /home/y'))
    out = sh('cp /home/s2 /home/letter2; xpkg run t.sh2 /home/letter2'); t.ok('what it starts may not read more than it does', no(out) and 'my diary' not in out and 'my letter' not in out, out)
    for l in ('#include <stdio.h>', '#include <sys/mman.h>', 'int main(void) { unsigned char *p = mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); *p = 0xC3; if (mprotect(p, 4096, PROT_READ | PROT_EXEC)) { perror("no code"); return 1; } ((void (*)(void))p)(); puts("its code ran"); return 0; }'): sh("echo '%s' >> /tmp/code.c" % l)
    for id, conf in (('t.code', 'permissions=files,network,sound,programs'), ('t.code2', 'permissions=code')): make(v, id, '/bin/true', conf); sh('xcc /tmp/code.c -o /tmp/%s/run' % id); out = sh('xpkg run /tmp/' + id); t.ok('without "code" it runs none that it made itself' if id == 't.code' else 'with it, it may', no(out) and 'its code ran' not in out if id == 't.code' else 'its code ran' in out, out)
    own = ('#include <fcntl.h>', '#include <stdio.h>', '#include <sys/stat.h>', '#include <time.h>', 'static int change(const char *p) { struct timespec t[2] = {{1, 0}, {1, 0}}; int fd = open(p, O_RDONLY); return fd < 0 ? 9 : !fchmod(fd, 0777) + 2 * !futimens(fd, t); }', 'int main(int n, char **a) { mkdir("/home/.apps/t.own/f", 0700); printf("home %d, letter %d, own %d\\n", change("/home"), change(a[1]), change("/home/.apps/t.own/f")); return 0; }')
    for l in own: sh("echo '%s' >> /tmp/own.c" % l)
    make(v, 't.own', '/bin/true', ''); out = sh('xcc /tmp/own.c -o /tmp/t.own/run && xpkg build /tmp/t.own /tmp/p.xvapp; xpkg install /tmp/p.xvapp; xpkg run t.own /home/letter'); t.ok('what it can only read keeps its rights and its time, also through an open file', 'home 0, letter 0, own 3' in out, out)
    srv.shutdown()

@group(90)
def apps_window(t):
    """The same with the mouse: the package opens in a window, the application appears, and a crash is reported."""
    v = t.desktop(); sh = v.sh; make(v, 'org.test.clock', '/apps/calculator', 'permissions=sound\nicon=tile:star:D04060\ntypes=tst', 'Little Sums'); sh('xpkg build /tmp/org.test.clock /home/sums.xvapp; echo hello > /home/a.tst; open /home/sums.xvapp')
    v.window('Install an Application'); t.ok('the window shows name, author and permissions', v.sees('Little Sums') and v.sees('Version 1.2 by Ada') and v.sees('Play sounds') and v.unseen('Use the network'), v.texts()); time.sleep(.4); t.shot(v, 'apps-package')
    v.press('Install'); t.ok('installed', v.sees('It is installed for you*'), v.texts()); time.sleep(.3); t.shot(v, 'apps-package-done'); v.press('Open'); w = v.window('Calculator'); t.ok('Open starts it', w and v.gone('Install an Application')); t.ok('with its own name in the menu bar', wait(lambda: 'Little Sums' in v.titles()), v.titles()); time.sleep(.5); t.shot(v, 'apps-running')
    v.key('alt-f4'); v.gone('Calculator'); v.key('meta_l-spc'); time.sleep(.4); v.type('little'); t.ok('the search finds it', v.sees('Little Sums', 0), v.texts(0)); v.key('ret'); t.ok('and starts it', v.window('Calculator'))
    v.key('alt-f4'); v.gone('Calculator'); make(v, 't.fragile', '/bin/hang', 'icon=tile:bug:4070D0', 'Fragile Thing'); sh('xpkg build /tmp/t.fragile /tmp/f.xvapp; xpkg install /tmp/f.xvapp; open t.fragile'); v.window('Fragile'); v.key('x')
    t.ok('a crash is reported', v.sees('“Fragile Thing” has crashed', part='dialog'), v.texts(0)); time.sleep(.4); t.shot(v, 'apps-crash'); v.press('Open Again', part='dialog'); t.ok('Open Again', v.window('Fragile')); v.key('alt-f4'); v.gone('Fragile')
    v.sh('/apps/settings applications &'); v.window('System Settings'); t.ok('the settings list it with what it may do', v.sees('Little Sums') and v.sees('Version 1.2 by Ada, for you') and v.sees('Play sounds') and v.sees('Part of Xevyron OS'), v.texts()); time.sleep(.3); t.shot(v, 'apps-settings')
    x, y, *_ = v.find('Part of Xevyron OS'); v.move(x + 60, y); v.wheel(False, 6); t.ok('and further down those of the system', v.sees('Calculator'), v.texts()); v.wheel(True, 12); time.sleep(.3)
    s = v.find('Play sounds'); f = lambda: v.sh('cat /home/.config/permissions.conf'); v.click(s[0] + 480, s[1] + 9); t.ok('a permission can be taken away', wait(lambda: 'org.test.clock=sound' in f()), f()); v.press('Remove…', nth=1); v.press('Remove'); t.ok('and the application removed', wait(lambda: 'org.test.clock' not in sh('xpkg list')) and v.unseen('Little Sums'), sh('xpkg list'))
    make(v, 't.look', '/bin/windows', '', 'Look'); make(v, 't.look2', '/bin/windows', 'permissions=files', 'Look2'); i = v.window('System Settings')['id']; other = 'xpkg run /tmp/t.look%s -l %d'
    out = sh(other % ('2', i), 10); t.ok('with "files" the texts of another window can be read', 'Applications' in out, out); out = sh(other % ('', i), 10); t.ok('without it they cannot', 'Applications' not in out, out)
    make(v, 't.end', '/bin/true', '', 'End'); sh("echo '#include <gui.h>' > /tmp/e.c; echo 'int main(void) { desktop_send(GUI_END, POWER_OFF, 0, 0); return 0; }' >> /tmp/e.c; xcc /tmp/e.c -o /tmp/t.end/run", 10); out = sh('xpkg run /tmp/t.end; echo =$?'); time.sleep(1.5)
    t.ok('without "system" the computer cannot be switched off by asking the desktop', '=0' in out and v.window('System Settings'), out)
    v.key('alt-f4'); v.gone('System Settings'); t.ok('a normal end is not a crash', v.unseen('*has crashed*', 0), v.texts(0))

@group(90)
def apps_finder(t):
    """Applications in the Finder: what the user has installed lies beside the programs of the system."""
    v = t.desktop(); sh = v.sh; make(v, 'org.test.sums', '/apps/calculator', 'icon=tile:star:D04060', 'Little Sums'); make(v, 'org.test.all', '/apps/calculator', '', 'For Everybody'); sh('xpkg build /tmp/org.test.sums /tmp/s.xvapp; xpkg build /tmp/org.test.all /tmp/a.xvapp')
    sh('open /home'); v.window('Home'); v.press('Applications', nth=0); w = v.window('Applications'); t.ok('the sidebar opens Applications', w and v.sees('Calculator') and v.sees('Text Editor'), v.texts()); t.ok('without anything installed', v.unseen('Little Sums', timeout=1)); names = lambda: [x for x in v.texts() if x in ('Little Sums', 'For Everybody', 'org.test.sums', 'org.test.all')]
    sh('xpkg install /tmp/s.xvapp'); t.ok('what is installed appears in the open window', v.sees('Little Sums'), v.texts()); sh('sudo xpkg install -s /tmp/a.xvapp'); t.ok('and what is there for all users', v.sees('For Everybody'), v.texts()); time.sleep(.4); t.shot(v, 'apps-finder')
    sh('sudo xpkg install -s /tmp/s.xvapp'); time.sleep(2.5); t.eq('one that is there twice is shown once', sorted(names()), ['For Everybody', 'Little Sums']); sh('sudo rm -r /apps/org.test.sums'); time.sleep(2.5); t.eq('and stays when one of them goes', sorted(names()), ['For Everybody', 'Little Sums'])
    v.menu('View', 'as List'); v.sees('Date Modified'); time.sleep(.3); rows = [r[4] for r in sorted((r for r in v.read() if r[4] in ('Calculator', 'For Everybody', 'Little Sums', 'Paint', 'Text Editor')), key=lambda r: r[1])]; t.eq('sorted by name among the others', rows, ['Calculator', 'For Everybody', 'Little Sums', 'Paint', 'Text Editor']); t.shot(v, 'apps-finder-list'); v.menu('View', 'as Icons')
    v.key('ctrl-f'); v.type('sums'); t.ok('the search in Applications finds it', v.sees('Little Sums') and v.unseen('Paint') and v.unseen('app.conf', timeout=1), v.texts()); v.key('esc'); v.sees('Paint')
    v.press('Little Sums', n=2); t.ok('a double click starts it', v.window('Calculator')); v.key('alt-f4'); v.gone('Calculator'); v.press('Little Sums'); v.key('f2'); t.ok('it keeps its name', v.sees('An application keeps its name*'), v.texts()); v.press('OK'); v.unseen('An application keeps its name*')
    a = v.find('Little Sums'); b = v.find('Paint'); v.drag(a[0] + 20, a[1] - 40, b[0] + 10, b[1] + 60); time.sleep(1); t.ok('moved within the window it stays where it is', v.unseen('That did not work', timeout=1) and 'this user' in sh('xpkg list'), v.texts())
    v.press('Little Sums'); v.key('delete'); t.ok('it can be put into the Trash', v.unseen('Little Sums') and 'org.test.sums' not in sh('xpkg list'), sh('xpkg list')); v.key('ctrl-z'); t.ok('and comes back with Undo', v.sees('Little Sums') and 'org.test.sums' in sh('xpkg list'), v.texts()); sh('xpkg remove org.test.sums'); t.ok('removed elsewhere, it disappears', v.unseen('Little Sums'), v.texts())

def tiles(v): return {t[4].split()[1]: (t[0], t[1], int(t[4].split()[2])) for t in v.read(0, 'widget') if t[4].startswith(':widget ')}

@group(110)
def apps_widgets(t):
    """Widgets of programs: add, move, remove, what is kept, and what happens when one of them fails."""
    v = t.vm(image=own_image('widgets', (dict(name='user', full='User', uid=1000, password=''),), autologin='user', sudo='nopassword'), snapshot=False, reboot=True); v.size = 1440, 900; v.expect(r'desktop: (\d+)x(\d+), ready', 40); v.pos = 0; v.shell_ready(); conf = lambda: v.sh('cat /home/.config/widgets.conf'); place = lambda k: tiles(v).get(k, (None, None))[:2]
    v.context_at = lambda x, y: v.click(x, y, 'right'); v.context_at(700, 400); v.context('Edit Widgets…'); t.ok('the gallery opens', v.sees('Processor Load', part='panel') and v.sees('Recent Files', part='panel'), v.texts(part='panel')); time.sleep(.4); t.shot(v, 'widgets-gallery')
    def add(title): p = v.find(title, part='panel'); v.press('Add', part='panel', where=lambda r: r[0] > p[0] and abs(r[1] - p[1]) < 14 and r[0] - p[0] < 260)
    add('Processor Load'); add('Recent Files'); add('Network'); add('Note'); t.ok('four of other programs', wait(lambda: len(tiles(v)) == 4), (tiles(v), conf())); time.sleep(1.5); t.shot(v, 'widgets-added'); rs = [(x, y, 334 if k.split('/')[1] in ('load', 'recent') else 158, 158) for k, (x, y, _) in tiles(v).items()] + [(26 + i * 176, 48, 158, 158) for i in range(3)]
    t.eq('none lies on another', [(a, b) for i, a in enumerate(rs) for b in rs[:i] if a[0] < b[0] + b[2] and b[0] < a[0] + a[2] and a[1] < b[1] + b[3] and b[1] < a[1] + a[3]], []); t.eq('the arrangement is stored', len(conf().splitlines()), 7)
    v.press('Done', part='panel'); v.unseen('Processor Load', part='panel'); x, y, _ = tiles(v)['settings/network']; v.drag(x + 80, y + 80, 900, 600); t.becomes('move one with the mouse', lambda: place('settings/network'), (820, 520), 9); t.ok('no program was opened by that', not v.windows(), v.windows()); t.ok('it is stored', wait(lambda: 'settings/network|82' in conf() or 'settings/network|81' in conf()), conf())
    x, y, _ = tiles(v)['editor/note']; v.drag(x + 80, y + 80, 820 + 90, 520 + 90); time.sleep(.5); a, b = place('editor/note'), place('settings/network'); t.ok('dropped on another it finds a place beside it', abs(a[0] - b[0]) >= 158 or abs(a[1] - b[1]) >= 158, (a, b))
    v.drag(26 + 80, 48 + 80, 26 + 80, 700); t.ok('the clock moves too', wait(lambda: 'desktop/clock|26|6' in conf()), conf()); v.sh('mkdir /home/Documents; echo buy milk > /home/Documents/Note.txt'); i = tiles(v)['editor/note'][2]; t.ok('the note is shown', v.sees('buy milk', i, timeout=6), v.texts(i))
    x, y, _ = tiles(v)['editor/note']; v.click(x + 80, y + 80); t.ok('a click opens its program', v.window('Note.txt'), v.windows()); v.key('alt-f4'); v.gone('Note.txt'); t.shot(v, 'widgets-moved')
    v.click(x + 80, y + 80, 'right'); v.context('Remove Widget'); t.ok('remove one', wait(lambda: 'editor/note' not in conf()) and 'editor/note' not in tiles(v), conf()); before = conf(); at = {k: q[:2] for k, q in tiles(v).items()}
    pid = next(l.split()[0] for l in v.sh('ps').splitlines() if ' files' in l); v.sh('kill ' + pid); t.ok('a widget whose program ends comes back', wait(lambda: 'files/recent' not in tiles(v), 3) is not None and wait(lambda: 'files/recent' in tiles(v), 6), tiles(v))
    v.menu('View', 'Show Widgets'); t.ok('switched off, their programs end', wait(lambda: not re.search(r' (monitor|files|settings)\b', v.sh('ps'))), v.sh('ps')); v.menu('View', 'Show Widgets'); t.ok('and on again', wait(lambda: len(tiles(v)) == 3), tiles(v))
    time.sleep(1); p = len(v.log); v.send('reboot\n'); v.ready = False; v.expect(r'(?s)reboot.*desktop: (\d+)x(\d+), ready', 40); v.pos = p + 10; v.shell_ready(); t.ok('after a restart everything lies where it was', wait(lambda: {k: q[:2] for k, q in tiles(v).items()} == at) and conf() == before, (at, tiles(v), before, conf()))
    make(v, 't.tile', '/bin/hang', 'widget=mini|Mini|small|A widget of an application'); v.sh('xpkg build /tmp/t.tile /tmp/w.xvapp; xpkg install /tmp/w.xvapp'); v.menu('View', 'Edit Widgets…'); v.wheel(False, 5) if v.sees('Widgets', part='panel') and (v.move(720, 700) or True) else 0; add('Mini'); t.ok('one of an installed application', wait(lambda: 't.tile/mini' in conf()), conf()); t.ok('that fails says so', v.sees('Does not work', part='widget', timeout=14), v.texts(part='widget')); t.shot(v, 'widgets-failed')
    v.sh('xpkg remove t.tile'); t.ok('and goes with its application', v.unseen('Mini', part='widget'), v.texts(part='widget'))
