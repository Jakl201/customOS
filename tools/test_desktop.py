"""Tests of the desktop and its programs. They are operated the way a person does it, with mouse and keyboard;
`windows -l` tells where a text or a button is on the screen, the click then goes to that place."""
import os, random, re, struct, threading, time, wave
from testkit import *

def geo(w): return w['x'], w['y'], w['w'], w['h']
def start(v, cmd, title): v.sh(cmd + ' &'); return v.window(title)
def focused(v): return next((w['title'] for w in v.windows() if 'focused' in w['state']), None)
def conf(v): return v.sh('cat /etc/xevyron.conf /home/.config/xevyron.conf')
def switch(v, name):
    """Turn the switch in the row of a text."""
    y = v.find(name, where=lambda r: r[0] > 530)[1]; r = v.find(':switch*', where=lambda r: abs(r[1] + r[3] // 2 - y - 8) < 22); v.click(r[0] + r[2] // 2, r[1] + r[3] // 2)
def ls(v, path, flags=''): return v.sh('ls %s "%s"' % (flags, path)).replace('\x1b[0m', '').replace('\x1b[1;34m', '')
def flicks(v, title, n=6):
    """Drag a window n times without a pause between press, movement and release -> the distances that are wrong."""
    bad = []
    for i in range(n):
        w = v.window(title); d = (90, 60) if i % 2 == 0 else (-90, -60); v.drag(w['x'] + 120, w['y'] + 14, w['x'] + 120 + d[0], w['y'] + 14 + d[1], 6, 0); wait(lambda: geo(v.window(title))[:2] == (w['x'] + d[0], w['y'] + d[1]), 1.5); g = v.window(title); h = (g['x'] - w['x'], g['y'] - w['y']); bad += [(h, d)] if h != d else []
    return bad
def box(v, x, y, w, h, name='look'):
    return picture(v.shot(os.path.join(TMP, '%s-%d.png' % (name, v.p.pid)))).crop((x, y, x + w, y + h))

# ---------------------------------------------------------------- windows and menus
@group()
def windows(t):
    v = t.desktop(); W, H = v.size; top = v.find('Finder', part='dock')[1]; at = lambda title='Terminal': geo(v.window(title)); state = lambda title='Terminal': v.window(title)['state']
    v.key('meta_l'); t.ok('Super opens the applications', v.sees('Terminal', part='panel')); v.type('term\n'); w = at(); t.becomes('search and start with the keyboard', lambda: focused(v)[:8], 'Terminal')
    v.type('echo typed text > /tmp/t1\n'); t.becomes('typing reaches the active window', lambda: v.sh('cat /tmp/t1'), 'typed text\n')
    x, y, w, h = at(); v.drag(x + 200, y + 15, x + 290, y + 75); t.becomes('move by the title bar', at, (x + 90, y + 60, w, h)); t.eq('quick drags lose nothing', flicks(v, 'Terminal'), [])
    w = v.window('Terminal'); v.sh('windows -f'); v.move(w['x'] + 200, w['y'] + 15); v.button(True); t0 = time.time()
    while time.time() - t0 < 2: k = (time.time() - t0) * 3; v.move(int(w['x'] + 200 + 100 * math.sin(k)), int(w['y'] + 15 + 50 * (1 - math.cos(k))), .008)
    v.move(w['x'] + 200, w['y'] + 15); v.button(False); f = lambda: [float(x) for x in re.findall(r'[\d.]+', v.sh('windows -f'))]; q = f(); t.ok('a moving glass window is redrawn at least 40 times a second', q[0] / q[1] >= 40, q); time.sleep(2); q = f(); t.ok('a desktop at rest draws only the hand of the clock and the blinking cursor', q[0] / q[1] <= 4, q)
    x, y, w, h = at(); v.drag(x + w - 7, y + h - 7, x + w - 107, y + h - 87); t.becomes('resize by the rounded corner', at, (x, y, w - 100, h - 80))
    x, y, w, h = at(); v.drag(x, y + 200, x - 40, y + 200); t.becomes('resize by the left edge', at, (x - 40, y, w + 40, h))
    x, y, w, h = at(); v.drag(x + 200, y, x + 200, y - 30); t.becomes('resize by the top edge', at, (x, y - 30, w, h + 30))
    x, y, w, h = at(); v.drag(x + w - 7, y + h - 7, x + 5, y + 5); time.sleep(.3); n = at(); t.ok('a window keeps its smallest size', n[:2] == (x, y) and n[2] > 150 and n[3] > 80, n)
    v.menu('Window', 'Centre'); t.becomes('Window menu: Centre', lambda: (at()[0] + at()[2] / 2,), (W / 2,), 1); x, y, w, h = at(); size = w, h
    v.menu('Window', 'Zoom'); wait(lambda: 'maximized' in state()); a = at(); t.ok('Zoom fills the space between menu bar and Dock', a[1] >= 28 and a[1] + a[3] < top and a[2] > W - 40, a); half = (a[2] - 8) // 2; v.still('Terminal')
    v.click(a[0] + 200, a[1] + 15, n=2); t.becomes('double click on the title bar restores the size', lambda: at()[2:], size); v.still('Terminal')
    x, y, w, h = at(); v.drag(x + 90, y + 15, 640, 0); t.becomes('dragged to the top it is zoomed', at, a); v.still('Terminal')
    v.click(a[0] + 200, a[1] + 15, n=2); wait(lambda: at()[2:] == size); v.still('Terminal'); x, y, w, h = at(); v.drag(x + 90, y + 15, 0, 300); t.becomes('dragged to the left edge it takes the left half', at, (a[0], a[1], half, a[3])); t.ok('and is marked as tiled', 'snapped' in state(), state()); v.still('Terminal')
    v.drag(a[0] + 150, a[1] + 15, 500, 200); t.becomes('dragged away it has its old size again', lambda: at()[2:], size); v.still('Terminal')
    v.key('meta_l-right'); t.becomes('Super+Right takes the right half', at, (a[0] + a[2] - half, a[1], half, a[3])); start(v, '/apps/files', 'Home'); t.becomes('a new window is active', lambda: focused(v), 'Home')
    v.menu('Window', 'Tile Left'); t.becomes('Window menu: Tile Left', lambda: at('Home'), (a[0], a[1], half, a[3])); v.still('Home'); time.sleep(.3); t.shot(v, 'windows-tiled')
    v.click(a[0] + a[2] - 200, a[1] + 300); t.becomes('a click activates a window behind', lambda: focused(v)[:8], 'Terminal')
    v.hold('alt'); v.key('tab'); t.ok('Alt+Tab shows the switcher', v.sees('Home', part='dialog'), v.texts(part='dialog')); t.shot(v, 'windows-switcher'); v.hold('alt', False); t.becomes('and changes the window when Alt is released', lambda: focused(v), 'Home')
    v.key('alt-tab'); t.becomes('and back', lambda: focused(v)[:8], 'Terminal')
    v.press(':minimise', part='buttons'); t.ok('yellow button: into the Dock', wait(lambda: 'minimized' in state() and v.texts(part='dock').count('Terminal — ~ — sh') == 1), v.texts(part='dock')); time.sleep(.5); t.shot(v, 'windows-minimised')
    v.dock('Terminal — *'); t.ok('a click in the Dock brings it back', wait(lambda: 'minimized' not in state() and focused(v)[:8] == 'Terminal'), v.windows())
    v.press(':zoom', part='buttons'); t.becomes('green button: full size', at, a); v.still('Terminal'); v.press(':zoom', part='buttons'); t.becomes('and back', lambda: at()[2:], size)
    v.key('meta_l-d'); t.ok('Super+D shows the desktop', wait(lambda: all('minimized' in w['state'] for w in v.windows())), v.windows()); v.key('meta_l-d'); t.ok('and the windows again', wait(lambda: not any('minimized' in w['state'] for w in v.windows())), v.windows())
    if focused(v)[:8] != 'Terminal': v.dock('Terminal'); wait(lambda: focused(v)[:8] == 'Terminal')
    v.key('meta_l-h'); t.becomes('Super+H hides the program', lambda: focused(v), 'Home'); v.dock('Terminal'); t.becomes('its Dock icon shows it again', lambda: focused(v)[:8], 'Terminal')
    x, y, w, h = at(); v.hold('alt'); v.drag(x + 100, y + 90, x + 140, y + 100); v.hold('alt', False); t.becomes('Alt and drag moves a window from anywhere', at, (x + 40, y + 10, w, h))
    pid = v.window('Terminal')['pid']; v.press(':close', part='buttons'); t.ok('red button closes', v.gone('Terminal')); t.ok('its process has ended', wait(lambda: not re.search(r'^\s*%d ' % pid, v.sh('ps'), re.M), 3), v.sh('ps'))
    v.key('alt-f4'); t.ok('Alt+F4 closes', v.gone('Home')); t.eq('no window is left', v.windows(), [])

BARS = {'terminal': ('Terminal', 'File', 'Edit', 'View', 'Shell'), 'files': ('Finder', 'File', 'Edit', 'View', 'Go'), 'editor': ('Text Editor', 'File', 'Edit', 'View', 'Go'), 'browser': ('Web Viewer', 'File', 'Edit', 'View', 'History', 'Bookmarks'),
        'calculator': ('Calculator', 'File', 'Edit', 'View'), 'monitor': ('System Monitor', 'File', 'Edit', 'View', 'Process'), 'settings': ('System Settings', 'File', 'Edit', 'View'), 'paint': ('Paint', 'File', 'Edit', 'View', 'Picture', 'Tools'),
        'player': ('Player', 'File', 'Playback'), 'studio': ('Studio', 'File', 'Edit', 'Program', 'Debug', 'View'), 'snake': ('Snake', 'Game'), 'about': ('About Xevyron OS', 'File')}
@group()
def menu_bar(t):
    """The menu bar belongs to the active program."""
    v = t.desktop(); t.eq('menu bar without a window', v.titles(), ['Xevyron OS', 'Finder', 'File', 'Edit', 'View', 'Go', 'Window', 'Help'])
    for p, bar in BARS.items():
        v.sh('/apps/%s &' % p); want = ['Xevyron OS', *bar, 'Window', 'Help']; wait(lambda: v.titles() == want, 5); t.eq('menu bar of %s' % bar[0], v.titles(), want)
    v.dock('Terminal'); t.ok('it follows the active window', wait(lambda: v.titles() == ['Xevyron OS', *BARS['terminal'], 'Window', 'Help']), v.titles()); t.shot(v, 'menu-bar')
    for p, bar in BARS.items(): # Quit in the menu of each program
        if v.titles()[1] != bar[0]: v.dock(bar[0]); wait(lambda: v.titles()[1] == bar[0], 4)
        n = len(v.windows()); v.menu(bar[0], 'Quit ' + bar[0]); t.ok('%s: Quit in its menu' % bar[0], wait(lambda: len(v.windows()) < n, 5), v.windows())
    t.eq('all programs have ended', v.windows(), []); t.eq('the menu bar is the one of the desktop again', v.titles()[1:4], ['Finder', 'File', 'Edit'])

@group()
def menus(t):
    """How menus behave, and that their entries do what they say."""
    v = t.desktop(); w = start(v, '/apps/terminal', 'Terminal'); rows = lambda: v.texts(part='menu')
    v.press('Shell', part='bar'); t.ok('a click opens a menu', 'System Information' in rows(), rows()); t.shot(v, 'menu-open')
    x, y, tw, h, _ = v.find('Edit', part='bar'); v.move(x + tw // 2, y + 8); t.ok('the pointer moves on to the next menu', wait(lambda: 'Find…' in rows() and 'System Information' not in rows()), rows())
    v.key('esc'); t.eq('Esc closes it', rows(), []); v.press('Shell', part='bar'); v.press('Shell', part='bar'); t.eq('a second click closes it', rows(), [])
    v.press('Shell', part='bar'); v.click(1400, 600); t.eq('a click elsewhere closes it', rows(), [])
    v.menu('Shell', 'System Information'); t.ok('System Information shows the system in the Terminal', wait(lambda: any('Kernel' in x for x in v.texts())), v.texts())
    v.menu('Shell', 'Clear'); t.ok('Clear empties the Terminal', wait(lambda: not any('Kernel' in x for x in v.texts())), v.texts())
    size = lambda: re.search(r'(\d+)×(\d+)', ' '.join(v.texts())); a = int(size()[1]); v.menu('View', 'Bigger Text'); t.ok('Bigger Text', wait(lambda: int(size()[1]) < a), size()); v.menu('View', 'Default Size'); t.ok('Default Size', wait(lambda: int(size()[1]) == a), size())
    x, y, tw, h, _ = v.find('File', part='bar'); v.move(x + tw // 2, y + 8); v.button(True); time.sleep(.45); r = v.find('New Tab', part='menu'); v.move(r[0] + 20, r[1] + 8); v.button(False); t.ok('press, drag and release chooses an entry', wait(lambda: v.texts().count('~ — sh') == 2), v.texts())
    v.key('f10'); t.ok('F10 opens the first menu', 'About This Xevyron OS' in rows(), rows()); v.key('right', 'right'); t.ok('arrow keys change the menu', 'New Window' in rows(), rows()); v.key('down', 'up', 'ret'); t.ok('Enter chooses', wait(lambda: sum('Terminal' in w['title'] for w in v.windows()) == 2), v.windows())
    v.menu('Terminal', 'Quit Terminal'); t.ok('Quit closes all windows of the program', wait(lambda: not v.windows()), v.windows())
    start(v, '/apps/editor', 'Untitled'); v.press('Edit', part='bar'); v.press('Undo', part='menu'); t.ok('a grey entry does nothing', 'Undo' in rows()); v.key('esc'); v.key('alt-f4'); v.gone('Untitled')
    start(v, '/apps/files /sys/help', 'help'); v.menu('View', 'as List'); t.ok('as List', v.sees('Date Modified')); v.menu('View', 'Sort By', 'Size'); size = [x[4] for x in v.read() if x[4].endswith('.html')]
    want = [l.split()[-1] for l in sorted(ls(v, '/sys/help', '-l').splitlines(), key=lambda l: -int(re.findall(r'\d+', l)[0]) if re.findall(r'\d+', l) else 0) if '.html' in l]
    t.ok('submenu: sorted by size', sorted(size) == sorted(want) and len(size) == 4, (size, want)); t.ok('the choice is kept', 'finder=12' in conf(v), conf(v)); v.key('alt-f4'); v.gone('help')
    v.menu('Xevyron OS', 'About This Xevyron OS'); t.ok('About This Xevyron OS', v.window('About')); v.key('alt-f4'); v.menu('Xevyron OS', 'System Settings…'); t.ok('System Settings…', v.window('System Settings')); v.key('alt-f4')
    v.menu('Xevyron OS', 'Force Quit…'); t.ok('Force Quit… opens the System Monitor', v.window('System Monitor')); v.key('alt-f4'); v.menu('Xevyron OS', 'Applications…'); t.ok('Applications…', v.sees('Calculator', part='panel')); v.key('esc')
    for l, b in (('Restart…', 'Restart'), ('Shut Down…', 'Shut Down')): v.menu('Xevyron OS', l); t.ok('%s asks first' % l, v.sees(b, part='dialog'), v.texts(part='dialog')); v.press('Cancel', part='dialog'); t.ok('and can be cancelled', v.unseen('Cancel', part='dialog'))
    v.menu('Finder', 'About Finder'); t.ok('About Finder', v.sees('Part of Xevyron OS', part='dialog')); t.shot(v, 'about-app'); v.press('OK', part='dialog')
    for l, title in (('Xevyron OS Help', 'Xevyron OS'), ('Keyboard Shortcuts', 'Keyboard'), ('Terminal Commands', 'Terminal')): v.menu('Help', l); w = v.window(title); t.ok('Help: %s' % l, w); v.key('alt-f4'); v.gone(w['title'])
    v.menu('Go', 'Downloads'); t.ok('Go menu of the desktop', v.window('Downloads')); v.key('alt-f4'); v.gone('Downloads')
    v.click(700, 500, b='right'); v.context('New Folder'); time.sleep(.3); v.type('Plans\n'); t.ok('context menu of the desktop: New Folder with a name', wait(lambda: 'Plans' in ls(v, '/home/Desktop')), ls(v, '/home/Desktop')); t.ok('its icon is there', v.sees('Plans', part='desktop'))
    v.press('Plans', part='desktop', b='right'); v.context('Rename'); time.sleep(.3); v.key('ctrl-a'); v.type('Ideas\n'); t.ok('Rename', wait(lambda: 'Ideas' in ls(v, '/home/Desktop')), ls(v, '/home/Desktop'))
    v.press('Ideas', part='desktop', n=2); t.ok('double click opens it', v.window('Ideas')); v.key('alt-f4'); v.gone('Ideas'); v.press('Ideas', part='desktop'); v.menu('File', 'Move to Trash'); t.ok('Move to Trash', wait(lambda: 'Ideas' in ls(v, '/home/.Trash')), ls(v, '/home/.Trash'))
    v.menu('View', 'Show Widgets'); t.ok('widgets can be hidden', wait(lambda: not v.texts(part='widget')), v.texts(part='widget')); v.menu('View', 'Show Widgets'); t.ok('and shown', v.sees('Uptime', part='widget'))

@group()
def dock(t):
    v = t.desktop(); W, H = v.size; names = lambda: v.texts(part='dock')
    first = ['Finder', 'Applications', 'Terminal', 'Text Editor', 'Web Viewer', 'Paint', 'Calculator', 'System Monitor', 'System Settings', 'Trash']; t.eq('icons in the Dock', names(), first)
    r = v.read(part='dock'); t.near('it is in the middle', (r[0][0] + r[-1][0] + r[-1][2],), (W,), 2); t.ok('and floats above the lower edge', H - 40 < r[0][1] + r[0][3] < H - 8, r[0]); before = t.shot(v, 'dock')
    x, y, w, h, _ = v.find('Paint', part='dock'); v.move(x + w // 2, y + 20); time.sleep(.35); big = v.read(part='dock'); t.ok('the name appears above the icon', [q[4] for q in big].count('Paint') == 2, big)
    wide = next(q for q in big if q[4] == 'Paint'); t.ok('icons grow under the pointer', wide[2] > w + 8, (wide, w)); t.shot(v, 'dock-hover'); v.move(700, 400); time.sleep(.3)
    for n, title in (('Finder', 'Home'), ('Terminal', 'Terminal'), ('Text Editor', 'Untitled'), ('Web Viewer', 'Web Viewer'), ('Paint', 'Untitled'), ('Calculator', 'Calculator'), ('System Monitor', 'System Monitor'), ('System Settings', 'System Settings')):
        k = len(v.windows()); v.dock(n); t.ok('%s starts from the Dock' % n, wait(lambda: len(v.windows()) == k + 1) and title in v.windows()[0]['title'], v.windows())
    v.move(20, 600); time.sleep(.5); after = t.shot(v, 'dock-running'); a, b = picture(before), picture(after)
    dot = lambda im, q: sum(im.getpixel((q[0] + q[2] // 2, q[1] + 61 - 5 + d))[1] for d in (0, 1)) / 2
    lit = [q[4] for q in v.read(part='dock') if dot(b, q) > dot(a, q) + 40]; t.eq('a dot marks the running programs', lit, [n for n in first if n not in ('Applications', 'Trash')])
    v.dock('Calculator'); t.ok('the icon of a running program activates its window', wait(lambda: focused(v) == 'Calculator') and len(v.windows()) == 8, v.windows()); v.dock('Calculator'); t.ok('a second click minimises it', wait(lambda: 'minimized' in v.window('Calculator')['state']), v.windows())
    v.dock('Calculator', nth=-1); t.ok('its picture in the Dock restores it', wait(lambda: focused(v) == 'Calculator'), v.windows())
    v.dock('Calculator', b='right'); m = v.texts(part='menu'); t.ok('context menu of a program', all(x in m for x in ('Calculator', 'New Window', 'Keep in Dock', 'Hide', 'Quit')), m); t.shot(v, 'dock-menu'); v.context('Keep in Dock'); v.dock('Calculator', b='right'); v.context('Quit')
    t.ok('taken out of the Dock it is gone after it ends', wait(lambda: 'Calculator' not in names()), names()); t.ok('and stays out', 'calculator' not in re.search(r'^dock=(.*)$', conf(v), re.M)[1], conf(v))
    v.sh('/apps/snake &'); v.window('Snake'); t.ok('a running program without a fixed place shows up', v.sees('Snake', part='dock')); v.dock('Snake', b='right'); v.context('Keep in Dock'); v.key('alt-f4'); v.gone('Snake'); t.ok('and stays when asked to', v.sees('Snake', part='dock'))
    a, b = v.find('Paint', part='dock'), v.find('Terminal', part='dock'); v.drag(a[0] + a[2] // 2, a[1] + 25, b[0] + 6, b[1] + 25, 14); v.move(700, 400); t.ok('icons can be moved', wait(lambda: names().index('Paint') < names().index('Terminal')), names())
    v.dock('Trash'); t.ok('Trash opens', v.window('Trash')); v.key('alt-f4')
    v.sh('echo drop > /home/Documents/drop.txt; echo gone > /home/Documents/old.txt'); [v.key('meta_l-q') or time.sleep(.3) for _ in range(12) if v.windows()]; t.eq('Super+Q ends one program after the other', v.windows(), []); start(v, '/apps/files /home/Documents', 'Documents')
    a = v.find('drop.txt'); b = v.find('Text Editor', part='dock'); v.drag(a[0] + a[2] // 2, a[1] - 40, b[0] + b[2] // 2, b[1] + 25, 14); t.ok('a file dropped on a program is opened by it', v.window('drop.txt')); v.key('alt-f4'); v.gone('drop.txt')
    a = v.find('old.txt'); b = v.find('Trash', part='dock'); v.drag(a[0] + a[2] // 2, a[1] - 40, b[0] + b[2] // 2, b[1] + 25, 14); t.ok('a file dropped on the Trash is moved there', wait(lambda: 'old.txt' in ls(v, '/home/.Trash')), ls(v, '/home/.Trash'))
    v.dock('Trash', b='right'); v.context('Empty Trash…'); v.press('Empty Trash', part='dialog'); t.ok('Empty Trash… empties it after a question', wait(lambda: 'old.txt' not in ls(v, '/home/.Trash')), ls(v, '/home/.Trash'))
    v.dock('Applications'); t.ok('Applications opens the overview', v.sees('Snake', part='panel')); v.press('Games', part='panel'); time.sleep(.2); p = v.texts(part='panel'); t.ok('a category shows its programs', 'Snake' in p and 'Paint' not in p, p); t.shot(v, 'applications')
    v.type('welc'); t.ok('the search finds files too', v.sees('Welcome.txt', part='panel'), v.texts(part='panel')); v.press('Welcome.txt', part='panel'); t.ok('and opens them', v.window('Welcome.txt')); v.dock('Applications'); v.sees('All', part='panel'); v.click(40, 500); t.ok('a click elsewhere closes the overview', wait(lambda: not v.texts(part='panel')), v.texts(part='panel'))

# ---------------------------------------------------------------- random operation
def monkey(t, seed, seconds, programs, area=None):
    """Clicks, drags, wheel and keys at random places. Nothing may crash; at the end everything still works."""
    v = t.desktop(limit=seconds + 45); rnd = random.Random(seed); n = 0; W, H = v.size; end = time.time() + seconds
    for p in programs: v.sh('/apps/%s &' % p)
    keys = ['ret', 'esc', 'tab', 'up', 'down', 'left', 'right', 'delete', 'backspace', 'spc', 'home', 'end', 'pgup', 'pgdn', 'f2', 'f3', 'f10', 'ctrl-a', 'ctrl-c', 'ctrl-v', 'ctrl-x', 'ctrl-z', 'ctrl-shift-z', 'ctrl-f', 'ctrl-n', 'ctrl-o', 'ctrl-1', 'ctrl-2', 'ctrl-3', 'ctrl-equal', 'ctrl-minus',
            'alt-tab', 'meta_l-d', 'meta_l-left', 'meta_l-right', 'meta_l-up', 'meta_l-down', 'meta_l-m', 'meta_l-h', 'meta_l', 'alt-left', 'alt-right']
    while time.time() < end:
        n += 1; x, y = rnd.randrange(W), rnd.randrange(H); k = rnd.random()
        if area and rnd.random() < .5: x, y = rnd.randrange(area[0], area[2]), rnd.randrange(area[1], area[3])
        if k < .5: v.click(x, y, n=rnd.choice((1, 1, 2)))
        elif k < .6: v.click(x, y, b='right')
        elif k < .7: v.drag(x, y, rnd.randrange(W), rnd.randrange(H), 4)
        elif k < .75: v.move(x, y); v.wheel(rnd.random() < .5, 2)
        elif k < .95: v.key(rnd.choice(keys))
        else: v.type(rnd.choice(('abc', '12+3', 'ls', '/home', 'Test')))
        if b'Restarting' in v.log[-300:] or v.p.poll() is not None: break
    bad = [l for l in v.sh('dmesg', 20).splitlines() if 'segfault' in l or 'fault' in l.lower()]
    t.ok('%d random actions with %s: no program has crashed' % (n, ', '.join(programs)), not bad, bad); t.eq('the desktop was started only once', v.log.count(b'ready after'), 1)
    for _ in range(4): v.key('esc')
    v.sh('/apps/calculator &'); t.ok('and still opens windows', v.window('Calculator'))

@group(90)
def monkey_1(t): monkey(t, 1, 30, ('files', 'terminal', 'editor'), (300, 800, 1140, 890))
@group(90)
def monkey_2(t): monkey(t, 2, 30, ('settings', 'monitor', 'calculator'), (0, 0, 1440, 60))
@group(90)
def monkey_3(t): monkey(t, 3, 30, ('paint', 'browser', 'player', 'snake', 'studio'))

# ---------------------------------------------------------------- menu bar symbols, Control Center, notifications
@group()
def panels(t):
    v = t.desktop(extra=vm.sound('none')); W, H = v.size; pan = lambda: v.texts(part='panel'); vol = lambda: int(re.search(r'\d+', v.sh('volume'))[0]); mean = lambda name: [sum(c) / len(c) for c in zip(*picture(t.shot(v, name)).crop((400, 100, 1300, 700)).resize((90, 60)).getdata())]
    v.press(':speaker*', part='bar'); t.ok('volume symbol: shows the sound device', v.sees('Sound', part='panel') and v.sees('Output', part='panel'), pan())
    x, y, w, h, _ = v.find(':slider*', part='panel'); v.click(x + w // 4, y + h // 2); t.becomes('a click on the slider sets the volume', lambda: (vol(),), (25,), 5); v.drag(x + w // 4, y + h // 2, x + w * 3 // 4, y + h // 2); t.becomes('and it can be dragged', lambda: (vol(),), (75,), 5); t.shot(v, 'panel-sound')
    v.press(':speaker*', part='bar'); t.ok('a second click closes the panel', wait(lambda: not pan()), pan())
    v.press(':network', part='bar'); p = pan(); t.ok('network symbol: the real addresses', all(a in p for a in ('10.0.2.15', '10.0.2.2', '10.0.2.3', 'Connected')) and '10.0.2.15' in v.sh('ifconfig'), p); t.shot(v, 'panel-network')
    v.press(':plug', part='bar'); t.ok('power symbol: says that there is no battery', v.sees('This computer has no battery', part='panel'), pan())
    v.press(':controls', part='bar'); t.ok('Control Center', v.sees('Dark Mode', part='panel') and '10.0.2.15' in pan(), pan()); time.sleep(.3); t.shot(v, 'control-center')
    v.press('Dark Mode', part='panel'); t.ok('Dark Mode switches the appearance', wait(lambda: 'theme=light' in conf(v)), conf(v)); time.sleep(.3); t.shot(v, 'control-center-light'); v.press('Dark Mode', part='panel'); t.ok('and back', wait(lambda: 'theme=dark' in conf(v)), conf(v)); time.sleep(.4)
    a = mean('screen-normal'); v.press('Night Light', part='panel'); time.sleep(.9); b = mean('screen-night'); t.ok('Night Light takes blue out of the picture', b[2] < a[2] * .8 and b[0] > a[0] * .9, (a, b)); v.press('Night Light', part='panel'); time.sleep(.9)
    x, y, w, h, _ = v.find(':slider*', part='panel', nth=0); v.click(x + 8, y + h // 2); time.sleep(.9); c = mean('screen-dim'); t.ok('the brightness slider makes the screen darker', sum(c) < sum(a) * .5, (a, c)); v.click(x + w - 4, y + h // 2); time.sleep(.9); d = mean('screen-bright'); t.ok('and brighter again', abs(sum(d) - sum(a)) < 6, (a, d))
    v.press('Do Not Disturb', part='panel'); v.key('esc'); wait(lambda: not pan()); v.key('meta_l-s'); time.sleep(.6); t.ok('Do Not Disturb keeps notifications away', not v.texts(part='note'), v.texts(part='note'))
    v.press(':controls', part='bar'); v.press('Do Not Disturb', part='panel'); v.press('Screenshot', part='panel'); t.ok('a notification appears', v.sees('Screenshot saved', part='note'), v.texts(part='note')); t.shot(v, 'notification'); t.ok('the pictures are in the folder', wait(lambda: ls(v, '/home/Pictures').count('Screenshot') == 2), ls(v, '/home/Pictures'))
    v.press('Screenshot saved', part='note'); t.ok('a click dismisses it', wait(lambda: not v.texts(part='note')), v.texts(part='note'))
    v.sh('notify Long /home/%s.txt' % ('ä' * 90)); t.ok('a text that is too long is cut off', v.sees('Long', part='note') and any(x.endswith('ä…') for x in v.texts(part='note')), v.texts(part='note')); v.press('Long', part='note'); wait(lambda: not v.texts(part='note'))
    import datetime as D; n = D.datetime.now(D.timezone.utc); v.press('%s*' % n.strftime('%a'), part='bar', nth=0); p = pan(); t.ok('the clock opens the calendar with the current month', n.strftime('%B %Y') in p, p); t.ok('and the last notifications', p.count('Screenshot saved') == 2, p); time.sleep(.3); t.shot(v, 'calendar'); v.key('meta_l-s'); t.ok('a new one is added to the open list and covers nothing', wait(lambda: pan().count('Screenshot saved') == 3) and not v.texts(part='note'), (pan(), v.texts(part='note')))
    v.press(':network', part='bar'); v.key('meta_l-s'); v.sees('Screenshot saved', part='note'); q = [r for r in v.read(part='note') if r[4] == 'Screenshot saved'][0]; t.ok('beside another open panel there is room for it', q[0] + 344 - 66 <= min(r[0] for r in v.read(part='panel')) + 20, (q, v.read(part='panel'))); time.sleep(.4); t.shot(v, 'notification-beside'); v.press('%s*' % n.strftime('%a'), part='bar', nth=0); t.ok('opening the list takes the notification away', wait(lambda: not v.texts(part='note')) and pan().count('Screenshot saved') == 4, v.texts(part='note'))
    first = (n.replace(day=1) + D.timedelta(32)).replace(day=1); v.press(':chevron.right', part='panel'); t.ok('next month', first.strftime('%B %Y') in pan(), pan()); v.click(500, 600)
    old = vol(); v.key('volumedown', 'volumedown'); t.becomes('volume keys', lambda: (vol(),), (old - 12,), 1); t.ok('show the volume', bool(v.read(part='dialog')), v.texts(part='dialog')); v.key('audiomute'); t.ok('mute key', wait(lambda: 'muted' in v.sh('volume')), v.sh('volume')); v.key('audiomute')
    t.ok('the volume is kept for the next start', wait(lambda: 'volume=%d' % vol() in conf(v), 4), conf(v))
    v.key('ctrl-spc'); v.type('calcu'); t.ok('Ctrl+Space and typing finds a program', v.sees('Calculator', part='panel')); v.key('ret'); t.ok('Enter starts it', v.window('Calculator')); v.key('alt-f4')
    p = v.texts(part='widget'); m = [int(x) for x in re.findall(r'\d+', v.sh('free'))]; used = [int(x[:-1]) for x in p if re.fullmatch(r'\d+%', x)]; t.ok('widgets show processor, memory, disk and running time', len(used) == 3 and 'Uptime' in p and any(x.endswith('min') for x in p), p)
    far = []
    def agree(): # both are looked at together, and the widget is renewed every few seconds only
        m = [int(x) for x in re.findall(r'\d+', v.sh('free'))]; u = [int(x[:-1]) for x in v.texts(part='widget') if re.fullmatch(r'\d+%', x)]; far.append((u, m)); return any(abs(u[1] - 100 * b / a) <= 2 for a in m for b in m if a > 400000 and b < a)
    t.ok('the memory shown is the real one', wait(agree), far)

@group()
def battery(t):
    """A firmware table that describes a battery, as in a notebook."""
    f = os.path.join(TMP, 'battery-%d.aml' % os.getpid()); open(f, 'wb').write(bytes.fromhex('5B820F' + 'BAT0'.encode().hex() + '08' + '_HID'.encode().hex() + '0C41D00C0A')) # Device (BAT0) { Name (_HID, EisaId ("PNP0C0A")) }
    v = t.desktop(extra=['-acpitable', 'sig=SSDT,rev=2,data=' + os.path.relpath(f).replace('\\', '/')]); t.ok('the menu bar shows a battery', v.sees(':battery', part='bar'), v.texts(part='bar')); v.press(':battery', part='bar', nth=0); t.ok('its panel says what is known', v.sees('Charge level not available', part='panel'), v.texts(part='panel')); t.ok('fastfetch too', 'battery present' in v.sh('fastfetch')); time.sleep(.3); t.shot(v, 'panel-battery'); v.close()
    open(f, 'wb').write(bytes.fromhex('5B8218' + 'BAT0'.encode().hex() + '08' + '_HID'.encode().hex() + '0C41D00C0A' + '1408' + '_STA'.encode().hex() + '00A400')) # the same with Method (_STA) { Return (Zero) }, as in many desktop computers
    v = t.vm(cmdline='nogui', extra=['-acpitable', 'sig=SSDT,rev=2,data=' + os.path.relpath(f).replace('\\', '/')]); v.shell_ready(); t.ok('a battery that is described as missing is not shown', ' SSDT' in v.sh('dmesg') and 'battery' not in v.sh('fastfetch'), v.sh('fastfetch')); v.close(); discard(f)

# ---------------------------------------------------------------- Finder
FILES = 'mkdir -p /home/T/sub; echo alpha text > /home/T/a.txt; echo beta > /home/T/b.txt; seq 1 5000 > /home/T/numbers.txt; echo "<h1>Page</h1>" > /home/T/page.html; echo secret > /home/T/.hidden'
@group()
def finder_look(t):
    """Moving around and looking at things."""
    v = t.desktop(); v.sh(FILES); v.dock('Finder'); v.window('Home'); title = lambda: focused(v)
    for name in ('Applications', 'Desktop', 'Documents', 'Downloads', 'Pictures', 'Music', 'Home', 'Xevyron OS', 'Trash', 'Recents'): v.press(name, nth=0 if name in ('Recents', 'Applications') else -1, where=lambda r: r[0] < 440); t.becomes('sidebar: %s' % name, title, name)
    v.press(':chevron.left', nth=0); t.becomes('back button', title, 'Trash'); v.press(':chevron.right', nth=0); t.becomes('forward button', title, 'Recents'); t.ok('Recents shows new files', v.sees('numbers.txt'), v.texts())
    v.key('ctrl-l'); v.sees('Go to the folder:'); v.key('ctrl-a'); v.type('/home/T\n'); t.becomes('Go to Folder…', title, 'T'); t.shot(v, 'finder-grid'); n = v.texts(); t.ok('all files are shown, the hidden one is not', all(x in n for x in ('sub', 'a.txt', 'b.txt', 'numbers.txt', 'page.html')) and '.hidden' not in n, n)
    v.key('ctrl-h'); t.ok('hidden files on demand', v.sees('.hidden')); v.key('ctrl-h'); v.press('a.txt', dy=-40); t.ok('a click selects', v.sees('1 of 5 selected, 11 bytes', timeout=2) or v.sees('1 of 5 selected*', timeout=2), v.texts())
    v.key('spc'); t.ok('Space: Quick Look shows the text', v.sees('alpha text')); time.sleep(.3); t.shot(v, 'finder-quicklook'); v.key('right'); t.ok('arrow key: the next file', v.sees('beta')); v.key('esc'); t.ok('Esc closes it', v.unseen('beta'))
    v.press(':list'); t.ok('list view', v.sees('Date Modified') and v.sees('24 KB', timeout=2) or '23.3 KB' in v.texts(), v.texts()); v.press('Size', nth=0); v.press('Size', nth=0); o = [r[4] for r in sorted(v.read(), key=lambda r: r[1]) if r[4] in ('a.txt', 'b.txt', 'numbers.txt', 'page.html')]; t.eq('a click on a column sorts, a second one reverses', o, ['b.txt', 'a.txt', 'page.html', 'numbers.txt']); t.shot(v, 'finder-list')
    v.press('Name', nth=0); v.type('pag'); t.ok('typing selects by name', v.sees('1 of 5 selected*'), v.texts()); v.key('ctrl-i'); w = v.window('page.html'); t.ok('Get Info', v.sees('Where:') and '15 B (15 bytes)' in v.texts() or 'Web Page' in v.texts(), v.texts()); t.shot(v, 'finder-info'); v.key('alt-f4'); v.gone('page.html Info')
    v.press('sub', n=2); t.becomes('double click opens a folder', title, 'sub'); t.ok('an empty folder says so', v.sees('This folder is empty')); v.key('backspace'); t.becomes('Backspace goes up', title, 'T'); v.press('Home', where=lambda r: r[1] > 600); t.becomes('the path at the bottom can be clicked', title, 'Home')
    v.key('ctrl-f'); v.type('numb'); t.ok('search finds files in folders below', v.sees('numbers.txt'), v.texts()); v.key('esc'); t.ok('Esc ends the search', v.unseen('numbers.txt')); v.key('ctrl-1')
    v.sh('mkdir /home/Many; touch ' + ' '.join('/home/Many/f%02d' % i for i in range(60))); v.sh('/apps/files /home/Many &'); v.window('Many'); a = v.texts(); w = v.window('Many'); v.move(w['x'] + 500, w['y'] + 300); v.wheel(False, 14); t.ok('a long folder scrolls', wait(lambda: 'f59' in v.texts() and 'f59' not in a), v.texts()); v.key('alt-f4'); v.gone('Many')
    v.press('Applications', where=lambda r: r[0] < 440); v.press('Calculator', n=2, dy=-40); t.ok('programs start from Applications', v.window('Calculator')); v.key('alt-f4'); v.press('Pictures', where=lambda r: r[0] < 440); v.key('meta_l-s'); v.sees('Screenshot'); time.sleep(.8); t.shot(v, 'finder-pictures')

@group()
def finder_files(t):
    """Everything that changes files."""
    v = t.desktop(); v.sh(FILES); start(v, '/apps/files /home/T', 'T'); d = lambda p='/home/T': ls(v, p).split('\n') if p else ''; has = lambda name, p='/home/T': name in ls(v, p)
    v.menu('File', 'New Folder'); time.sleep(.3); v.type('box\n'); t.ok('New Folder', wait(lambda: has('box')), ls(v, '/home/T')); v.menu('File', 'New Text File'); time.sleep(.3); v.type('note\n'); t.ok('New Text File', wait(lambda: has('note')), ls(v, '/home/T'))
    v.press('a.txt', dy=-40); v.key('f2'); time.sleep(.2); v.type('renamed\n'); t.ok('Rename keeps the ending', wait(lambda: has('renamed.txt') and not has('a.txt')), ls(v, '/home/T'))
    v.press('b.txt', dy=-40); v.key('f2'); time.sleep(.2); v.type('renamed\n'); t.ok('a name that is taken is refused with a message', v.sees('The name “renamed.txt” is already taken.'), v.texts()); v.key('ret'); v.key('esc'); t.ok('and nothing is lost', has('b.txt') and has('renamed.txt'))
    v.press('sub', dy=-40); v.key('ctrl-c'); v.press('sub', dy=-40, n=2); v.window('sub'); v.key('ctrl-v'); t.ok('a folder is not copied into itself', v.sees('be put into itself.') and ls(v, '/home/T/sub').strip() == '', v.texts()); v.key('ret', 'backspace'); v.window('T')
    v.press('renamed.txt', dy=-40); v.key('ctrl-c', 'ctrl-v'); t.ok('copy and paste makes a second file', wait(lambda: sum('renamed' in x for x in ls(v, '/home/T').split('\n')) == 2 or ls(v, '/home/T').count('renamed') == 2), ls(v, '/home/T')); v.key('ctrl-z'); t.ok('Undo removes the copy', wait(lambda: ls(v, '/home/T').count('renamed') == 1), ls(v, '/home/T'))
    v.press('b.txt', dy=-40); v.key('ctrl-d'); t.ok('Duplicate', wait(lambda: ls(v, '/home/T').count('b') >= 3), ls(v, '/home/T'))
    v.press('renamed.txt', dy=-40); v.key('ctrl-x'); v.press('sub', dy=-40, n=2); v.window('sub'); v.key('ctrl-v'); t.ok('cut and paste moves', wait(lambda: has('renamed.txt', '/home/T/sub') and not has('renamed.txt')), ls(v, '/home/T/sub')); v.key('ctrl-z'); t.ok('Undo brings it back', wait(lambda: has('renamed.txt')), ls(v, '/home/T')); v.key('backspace'); v.window('T')
    def drag(a, b, bpart=None, ctrl=False, dy=-40): x, y, w, h, _ = v.find(a); X, Y, W, H, _ = v.find(b, part=bpart) if bpart else v.find(b, where=lambda r: (r[0] < 440) == (dy == 0)); v.hold('ctrl') if ctrl else 0; v.drag(x + w // 2, y - 40, X + W // 2, Y + H // 2 + dy, 14); v.hold('ctrl', False) if ctrl else 0
    drag('b.txt', 'box'); t.ok('drag into a folder moves', wait(lambda: has('b.txt', '/home/T/box')), ls(v, '/home/T/box')); drag('numbers.txt', 'box', ctrl=True); t.ok('with Ctrl it copies', wait(lambda: has('numbers.txt', '/home/T/box') and has('numbers.txt')), ls(v, '/home/T/box')); t.eq('the copy is complete', v.sh('wc -c < /home/T/box/numbers.txt'), v.sh('wc -c < /home/T/numbers.txt'))
    drag('page.html', 'Downloads', dy=0); t.ok('drag to the sidebar', wait(lambda: has('page.html', '/home/Downloads')), ls(v, '/home/Downloads'))
    v.press('renamed.txt', dy=-40); v.key('delete'); t.ok('Delete moves to the Trash', wait(lambda: has('renamed.txt', '/home/.Trash') and not has('renamed.txt')), ls(v, '/home/.Trash')); v.key('ctrl-z'); t.ok('Undo Move to Trash', wait(lambda: has('renamed.txt')), ls(v, '/home/T')); v.press('renamed.txt', dy=-40); v.key('delete'); wait(lambda: not has('renamed.txt'))
    v.press('Trash', where=lambda r: r[0] < 440); v.window('Trash'); v.press('renamed.txt', dy=-40, b='right'); t.shot(v, 'finder-trash'); v.context('Put Back'); t.ok('Put Back', wait(lambda: has('renamed.txt')), ls(v, '/home/T'))
    v.sh('echo x > /home/T/junk1; echo y > /home/T/junk2'); v.press('Home', where=lambda r: r[0] < 440 and r[1] < 600); v.press('T', dy=-40, n=2, where=lambda r: r[0] > 440 and r[1] > 170); v.window('T'); v.sees('junk1'); v.press('junk1', dy=-40); v.hold('ctrl'); v.press('junk2', dy=-40); v.hold('ctrl', False); t.ok('Ctrl adds to the selection', v.sees('2 of*'), v.texts()); v.press('junk2', dy=-40, b='right'); v.context('Move to Trash'); t.ok('several items at once', wait(lambda: not has('junk')), ls(v, '/home/T'))
    v.menu('Go', 'Trash'); v.window('Trash'); v.press('junk1', dy=-40); v.key('delete'); v.sees('Delete this item for good?'); v.press('Delete'); t.ok('Delete Immediately asks, then deletes', wait(lambda: not has('junk1', '/home/.Trash')), ls(v, '/home/.Trash')); v.press('Empty…'); v.sees('Empty the Trash?'); time.sleep(.2); t.shot(v, 'finder-empty'); v.press('Empty Trash', nth=-1); t.ok('Empty Trash', wait(lambda: not has('junk2', '/home/.Trash')), ls(v, '/home/.Trash'))
    v.menu('Go', 'Back'); v.window('T'); v.sh('touch /home/T/fromshell'); t.ok('files made elsewhere appear by themselves', v.sees('fromshell'))
    w = v.window('T'); v.click(w['x'] + w['w'] - 60, w['y'] + w['h'] - 60, b='right'); v.context('Open Terminal Here'); v.window('Terminal'); t.ok('Open Terminal Here', wait(lambda: any('T $' in x for x in v.texts())), v.texts()); v.key('alt-f4'); v.gone('Terminal')
    v.press('renamed.txt', dy=-40, b='right'); v.context('Open With', 'Text Editor'); t.ok('Open With', v.window('renamed.txt')); v.key('alt-f4'); v.gone('renamed.txt'); start(v, '/apps/files /home/T/box', 'box'); v.menu('Window', 'Tile Right')
    v.key('alt-tab'); v.menu('Window', 'Tile Left'); time.sleep(.4); a = v.find('renamed.txt'); w = v.window('box'); v.drag(a[0] + 20, a[1] - 40, w['x'] + w['w'] - 80, w['y'] + w['h'] - 100, 14); t.ok('drag from one window to another', wait(lambda: has('renamed.txt', '/home/T/box')), ls(v, '/home/T/box')); time.sleep(.3); t.shot(v, 'finder-two')

# ---------------------------------------------------------------- Terminal
PROMPT = 'user@xevyron '
def screen(v):
    """The lines of the Terminal, without title and tabs."""
    w = next(w for w in v.windows() if 'focused' in w['state']); return [r[4] for r in v.read() if r[0] == w['x'] + 12 and r[2] > 200]
def typed(v, cmd, timeout=6):
    """Type a command into the Terminal, return the lines it printed."""
    v.type('clear\n'); wait(lambda: len(screen(v)) == 1, 4); v.type(cmd + '\n'); wait(lambda: (lambda s: len(s) > 1 and s[-1].startswith(PROMPT) and s[-1].endswith('$'))(screen(v)), timeout); return screen(v)[1:-1]
@group()
def terminal(t):
    v = t.desktop(mem=700); start(v, '/apps/terminal', 'Terminal'); T_ = lambda c: typed(v, c)
    h = T_('help'); t.ok('help lists the commands in groups', all(any(x in l for l in h) for x in ('fastfetch', 'mkdir', 'uptime', 'whoami', 'Files')), h); t.shot(v, 'terminal-help')
    t.eq('pwd', T_('pwd'), ['/home']); t.eq('mkdir, cd', T_('mkdir work && cd work && pwd'), ['/home/work']); t.eq('the prompt shows the folder', screen(v)[-1], 'user@xevyron ~/work $')
    t.eq('touch, ls', T_('touch one two && ls'), ['one  two']); t.eq('echo and cat', T_('echo hello world > one && cat one'), ['hello world']); t.eq('whoami', T_('whoami'), ['user']); u = T_('uname -a'); t.ok('uname', len(u) == 1 and 'Xevyron OS' in u[0] and 'x86_64' in u[0], u); u = T_('uptime'); t.ok('uptime', len(u) == 1 and re.search(r'up .*\d', u[0]), u)
    f = '\n'.join(T_('fastfetch')); time.sleep(.2); im = picture(t.shot(v, 'fastfetch')); val = lambda k: (re.search(r'%s: (.*)' % k, f) or [0, ''])[1]; version = v.sh('uname -a')
    t.ok('fastfetch shows logo and values', 'NNNN' in f and all(val(k) for k in ('OS', 'Kernel', 'Uptime', 'Shell', 'Display', 'CPU', 'GPU', 'Memory', 'Disk', r'Local IP \(eth0\)')), f); t.ok('fastfetch: version as reported by the kernel', re.search(r'(\d+\.\d+\.\d+)', val('OS'))[1] in version, (val('OS'), version))
    m = [float(x) for x in re.findall(r'([\d.]+) MB', val('Memory'))]; t.ok('fastfetch: memory of this machine (700 MB)', 660 < m[1] <= 700 and 20 < m[0] < 200, val('Memory')); t.eq('fastfetch: resolution', val('Display').split()[0], '1440x900'); t.eq('fastfetch: address', val(r'Local IP \(eth0\)'), '10.0.2.15/24')
    t.ok('fastfetch: in colour', len(set(p for p in im.resize((720, 450)).getdata() if max(p) - min(p) > 90)) > 60)
    v.sh('/apps/monitor &'); v.window('System Monitor'); v.key('ctrl-2'); v.sees('Model'); x = v.texts(); t.ok('fastfetch: the processor System Monitor shows', x[x.index('Model') + 1] in val('CPU'), (x, val('CPU'))); v.key('alt-f4'); v.gone('System Monitor')
    v.key('up'); time.sleep(.2); t.ok('arrow up: the last command', wait(lambda: screen(v)[-1].endswith('$ fastfetch')), screen(v)[-1:]); v.key('ctrl-c'); v.type('cat /home/Wel'); v.key('tab'); t.ok('Tab completes names', wait(lambda: screen(v)[-1].endswith('cat /home/Welcome.txt')), screen(v)[-1:]); v.key('ctrl-c')
    v.type('sleep 100\n'); time.sleep(.3); v.key('ctrl-c'); t.eq('Ctrl+C stops a program', T_('echo back'), ['back']); l = T_('seq 1 200'); t.ok('long output scrolls', l[-1] == '200', l[-3:]); w = v.window('Terminal'); v.move(w['x'] + 300, w['y'] + 300); v.wheel(True, 8); t.ok('the wheel shows earlier lines', wait(lambda: '160' in screen(v) and '200' not in screen(v)), screen(v)); v.type('x'); t.ok('typing jumps back to the end', wait(lambda: screen(v)[-1].endswith('$ x')), screen(v)[-2:]); v.key('ctrl-c')
    T_('echo select-me please'); x, y, W, H, _ = v.find('select-me please'); v.click(x + 30, y + 8, n=2); v.key('ctrl-shift-c'); t.becomes('double click selects a word, copy', lambda: v.sh('cat /tmp/.clipboard'), 'select-me'); v.drag(x + 1, y + 8, x + 16 * 8, y + 8); v.key('ctrl-shift-c'); t.becomes('drag selects', lambda: v.sh('cat /tmp/.clipboard'), 'select-me please')
    v.type('echo '); v.key('ctrl-shift-v', 'ret'); t.ok('paste', wait(lambda: screen(v).count('select-me please') == 2), screen(v)); T_('seq 1 60'); v.key('ctrl-shift-f'); v.type('41'); time.sleep(.3); v.key('ret'); t.ok('find scrolls to the text', wait(lambda: '41' in screen(v)), screen(v)); t.shot(v, 'terminal-find'); v.key('esc')
    v.key('ctrl-shift-t'); t.ok('a second tab', wait(lambda: v.texts().count('~/work — sh') >= 1 and v.texts().count('~ — sh') + v.texts().count('~/work — sh') == 2), v.texts()); v.type('cd /sys\n'); time.sleep(.3); v.press('~/work — sh', nth=0); t.ok('a click changes the tab, which is still where it was', wait(lambda: '41' in screen(v)), screen(v)); v.type('exit\n'); t.ok('exit closes the tab', wait(lambda: '/sys $' in screen(v)[-1]), screen(v)[-1:])
    v.menu('View', 'Light'); time.sleep(.4); w = v.window('Terminal'); p = picture(t.shot(v, 'terminal-light')).getpixel((w['x'] + 400, w['y'] + 400)); t.ok('light window on request', min(p) > 180, p); v.menu('View', 'Match System Appearance'); v.type('exit\n'); t.ok('the window closes with the last shell', v.gone('Terminal'))
    # the list behind "help" is complete
    cmds = {l.split('|')[0]: l.split('|') for l in v.sh('cat /sys/commands.list').splitlines() if '|' in l and l[0] != '#'}; progs = re.sub(r'\x1b\[[\d;]*m', '', v.sh('ls /bin')).split(); t.eq('every program is explained by help', sorted(p for p in progs if p not in cmds), [])
    built = ('help', 'echo', 'history', 'exit', 'cd'); t.eq('and every command listed exists', sorted(c for c in cmds if c not in progs and c not in built), []); t.ok('help NAME explains one', 'Create folders' in v.sh('help mkdir'), v.sh('help mkdir'))

# ---------------------------------------------------------------- programs
@group()
def editor(t):
    v = t.desktop(); v.sh('echo keep > /tmp/old.txt'); start(v, '/apps/editor /tmp/note.txt', 'note.txt'); cat = lambda p='/tmp/note.txt': v.sh('cat "%s"' % p)
    v.type('First line\nSecond [x] = 5;\n'); t.ok('unsaved changes are marked', v.sees('Edited*'), v.texts()); v.key('ctrl-z'); time.sleep(.1); v.key('ctrl-shift-z', 'ctrl-s'); t.becomes('typing, undo, redo and save', cat, 'First line\nSecond [x] = 5;\n')
    v.key('ctrl-a', 'ctrl-c', 'ctrl-end', 'ctrl-v', 'ctrl-s'); t.becomes('select all, copy and paste', lambda: v.sh('wc -l < /tmp/note.txt').strip(), '4'); v.key('ctrl-z'); v.key('ctrl-s'); t.becomes('Undo takes the paste back', lambda: v.sh('wc -l < /tmp/note.txt').strip(), '2')
    x, y, w, h, _ = v.find('First line'); v.click(x + 8 * 2, y + 8, n=2); v.type('Last'); v.key('ctrl-s'); t.becomes('double click selects a word, typing replaces it', cat, 'Last line\nSecond [x] = 5;\n')
    v.key('ctrl-f'); v.type('x'); v.sees('1 of 1', timeout=1); v.key('tab'); v.key('esc'); v.key('ctrl-end'); v.type('one two one two one'); v.key('ctrl-f'); v.key('ctrl-a'); v.type('one'); t.ok('find counts the places', v.sees('* of 3', timeout=1) or any(re.search(r'of 3|3 found', x) for x in v.texts()), v.texts()); t.shot(v, 'editor-find'); v.press(':field*', nth=-1); v.type('1'); v.press('All'); v.press('Done'); v.key('ctrl-s'); t.becomes('replace all', lambda: cat().split('\n')[-1], '1 two 1 two 1')
    v.key('ctrl-l'); v.sees('Go to line'); v.type('2\n'); t.ok('go to a line', v.sees('Line 2, Column 1'), v.texts()); v.key('alt-f4'); t.ok('a saved document closes at once', v.gone('note.txt'))
    start(v, '/apps/editor /tmp/note.txt', 'note.txt'); v.type('zz'); v.key('alt-f4'); t.ok('closing with changes asks', v.sees('Do you want to save*'), v.texts()); time.sleep(.3); t.shot(v, 'editor-unsaved'); v.press('Cancel'); time.sleep(.2); t.ok('Cancel keeps the window', v.window('note.txt')); v.key('alt-f4'); v.press("Don't Save"); t.ok("Don't Save closes", v.gone('note.txt')); t.ok('and changes nothing', 'zz' not in cat())
    start(v, '/apps/editor', 'Untitled'); v.type('brand new'); v.key('ctrl-s'); v.sees('Save As'); time.sleep(.2); t.shot(v, 'editor-save'); v.press('Downloads'); v.press('Downloads'); v.press(':field*'); v.key('ctrl-a'); v.type('mine.txt'); v.press('Save'); t.becomes('the save dialog: another folder, a name', lambda: cat('/home/Downloads/mine.txt'), 'brand new'); t.ok('the window has the name', v.window('mine.txt'))
    v.key('ctrl-shift-s'); v.sees('Save As'); v.key('ctrl-a'); v.type('/tmp/old.txt\n'); t.ok('an existing file is not replaced without a question', v.sees('This file exists*') and cat('/tmp/old.txt') == 'keep\n', v.texts()); v.key('ret'); t.becomes('and then it is', lambda: cat('/tmp/old.txt'), 'brand new'); v.type('!'); v.menu('File', 'Revert to Saved'); v.press('Revert'); t.ok('Revert', v.sees('brand new'), v.texts())
    v.key('ctrl-o'); v.sees('Open'); v.press('Home'); v.press('Welcome.txt', n=2); t.ok('Open… with a double click', v.window('Welcome.txt') or v.window('old.txt')); v.key('alt-f4'); time.sleep(.3)
    v.sh('echo "int main(void) { return 42; } /* text */" > /tmp/a.c; seq 1 3000 > /tmp/long.txt'); start(v, '/apps/editor /tmp/a.c', 'a.c'); time.sleep(.4); w = v.window('a.c'); c = lambda: len(set(p for p in box(v, w['x'] + 60, w['y'] + 56, 400, 40).getdata() if max(p) - min(p) > 60)); a = c(); v.menu('View', 'Syntax Colours'); time.sleep(.3); t.ok('program text is coloured, and it can be turned off', a > 30 and c() < 5, (a, c())); v.menu('View', 'Syntax Colours'); v.key('alt-f4'); v.gone('a.c')
    start(v, '/apps/editor /tmp/long.txt', 'long.txt'); v.key('ctrl-end'); t.ok('a file of 3000 lines', v.sees('Line 3001, Column 1'), v.texts()); w = v.window('long.txt'); v.move(w['x'] + 300, w['y'] + 300); v.wheel(True, 10); t.ok('scrolls with the wheel', wait(lambda: '2965' in v.texts() or '2960' in v.texts()), v.texts())

@group()
def old_faults(t):
    """Faults that were fixed once and that the other groups would notice only by chance."""
    v = t.desktop(extra=vm.sound('none')); note = lambda: v.texts(part='note')
    v.key('meta_l-s'); v.press('Screenshot saved', part='note'); t.ok('a notification dismissed right after the start is gone at once', wait(lambda: not note(), 1.5), note())
    w = start(v, '/apps/calculator', 'Calculator'); big = lambda: max(v.read(), key=lambda r: r[3])[4]; x, y = w['x'] - 60, w['y'] + w['h'] // 2
    v.press('View', part='bar'); v.key('esc'); v.press('7'); t.becomes('the first click after a closed menu counts', big, '7'); v.click(x, y, b='right'); v.sees('New Folder', part='menu'); v.key('esc'); v.press('8', w['id']); t.becomes('and after a context menu', big, '78')
    v.press(':speaker*', part='bar'); v.sees('Sound', part='panel'); time.sleep(.3); v.move(x, y); v.button(True, pause=0); v.button(False, pause=0); v.key('volumedown'); t.ok('the volume is shown although a panel is still closing', wait(lambda: v.read(part='dialog'), 1.2), v.texts(part='dialog'))
    v.press('C', w['id']); v.key('alt-f4'); v.gone('Calculator'); w = start(v, '/apps/files /sys/help', 'help'); v.sees('index.html'); v.move(100, 500); look = lambda: box(v, w['x'] + 240, w['y'] + 60, w['w'] - 260, w['h'] - 100).tobytes()
    v.key('meta_l-left'); w = v.still('help'); left = geo(w); v.key('meta_l-up'); full = geo(v.still('help')); bad = []
    for want, k in ((left, 'left'), (full, 'up')) * 2: v.key('meta_l-' + k); v.click(w['x'] + 200, w['y'] + 15); g = geo(v.still('help')); bad += [(k, g, want)] if g != want else [] # one press on the title bar while the window glides
    t.eq('a press does not stop a window halfway to its new size', bad, []); v.key('meta_l-down'); w = v.still('help')
    v.key('f10', 'right', 'right', 'right', 'right', 'down', 'ret'); time.sleep(.6); a = look(); rows = v.texts(); time.sleep(.3); t.ok('a menu command shows its final picture at once', 'Date Modified' in rows and a == look(), rows) # reading the texts makes the program draw again

@group()
def calculator(t):
    v = t.desktop(); start(v, '/apps/calculator', 'Calculator'); clip = lambda: v.sh('cat /tmp/.clipboard'); big = lambda: max(v.read(), key=lambda r: r[3])[4]
    for k in ('7', ':xmark', '8', ':minus', '6', ':equal'): v.press(k)
    t.becomes('7 × 8 − 6 with the mouse', big, '50'); v.press(':divide'); v.press('4'); v.press(':equal'); t.becomes('goes on with the result', big, '12.5'); v.press('AC'); t.becomes('AC', big, '0')
    for e, r in (('2*(3+4)^2', '98'), ('1/8', '0.125'), ('sqrt(2)*sqrt(2)', '2'), ('5!-20%', '119.8'), ('0.1+0.2', '0.3'), ('sin(pi/2)', '1')): v.key('esc'); v.type(e + '\n'); v.key('ctrl-c'); t.becomes('%s = %s' % (e, r), clip, r)
    v.key('esc'); v.type('1/0\n'); t.ok('1/0 is refused', v.sees('This cannot be calculated'), v.texts()); v.key('ctrl-2'); t.ok('scientific keys', v.sees('sin') and v.sees('Radians'), v.texts()); v.menu('View', 'Degrees'); v.key('esc'); v.type('sin(30)\n'); v.key('ctrl-c'); t.becomes('degrees', clip, '0.5'); v.key('ctrl-h'); t.ok('history', v.sees('History') and '0.5' in v.texts(), v.texts()); time.sleep(.4); t.shot(v, 'calculator'); v.press('AC'); v.type('12+'); v.press('98'); v.key('ret', 'ctrl-c'); t.becomes('an old result can be used again', clip, '110')
    v.sh('echo -n 17*2 > /tmp/.clipboard'); v.key('esc', 'ctrl-v', 'ret', 'ctrl-c'); t.becomes('paste', clip, '34'); v.key('alt-f4'); v.gone('Calculator'); start(v, '/apps/calculator', 'Calculator'); t.ok('the layout is remembered', v.sees('sin') and v.sees('History'), v.texts())

@group()
def paint_shapes(t):
    """Lines, ovals, text and the size of a picture."""
    v = t.desktop(); start(v, '/apps/paint', 'Untitled'); time.sleep(.4); red, white = (229, 52, 43), (255, 255, 255); info = lambda: next((x for x in v.texts() if re.match(r'\d+ × \d+', x)), '')
    def pts(*q): X, Y = v.find(':picture')[:2]; im = box(v, 0, 0, *v.size); return [im.getpixel((X + x, Y + y)) for x, y in q]
    def ink(x, y, w, h): X, Y = v.find(':picture')[:2]; return sum(p != white for p in box(v, X + x, Y + y, w, h).getdata())
    X, Y = v.find(':picture')[:2]; stroke = lambda a, b, c, d, shift=False: (v.hold('shift') if shift else 0, v.drag(X + a, Y + b, X + c, Y + d), v.hold('shift', False) if shift else 0)
    v.press(':colour E5342B'); v.key('l'); stroke(100, 100, 300, 200); t.becomes('Line', lambda: pts((200, 150), (200, 100), (110, 190)), [red, white, white]); stroke(100, 250, 300, 262, True); t.becomes('with Shift it is straight', lambda: pts((200, 250), (200, 257)), [red, white])
    v.key('o'); stroke(400, 100, 600, 200); t.becomes('Oval', lambda: pts((500, 150), (500, 101), (401, 150), (404, 104)), [white, red, red, white]); v.menu('Tools', 'Filled Shapes'); stroke(650, 100, 750, 130, True); t.becomes('filled and with Shift a circle', lambda: pts((700, 150), (700, 192), (655, 105)), [red, red, white])
    v.key('t'); v.click(X + 100, Y + 350); v.type('flower\n'); t.ok('Text, with letters that are shortcuts of tools', wait(lambda: ink(90, 330, 200, 50) > 150), ink(90, 330, 200, 50)); v.click(X + 100, Y + 430); v.type('no'); v.key('esc'); v.move(X + 5, Y + 5); t.becomes('Escape leaves the picture as it was', lambda: ink(90, 405, 200, 50), 0); time.sleep(.2); t.shot(v, 'paint-shapes'); v.key('ctrl-z'); t.becomes('Undo removes the text only', lambda: (ink(90, 330, 200, 50), pts((700, 150))), (0, [red]))
    def size(w, h, how=None):
        v.menu('Picture', 'Size…'); v.sees('Size of the Picture'); v.press(how) if how else 0; v.press(':field*', nth=0) if how else 0; v.key('ctrl-a'); v.type(str(w)); v.key('tab', 'ctrl-a'); v.type(str(h) + '\n')
    size(700, 300); t.becomes('Size…, cropped', lambda: info()[:9], '700 × 300'); t.becomes('the rest stays in place', lambda: pts((200, 150), (500, 101), (10, 290)), [red, red, white]); size(350, 150, 'Scale'); t.becomes('Size…, scaled', lambda: info()[:9], '350 × 150'); t.becomes('the drawing is half as big', lambda: pts((100, 75), (340, 75), (20, 120)), [red, red, white]); v.menu('Picture', 'Mirror Vertically'); t.becomes('Mirror Vertically', lambda: pts((100, 74), (140, 54), (60, 94)), [red, red, red])
    v.menu('Picture', 'Size…'); v.sees('Size of the Picture'); v.key('ctrl-a'); v.type('5'); v.key('esc'); t.ok('Escape keeps the size', v.unseen('Size of the Picture') and info()[:9] == '350 × 150', info())
    v.key('ctrl-shift-s'); v.sees('Save As'); v.key('ctrl-a'); v.type('/home/Pictures/small.bmp\n'); v.window('small.bmp'); v.key('ctrl-n'); v.window('Untitled'); v.menu('Window', 'Tile Left'); start(v, '/apps/files /home/Pictures', 'Pictures'); v.menu('Window', 'Tile Right'); time.sleep(.5); a = v.find('small.bmp', where=lambda r: r[0] > 700); v.drag(a[0] + a[2] // 2, a[1] - 40, 350, 420, 14); t.ok('a picture dropped on the window opens', wait(lambda: sum(x['title'] == 'small.bmp' for x in v.windows()) == 2), v.windows())

@group()
def paint(t):
    v = t.desktop(); w = start(v, '/apps/paint', 'Untitled'); time.sleep(.4); X, Y = v.find(':picture')[:2]; px = lambda x, y: box(v, X + x, Y + y, 1, 1).getpixel((0, 0)); white = (255, 255, 255); info = lambda: next((x for x in v.texts() if re.match(r'\d+ × \d+', x)), ''); red, blue = (229, 52, 43), (10, 122, 255); colour = lambda c: v.press(':colour %02X%02X%02X' % c)
    t.eq('a new picture is white', px(400, 250), white); v.drag(X + 100, Y + 100, X + 300, Y + 100); t.becomes('the brush draws', lambda: px(200, 100) != white, True); v.key('ctrl-z'); t.becomes('Undo', lambda: px(200, 100), white); v.key('ctrl-shift-z'); t.becomes('Redo', lambda: px(200, 100) != white, True)
    colour(red); v.key('f'); v.click(X + 400, Y + 300); t.becomes('Fill with a colour of the palette', lambda: (px(440, 340), px(5, 5)), (red, red)); t.shot(v, 'paint-fill')
    v.key('e'); v.drag(X + 500, Y + 300, X + 600, Y + 300); t.becomes('the eraser', lambda: px(550, 300), white); v.key('r'); v.menu('Tools', 'Filled Shapes'); colour(blue); v.key('r'); v.drag(X + 50, Y + 200, X + 150, Y + 280); t.becomes('a filled rectangle', lambda: px(100, 240), blue); v.key('i'); v.click(X + 550, Y + 300); v.drag(X + 60, Y + 240, X + 140, Y + 240); t.becomes('Pick a Colour takes it from the picture', lambda: px(100, 240), white)
    v.key('s'); v.drag(X + 40, Y + 190, X + 160, Y + 290); v.key('ctrl-c', 'ctrl-v'); time.sleep(.3); v.drag(X + 380, Y + 220, X + 680, Y + 120); v.key('esc'); v.move(X + 10, Y + 10); t.becomes('copy, paste and move a part', lambda: (px(690, 120), px(140, 210), px(390, 220), px(700, 300)), (blue, blue, red, red)); t.shot(v, 'paint-paste')
    v.key('ctrl-shift-s'); v.sees('Save As'); v.key('ctrl-a'); v.type('/home/Pictures/art.bmp\n'); t.ok('Save As…', wait(lambda: 'art.bmp' in ls(v, '/home/Pictures')) and v.window('art.bmp'), ls(v, '/home/Pictures')); hd = v.sh('hexdump /home/Pictures/art.bmp | head -n 4'); t.ok('it is a real bitmap of the right size', '42 4d' in hd and 840 * 500 * 3 < int(v.sh('wc -c < /home/Pictures/art.bmp')), hd)
    v.menu('Picture', 'Invert Colours'); t.becomes('Invert Colours', lambda: px(550, 300), (0, 0, 0)); v.key('ctrl-z'); v.menu('Picture', 'Turn Right'); t.becomes('Turn Right', lambda: info()[:9], '500 × 840'); v.key('ctrl-z'); t.becomes('and Undo', lambda: info()[:9], '840 × 500'); v.menu('Picture', 'Mirror Horizontally'); v.key('ctrl-0'); t.becomes('Mirror', lambda: px(840 - 1 - 550, 300), white)
    v.key('s'); v.drag(X + 100, Y + 100, X + 300, Y + 250); v.key('ctrl-k'); t.becomes('Crop to Selection', lambda: info()[:9], '200 × 150'); v.menu('Picture', 'Size…'); time.sleep(.3); t.shot(v, 'paint-size'); v.key('esc'); v.key('ctrl-equal'); t.ok('zoom', v.sees('150%'), v.texts()); v.key('alt-f4'); t.ok('closing asks', v.sees('Do you want to save*'), v.texts()); v.press("Don't Save"); t.ok('and closes', v.gone('art.bmp'))
    w = start(v, '/apps/paint /home/Pictures/art.bmp', 'art.bmp'); time.sleep(.4); X, Y = v.find(':picture')[:2]; t.eq('the saved picture opens unchanged', (px(440, 340), px(550, 300), px(690, 120)), (red, white, blue)); v.menu('File', 'Set as Wallpaper'); t.ok('Set as Wallpaper', wait(lambda: 'wallpaper=/home/Pictures/art.bmp' in conf(v)), conf(v)); v.key('alt-f4'); v.gone('art.bmp'); time.sleep(.5); c = picture(t.shot(v, 'paint-wallpaper')).getpixel((1000, 600)); t.ok('and it is there', sum(abs(p - q) for p, q in zip(c, red)) < 90, (c, red))

@group()
def snake(t):
    """A small player steers the snake to its food: it knows the pace and turns when the head has reached the right row."""
    v = t.desktop(); start(v, '/apps/snake', 'Snake'); v.key('ctrl-1'); w = v.window('Snake'); step = .18
    def look():
        r = v.read(); at = lambda k: [((x[0] - w['x'] - 20) // 24, (x[1] - w['y'] - 56) // 24) for x in r if x[4] == k]; return at(':food')[0], at(':head')[0], at(':body'), int(next(x[4] for x in r if x[4].isdigit())), [x[4] for x in r]
    keys = {(1, 0): 'right', (-1, 0): 'left', (0, 1): 'down', (0, -1): 'up'}; v.key('right'); d = (1, 0); end = time.time() + 40; eaten = 0
    while time.time() < end and eaten < 3:
        f, h, b, eaten, words = look()
        if 'Game Over' in words: break
        while True: # the moment of a step
            o = h; f, h, b, eaten, words = look()
            if h != o or 'Game Over' in words or time.time() > end: break
        t0 = time.time(); d = (h[0] - o[0], h[1] - o[1]) if h != o else d; r = f[0] - h[0], f[1] - h[1]; ahead = r[0] * d[0] + r[1] * d[1]; side = (r[0], 0) if d[1] else (0, r[1])
        if not any(side) and ahead >= 0: time.sleep(step * .5); continue
        if not any(side): side = ((1, 0) if h[0] < 12 else (-1, 0)) if d[1] else ((0, 1) if h[1] < 8 else (0, -1)) # it lies behind: turn round
        turn = tuple((x > 0) - (x < 0) for x in side); wait_ = max(0, ahead); time.sleep(max(0, t0 + wait_ * step + step * .25 - time.time())); v.key(keys[turn], hold=.005); time.sleep(step)
    f, h, b, eaten, words = look(); t.ok('the snake eats and grows (%d)' % eaten, eaten >= 3 and len(b) == 3 + eaten, words); t.shot(v, 'snake'); v.key('spc'); t.ok('Space pauses', v.sees('Paused'), v.texts()); a = look()[:3]; time.sleep(.5); t.eq('it really stands still', look()[:3], a); v.key('spc'); v.unseen('Paused')
    t.ok('the wall ends the game', v.sees('Game Over', timeout=12), v.texts()); t.ok('the best result is kept', wait(lambda: re.search(r'snake_best=[3-9]', conf(v))), conf(v)); v.menu('Game', 'New Game'); t.ok('New Game', v.unseen('Game Over')); v.key('ctrl-3'); v.key('right'); t.ok('the fast game runs into the wall sooner', v.sees('Game Over', timeout=3), v.texts())

@group(90)
def settings(t):
    v = t.desktop(extra=vm.sound('none')); start(v, '/apps/settings', 'System Settings'); page = lambda n: (v.press(n, nth=0, where=lambda r: r[0] < 530), time.sleep(.15)); has = lambda k: lambda: k in conf(v).split('\n'); w = v.window('System Settings'); px = lambda x, y: picture(v.shot(os.path.join(TMP, 'set-%d.png' % v.p.pid))).getpixel((x, y)); mid = w['x'] + 600, w['y'] + 560
    page('Appearance'); v.press('Light', dy=-60); t.ok('light appearance', wait(has('theme=light')) and wait(lambda: min(px(*mid)) > 200), px(*mid)); t.shot(v, 'settings-light'); v.press('Dark', dy=-60); t.ok('dark appearance', wait(has('theme=dark')) and wait(lambda: max(px(*mid)) < 70), px(*mid))
    v.press(':accent Green'); t.ok('accent colour', wait(has('accent=5')) and v.sees('Green'), conf(v)); page('Sound'); time.sleep(.2); x, y, a, b, _ = v.find(':slider*'); c = px(x + 8, y + b // 2); t.ok('and the controls have it', c[1] > c[0] + 40 and c[1] > c[2] + 40, c); page('Appearance'); v.press(':accent Blue')
    page('Sound'); v.click(x + a * 3 // 10, y + b // 2); t.ok('the volume slider', wait(lambda: abs(int(re.search(r'(\d+)%', v.sh('volume'))[1]) - 30) < 4), v.sh('volume')); switch(v, 'Mute'); t.ok('mute', wait(lambda: 'muted' in v.sh('volume')), v.sh('volume')); switch(v, 'Mute')
    page('Wallpaper'); o = px(1300, 500); v.press('Dusk', dy=-80); t.ok('another wallpaper', wait(has('wallpaper=dusk')) and wait(lambda: px(1300, 500) != o), conf(v)); time.sleep(.5); t.shot(v, 'settings-wallpaper'); v.sh('wget -h > /dev/null'); s, url = web(); v.sh('wget %s/pic.bmp /home/Pictures/mine.bmp' % url); v.press('Choose…'); v.press('Pictures', nth=0, where=lambda r: r[0] > w['x'] + 90 and r[1] > w['y'] + 90); v.press('mine.bmp', n=2); t.ok('a picture of the user', wait(has('wallpaper=/home/Pictures/mine.bmp')) and wait(lambda: sum(abs(p - q) for p, q in zip(px(1300, 500), (40, 160, 240))) < 90), px(1300, 500)); v.press('Xevyron Flow', dy=-80)
    page('Desktop & Dock'); size = lambda: v.find('Finder', part='dock')[3]; o = size(); x, y, a, b, _ = v.find(':slider*'); v.click(x + a - 4, y + b // 2); t.ok('larger Dock', wait(lambda: size() > o + 8), (o, size())); t.shot(v, 'settings-dock'); v.click(x + 4, y + b // 2); t.ok('smaller Dock', wait(lambda: size() < o - 8), (o, size())); v.click(x + a // 2, y + b // 2); wait(lambda: abs(size() - o) < 3)
    switch(v, 'Magnification'); t.ok('magnification can be turned off', wait(has('dockzoom=0')), conf(v)); o = v.find('Terminal', part='dock'); v.move(o[0] + 20, o[1] + 20); time.sleep(.4); n = v.find('Terminal', part='dock', where=lambda r: r[3] >= 30); t.ok('the icons keep their size then', n[3] == o[3], (o, n)); switch(v, 'Magnification'); switch(v, 'Widgets'); t.ok('widgets can be hidden', wait(lambda: not v.texts(part='widget')), v.texts(part='widget')); switch(v, 'Widgets'); t.ok('and shown', wait(lambda: 'Uptime' in v.texts(part='widget')), v.texts(part='widget'))
    page('Keyboard & Mouse'); v.press('German'); v.press(':field*'); v.key('y', 'z'); t.ok('German keyboard: y and z change places', wait(lambda: 'zy' in v.texts()), v.texts()); v.press('English (US)'); v.press(':field*'); v.key('y', 'z'); t.ok('English again', wait(lambda: 'zyyz' in v.texts()), v.texts()); r = v.find(':slider*'); v.click(r[0] + r[2] - 4, r[1] + r[3] // 2); t.ok('fastest pointer', wait(has('mousespeed=320')), conf(v))
    page('Date & Time'); h = lambda: int(re.search(r'(\d\d):\d\d', v.sh('date'))[1]); o = h(); shown = lambda: int(next(x for x in v.texts() if re.fullmatch(r'\d\d:\d\d:\d\d', x))[:2]); w_ = v.window('System Settings'); v.press('Dubai'); t.ok('time zone: the clock goes four hours forward', wait(lambda: (shown() - o) % 24 == 4), (o, shown())); t.eq('the shell agrees', (h() - o) % 24, 4); t.ok('and the menu bar', wait(lambda: any(x.endswith(' %02d:' % h()) or ' %02d:' % h() in x for x in v.texts(part='bar')), 3), v.texts(part='bar'))
    page('Storage'); wait(lambda: 'Measuring…' not in v.texts()); x = v.texts(); t.ok('storage: the numbers of the file system', any(re.search(r'of 256 MB used', a) for a in x), x); page('Network'); x = v.texts(); m = re.search(r'([\da-f]{2}:){5}[\da-f]{2}', v.sh('ifconfig'), re.I); t.ok('network: address and hardware address as reported by ifconfig', '10.0.2.15' in x and m and m[0].lower() in x, (x, m))
    v.press('Administrator'); v.press('Change…', nth=0); v.sees('Change Name'); v.key('ctrl-a'); v.type('Ada\n'); t.ok('another name', wait(lambda: ':Ada:' in v.sh('cat /etc/passwd')) and v.sees('Ada'), v.sh('cat /etc/passwd')); page('Display'); v.press('1024 × 768'); v.expect(r'fb: switched to 1024x768', 10); v.size = 1024, 768; time.sleep(.6); q = v.find('1024 × 768'); t.ok('the chosen resolution is ticked', any(abs(r[1] - q[1]) < 8 for r in v.read() if r[4] == ':check'), v.read()); a = v.window('System Settings'); d = [r for r in v.read(part='dock') if r[3] > 30]; t.ok('another resolution: window, Dock and menu bar fit', a['x'] >= 0 and a['x'] + a['w'] <= 1024 and a['y'] >= 28 and d[0][0] > 0 and d[-1][0] + d[-1][2] < 1024 and d[-1][1] + d[-1][3] < 768 and v.texts(part='bar'), (a, d)); t.shot(v, 'settings-1024')
    v.key('alt-f4'); t.ok('closes', v.gone('System Settings')); start(v, '/apps/terminal', 'Terminal'); t.ok('the account is in the prompt', wait(lambda: any(x.startswith('user@xevyron') for x in v.texts())), v.texts())

@group()
def web_viewer(t):
    s, url = web(); v = t.desktop(); w = start(v, '/apps/browser', 'Web Viewer'); tx = v.texts; has = lambda *k: all(x in tx() for x in k); title = lambda: focused(v); go = lambda a: (v.key('ctrl-l'), v.type(a + '\n')); below = lambda r: r[1] > w['y'] + 56
    t.ok('start page with favourites', v.sees('Favourites') and has('Xevyron OS Help', 'Welcome'), tx()); t.shot(v, 'web-start'); go(url + '/page.html'); t.becomes('an address opens the page', title, 'Test Page'); t.ok('its text', v.sees('Heading') and has('&', 'more', 'Some', 'text'), tx()); t.shot(v, 'web-page')
    v.press('follow'); t.becomes('a click on a link', title, 'Second Page'); v.press(':chevron.left'); t.becomes('back', title, 'Test Page'); v.key('alt-right'); t.becomes('Alt+Right: forward', title, 'Second Page'); n = len(s.seen); v.key('ctrl-r'); t.ok('Reload asks the server again', wait(lambda: s.seen[n:] == ['/next.html']), s.seen); a = v.find('Heading')[3]; v.key('ctrl-equal', 'ctrl-equal', 'ctrl-equal'); t.ok('larger text', wait(lambda: v.find('Heading')[3] > a * 1.2), (a, v.find('Heading'))); v.key('ctrl-0')
    v.key('ctrl-d'); t.ok('add a bookmark', wait(lambda: url + '/next.html\tSecond Page' in v.sh('cat /home/.bookmarks')), v.sh('cat /home/.bookmarks')); v.key('alt-home'); t.ok('the start page has it, and the last pages', v.sees('Second Page') and has('Recently Visited', 'Test Page'), tx()); t.shot(v, 'web-bookmark'); v.menu('History', 'Test Page'); t.becomes('History menu', title, 'Test Page'); v.menu('Bookmarks', 'Second Page'); t.becomes('Bookmarks menu', title, 'Second Page'); v.key('ctrl-d'); t.ok('and it can be removed', wait(lambda: 'Second Page' not in v.sh('cat /home/.bookmarks')), v.sh('cat /home/.bookmarks'))
    import urllib.parse as U; go(url + '/form.html'); t.becomes('a page with a form', title, 'Form Page'); wait(lambda: v.find(':picture')[2] == 120); x, y, a, b, _ = v.find(':picture'); t.ok('its picture is shown', (a, b) == (120, 60) and wait(lambda: box(v, x + 60, y + 30, 1, 1).getpixel((0, 0)) == (40, 160, 240)), (a, b)); t.shot(v, 'web-form'); v.press(':field*', where=below); v.key('ctrl-a'); v.type('Ada & Bob/50%'); v.press('Send'); t.becomes('a form is sent', title, 'Answer'); t.eq('the server gets exactly what was typed', U.parse_qs(U.urlsplit(s.seen[-1]).query), {'who': ['Ada & Bob/50%']})
    v.key('alt-left'); wait(lambda: title() == 'Form Page'); v.press(':field*', where=below); v.key('ctrl-a'); v.type('x\n'); t.ok('Enter sends it too', wait(lambda: s.seen[-1] == '/got?who=x'), s.seen[-3:]); wait(lambda: title() == 'Answer'); v.key('alt-left'); wait(lambda: title() == 'Form Page'); v.press('jump'); t.ok('a link into the middle of a page', v.sees('Finish') and title() == 'Long Page', tx()); v.key('home'); t.ok('Home key', v.sees('Beginning')); v.move(w['x'] + 400, w['y'] + 300); v.wheel(False, 5); t.ok('the wheel', v.unseen('Beginning'))
    go(url + '/page.html'); wait(lambda: title() == 'Test Page'); x, y, a, b, _ = v.find('Some'); v.click(x + a // 2, y + b // 2, n=2); v.key('ctrl-c'); t.becomes('double click and Ctrl+C copy a word', lambda: v.sh('cat /tmp/.clipboard'), 'Some'); v.key('ctrl-s'); v.sees('Save Page As'); v.press('Save'); t.ok('Save Page As…', wait(lambda: v.sh('cat /home/Downloads/page.html').strip() == PAGE.decode()), v.sh('cat /home/Downloads/page.html')); v.key('ctrl-u'); t.ok('Show Source opens the Text Editor', v.window('source.html') and v.sees('<html>*'), tx()); v.key('alt-f4'); v.gone('source.html')
    go(url + '/none'); t.ok('the answer of the server to a wrong address', v.sees('nothing'), tx()); go('http://127.0.0.1:1/'); t.ok('a computer that refuses the connection', v.sees('could') and has('not', 'be', 'opened'), tx()); t.shot(v, 'web-error'); v.qmp('set_link', name='net0', up=False); go('https://example.com/'); t.ok('without a cable it says so at once', v.sees('no') and has('network.'), tx()); v.qmp('set_link', name='net0', up=True); go('/home/Welcome.txt'); t.ok('files of this computer', v.sees('Welcome'), tx()); go(url + '/slow'); time.sleep(.5); v.key('esc'); time.sleep(5); t.eq('Esc stops loading', title(), 'Welcome.txt')

@group()
def monitor(t):
    v = t.desktop(mem=700); start(v, '/apps/monitor', 'System Monitor'); tx = v.texts; after = lambda k: (lambda x: x[x.index(k) + 1] if k in x else '')(tx()); pct = lambda: int(re.match(r'(\d+)%|$', after('Processor'))[1] or -1)
    t.ok('the overview shows all four graphs', v.sees('Processor') and all(x in tx() for x in ('Memory', 'Disk', 'Network')) and wait(lambda: 0 <= pct() < 40), tx()); v.sh('/bin/hang &'); t.ok('a program that computes without end keeps one of two cores busy', wait(lambda: 48 <= pct() < 75), tx()); time.sleep(1); t.shot(v, 'monitor-load')
    v.key('ctrl-2'); t.ok('the load of each core', v.sees('Cores') and wait(lambda: (lambda c: len(c) == 2 and max(c) - min(c) >= 15 and max(c) >= 85)([int(r[4][:-1]) for r in v.read() if re.fullmatch(r'\d+%', r[4]) and r[1] > v.find('Cores')[1] + 40])), tx()); t.shot(v, 'monitor-cores'); v.key('ctrl-3'); v.sees('Installed'); m = list(map(int, re.findall(r'\d+', v.sh('free')))); total = int(after('Installed').split()[0]); t.ok('memory: the numbers of the kernel', abs(total * 1024 - m[0]) < 1100 and abs(float(after('In use').split()[0]) * 1024 - m[1]) < 4000, (tx(), m)); v.key('ctrl-6'); first = lambda: (lambda x: next(r[4] for r in sorted(x, key=lambda r: (r[1], r[0])) if r[1] > next(h[1] for h in x if h[4] == 'CPU Time') + 8 and r[0] > v.window('System Monitor')['x'] + 200))(v.read())
    t.becomes('processes, the busiest first', first, 'hang'); t.shot(v, 'monitor-processes'); v.press('hang'); v.key('delete'); t.ok('End Process asks', v.sees('Do you want to end this process?'), tx()); v.press('Cancel'); t.ok('Cancel leaves it running', 'hang' in v.sh('ps')); v.press('hang'); v.menu('Process', 'End Process…'); v.press('End Process'); t.ok('End Process ends it', wait(lambda: 'hang' not in v.sh('ps')), v.sh('ps')); t.ok('and it disappears from the list', v.unseen('hang'))
    v.press('Name'); t.becomes('sorted by name', lambda: [r[4] for r in sorted(v.read(), key=lambda r: r[1]) if r[4] in ('desktop', 'init', 'System Monitor')], ['desktop', 'init', 'System Monitor']); v.press('Search'); v.type('desk'); t.ok('search', wait(lambda: 'init' not in tx() and 'desktop' in tx()), tx()); v.key('esc'); v.key('ctrl-1'); t.ok('the load has gone down again', wait(lambda: 0 <= pct() < 40), tx()); v.key('ctrl-7'); n = len([l for l in v.sh('lspci').splitlines() if l.strip()]); t.eq('devices: as many as lspci lists', len([x for x in tx() if x.startswith('Bus ')]), n)

@group(100)
def robustness(t):
    """Programs that hang or crash, and a desktop that does, take nothing else with them."""
    v = t.desktop(); start(v, '/apps/editor /home/Welcome.txt', 'Welcome.txt'); start(v, '/apps/snake', 'Snake'); out = v.sh('utest', 60); m = re.search(r'(\d+) checks?, (\d+) failed', out); t.ok('the kernel test program passes beside a running desktop', m and m[2] == '0', out[-900:])
    pid = v.window('Snake')['pid']; v.sh('kill %d' % pid); t.ok('the window of a program that was stopped disappears', v.gone('Snake')); v.sh('/bin/hang window &'); h = v.window('Hanging'); time.sleep(.6); v.key('alt-f4'); t.ok('a program that does not answer is closed by force', v.gone('Hanging', 12)); t.ok('and has ended', wait(lambda: not re.search(r'^\s*%d ' % h['pid'], v.sh('ps'), re.M)), v.sh('ps'))
    t.ok('a second desktop does not start', 'already running' in v.sh('/apps/desktop'), ''); d = int(re.search(r'^\s*(\d+) .*desktop', v.sh('ps'), re.M)[1]); v.pos = len(v.log); v.sh('kill %d' % d); v.expect(r'desktop: \d+x\d+, ready', 15); t.ok('after a crash the desktop starts again and the open windows come back', v.window('Welcome.txt') and v.sees('Welcome to Xevyron OS*'), v.windows()); time.sleep(.5); t.shot(v, 'robustness-restarted')
    v.click(v.window('Welcome.txt')['x'] + 300, v.window('Welcome.txt')['y'] + 300); v.key('ctrl-end'); v.type('still here'); v.key('ctrl-s'); t.ok('and work as before', wait(lambda: v.sh('cat /home/Welcome.txt').endswith('still here')), v.sh('tail -n 2 /home/Welcome.txt')); v.menu('Xevyron OS', 'Shut Down…'); v.press('Shut Down', part='dialog'); t.ok('Shut Down from the menu switches the computer off', v.wait_exit(20))

@group()
def ps2_mouse(t):
    """The same with the old PS/2 mouse, which only reports movements."""
    v = t.desktop(tablet=False); t.ok('no tablet in this machine', 'virtio-input' not in v.sh('lspci') and '1af4:1052' not in v.sh('lspci'), v.sh('lspci')); go = lambda x, y: ([v.rel(-120, -120) for _ in range(20)], [v.rel(x // 10, y // 10) for _ in range(10)], v.rel(x % 10, y % 10), time.sleep(.1)); click = lambda n=1: [(v.button(True), v.button(False)) for _ in range(n)]
    go(62, 14); click(); t.ok('a click opens the system menu', v.sees('About This Xevyron OS', part='menu')); v.key('esc'); x, y, w, h, _ = v.find('Xevyron OS', part='desktop'); go(x + w // 2, y + h // 3); click(2); t.ok('a double click opens an icon', v.window('Xevyron OS')); a = v.window('Xevyron OS'); go(a['x'] + 400, a['y'] + 16); v.button(True); [v.rel(-10, 5) for _ in range(6)]; v.button(False); t.becomes('windows can be moved', lambda: geo(v.window('Xevyron OS'))[:2], (a['x'] - 60, a['y'] + 30))
    start(v, '/apps/editor /home/Welcome.txt', 'Welcome.txt'); v.sh('seq 1 500 > /tmp/n'); start(v, '/apps/editor /tmp/n', 'n'); a = v.window('n'); go(a['x'] + 300, a['y'] + 300); v.wheel(False, 6); t.ok('the wheel scrolls down', wait(lambda: '1' not in v.texts() and '25' in v.texts()), v.texts()); v.wheel(True, 8); t.ok('and up', wait(lambda: '1' in v.texts()), v.texts())

@group(100)
def desktop_tcg(t):
    """The desktop on a processor that QEMU emulates: slower, with other timing."""
    v = t.desktop(accel='tcg'); v.dock('Terminal'); w = v.window('Terminal', 20); v.type('echo from the terminal > /tmp/x\n'); t.becomes('typing', lambda: v.sh('cat /tmp/x'), 'from the terminal\n', timeout=10); v.drag(w['x'] + 200, w['y'] + 15, w['x'] + 260, w['y'] + 65); t.becomes('moving', lambda: geo(v.window('Terminal')), (w['x'] + 60, w['y'] + 50, w['w'], w['h']), timeout=10); t.eq('quick drags lose nothing', flicks(v, 'Terminal'), []); v.menu('Window', 'Zoom'); t.ok('Zoom', wait(lambda: 'maximized' in v.window('Terminal')['state'])); v.still('Terminal', 15); time.sleep(1); t.shot(v, 'desktop-tcg');
    big = lambda: 'maximized' in v.still('Terminal', 15)['state']
    def zooms(gap, work): # two clicks on the title bar while the desktop is kept busy, so that it gets to them late -> does the window change its size?
        was = big(); w = v.window('Terminal'); v.move(w['x'] + 200, w['y'] + 15); time.sleep(.5); v.pos = len(v.log); v.send('/bin/hang desktop %s; echo fin""ished\n' % work); v.expect('busy for', 10); t0 = time.time()
        for at in (0, gap): time.sleep(max(0, t0 + at - time.time())); v.button(True, pause=.02); v.button(False, pause=0)
        v.expect('finished', 10); return bool(wait(lambda: big() != was, 2))
    t.eq('two quick clicks are a double click even if the desktop gets to the second one much later', [zooms(.3, '600 600') for _ in range(3)], [True] * 3)
    t.eq('two slow ones are none even if it handles them together', [zooms(.7, '1200') for _ in range(2)], [False] * 2); v.key('alt-f4'); t.ok('closing', v.gone('Terminal', 10))

@group(100, realtime=True)
def sound(t):
    """The sound card writes a file, which is then taken apart into its frequencies."""
    import numpy as np
    rec = os.path.join(TMP, 'sound-%d.wav' % os.getpid()); s, url = web(); v = t.desktop(extra=vm.sound('wav,path=%s,out.frequency=48000,out.channels=2' % rec.replace('\\', '/'))); tx = v.texts
    v.sh('volume 100; mkdir /home/Music/T; cd /home/Music/T; wget %s/tone440 a440.wav; wget %s/tone1000 b1000.wav; wget %s/tone440x2 c440.wav; cd /' % (url, url, url)); w = start(v, '/apps/player /home/Music/T/a440.wav', 'a440.wav'); clock = lambda: (lambda x: int(x[0]) * 60 + int(x[1]))(next(x for x in tx() if re.fullmatch(r'\d+:\d\d', x)).split(':'))
    t.ok('the Player shows what it plays', v.sees('24 kHz, mono, 16 bit') and 'a440' in tx() and '0:06' in tx(), tx()); t.ok('time goes on', wait(lambda: clock() >= 1, 4), tx()); v.key('spc'); time.sleep(.2); a = clock(); time.sleep(1.3); t.eq('Space pauses', clock(), a); t.shot(v, 'player'); v.key('right'); t.ok('arrow keys jump', wait(lambda: clock() >= min(a + 4, 6)), (a, clock())); v.key('ctrl-right'); t.ok('next piece', v.window('b1000.wav')); v.key('ctrl-left'); t.ok('previous piece', v.window('a440.wav'))
    start(v, '/apps/player /home/Music/T/b1000.wav', 'b1000.wav'); time.sleep(1.5); t.ok('a second Player plays at the same time', sum(x['title'] in ('a440.wav', 'b1000.wav') for x in v.windows()) == 2); v.key('ctrl-r'); time.sleep(6.5); t.ok('Repeat starts again', ':pause' in tx() and clock() < 5, tx()); v.key('spc', 'alt-f4'); v.gone('b1000.wav'); v.key('alt-f4'); v.gone('a440.wav'); start(v, '/apps/player /home/Welcome.txt', 'Player'); t.ok('a file that is no sound', v.sees('“Welcome.txt” is not a WAV file*'), tx()); v.key('alt-f4'); v.gone('Player')
    v.sh('volume 100'); t.eq('play in the shell', v.sh('play /home/Music/T/c440.wav', 12), ''); v.sh('volume 0'); v.sh('play /home/Music/T/c440.wav'); v.close(); d = np.frombuffer(open(rec, 'rb').read()[44:], dtype='<i2').reshape(-1, 2)[:, 0].astype(float); n = 9600; have = []
    for i in range(0, len(d) - n, n): # fifths of a second
        f = np.abs(np.fft.rfft(d[i:i + n] * np.hanning(n))); q = lambda hz: f[round(hz * n / 48000) - 1:round(hz * n / 48000) + 2].max() / (n / 4); have.append((q(440) > 300, q(1000) > 300, np.sqrt((d[i:i + n] ** 2).mean()) > 30))
    t.ok('the recording has the first tone alone', sum(a and not b for a, b, _ in have) > 5, have); t.ok('the second alone', sum(b and not a for a, b, _ in have) > 3, have); t.ok('and both mixed', sum(a and b for a, b, _ in have) > 5, have); t.ok('at volume 0 nothing can be heard', not any(c for *_, c in have[-6:]) and any(c for *_, c in have[-20:]), have[-20:]); discard(rec)

@group()
def sound_interface(t):
    """Sounds of the desktop itself, a file dropped on the Player, and a computer without a sound card."""
    import numpy as np
    rec = os.path.join(TMP, 'interface-%d.wav' % os.getpid()); s, url = web(); v = t.desktop(extra=vm.sound('wav,path=%s,out.frequency=48000,out.channels=2' % rec.replace('\\', '/'))); v.sh('volume 100; mkdir /home/Music/T; wget %s/tone440x2 /home/Music/T/c440.wav' % url)
    w = start(v, '/apps/player', 'Player'); v.drag(w['x'] + 200, w['y'] + 20, w['x'] - 260, w['y'] + 20); start(v, '/apps/files /home/Music/T', 'T'); v.menu('Window', 'Tile Right'); time.sleep(.4); a = v.find('c440.wav'); p = v.window('Player'); v.drag(a[0] + a[2] // 2, a[1] - 40, p['x'] + 60, p['y'] + 200, 14); t.ok('a file dropped on the Player is played', v.window('c440.wav')); time.sleep(2.3); v.key('alt-f4'); v.gone('T'); v.key('alt-f4'); v.gone('c440.wav')
    def heard(what): # is anything audible in the recording while something is done?
        a = os.path.getsize(rec); what(); time.sleep(.7); b = os.path.getsize(rec); x = np.frombuffer(open(rec, 'rb').read()[a - a % 4:b - b % 4], dtype='<i2'); return len(x) > 0 and np.abs(x.astype(int)).max() > 200
    time.sleep(.5); t.ok('silence while nothing happens', not heard(lambda: None)); t.ok('the volume keys make a sound', heard(lambda: v.key('volumedown'))); t.ok('a notification does', heard(lambda: v.key('meta_l-s'))); start(v, '/apps/settings', 'System Settings'); v.press('Sound', nth=0, where=lambda r: r[0] < 530); switch(v, 'Play interface sounds'); wait(lambda: 'sounds=0' in conf(v)); time.sleep(1); t.ok('not when interface sounds are turned off', not heard(lambda: v.key('volumeup')) and not heard(lambda: v.key('meta_l-s'))); v.close(); discard(rec)
    v = t.desktop(); start(v, '/apps/player', 'Player'); t.ok('without a sound card: the symbol in the menu bar is crossed out', any(x.startswith(':speaker.') and x != ':speaker.2' for x in v.texts(part='bar')), v.texts(part='bar')); v.sh('mkdir -p /home/Music; true'); v.key('alt-f4'); start(v, '"/apps/player" "/home/Music/Xevyron Morning.wav"', 'Xevyron Morning.wav'); t.ok('and the Player says so', v.sees('There is no sound device*'), v.texts()); t.ok('volume says so too', 'no sound device' in v.sh('volume'), v.sh('volume'))
