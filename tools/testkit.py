"""What the tests share: checks, virtual machines, a web server, the runner and the report."""
import concurrent.futures, datetime, glob, http.server, itertools, math, os, random, re, struct, sys, threading, time, traceback

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import vm, build
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = build.OUT; TMP = os.path.join(OUT, 'test')
IMG = os.path.join(TMP, 'base-%d.img' % os.getpid())    # a new system with neutral settings: results do not depend on what the user has changed
GROUPS = {}
ISOS = {}; _isos = threading.Lock()
def live_iso(**conf):
    """An ISO image of the live system from what has been built, with neutral settings. Made once for each choice of settings."""
    conf = {'keymap': 'us', 'timezone': '0', 'theme': 'dark', **conf}; key = tuple(sorted(conf.items()))
    with _isos:
        if key not in ISOS: path = os.path.join(TMP, 'live-%d-%d.iso' % (os.getpid(), len(ISOS))); build.live_iso(path, conf); ISOS[key] = path
        return ISOS[key]

def group(limit=70):
    """Marks a function as a group of checks. limit: seconds after which its machines are stopped."""
    def deco(f): GROUPS[f.__name__] = (f, limit); return f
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
        elif p == '/moved': self.reply(b'', 302, Location='/small')
        elif p == '/small': self.reply(b'small body\n')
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
        f.write('# Test results\n\nWritten by `python tools/test.py`; do not edit by hand. Every line is an observation made on a running virtual machine; in `usb_model` the USB driver runs against a model of the hardware instead.\n\n')
        f.write('- Date: %s\n- Result: **%d of %d checks passed**, %d groups, %.0f s\n- Accelerator: %s (groups ending in `_tcg` use full emulation)\n\n' % (datetime.datetime.now().strftime('%Y-%m-%d %H:%M'), n - bad, n, len(ts), total, vm.default_accel()))
        for t in ts:
            f.write('## %s (%.1f s)\n\n' % (t.name, t.time)); f.writelines('- %s %s%s\n' % ('pass' if ok else '**FAIL**', w, '' if ok else ': `%s`' % d.replace('\n', ' ')[:300].replace('`', "'")) for w, ok, d in t.checks); f.write('\n')

def main():
    """[GROUP...] [-j N] [--no-report]"""
    sys.stdout.reconfigure(encoding='utf-8', errors='replace') # a Windows console may use another character set
    a = sys.argv[1:]; jobs = 5; rep = '--no-report' not in a
    if '-j' in a: i = a.index('-j'); jobs = int(a[i + 1]); del a[i:i + 2]
    names = [x for x in a if not x.startswith('-')] or list(GROUPS)
    for x in names:
        if x not in GROUPS: sys.exit('unknown group %s, available: %s' % (x, ' '.join(GROUPS)))
    os.makedirs(TMP, exist_ok=True)
    old = [p for k in ('*.png', '*.log') for p in glob.glob(os.path.join(TMP, k)) if len(names) == len(GROUPS) and time.time() - os.path.getmtime(p) > 600] # a complete run starts with an empty folder
    for p in old + [p for k in ('base-*.img', 'live-*.iso', 'disk-*.img') for p in glob.glob(os.path.join(TMP, k))]: # images are left behind by a run that was stopped; one that is in use stays
        try: os.remove(p)
        except OSError: pass
    build.test_image(IMG); vm.default_accel(); vm.firmware(); t0 = time.time()
    try:
        with concurrent.futures.ThreadPoolExecutor(jobs) as ex: ts = list(ex.map(run, names))
    finally: [discard(p) for p in (IMG, *ISOS.values())]
    if rep and len(names) == len(GROUPS): report(ts, time.time() - t0)
    bad = sum(not c[1] for t in ts for c in t.checks); print('%d checks, %d failed, %.0f s' % (sum(len(t.checks) for t in ts), bad, time.time() - t0)); sys.exit(bad > 0)
