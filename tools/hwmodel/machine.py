"""What the models of hardware have in common.

A driver of the kernel is compiled for this computer, together with a stand-in for the rest of the kernel (kernel.c), and works
with a model instead of hardware. The model is strict: whatever the driver should not have done is written down in `bugs`.
Time is the model's own, so a scene of ten minutes takes a moment. A scene is a function that arranges events and checks."""
import ctypes, heapq, json, os, struct, subprocess, sys, threading, traceback

HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(os.path.dirname(HERE))
PHYS = 0x4_8000_0000; PAGES = 4096; HEAP = 0x2_0000_0000; HEAP_SIZE = 8 << 20; MS = 1_000_000; S = 1000 * MS

def library(name, drivers, around=None, flags=(), folders=(('kernel', 'include'),), target='x86_64-pc-windows-msvc'):
    """Compile the driver together with the stand-in kernel. around: other files to put around the source instead"""
    sys.path.insert(0, ROOT); import build
    out_dir = os.environ.get('HWMODEL_DIR') or os.path.join(build.OUT, 'hwmodel'); os.makedirs(out_dir, exist_ok=True); out = os.path.join(out_dir, name + ('.dll' if os.name == 'nt' else '.so'))
    src = [os.path.join(ROOT, *p.split('/')) for p in (*drivers, 'lib/string.c', *(around or ('tools/hwmodel/kernel.c', 'tools/hwmodel/kernel_%s.c' % name)))]
    dep = src + [__file__] + [os.path.join(d, f) for d in (HERE, os.path.join(ROOT, 'include', 'xevyron'), *(os.path.join(ROOT, *p) for p in folders)) for f in os.listdir(d) if f.endswith('.h')]
    if os.path.exists(out) and all(os.path.getmtime(d) < os.path.getmtime(out) for d in dep): return out
    cc = [build.tool('clang'), '-std=gnu17', '-O1', '-g', '-ffreestanding', '-fno-builtin', '-fno-stack-protector', '-fno-strict-aliasing', '-fsanitize=undefined', '-fno-sanitize=alignment', '-fsanitize-trap=undefined', '-Wall', '-Wno-unused-parameter', '-Wno-format', *flags, *('-I' + os.path.join(ROOT, *p) for p in (('tools', 'hwmodel'), *folders, ('include',), ('lib',)))]
    if os.name == 'nt':
        obj = [os.path.join(out_dir, name + '-' + os.path.basename(s) + '.obj') for s in src]
        for s, o in zip(src, obj):
            if os.path.exists(o) and all(os.path.getmtime(d) < os.path.getmtime(o) for d in [s] + dep[len(src):]): continue
            subprocess.run(cc + ['-target', target, '-mno-stack-arg-probe', '-c', s, '-o', o], check=True)
        subprocess.run([build.tool('lld-link'), '/dll', '/noentry', '/nodefaultlib', '/debug', '/ignore:4217', '/out:' + out] + obj, check=True)
    else: subprocess.run(cc + ['-fPIC', '-shared', '-nostdlib', *src, '-o', out], check=True)
    return out

class Machine:
    """A computer with one device. The device is added by a class derived from this one: read() and write() for its registers."""
    def __init__(s, name, drivers, extra=()):
        """extra: more functions for the driver to call, as pairs of a ctypes signature and a function"""
        s.lib = ctypes.CDLL(library(name, drivers)); s.raw = (ctypes.c_ubyte * (PAGES * 4096 + 4096))(); at = ctypes.addressof(s.raw); s.shift = -at % 4096; s.mem = memoryview(s.raw).cast('B')[s.shift:]
        s.heap = memoryview((ctypes.c_ubyte * HEAP_SIZE).in_dll(s.lib, 'heap')).cast('B'); s.now_ = ctypes.c_uint64.in_dll(s.lib, 'shim_now'); s.used = memoryview((ctypes.c_ubyte * 8192).in_dll(s.lib, 'shim_used')).cast('B')
        s.bugs = []; s.lines = []; s.q = []; s.n = 0; u32, u64, text = ctypes.c_uint32, ctypes.c_uint64, ctypes.c_char_p; s.keep = []
        s.lib.shim_setup.argtypes = [ctypes.c_void_p, ctypes.c_void_p, u64, u64]
        s.lib.shim_setup(s.table(((u32, u64), s.read), ((None, u64, u32), s.write), ((None, u64), s.step), ((None, text), lambda t: s.log(t.decode())), ((None, text), lambda t: s.bad(t.decode()))), at + s.shift, PHYS, PAGES)
        s.host_turns = {0: threading.Semaphore(0)}; s.host_me = threading.local(); s.host_me.turn = s.host_turns[0]; s.lib.shim_hosts.argtypes = [ctypes.c_void_p]; s.lib.shim_hosts(s.table(((None, ctypes.c_int), s.host_start), ((None, ctypes.c_int), s.host_turn)))
        if extra: s.lib.shim_extra.argtypes = [ctypes.c_void_p]; s.lib.shim_extra(s.table(*extra))
    def table(s, *functions):
        def guard(f, default):
            def g(*a):
                try: r = f(*a); return default if r is None else r
                except BaseException: print('MODEL ERROR', traceback.format_exc(), flush=True); os._exit(3)
            return g
        fn = [ctypes.CFUNCTYPE(*sig)(guard(f, None if sig[0] is None else 0)) for sig, f in functions]; tab = (ctypes.c_void_p * len(fn))(*[ctypes.cast(f, ctypes.c_void_p).value for f in fn]); s.keep += [fn, tab]; return tab
    # ---- threads of the kernel: each one has a thread here, and only the one that has been given the turn runs
    def host_start(s, i):
        mine = s.host_turns[i] = threading.Semaphore(0)
        def run(): s.host_me.turn = mine; mine.acquire(); s.lib.shim_task(i)
        threading.Thread(target=run, daemon=True).start()
    def host_turn(s, i): s.host_turns[i].release(); s.host_me.turn.acquire()
    now = property(lambda s: s.now_.value)
    def number(s, name, value=None, kind=ctypes.c_int):
        v = kind.in_dll(s.lib, name)
        if value is not None: v.value = value
        return v.value
    def bad(s, what):
        if len(s.bugs) < 40 and (not s.bugs or s.bugs[-1][1] != what): s.bugs.append((s.now / 1e9, what))
    def log(s, t): s.lines.append((s.now / 1e9, t))
    def said(s, text): return any(text in l for _, l in s.lines)
    def at(s, ns, f, *a): s.n += 1; heapq.heappush(s.q, (max(int(ns), s.now), s.n, f, a))
    def step(s, until):
        if s.q and s.q[0][0] <= until: t, _, f, a = heapq.heappop(s.q); s.now_.value = max(t, s.now); f(*a)
        else: s.now_.value = max(until, s.now)
    def finish(s, scene): pass # checks at the end of every scene
    # ---- memory: only pages that the driver has allocated
    def own(s, pa, n, what):
        if pa < PHYS or pa + n > PHYS + PAGES * 4096: s.bad('%s: address %x is no memory' % (what, pa)); return False
        if not all(s.used[p] for p in range((pa - PHYS) >> 12, (pa - PHYS + n + 4095) >> 12)): s.bad('%s: address %x is not in use' % (what, pa)); return False
        return True
    def rb(s, pa, n, what='memory'):
        if HEAP <= pa and pa + n <= HEAP + HEAP_SIZE: return bytes(s.heap[pa - HEAP:pa - HEAP + n])
        return bytes(s.mem[pa - PHYS:pa - PHYS + n]) if s.own(pa, n, what) else bytes(n)
    def wb(s, pa, d, what='memory'):
        if HEAP <= pa and pa + len(d) <= HEAP + HEAP_SIZE: s.heap[pa - HEAP:pa - HEAP + len(d)] = d; return
        if s.own(pa, len(d), what): s.mem[pa - PHYS:pa - PHYS + len(d)] = d
    def r32(s, pa, what='memory'): return struct.unpack('<I', s.rb(pa, 4, what))[0]
    def r64(s, pa, what='memory'): return struct.unpack('<Q', s.rb(pa, 8, what))[0]

# ---------------------------------------------------------------- scenes
SCENES = {}
checks = []
def scene(name=None, **options):
    """options: how the device is made, for the class that models it. The same scene can be played with several devices."""
    def deco(f): SCENES[name or f.__name__] = f, options; return f
    return deco
def ok(what, cond, detail=''): checks.append((what, bool(cond), '' if cond else str(detail)[:1500]))
def eq(what, got, want): ok(what, got == want, 'got %r, expected %r' % (got, want))
def do(m, start, gap, *steps):
    """Run steps one after the other, `gap` apart; a step is a function. Returns the time after the last one."""
    for i, f in enumerate(steps): m.at(int(start + i * gap), f)
    return int(start + len(steps) * gap)

def main(kind):
    """Without a name: list the scenes. With one: play it and print one line of JSON for each check; -v shows what the driver says.
    A scene returns the time when it is over, or None when it calls m.over() itself."""
    if len(sys.argv) < 2: return print(*SCENES)
    sys.stdout.reconfigure(encoding='utf-8'); f, options = SCENES[sys.argv[1]]; m = kind(**options); end = f(m)
    dog = threading.Timer(50, lambda: (print(json.dumps(['the scene comes to an end', False, 'stopped at %.3f s; %s %s' % (m.now / 1e9, m.lines[-3:], m.bugs[-3:])]), flush=True), os._exit(1))); dog.daemon = True; dog.start()
    def finish():
        m.finish(sys.argv[1]); ok('no mistake in the use of the hardware', not m.bugs, m.bugs)
        if '-v' in sys.argv: [print('%8.3f  %s' % l) for l in m.lines]
        for c in checks: print(json.dumps(c))
        sys.stdout.flush(); os._exit(0)
    m.over = finish
    if end is not None: m.at(end + 100 * MS, finish)
    m.lib.shim_run()
