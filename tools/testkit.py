"""What the tests share: checks, virtual machines, a web server, the runner and the report."""
import concurrent.futures, datetime, glob, http.server, itertools, math, os, random, re, shutil, socket, struct, sys, threading, time, traceback

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import vm, build
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = build.OUT; TMP = os.path.join(OUT, 'test')
IMG = os.path.join(TMP, 'base-%d.img' % os.getpid())    # a new system with neutral settings: results do not depend on what the user has changed
GROUPS = {}
ISOS = {}; _isos = threading.Lock()
def live_iso(words=None, **conf):
    """An ISO image of the live system from what has been built, with neutral settings. Made once for each choice of settings."""
    conf = {'keymap': 'us', 'timezone': '0', 'theme': 'dark', 'timesync': 'off', 'autologin': 'user', 'sudo': 'nopassword', **conf}; key = (words, *sorted(conf.items()))
    with _isos:
        if key not in ISOS: path = os.path.join(TMP, 'live-%d-%d.iso' % (os.getpid(), len(ISOS))); build.live_iso(path, conf, words); ISOS[key] = path
        return ISOS[key]

def own_image(name, people, **conf):
    """A system with its own accounts, for tests that change it or need other people."""
    p = os.path.join(TMP, 'disk-%s-%d.img' % (name, os.getpid())); build.test_image(p, people, **conf); return p

REALTIME = set()
def group(limit=70, realtime=False):
    """Marks a function as a group of checks. limit: seconds after which its machines are stopped. realtime: it checks that every picture and every sound comes in time, so it runs after the others, with one group beside it."""
    def deco(f):
        GROUPS[f.__name__] = (f, limit)
        if realtime: REALTIME.add(f.__name__)
        return f
    return deco

class T:
    """Collects checks of one group."""
    def __init__(self, name, limit): self.name, self.limit, self.checks, self.vms, self.number = name, limit, [], [], itertools.count()
    def ok(self, what, cond, detail=''):
        s = '' if cond else str(detail); self.checks.append((what, bool(cond), s if len(s) < 1500 else s[:400] + ' [...] ' + s[-1000:])); return bool(cond)
    def eq(self, what, got, want): return self.ok(what, got == want, 'got %r, expected %r' % (got, want))
    def becomes(self, what, get, want, by=0, timeout=4):
        """Wait until a value is what it should be (numbers: within `by`)."""
        same = lambda: (lambda g: g == want if not by else all(abs(a - b) <= by for a, b in zip(g, want)))(get())
        return self.ok(what, wait(same, timeout), 'is %r, expected %r' % (get(), want))
    def near(self, what, got, want, by): return self.ok(what, all(abs(a - b) <= by for a, b in zip(got, want)), 'got %r, expected %r within %r' % (got, want, by))
    def vm(self, **kw):
        kw.setdefault('limit', self.limit)
        if 'args' not in kw: kw.setdefault('image', IMG)
        v = vm.VM(log=open(os.path.join(TMP, '%s-%d.log' % (self.name, next(self.number))), 'wb'), **kw); self.vms.append(v); return v
    def desktop(self, **kw):
        v = self.vm(**kw); m = v.expect(r'desktop: (\d+)x(\d+), ready', 40); v.size = int(m[1]), int(m[2]); v.pos = 0; v.shell_ready(); return v
    def shot(self, v, name): return v.shot(os.path.join(TMP, name + '.png'))

def wait(cond, timeout=8):
    end = time.time() + timeout
    while time.time() < end:
        r = cond()
        if r: return r
        time.sleep(.1)
    return cond()

def all_at_once(*jobs):
    with concurrent.futures.ThreadPoolExecutor(4) as ex: [f.result() for f in [ex.submit(j) for j in jobs]]

def discard(path):
    """Windows may hold a file a moment longer than the machine that used it."""
    for _ in range(40):
        try: os.remove(path); return
        except OSError: time.sleep(.1)

def picture(path):
    from PIL import Image
    return Image.open(path).convert('RGB')

BIG = bytes(random.Random(5).randbytes(3_000_000))
PAGE = b'<html><head><title>Test Page</title></head><body><a href="next.html">follow me</a><h1>Heading &amp; more</h1><p>Some text</p></body></html>'
LONG = b'<html><head><title>Long Page</title></head><body><p>Beginning</p>' + b''.join(b'<p>Paragraph %d of a long page.</p>' % i for i in range(120)) + b'<h2 id="end">Finish</h2></body></html>'
FORM = b'<html><head><title>Form Page</title></head><body><h2>Questions</h2><form action="/got"><p>Name <input type="text" name="who" value="nobody"></p><p><input type="submit" value="Send"></p></form><p><img src="/pic.bmp" alt="a picture"></p><p><a href="long.html#end">jump</a></p></body></html>'
def bitmap(w, h, rgb): return b'BM' + struct.pack('<IHHI', 54 + w * h * 4, 0, 0, 54) + struct.pack('<IiiHHIIiiII', 40, w, h, 1, 32, 0, w * h * 4, 0, 0, 0, 0) + bytes((*rgb[::-1], 255)) * (w * h)
def tone(hz, seconds, rate=24000): # a WAV file
    d = b''.join(struct.pack('<h', int(12000 * math.sin(2 * math.pi * hz * i / rate))) for i in range(int(seconds * rate))); return b'RIFF' + struct.pack('<I', 36 + len(d)) + b'WAVEfmt ' + struct.pack('<IHHIIHH', 16, 1, 1, rate, rate * 2, 2, 16) + b'data' + struct.pack('<I', len(d)) + d
class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'
    def log_message(self, *a): pass
    def reply(self, body, code=200, **h):
        self.send_response(code); self.send_header('Content-Length', str(len(body)))
        for k, x in h.items(): self.send_header(k, x)
        self.end_headers(); self.wfile.write(body)
    def do_GET(self):
        p = self.path; self.server.seen.append(p)
        if p == '/big': self.reply(BIG)
        elif p == '/chunked':
            self.send_response(200); self.send_header('Transfer-Encoding', 'chunked'); self.end_headers()
            for i in range(200): c = b'part %d\n' % i * 50; self.wfile.write(b'%x\r\n%s\r\n' % (len(c), c))
            self.wfile.write(b'0\r\n\r\n')
        elif p.startswith('/moved'): self.reply(b'', 302, Location={'': '/small', '1': '//%s/small' % self.headers['Host'], '2': 'http://%s/deep/moved?to=/x' % self.headers['Host']}[p[6:]])
        elif p.startswith('/deep/moved'): self.reply(b'', 301, Location='small')
        elif p in ('/small', '/deep/small'): self.reply(b'small body\n')
        elif p == '/page.html': self.reply(PAGE)
        elif p == '/next.html': self.reply(PAGE.replace(b'Test Page', b'Second Page'))
        elif p == '/form.html': self.reply(FORM)
        elif p == '/long.html': self.reply(LONG)
        elif p == '/pic.bmp': self.reply(bitmap(120, 60, (40, 160, 240)))
        elif p.startswith('/got?'): self.reply(b'<title>Answer</title><p>received</p>')
        elif p.startswith('/tone'): self.reply(tone(int(re.search(r'\d+', p)[0]), 2 if p.endswith('x2') else 6))
        elif p == '/slow': time.sleep(5); self.reply(PAGE.replace(b'Test Page', b'Slow Page'))
        else: self.reply(b'nothing here', 404)
def web():
    s = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Handler); s.daemon_threads = True; s.seen = []; threading.Thread(target=s.serve_forever, daemon=True).start(); return s, 'http://10.0.2.2:%d' % s.server_port

class Router(threading.Thread):
    """A network with a single router that behaves as the test wants. QEMU sends every frame with its length in front."""
    def __init__(self, net='192.168.178.', delay=0, unicast=False, lease=86400):
        super().__init__(daemon=True); self.net, self.delay, self.unicast, self.lease = net, delay, unicast, lease; self.silent = False; self.refuse = 0; self.heard = []; self.pings = 0; self.mac = bytes.fromhex('020102030405')
        self.srv = socket.create_server(('127.0.0.1', 0)); self.port = self.srv.getsockname()[1]; self.start()
    def ip(self, n): return socket.inet_aton(self.net + str(n))
    def said(self, kind): return [t for t, k, _ in self.heard if k == kind]
    def run(self):
        c = self.srv.accept()[0]; f = c.makefile('rb'); self.out = c
        try:
            while h := f.read(4): self.frame(f.read(int.from_bytes(h, 'big')))
        except OSError: pass
    def send(self, to, kind, data): d = (to + self.mac + kind + data).ljust(60, b'\0'); self.out.sendall(len(d).to_bytes(4, 'big') + d)
    @staticmethod
    def sum(d): s = sum(struct.unpack('>%dH' % ((len(d) + 1) // 2), d + b'\0' * (len(d) % 2))); s = (s & 0xFFFF) + (s >> 16); return ~(s + (s >> 16)) & 0xFFFF
    def packet(self, to, proto, dst, data): h = struct.pack('>BBHHHBBH4s4s', 0x45, 0, 20 + len(data), 7, 0, 64, proto, 0, self.ip(1), dst); self.send(to, b'\x08\x00', h[:10] + self.sum(h).to_bytes(2, 'big') + h[12:] + data)
    def frame(self, d):
        me, kind, p = d[6:12], d[12:14], d[14:]
        if kind == b'\x08\x06' and p[7] == 1 and p[24:28] == self.ip(1): self.send(me, kind, p[:7] + b'\2' + self.mac + self.ip(1) + me + p[14:18])
        elif kind == b'\x08\x00' and p[9] == 1 and p[16:20] == self.ip(1) and p[20] == 8: self.pings += 1; e = b'\0\0\0\0' + p[24:int.from_bytes(p[2:4], 'big')]; self.packet(me, 1, p[12:16], e[:2] + self.sum(e).to_bytes(2, 'big') + e[4:])
        elif kind == b'\x08\x00' and p[9] == 17 and p[22:24] == b'\0\x43':
            q = p[28:]; o = 240; opt = {}
            while q[o] != 255: opt[q[o]] = q[o + 2:o + 2 + q[o + 1]]; o += 2 + q[o + 1]
            self.heard.append((time.time(), opt[53][0], opt.get(50)))
            if not self.silent: threading.Timer(self.delay, self.answer, (me, q, opt, self.net)).start()
    def answer(self, me, q, opt, net):
        if net != self.net: return # the cable has been plugged in somewhere else
        kind = 2 if opt[53][0] == 1 else 5 if opt.get(50) == self.ip(23) and opt.get(54) == self.ip(1) and not self.refuse else 6
        if kind == 6: self.refuse = max(self.refuse - 1, 0)
        a = b'\2' + q[1:8] + bytes(8) + (self.ip(23) if kind != 6 else bytes(4)) + self.ip(1) + bytes(4) + q[28:44] + bytes(192) + q[236:240] + bytes((53, 1, kind, 54, 4)) + self.ip(1)
        if kind != 6: a += b'\x33\4' + self.lease.to_bytes(4, 'big') + b'\1\4\xff\xff\xff\0' + b'\3\4' + self.ip(1) + b'\6\x08' + self.ip(1) + self.ip(2) + b'\x0f\7example'
        a += b'\xff'; u = struct.pack('>HHHH', 67, 68, 8 + len(a), 0) + a; one = self.unicast and kind != 6; self.packet(me if one else b'\xff' * 6, 17, self.ip(23) if one else b'\xff' * 4, u)

# ---------------------------------------------------------------- runner
def run(name):
    f, limit = GROUPS[name]; t = T(name, limit); t0 = time.time()
    try: f(t)
    except Exception as e: t.ok('group completed', False, ''.join(traceback.format_exception_only(e)) + ' at ' + ''.join(traceback.format_tb(e.__traceback__)[-2:]))
    for i, v in enumerate(t.vms):
        if b'KERNEL PANIC' in v.log and name != 'panic': t.ok('no kernel panic', False, v.log[-2000:].decode(errors='replace'))
        v.close()
        if v.logfile: v.logfile.close()
    t.time = time.time() - t0; bad = [c for c in t.checks if not c[1]]
    print('%-14s %3d ok %2d failed  %5.1f s' % (name, len(t.checks) - len(bad), len(bad), t.time), flush=True)
    for c in bad: print('   FAILED: %s\n      %s' % (c[0], c[2].replace('\n', '\n      ')), flush=True)
    return t

def report(ts, total):
    n = sum(len(t.checks) for t in ts); bad = sum(not c[1] for t in ts for c in t.checks)
    with open(os.path.join(ROOT, 'TEST_RESULTS.md'), 'w', encoding='utf-8', newline='\n') as f:
        f.write('# Test results\n\nWritten by `python tools/test.py`; do not edit by hand. Every line is an observation made on a running virtual machine; in `usb_model`, `nic_model`, `wifi_model` and `disk_model` the drivers for USB, the network, Wi-Fi and disks run against models of the hardware instead, in `program_model` the installer against a model of the kernel.\n\n')
        f.write('- Date: %s\n- Result: **%d of %d checks passed**, %d groups, %.0f s\n- Accelerator: %s (groups ending in `_tcg` use full emulation)\n\n' % (datetime.datetime.now().strftime('%Y-%m-%d %H:%M'), n - bad, n, len(ts), total, vm.default_accel()))
        for t in ts:
            f.write('## %s (%.1f s)\n\n' % (t.name, t.time)); f.writelines('- %s %s%s\n' % ('pass' if ok else '**FAIL**', w, '' if ok else ': `%s`' % d.replace('\n', ' ')[:300].replace('`', "'")) for w, ok, d in t.checks); f.write('\n')

def main():
    """[GROUP...] [-j N] [--no-report]"""
    sys.stdout.reconfigure(encoding='utf-8', errors='replace') # a Windows console may use another character set
    a = sys.argv[1:]; jobs = 5; rep = '--no-report' not in a
    if '-j' in a: i = a.index('-j'); jobs = int(a[i + 1]); del a[i:i + 2]
    if set(x for x in a if x.startswith('-')) - {'--no-report'}: sys.exit('python tools/test.py [GROUP...] [-j N] [--no-report]\nGroups: ' + ' '.join(GROUPS)) # also for --help
    names = [x for x in a if x != '--no-report'] or list(GROUPS)
    for x in names:
        if x not in GROUPS: sys.exit('unknown group %s, available: %s' % (x, ' '.join(GROUPS)))
    os.makedirs(TMP, exist_ok=True)
    old = [p for k in ('*.png', '*.log') for p in glob.glob(os.path.join(TMP, k)) if len(names) == len(GROUPS) and time.time() - os.path.getmtime(p) > 600] # a complete run starts with an empty folder
    for p in old + [p for k in ('base-*.img', 'live-*.iso', 'disk-*.img') for p in glob.glob(os.path.join(TMP, k)) if time.time() - os.path.getmtime(p) > 1800]: # images are left behind by a run that was stopped; a younger one may belong to a run beside this one
        try: os.remove(p)
        except OSError: pass
    [shutil.rmtree(p, ignore_errors=True) for p in glob.glob(os.path.join(TMP, 'root-*')) if time.time() - os.path.getmtime(p) > 600]
    build.test_image(IMG); vm.default_accel(); vm.firmware(); t0 = time.time()
    try:
        done = {}
        for part, at_once in (([n for n in names if n not in REALTIME], jobs), ([n for n in names if n in REALTIME], min(jobs, 2))):
            with concurrent.futures.ThreadPoolExecutor(at_once) as ex: done.update(zip(part, ex.map(run, part)))
        ts = [done[n] for n in names]
    finally: [discard(p) for p in (IMG, *ISOS.values())]
    if rep and len(names) == len(GROUPS): report(ts, time.time() - t0)
    bad = sum(not c[1] for t in ts for c in t.checks); print('%d checks, %d failed, %.0f s' % (sum(len(t.checks) for t in ts), bad, time.time() - t0)); sys.exit(bad > 0)
