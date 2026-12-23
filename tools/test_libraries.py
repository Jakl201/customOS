"""Tests of the libraries of other projects: their own test programs run in the system, and what they expect comes from their own files."""
import glob, hashlib, os, re, struct, subprocess, sys, time, zlib
from testkit import *
import novafs
from test_users import login
from test_developer import with_files, in_image

P = 'third_party/'
def make(t, programs):
    """Compiles for the system what the projects bring along. programs: name -> arguments"""
    import xevcc; from concurrent.futures import ThreadPoolExecutor as Pool
    out = lambda n: '%s/%s-%s' % (TMP, t.name, n) # groups run side by side
    r = list(Pool(4).map(lambda n: xevcc.compile_link(['-w', '-o', out(n)] + [x.replace('@', ROOT + '/' + P) for x in programs[n]]), programs)); t.eq('the test programs can be compiled', r, [0] * len(programs))
    return {n: out(n) for n in programs}
def user_vm(t, name, tree): v = t.vm(image=with_files(name, tree), cmdline='nogui', snapshot=False); login(v, 'user', 'secret'); v.sh('cd /home/src; chmod 755 *'); return v
def folder(d, to): return {to + '/' + os.path.relpath(f, ROOT + '/' + d).replace('\\', '/'): os.path.relpath(f, ROOT) for f in glob.glob(ROOT + '/' + d + '/**/*.*', recursive=True) if os.path.isfile(f)}
def script(t, tree, lines): f = '%s/%s-run.sh' % (TMP, t.name); open(f, 'w', newline='\n').write('\n'.join(lines) + '\n'); tree['run.sh'] = f

@group(90)
def lib_zlib(t):
    """zlib: its example.c and minigzip.c, compiled by clang and by the compiler of the system; and data that Python has packed."""
    import gzip, random; r = random.Random(7); data = b''.join(bytes([r.choice(b'abcdefg \n')]) * r.randint(1, 9) for _ in range(60000)) + r.randbytes(100000); raw = TMP + '/z.raw'; gz = TMP + '/z2.gz'; open(raw, 'wb').write(data); open(gz, 'wb').write(gzip.compress(data[::-1]))
    v = user_vm(t, 'libz', {**make(t, {'example': ['@zlib/test/example.c'], 'minigzip': ['@zlib/test/minigzip.c']}), 'raw': raw, 'back.gz': gz, 'example.c': P + 'zlib/test/example.c', 'minigzip.c': P + 'zlib/test/minigzip.c'}); sh = lambda c, s=60: v.sh(c, s)
    for who in 'clang', 'xcc':
        if who == 'xcc': out = sh('xcc -s -o example example.c && xcc -s -o minigzip minigzip.c'); t.ok('xcc compiles both, and finds the library itself', 'error' not in out and 'xcc:' not in out, out)
        out = sh('./example foo.gz && echo all fine'); t.ok(who + ': example.c finds nothing wrong', 'all fine' in out and out.count('inflate') >= 4 and 'large_inflate(): OK' in out and 'inflate with dictionary: hello, hello!' in out, out)
        sh('cp raw a%s; ./minigzip a%s; cp back.gz b%s.gz; ./minigzip -d b%s.gz' % ((who,) * 4)); packed, back = in_image(v, 'users/user/src/a%s.gz' % who, 'users/user/src/b' + who)
        t.ok(who + ': Python unpacks what minigzip packs', gzip.decompress(packed) == data and len(packed) < len(data) * .7, len(packed)); t.ok(who + ': and the other way round', back == data[::-1])

PNG = P + 'libpng/'
def png_runs(t, name, programs, runs, more=None):
    """Runs a list of (what, command) and asks each for its result. The pictures of libpng are in testpngs and pngsuite."""
    progs = make(t, {n: ['@libpng/pngtest.c'] if n == 'pngtest' else ['@libpng/contrib/libtests/%s.c' % n, '-I@libpng/contrib/libtests'] for n in programs}); tree = {**progs, **png_pictures(), 'pngtest.png': PNG + 'pngtest.png', **(more or {})}
    script(t, tree, ['%s > log%d 2>&1 && echo =%d good || echo =%d bad' % (c, i, i, i) for i, (_, c) in enumerate(runs)]); v = user_vm(t, name, tree); out = v.sh('sh run.sh', 160); res = dict(re.findall(r'=(\d+) (good|bad)', out))
    for i, (what, _) in enumerate(runs): t.ok(what, res.get(str(i)) == 'good', '' if res.get(str(i)) == 'good' else v.sh('tail -n 12 log%d' % i) if str(i) in res else 'not reached: ' + out[-300:])
    return v
def png_pictures(): return {**folder(PNG + 'contrib/testpngs', 'testpngs'), **folder(PNG + 'contrib/pngsuite', 'pngsuite')}

@group(120)
def lib_png(t):
    """libpng: pngtest, pngunknown, pngimage and pnggetset, with the pictures and in the ways its tests folder asks for."""
    pics = sorted(png_pictures()); runs = [('pngtest: its own picture', './pngtest --strict pngtest.png'), ('pngtest: png-3', './pngtest --strict testpngs/png-3/cicp-display-p3_reencoded.png'), ('pngtest: badcrc', './pngtest --relaxed testpngs/crashers/badcrc.png')]
    runs += [('pngtest: ' + os.path.basename(f), './pngtest --xfail ' + f) for f in pics if '/crashers/' in f and 'badcrc' not in f]
    runs += [('pngunknown: ' + o, './pngunknown --strict %s pngtest.png' % o) for o in ('default=discard', 'default=save', 'default=if-safe', 'default=discard IDAT=save', 'bKGD=save cHRM=save gAMA=save all=discard iCCP=save sBIT=save sRGB=save eXIf=save', 'sTER=if-safe', 'vpAg=if-safe')]
    suite = [f for f in pics if re.fullmatch(r'pngsuite/\w+\.png', f)]; runs += [('pngimage: part %d' % (i // 12 + 1), './pngimage --list-combos --log ' + ' '.join(suite[i:i+12])) for i in range(0, len(suite), 12)] + [('pnggetset', './pnggetset')]
    v = png_runs(t, 'libpng', ('pngtest', 'pngunknown', 'pngimage', 'pnggetset'), runs, {'pngtest.c': PNG + 'pngtest.c'})
    out = v.sh('xcc -s -o own pngtest.c && ./own --strict pngtest.png && echo all fine', 60); t.ok('compiled by xcc pngtest passes as well', 'all fine' in out and 'libpng passes test' in out, out[-1500:])

@group(150)
def lib_png_valid(t):
    """libpng: pngvalid, which makes pictures of every kind and compares each conversion with its own arithmetic."""
    ways = {'standard': '--standard', 'transform': '--transform', 'progressive-interlace-standard': '--standard --progressive-read --interlace', 'progressive-size': '--size --progressive-read', 'progressive-standard': '--standard --progressive-read'}
    ways.update({'gamma-' + o: '--gamma-' + o for o in ('threshold', 'transform', 'sbit', '16-to-8', 'background', 'alpha-mode')}); png_runs(t, 'libpngv', ('pngvalid',), [('pngvalid: ' + n, './pngvalid --strict ' + o) for n, o in ways.items()])

@group(150)
def lib_png_expand(t):
    """libpng: the parts of pngvalid that calculate with 16 bits."""
    png_runs(t, 'libpnge', ('pngvalid',), [('pngvalid: gamma-expand16-' + o, './pngvalid --strict --gamma-%s --expand16' % o) for o in ('alpha-mode', 'background', 'transform')])

def png_simple(t, name, gammas, extra):
    kind = lambda f: next((g for g in ('linear', 'sRGB', '1.8') if re.search('-%s[.-]' % re.escape(g), f)), 'none'); pics = [f for f in sorted(png_pictures()) if re.fullmatch(r'testpngs/[^/]+\.png', f)]; runs = []
    for g in gammas:
        for a in 'none', 'alpha':
            files = [f for f in pics if kind(f) == g and ('-alpha' in f) == (a == 'alpha')]; runs += [('pngstest: %s %s %d' % (g, a, i // 12 + 1), './pngstest --tmpfile %s%s- --log %s' % (g, a, ' '.join(files[i:i+12]))) for i in range(0, len(files), 12)]
    some = ' '.join('testpngs/%s.png' % n for n in ('gray-1', 'gray-16-linear', 'rgb-8-linear', 'rgb-16-linear', 'palette-8-tRNS', 'gray-alpha-8-linear', 'gray-alpha-16-linear', 'rgb-alpha-8-1.8', 'rgb-alpha-8-sRGB', 'rgb-alpha-16-linear'))
    for n, o, f in (('large stride', '--stride-extra 33000', 'testpngs/rgb-alpha-16-linear.png'), ('negative stride', '--negative-stride', some), ('negative stride and more', '--negative-stride --stride-extra 7', some)) * extra: runs.append(('pngstest: ' + n, './pngstest %s --tmpfile s- --log %s' % (o, f)))
    png_runs(t, name, ('pngstest',), runs)
@group(150)
def lib_png_simple(t):
    """libpng: pngstest, which tries the simple interface that the pictures of the system use."""
    png_simple(t, 'libpngs', ('none', 'linear'), 0)
@group(150)
def lib_png_simple2(t):
    """libpng: pngstest with the other two kinds of brightness, and with rows that lie apart or upside down."""
    png_simple(t, 'libpngt', ('sRGB', '1.8'), 1)

@group(200)
def lib_jpeg(t):
    """libjpeg-turbo: every test of the programs cjpeg, djpeg, jpegtran and example in its CMakeLists.txt, with the checksums from there."""
    import cmaketests; s = '@libjpeg-turbo/src/'; w = lambda *n: [s + 'wrapper/%s.c' % x for x in n]; f = ['-DBMP_SUPPORTED', '-DGIF_SUPPORTED', '-DPNG_SUPPORTED', '-DSPNG_STATIC', '-DPPM_SUPPORTED', '-DTARGA_SUPPORTED', '-I' + s[:-1], '-I' + s + 'spng', s + 'cdjpeg.c']; all3 = lambda n: ['%s-%d' % (n, b) for b in (8, 12, 16)]
    progs = make(t, {'cjpeg-static': f + [s + x + '.c' for x in ('cjpeg', 'rdbmp', 'rdgif', 'rdswitch', 'rdtarga', 'spng/spng')] + w(*all3('rdpng'), *all3('rdppm')), 'djpeg-static': f + [s + x + '.c' for x in ('djpeg', 'rdswitch', 'wrbmp', 'wrtarga', 'spng/spng')] + w('rdcolmap-8', 'rdcolmap-12', 'wrgif-8', 'wrgif-12', *all3('wrpng'), *all3('wrppm')),
        'jpegtran-static': f + [s + x + '.c' for x in ('jpegtran', 'rdswitch', 'transupp')], 'example-static': f[6:7] + [s + 'example.c']})
    tests = cmaketests.jpeg_tests(ROOT + '/' + P + 'libjpeg-turbo/CMakeLists.txt'); runs = [(n, c) for n, c in tests if c[0] in progs]; sums = [(n, c) for n, c in tests if c[0] == 'md5cmp']; t.eq('all tests of the project are known', [len(runs) + len(sums), len(sums) > 100], [len(tests), True])
    tree = {**progs, **folder(P + 'libjpeg-turbo/testimages', 'testimages')}; script(t, tree, ['./%s && echo =%d good || echo =%d bad' % (' '.join(c), i, i) for i, (_, c) in enumerate(runs)])
    v = user_vm(t, 'libjpeg', tree); out = v.sh('sh run.sh', 180); res = dict(re.findall(r'=(\d+) (good|bad)', out))
    for i, (n, _) in enumerate(runs): t.ok(n, res.get(str(i)) == 'good', out[-600:] if res.get(str(i)) != 'good' else '')
    v.sh('sync'); g, off, _ = novafs.open_image(v.image, 'rb'); fs = novafs.NovaFS(g, off)
    for n, c in sums: at = fs.find('users/user/src/' + c[2]); t.eq(n, hashlib.md5(fs.read(at)).hexdigest() if at else 'no file', c[1])
    g.close()

def trimmed(w, h, px):
    """The letter without empty lines and columns around it."""
    rows = [px[y*w:y*w+w] for y in range(h)]; ys = [y for y in range(h) if any(rows[y])]; xs = [x for x in range(w) if any(r[x] for r in rows)]
    return xs[-1] - xs[0] + 1, ys[-1] - ys[0] + 1, b''.join(r[xs[0]:xs[-1]+1] for r in rows[ys[0]:ys[-1]+1])

@group(120)
def lib_freetype(t):
    """FreeType: its regression tests, and letters that have to look like those that the FreeType inside Pillow draws on this computer."""
    ft = P + 'freetype/tests/'; fonts = [TMP + '/issue-1469-%d.ttf' % n for n in range(32764, 32768)]; subprocess.run([sys.executable, '-I', ROOT + '/' + ft + 'issue-1469/make-fonts.py'] + fonts, check=True, stdout=subprocess.DEVNULL)
    from PIL import ImageFont, __version__; face = ImageFont.load_default(20); face.path.seek(0); ttf = TMP + '/aileron.ttf'; open(ttf, 'wb').write(face.path.read())
    progs = make(t, {'varc': ['@freetype/tests/varc/main.c'], 'reverse': ['@freetype/tests/outline-reverse/main.c'], 'i1469': ['@freetype/tests/issue-1469/main.c'], 'typeface': [ROOT + '/tools/xcc/typeface.c']}); tree = {**progs, **folder(ft + 'data', 'data'), **{'f%d.ttf' % i: f for i, f in enumerate(fonts)}, 'aileron.ttf': ttf, 'typeface.c': 'tools/xcc/typeface.c'}; v = user_vm(t, 'libft', tree)
    for n, c in ('varc', 'export FREETYPE_TESTS_DATA_DIR=/home/src/data; ./varc'), ('outline-reverse', './reverse'), ('issue-1469', './i1469 f0.ttf f1.ttf f2.ttf f3.ttf'): out = v.sh(c + ' && echo all fine', 90); t.ok('its test ' + n, 'all fine' in out, out)
    word = 'Xevyron&@gS8'
    for size in 13, 32, 90:
        face = ImageFont.truetype(ttf, size, layout_engine=ImageFont.Layout.BASIC); lines = v.sh('./typeface aileron.ttf %d "%s"' % (size, word), 30).strip().split('\n'); t.ok('%d pixels: the font opens' % size, lines[0].startswith('Aileron Regular') and len(lines) == len(word) + 1, lines[0]); worst = 0; boxes = []
        for c, l in zip(word, lines[1:]):
            _, w, h, left, top, adv, *px = l.split(' '); mine = trimmed(int(w), int(h), bytes.fromhex(px[0])); mask, _ = face.getmask2(c, 'L'); his = trimmed(*mask.size, bytes(mask)); same = mine[:2] == his[:2]; boxes.append(same); worst = max([worst] + [abs(x - y) for x, y in zip(mine[2], his[2])]) if same else 255
        t.ok('%d pixels: the letters have the same size as in Pillow' % size, all(boxes), boxes); t.ok('%d pixels: and every point the same grey' % size, worst <= 1, worst)
    a = v.sh('./typeface aileron.ttf 32 Hello'); out = v.sh('xcc -s -o own typeface.c && ./own aileron.ttf 32 Hello', 60); t.eq('compiled by xcc it draws the same', out, a)

# ---- pictures in the system: <picture.h>, made from the libraries ----
def samples(folder):
    """Pictures of all kinds, made by Pillow. Returns name -> what the system should make of it (RGBA)"""
    from PIL import Image, ImageDraw; import random; r = random.Random(3); os.makedirs(folder, exist_ok=True); w, h = 90, 61
    rgb = Image.merge('RGB', [Image.linear_gradient('L').resize((w, h)), Image.radial_gradient('L').resize((w, h)), Image.linear_gradient('L').rotate(90).resize((w, h))]); ImageDraw.Draw(rgb).rectangle((5, 5, 30, 20), (250, 20, 30)); rgba = rgb.copy(); rgba.putalpha(Image.radial_gradient('L').resize((w, h)))
    pal = rgb.quantize(60); clear = pal.copy(); turned = Image.Exif(); turned[0x112] = 6; want = {}
    def add(name, im, seen=None, **kw): im.save(folder + '/' + name, **kw); want[name] = (seen or Image.open(folder + '/' + name)).convert('RGBA')
    add('rgb.png', rgb); add('rgba.png', rgba); add('gray.png', rgb.convert('L')); add('la.png', rgba.convert('LA')); add('palette.png', pal); add('clear.png', clear, transparency=0); add('bits.png', rgb.convert('1')); add('plain.bmp', rgb)
    add('rgb.jpg', rgb, quality=93); add('gray.jpeg', rgb.convert('L')); add('progressive.jpg', rgb, progressive=True, subsampling=0); add('small.jpg', rgb, subsampling=2, quality=60)
    add('turned.jpg', rgb, exif=turned.tobytes()); from PIL import ImageOps; want['turned.jpg'] = ImageOps.exif_transpose(Image.open(folder + '/turned.jpg')).convert('RGBA'); add('ink.jpg', rgb.convert('CMYK'), quality=95)
    for i in range(1, 9): e = Image.Exif(); e[0x112] = i; add('way%d.jpg' % i, rgb, exif=e.tobytes(), subsampling=0); want['way%d.jpg' % i] = ImageOps.exif_transpose(Image.open(folder + '/way%d.jpg' % i)).convert('RGBA')
    return want
def apart(a, b):
    """The largest and the mean difference of two pictures; colours count as much as they are visible."""
    from PIL import ImageChops, ImageStat
    if a.size != b.size: return 999, 999
    p = [ImageChops.multiply(x.convert('RGB'), x.getchannel('A').convert('RGB')) for x in (a, b)]; d = ImageChops.difference(*p); e = ImageChops.difference(a.getchannel('A'), b.getchannel('A')); return max([x[1] for x in d.getextrema()] + [e.getextrema()[1]]), max(ImageStat.Stat(d).mean)

@group(100)
def pictures(t):
    """<picture.h>: every kind of picture gives what Pillow gives; written pictures can be read by Pillow; broken files are refused."""
    from PIL import Image; import io, random; d = TMP + '/pics'; want = samples(d); r = random.Random(11); bad = TMP + '/broken'; os.makedirs(bad, exist_ok=True); names = sorted(want)
    for i in range(240):
        b = bytearray(open(d + '/' + names[i % len(names)], 'rb').read())
        for _ in range(r.choice((1, 3, 20))): b[r.randrange(len(b))] = r.randrange(256)
        open('%s/%03d' % (bad, i), 'wb').write(b[:r.randrange(1, len(b))] if i % 3 == 0 else b)
    chunk = lambda k, x: struct.pack('>I', len(x)) + k + x + struct.pack('>I', zlib.crc32(k + x)); big = b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', 16000, 16000, 8, 6, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(bytes(1000))) + chunk(b'IEND', b''); open(bad + '/bomb', 'wb').write(big)
    v = user_vm(t, 'pics', {**{'in/' + n: d + '/' + n for n in names}, **{'broken/%s' % n: bad + '/' + n for n in sorted(os.listdir(bad))}, 'pictures.c': 'tools/xcc/pictures.c'}); out = v.sh('xcc -s -o pictures pictures.c', 40); t.ok('a program of a developer reads pictures with xcc alone', 'error' not in out and 'xcc:' not in out, out)
    out = v.sh('mkdir out; ' + '; '.join('./pictures in/%s out/%s.png' % (n, n) for n in names), 60); t.eq('all of them can be read', out.count('saved'), len(names)); v.sh('./pictures in/rgb.png out/a.jpg; ./pictures in/rgb.png out/b.bmp; ./pictures in/rgb.jpg out/eighth.png 11'); made = lambda n: Image.open(io.BytesIO(in_image(v, 'users/user/src/out/' + n)[0]))
    for n in names: big, mean = apart(made(n + '.png').convert('RGBA'), want[n]); lossy = n.endswith(('jpg', 'jpeg')); t.ok('%s: as in Pillow' % n, big <= (6 if lossy else 2) and mean < 1.5, (big, mean))
    rgb = want['rgb.png']; f = io.BytesIO(); rgb.convert('RGB').save(f, 'JPEG', quality=92, subsampling=2); his = apart(Image.open(f).convert('RGBA'), rgb)[1]; t.ok('written as JPEG, as close as with Pillow', made('a.jpg').format == 'JPEG' and apart(made('a.jpg').convert('RGBA'), rgb)[1] <= his + .1, (apart(made('a.jpg').convert('RGBA'), rgb), his)); t.ok('written as BMP', made('b.bmp').format == 'BMP' and apart(made('b.bmp').convert('RGBA'), rgb)[0] == 0); t.eq('a large JPEG can be read smaller at once', made('eighth.png').size, (12, 8))
    t.eq('what is transparent stays so, the rest needs no alpha', [made('rgba.png.png').mode, made('rgb.png.png').mode], ['RGBA', 'RGB']); out = v.sh('./pictures -all broken', 60); t.ok('240 broken files and one that claims to be huge: nothing breaks', re.search(r'(\d+) pictures, (\d+) refused', out) and sum(map(int, re.search(r'(\d+) pictures, (\d+) refused', out).groups())) == 482, out)

@group(120)
def pictures_desktop(t):
    """PNG and JPEG in the Finder, Quick Look, Paint, as wallpaper, on web pages and as screenshots."""
    from PIL import Image, ImageDraw; import io, threading, http.server; from test_desktop import start, conf, ls; d = TMP + '/photos'; os.makedirs(d, exist_ok=True); red, green, blue = (220, 40, 40), (30, 170, 80), (40, 90, 220)
    photo = Image.new('RGB', (2400, 1600), green); ImageDraw.Draw(photo).rectangle((0, 0, 1199, 1599), red); photo.save(d + '/photo.jpg', quality=90); shape = Image.new('RGBA', (300, 200), (0, 0, 0, 0)); ImageDraw.Draw(shape).rectangle((100, 50, 199, 149), blue + (255,)); shape.save(d + '/shape.png'); near = lambda a, b, by=14: all(abs(x - y) <= by for x, y in zip(a, b))
    class H(http.server.BaseHTTPRequestHandler):
        def log_message(self, *a): pass
        def do_GET(self):
            b, k = {'/': (b'<html><title>Pictures</title><body><p><img src="photo.jpg?w=1"></p><p><img src="shape.png"></p></body></html>', 'text/html')}.get(self.path) or (open(d + '/' + self.path[1:].split('?')[0], 'rb').read(), 'image/*'); self.send_response(200); self.send_header('Content-Type', k); self.send_header('Content-Length', str(len(b))); self.end_headers(); self.wfile.write(b)
    s = http.server.ThreadingHTTPServer(('127.0.0.1', 0), H); threading.Thread(target=s.serve_forever, daemon=True).start(); url = 'http://10.0.2.2:%d/' % s.server_port; v = t.desktop(); v.sh('cd /home/Pictures; wget %sphoto.jpg; wget %sshape.png; echo no picture > wrong.png' % (url, url), 30)
    at = lambda x, y: picture(t.shot(v, 'pictures-now')).getpixel((x, y)); start(v, '/apps/files /home/Pictures', 'Pictures'); x, y, w, h = v.find('photo.jpg')[:4]; t.ok('the Finder shows small pictures', wait(lambda: near(at(x + w // 2 - 15, y - 36), red) and near(at(x + w // 2 + 15, y - 36), green)), (at(x + w // 2 - 15, y - 36), at(x + w // 2 + 15, y - 36))); t.shot(v, 'pictures-finder')
    v.press('photo.jpg', dy=-40); v.key('spc'); time.sleep(.6); im = picture(t.shot(v, 'pictures-quicklook')); n = sum(near(p, red) for p in im.getdata()); t.ok('Quick Look shows the photo', n > 25000, n); v.key('esc'); time.sleep(.3)
    v.press('shape.png', dy=-40); v.key('ret'); v.window('shape.png'); time.sleep(.4); X, Y = v.find(':picture')[:2]; t.ok('Paint opens a PNG, what was transparent is white', near(at(X + 150, Y + 100), blue) and near(at(X + 20, Y + 20), (255, 255, 255)), (at(X + 150, Y + 100), at(X + 20, Y + 20))); v.key('ctrl-s'); t.ok('it does not replace a transparent picture without a question', v.sees('Save Picture') or v.sees('Save As'), v.texts())
    v.key('ctrl-a'); v.type('/home/Pictures/copy\n'); t.ok('a name without ending becomes PNG', wait(lambda: 'copy.png' in ls(v, '/home/Pictures')), ls(v, '/home/Pictures')); v.window('copy.png'); v.key('ctrl-shift-s'); v.sees('Save As'); v.key('ctrl-a'); v.type('/home/Pictures/copy.jpg\n'); v.window('copy.jpg'); hd = v.sh('hexdump /home/Pictures/copy.jpg | head -n 1') + v.sh('hexdump /home/Pictures/copy.png | head -n 1'); t.ok('both are what they say', 'ff d8 ff' in hd and '89 50 4e 47' in hd, hd); v.key('alt-f4'); v.gone('copy.jpg')
    v.sh('open /home/Pictures/wrong.png &'); t.ok('a file that is no picture is refused in words', v.sees('*could not be opened*') or any('could not be opened' in x for x in v.texts()), v.texts()); v.key('ret'); time.sleep(.2); v.key('alt-f4'); time.sleep(.3)
    start(v, '/apps/paint /home/Pictures/photo.jpg', 'photo.jpg'); v.menu('File', 'Set as Wallpaper'); t.ok('a photo becomes the wallpaper', wait(lambda: 'wallpaper=/home/Pictures/photo.jpg' in conf(v)), conf(v)); v.key('alt-f4'); v.gone('photo.jpg'); v.key('meta_l-d'); time.sleep(.8); im = picture(t.shot(v, 'pictures-wallpaper')); W, H_ = im.size; t.ok('and fills the desktop', near(im.getpixel((W // 4, H_ // 2)), red, 30) and near(im.getpixel((W * 3 // 4, H_ // 2)), green, 30), (im.getpixel((W // 4, H_ // 2)), im.getpixel((W * 3 // 4, H_ // 2))))
    v.key('meta_l-s'); v.sees('Screenshot saved', part='note'); name = [n for n in ls(v, '/home/Pictures').split('\n') if 'Screenshot' in n]; name = re.search(r'Screenshot [\d.-]+ [\d.]+?\.png', ' '.join(name)); t.ok('a screenshot is a PNG', name, ls(v, '/home/Pictures')); v.sh('sync')
    if name: out = v.sh('ls -l "/home/Pictures/%s"; hexdump "/home/Pictures/%s" | head -n 2' % (name[0], name[0])); t.ok('it has the size of the screen', '89 50 4e 47' in out and all('%02x %02x' % (q >> 8, q & 255) in out for q in (W, H_)), out)
    start(v, '/apps/browser ' + url, 'Pictures'); place = lambda: sorted(r for r in v.read() if r[4] == ':picture'); t.ok('a web page has places for both', wait(lambda: sorted(r[2:4] for r in place()) [:1] == [(300, 200)] and len(place()) == 2 and all(abs(r[3] - r[2] * 2 / 3) < 2 for r in place()) and max(r[2] for r in place()) < v.window('Pictures')['w']), place())
    im = picture(t.shot(v, 'pictures-web')); (x, y, w, h), = [r[:4] for r in place() if r[2] > 300][:1] or [(0, 0, 8, 8)]; t.ok('and shows the photo', near(im.getpixel((x + 20, y + 20)), red) and near(im.getpixel((min(x + w * 3 // 4, W - 1), y + 20)), green) and not near(im.getpixel((x - 6, y + 20)), red, 60), [im.getpixel((x + 20, y + 20)), im.getpixel((x - 6, y + 20)), x, y, w, h])
    v.key('ctrl-end'); time.sleep(.6); im = picture(t.shot(v, 'pictures-web2')); small = [r for r in place() if r[2] == 300]; t.ok('and the PNG on the page, whose empty parts let the page through', small and near(im.getpixel((small[0][0] + 150, small[0][1] + 100)), blue) and near(im.getpixel((small[0][0] + 20, small[0][1] + 20)), im.getpixel((small[0][0] - 6, small[0][1] + 20)), 2), small); s.shutdown()
