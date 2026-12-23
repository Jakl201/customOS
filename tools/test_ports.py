"""Tests of the packages that come with the system, Freedoom and Lua: opened by a double click, installed, and used."""
import re, struct, time
from testkit import *
import novafs

GAME = 'Freedoom: Phase 1'; DATA = '/home/.apps/org.xevyron.freedoom'
def put(name, files):
    """A new system whose user has these files: name -> bytes."""
    img = own_image(name, ({},)); f, off, _ = novafs.open_image(img, 'r+b'); fs = novafs.NovaFS(f, off)
    for to, data in files.items(): fs.write('users/user/' + to, data)
    fs.close(); return img
def own_map():
    """A WAD file with one map: the third of Freedoom in the place of the first."""
    d = open(os.path.join(ROOT, 'third_party/freedoom/freedoom1.wad'), 'rb').read(); n, at = struct.unpack('<II', d[4:12]); parts = [struct.unpack('<II8s', d[at + 16 * i:at + 16 * i + 16]) for i in range(n)]
    i = [p[2].rstrip(b'\0') for p in parts].index(b'E1M3'); body = b''; table = struct.pack('<II8s', 12, 0, b'E1M1')
    for a, size, name in parts[i + 1:i + 11]: table += struct.pack('<II8s', 12 + len(body), size, name); body += d[a:a + size]
    return b'PWAD' + struct.pack('<II', 11, 12 + len(body)) + body + table
def view(t, v, name):
    """The picture of the game without the title bar."""
    w = v.window(GAME); return picture(t.shot(v, name)).crop((w['x'] + 2, w['y'] + 41, w['x'] + w['w'] - 2, w['y'] + w['h'] - 20))
def unlike(a, b):
    """How many of a hundred points differ clearly."""
    from PIL import ImageChops
    d = ImageChops.difference(a, b).convert('L').resize((80, 60)); return sum(x > 12 for x in d.getdata()) / 48
def begin(v):
    """From the title to the first map."""
    v.key('esc'); wait(lambda: ':game menu' in v.texts())
    for _ in range(3): v.key('ret'); time.sleep(.35)
    wait(lambda: ':game' in v.texts()); time.sleep(1.6)

@group(90)
def ports_open(t):
    """A package is opened with a double click and installed; those that come with the system are offered in the settings."""
    lua = open(os.path.join(build.OUT, 'root/sys/packages/Lua.xvapp'), 'rb').read(); v = t.desktop(image=put('open', {'Lua.xvapp': lua, 'Old.xapp': lua, 'Bad.xvapp': lua[:-9] + b'x' * 9, 'it\'s $(one).zz': b'the right content\n', 'two\ntouch hacked\n.zz': b'the wrong content\n', 'Desktop/Game.xvapp': open(os.path.join(build.OUT, 'root/sys/packages/Freedoom.xvapp'), 'rb').read()}), snapshot=False); sh = v.sh; ask = 'Install an Application'
    v.press('Game.xvapp', part='desktop', n=2); v.window(ask); t.ok('a double click on the desktop shows what it is', v.sees('Freedoom') and v.sees('Version 0.13*') and v.sees('Play sounds') and v.unseen('Read and change all your files'), v.texts()); time.sleep(.4); s = picture(t.shot(v, 'ports-package')); w = v.window(ask)
    t.ok('with its own picture', len(set(s.crop((w['x'] + 30, w['y'] + 55, w['x'] + 90, w['y'] + 115)).getdata())) > 300); t.eq('nothing is installed yet', 'freedoom' in sh('xpkg list'), False)
    a = time.time(); v.press('Install'); t.ok('installed', v.sees('It is installed for you*', timeout=25)); t.ok('within ten seconds', time.time() - a < 10, time.time() - a); v.press('Open'); t.ok('Open starts it', v.window(GAME)); v.key('alt-f4'); t.ok('and it ends', v.gone(GAME))
    sh('open /home'); v.window('Home'); v.press('Lua.xvapp', n=2); v.window(ask); t.ok('the same in Files', v.sees('Read and change all your files') and v.sees('Start other programs'), v.texts()); v.press('Cancel'); v.gone(ask); t.ok('Cancel installs nothing', 'lua' not in sh('xpkg list'))
    v.press('Bad.xvapp', n=2); t.ok('a damaged one is refused', v.sees('This cannot be installed') and v.unseen('Install', timeout=1), v.texts()); v.key('alt-f4'); v.gone(ask); v.press('Old.xapp', n=2); v.window(ask); t.ok('the old ending still works', v.sees('Install')); v.key('alt-f4'); v.gone(ask); v.key('alt-f4'); v.gone('Home')
    sh('/apps/settings applications &'); v.window('System Settings'); t.ok('the settings offer what comes with the system', v.sees('Ready to Install') and v.sees('Installed') and v.sees('Install…'), v.texts()); time.sleep(.3); t.shot(v, 'ports-settings')
    v.press('Install…'); v.window(ask); v.press('Install'); t.ok('and install it', v.sees('It is installed for you*') and 'org.lua.lua' in sh('xpkg list')); v.press('Open'); t.ok('Lua opens in the Terminal', wait(lambda: any('lua' in w['title'] and 'Terminal' in w['title'] for w in v.windows())), v.windows()); time.sleep(.5); v.type('print(6*7)\n'); time.sleep(.5); t.shot(v, 'ports-lua')
    from test_apps import make
    make(v, 't.show', '/bin/cat', 'command=tshow\ntypes=zz', 'Show'); sh('xpkg build /tmp/t.show /tmp/s.xvapp; xpkg install /tmp/s.xvapp; open /home/it*.zz'); t.ok('a file opens with a command in the Terminal, whatever signs its name has', v.sees('the right content'), v.texts())
    n = len(v.windows()); out = sh('open /home/two*.zz; sleep 1; ls /home'); t.ok('a line break in a name cannot begin another command', len(v.windows()) == n and 'hacked' not in out.split('\n'), out)

@group(80)
def ports_lua(t):
    """The language Lua as a command: its libraries, scripts, mistakes, and what the permissions leave of it."""
    files = {'calc.lua': b'print(1/2, 2^53, 10//3, -7%3, 0x10p2, math.maxinteger, math.sin(1))\nprint(string.format("%5.2f|%-4s|%x|%q", 3.14159, "ab", 255, "a\\nb"), ("x"):rep(3, ","))\nfor w in ("one two three"):gmatch("%a+") do io.write(w, ";") end print()\nprint(utf8.len("gr\xc3\xbcn"), #"gr\xc3\xbcn", select("#", table.unpack({}, 1, 200)))\n',
        'work.lua': b'local t = {} for i = 1, 200000 do t[i] = (i * 7919) % 100003 end table.sort(t) print(#t, t[1], t[200000])\nlocal c = coroutine.wrap(function() for i = 1, 3 do coroutine.yield(i) end end) print(c(), c(), c())\nfor i = 1, 60 do local s = ("x"):rep(1000000) end print(collectgarbage("count") < 30000)\nprint(pcall(function() local function f() return 1 + f() end return f() end))\n',
        'files.lua': b'local f = assert(io.open("/home/n.txt", "w")) f:write("a\\nb\\n", 12, "\\n") f:close()\nfor l in io.lines("/home/n.txt") do io.write("[", l, "]") end print()\nprint(os.rename("/home/n.txt", "/home/m.txt"), os.remove("/home/m.txt"), io.open("/home/m.txt"))\nprint(os.execute("true"), (select(3, os.execute("exit 7"))))\nlocal p = io.popen("echo piped") print(p:read("a"), p:close())\nprint(os.getenv("HOME"), os.time{year=2026, month=1, day=2, hour=3} > 1.7e9, os.date("%Y", 0))\n',
        'mod.lua': b'return {twice = function(x) return 2 * x end}\n', 'use.lua': b'print(require("mod").twice(21), ...)\nos.exit(3)\n'}
    v = t.vm(image=put('lua', files), cmdline='nogui', snapshot=False); sh = v.sh; t.ok('before it is installed there is no such command', 'not found' in sh('lua -v')); t.ok('install', 'is installed' in sh('xpkg install /sys/packages/Lua.xvapp')); t.ok('the version', 'Lua 5.5.1' in sh('lua -v'))
    t.eq('numbers and texts', sh('lua calc.lua').splitlines(), ['0.5\t9007199254740992.0\t3\t2\t64.0\t9223372036854775807\t0.8414709848078965', ' 3.14|ab  |ff|"a\\', 'b"\tx,x,x', 'one;two;three;', '4\t5\t200'])
    out = sh('lua work.lua', 40).splitlines(); t.eq('sorting, coroutines and memory', out[:3], ['200000\t0\t100002', '1\t2\t3', 'true']); t.ok('a recursion without an end is an error, not a crash', len(out) > 3 and out[3].startswith('false') and 'stack overflow' in out[3], out[3:5])
    t.eq('files and programs', sh('lua files.lua').splitlines(), ['[a][b][12]', 'true\ttrue\tnil\t/home/m.txt: no such file or directory\t2', 'true\t7', 'piped', '\ttrue\texit\t0', '/home\ttrue\t1970'])
    t.eq('modules, arguments and the result', sh('lua use.lua a "b c"; echo $?'), '42\ta\tb c\n3\n'); out = sh('lua -e "error([[oops]])"; echo $?'); t.ok('a mistake says where', 'oops' in out and 'stack traceback' in out and out.endswith('1\n'), out); t.ok('a missing file', 'cannot open' in sh('lua none.lua')); t.eq('from a pipe', sh('echo "print(5)" | lua -'), '5\n')
    v.send('lua\n'); v.expect(r'\n> '); v.send('x = 21\n'); v.expect(r'\n> '); v.send('x*2\n'); t.ok('line by line', v.expect(r'\n42')); v.send('for i=1,2 do\n'); t.ok('an unfinished line goes on', v.expect(r'>> ')); v.send('print("n"..i) end\n'); t.ok('and runs', v.expect(r'n1\s+n2')); v.send('os.exit()\n'); time.sleep(.3); t.ok('back in the shell', 'yes' in sh('echo yes'))
    v.send('lua\n'); v.expect(r'\n> '); v.send('while true do end\n'); time.sleep(.4); v.send('\x03'); time.sleep(.3); t.ok('^C ends it', 'yes' in sh('echo yes')); v.send('lu\t-v\n'); t.ok('Tab completes the command', v.expect(r'-v\s+Lua 5'))
    sh('echo org.lua.lua=files >> /home/.config/permissions.conf'); out = sh('lua calc.lua; lua -e "print(io.open([[/home/calc.lua]]))"'); t.ok('without "files" it reads the file it is given and no other', '0.5' in out and 'permission denied' in out, out); sh('rm /home/.config/permissions.conf; xpkg remove org.lua.lua'); t.ok('removed, the command is gone', 'not found' in sh('lua -v'))

@group(110)
def ports_game(t):
    """Freedoom: menu, walking, shooting, saving, settings, pause, own maps and broken files."""
    m = own_map(); v = t.desktop(image=put('game', {'map.wad': m, 'half.wad': m[:9000], 'text.wad': b'just a text\n' * 9}), snapshot=False); sh = v.sh; sh('xpkg install /sys/packages/Freedoom.xvapp', 30); go = lambda: (sh('open org.xevyron.freedoom > /dev/null'), v.window(GAME), time.sleep(1.5))
    go(); a = view(t, v, 'ports-title'); t.ok('the title is a picture and not stripes', len(set(a.resize((160, 110)).getdata())) > 100 and unlike(a, a.transpose(1)) > 20, (len(set(a.resize((160, 110)).getdata())), unlike(a, a.transpose(1))))
    v.key('f4'); time.sleep(.3); v.key('left'); v.key('left'); v.key('esc'); begin(v); a = view(t, v, 'ports-game'); v.hold('w'); time.sleep(.9); v.hold('w', False); time.sleep(.3); b = view(t, v, 'ports-walk'); t.ok('W walks', unlike(a, b) > 15, unlike(a, b)); v.hold('left'); time.sleep(.5); v.hold('left', False); time.sleep(.3); c = view(t, v, 'ports-turn'); t.ok('the arrows turn', unlike(b, c) > 15, unlike(b, c))
    ammo = lambda im: im.crop((0, 500, 95, 560)); v.key('ctrl'); time.sleep(.8); d = view(t, v, 'ports-shot'); t.ok('Ctrl shoots, there is less ammunition', unlike(ammo(c), ammo(d)) > 2, unlike(ammo(c), ammo(d))); v.key('ctrl-spc'); time.sleep(.4); t.ok('Ctrl+Space belongs to the game too', v.texts() == [GAME, ':game'], v.texts())
    v.key('f2'); time.sleep(.3); v.key('ret'); v.type('one'); v.key('ret'); time.sleep(.5); t.ok('a game is saved', 'doomsav0.dsg' in sh('ls %s/.savegame' % DATA), sh('ls -a %s' % DATA)); time.sleep(3); d = view(t, v, 'ports-saved')
    sh('open /home'); v.window('Home'); time.sleep(.8); v.key('alt-f4'); v.gone('Home'); e = [view(t, v, 'ports-pause')]; time.sleep(1.2); e.append(view(t, v, 'ports-pause2')); top = lambda im: im.crop((250, 0, 550, 60)); t.ok('it goes on when the window is in front again', unlike(top(d), top(e[1])) < 8, unlike(top(d), top(e[1])))
    v.key('f10'); time.sleep(.3); v.key('y'); t.ok('F10 and Y end it', v.gone(GAME)); t.ok('the settings are kept', 'sfx_volume 6\n' in sh('cat %s/settings.cfg' % DATA), sh('cat %s/settings.cfg' % DATA)); go(); v.key('f3'); time.sleep(.3); v.key('ret'); time.sleep(1.4); e = view(t, v, 'ports-loaded'); t.ok('and the saved game is loaded', unlike(d, e) < 15, unlike(d, e)); x = v.window(GAME); v.click(x['x'] + 400, x['y'] + 15, n=2); time.sleep(.8); t.ok('the window can be enlarged', v.window(GAME)['w'] > 1300); v.key('alt-f4'); v.gone(GAME)
    sh('open /home/map.wad > /dev/null'); v.window(GAME); time.sleep(1.5); begin(v); t.ok('a map of somebody else', unlike(a, view(t, v, 'ports-map')) > 25); v.key('alt-f4'); v.gone(GAME); t.ok('its saved games have a folder of their own', 'map.wad' in sh('ls %s' % DATA), sh('ls %s' % DATA))
    for f, says in (('half', '“/home/half.wad” is damaged or not complete.'), ('text', '“/home/text.wad” is not a WAD file.')): sh('open /home/%s.wad > /dev/null' % f); t.ok('%s.wad: a message' % f, v.sees('The game cannot go on') and v.sees(says), v.texts()); t.shot(v, 'ports-' + f); v.press('Close'); t.ok('%s.wad: and the end' % f, wait(lambda: not any('Freedoom' in w['title'] for w in v.windows())), v.windows())
    t.ok('no crash was reported', v.unseen('*has crashed*', 0), v.texts(0))

@group(90)
def ports_sound(t):
    """The music and the shots of Freedoom, recorded by the sound card; without a card or the permission it is silent and runs."""
    import numpy as np
    rec = os.path.join(TMP, 'game-%d.wav' % os.getpid()); v = t.desktop(extra=vm.sound('wav,path=%s,out.frequency=48000,out.channels=2' % rec.replace('\\', '/'))); sh = v.sh; sh('volume 100; xpkg install /sys/packages/Freedoom.xvapp', 30); sh('open org.xevyron.freedoom > /dev/null'); v.window(GAME); time.sleep(5); v.key('f4'); time.sleep(.3); v.key('down')
    for _ in range(9): v.key('left')
    v.key('esc'); time.sleep(.4); begin(v); time.sleep(1)
    for _ in range(3): v.key('ctrl'); time.sleep(.8)
    v.key('alt-f4'); v.gone(GAME); time.sleep(.5); v.close(); d = np.frombuffer(open(rec, 'rb').read()[44:], dtype='<i2').reshape(-1, 2).astype(float) / 32768; discard(rec); n = 4800; rms = np.array([np.sqrt((d[i:i + n] ** 2).mean()) for i in range(0, len(d) - n, n)])
    first = int(np.argmax(rms > .01)); tune = d[first * n:first * n + 4 * 48000]; f = np.abs(np.fft.rfft(tune[:, 0] * np.hanning(len(tune)))); note = lambda hz: f[int(hz * 4) - 6:int(hz * 4) + 7].max(); t.ok('the title music plays for seconds', (rms[first:first + 40] > .01).all(), rms[first:first + 40].round(3))
    t.ok('it is loud enough and not cut off', .03 < rms[first:first + 40].mean() < .4 and abs(d).max() < .99, (rms[first:first + 40].mean(), abs(d).max())); t.ok('the first notes are those of the piece, C and G', min(note(523.25), note(392)) > 8 * np.median(f[1200:3000]), (note(523.25), note(392), np.median(f[1200:3000]))); t.ok('it has no part that stands still', abs(tune.mean()) < .003, tune.mean())
    late = rms[-45:]; t.ok('with the music off the shots can be heard and end', (late > .01).sum() >= 3 and (late < .002).sum() >= 5, late.round(3))
    for what, extra, more in (('without a sound card', None, 'true'), ('without the permission', vm.sound('none'), 'mkdir /home/.config; echo org.xevyron.freedoom=sound >> /home/.config/permissions.conf')):
        v = t.desktop(extra=extra) if extra else t.desktop(); v.sh(more + '; xpkg install /sys/packages/Freedoom.xvapp; open org.xevyron.freedoom > /dev/null', 30); v.window(GAME); time.sleep(1.2); begin(v); a = view(t, v, 'ports-silent'); v.hold('up'); time.sleep(.7); v.hold('up', False); time.sleep(.2); t.ok(what + ' the game runs', unlike(a, view(t, v, 'ports-silent')) > 10); v.key('alt-f4'); t.ok(what + ' it ends', v.gone(GAME)); v.close()
