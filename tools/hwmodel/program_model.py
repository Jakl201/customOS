"""A model of what surrounds a program: the kernel with its files and drives, and memory that notices every step beyond the edge.

The program is the real one, compiled for this computer. Here its system calls are answered, strictly: writing to a drive that has
not been claimed, half a sector, a file that is never closed or memory that is not given back are all mistakes. Drives can fail at
any moment, and what they have not saved yet can get lost."""
import random
from machine import *

class Info(ctypes.Structure): _fields_ = [('name', ctypes.c_char * 16), ('model', ctypes.c_char * 48), ('serial', ctypes.c_char * 24), ('sectors', ctypes.c_uint64), ('block', ctypes.c_uint32), ('bus', ctypes.c_uint32), ('flags', ctypes.c_uint32), ('pad', ctypes.c_uint32)]
class Volume(ctypes.Structure): _fields_ = [('start', ctypes.c_uint64), ('sectors', ctypes.c_uint64), ('type', ctypes.c_ubyte * 16), ('guid', ctypes.c_ubyte * 16), ('kind', ctypes.c_char * 24), ('name', ctypes.c_char * 40)]
class Drive(ctypes.Structure): _fields_ = [('d', Info), ('error', ctypes.c_int), ('used', ctypes.c_bool), ('windows', ctypes.c_bool), ('linux', ctypes.c_bool), ('nova', ctypes.c_bool), ('raid', ctypes.c_bool), ('count', ctypes.c_int), ('more', ctypes.c_int), ('vol', Volume * 24)]
class Job(ctypes.Structure): _fields_ = [('target', Drive), ('keep', ctypes.c_bool), ('first', ctypes.c_bool), ('step', ctypes.c_int), ('percent', ctypes.c_int), ('done', ctypes.c_bool), ('why', ctypes.c_int), ('detail', ctypes.c_char * 512), ('drive', ctypes.c_int), ('entry', ctypes.c_int)]
WHY = 'NONE MEDIUM MEMORY FILE SMALL MANY GONE BUSY WRITE READ FORGETS CHANGING INTERNAL'.split(); UNTOUCHED, TRIED, ERASED = range(3)
EPERM, ENOENT, EIO, EBADF, EAGAIN, ENOMEM, EBUSY, ENODEV, EINVAL, EROFS, ENOSYS = 1, 2, 5, 9, 11, 12, 16, 19, 22, 30, 38
CHUNK = 65536

class Edge:
    """Blocks of memory between pages that nobody may touch. What is given back can never be used again."""
    def __init__(s):
        s.used = {}; s.old = []; s.nt = os.name == 'nt'; v, z = ctypes.c_void_p, ctypes.c_size_t
        if s.nt:
            k = ctypes.WinDLL('kernel32'); s.reserve = k.VirtualAlloc; s.reserve.restype = v; s.reserve.argtypes = [v, z, ctypes.c_uint32, ctypes.c_uint32]; s.release = k.VirtualFree; s.release.argtypes = [v, z, ctypes.c_uint32]
        else: k = ctypes.CDLL(None); s.map = k.mmap; s.map.restype = v; s.map.argtypes = [v, z, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_long]; s.protect = k.mprotect; s.protect.argtypes = [v, z, ctypes.c_int]; s.unmap = k.munmap; s.unmap.argtypes = [v, z]
    def take(s, n, fill=0xA5):
        pages = max(1, (n + 4095) // 4096) * 4096
        if s.nt: base = s.reserve(None, pages + 8192, 0x2000, 1); s.reserve(base + 4096, pages, 0x1000, 4)
        else: base = s.map(None, pages + 8192, 0, 0x22, -1, 0); s.protect(base + 4096, pages, 3)
        p = base + 4096 + pages - (n + 15 & ~15) if n else base + 4096 + pages; ctypes.memset(base + 4096, fill, pages); s.used[p] = n, base, pages; return p
    def give(s, p):
        n, base, pages = s.used.pop(p)
        if s.nt: s.release(base + 4096, pages, 0x4000)
        else: s.protect(base + 4096, pages, 0)
        s.old.append((base, pages))
        if len(s.old) > 400: base, pages = s.old.pop(0); s.release(base, 0, 0x8000) if s.nt else s.unmap(base, pages + 8192)
        return n

class Disk:
    """A drive: what is on it, and what is still in its cache. Nothing takes up space that nobody has written."""
    def __init__(s, size, block=512, name='sata0', model='Drive of the model', serial='M-1', flags=0): s.size, s.block, s.flags = size // block * block, block, flags; s.name, s.model, s.serial = name, model, serial; s.safe = {}; s.cache = []; s.claimed = s.taken = False; s.opened = 0; s.writes = 0; s.forgets = s.first_write = None
    def info(s): return Info(s.name.encode(), s.model.encode(), s.serial.encode(), s.size // 512, s.block, 1, s.flags, 0)
    def apply(s, chunks, at, data):
        for o in range(at // CHUNK * CHUNK, at + len(data), CHUNK):
            a, b = max(at, o), min(at + len(data), o + CHUNK); part = data[a - at:b - at]
            if len(part) == CHUNK: chunks[o] = part if any(part) else None; continue
            c = bytearray(chunks.get(o) or bytes(CHUNK)); c[a - o:b - o] = part; chunks[o] = bytes(c)
    def write(s, at, data): s.writes += 1; s.first_write = s.first_write or s.writes; s.cache.append((at, data)); s.apply(s.now, at, data) if s.now is not None else None
    now = None
    def begin(s): s.now = dict(s.safe)
    def flush(s): [s.apply(s.safe, *w) for w in s.cache]; s.cache = []
    def read(s, at, n, chunks=None):
        c = s.now if chunks is None else chunks; out = []; end = min(at + n, s.size)
        while at < end: o = at // CHUNK * CHUNK; b = min(end, o + CHUNK); d = c.get(o); out.append(d[at - o:b - o] if d else bytes(b - at)); at = b
        return b''.join(out)
class View:
    """Contents of a drive as a file, for the checks"""
    def __init__(s, disk, chunks): s.d, s.c, s.p = disk, chunks, 0
    def seek(s, p, how=0): s.p = p + (s.d.size if how == 2 else 0)
    def read(s, n): d = s.d.read(s.p, n, s.c); s.p += len(d); return d
    def write(s, d): s.d.apply(s.c, s.p, d); s.p += len(d)
    def flush(s): pass

class Program(Machine):
    SOURCES = 'user/apps/installer/engine.c', 'user/lib/drives.c', 'user/lib/libc.c'
    def __init__(s, seed=1):
        s.lib = ctypes.CDLL(library('program', s.SOURCES, ('tools/hwmodel/program.c',), ('-DNOVA_USER', '-DNOVA_MODEL', '-g0', '-Dmain=program_main', '-fsanitize=local-bounds', '-fsanitize-trap=local-bounds', '-fsanitize-coverage=trace-pc'), (('user', 'lib'), ('user', 'apps', 'installer')), 'x86_64-pc-windows-cygnus'))
        s.bugs = []; s.lines = []; s.now_ = ctypes.c_uint64(0); s.keep = []; s.rng = random.Random(seed); s.edge = Edge(); s.play = None; L = s.lib; u64, v = ctypes.c_uint64, ctypes.c_void_p
        s.sizes = list((u64 * 7).in_dll(L, 'shim_sizes')); assert s.sizes[:2] == [ctypes.sizeof(Drive), ctypes.sizeof(Job)], s.sizes; names = 'open close read write seek stat fstat readdir clock random hwinfo disk'.split()
        s.calls = dict(zip((ctypes.c_uint32 * len(names)).in_dll(L, 'shim_calls'), [(n, getattr(s, 'sys_' + n)) for n in names])); s.ways = (ctypes.c_ubyte * 65536).in_dll(L, 'shim_ways')
        L.shim_setup.argtypes = [v]; L.shim_look.argtypes = [v, ctypes.c_int]; L.shim_say.argtypes = [v, ctypes.c_int, v, u64]; L.shim_install.argtypes = [v]; L.shim_load.argtypes = [v, ctypes.c_int]
        L.shim_setup(s.table(((ctypes.c_int64,) + (u64,) * 6, s.call), ((v, u64), s.take), ((None, v), s.give), ((u64, v), lambda p: s.edge.used[p][0]), ((None,), lambda: s.play()))); s.fresh()
    def fresh(s): s.fds = {}; s.next = 3; s.files = {}; s.disks = []; s.original = b''; s.live = 1; s.cmdline = b''; s.hook = None; s.count = 0; s.asked = 0; s.refuse = 0; s.trace = None; s.startup = None; s.short = False
    # ---- memory
    def take(s, n):
        s.asked += 1
        return 0 if s.asked == s.refuse else s.edge.take(n)
    def give(s, p):
        if p not in s.edge.used: s.bad('memory is given back that does not exist'); return
        s.edge.give(p)
    # ---- system calls
    def call(s, n, a, b, c, d, e):
        if n not in s.calls: s.bad('system call %d' % n); return -ENOSYS
        name, f = s.calls[n]; s.count += 1
        if s.trace is not None: s.trace.append((name, a))
        if s.hook:
            r = s.hook(name, a, b, c)
            if r is not None: return r
        return f(a, b, c)
    def text(s, p): return ctypes.string_at(p).decode()
    def add(s, **k): s.next += 1; s.fds[s.next] = dict(k, pos=0); return s.next
    def sys_open(s, p, flags, _):
        p = s.text(p)
        if p == '/dev/original': return s.add(kind='bytes', data=s.original, path=p) if s.original else -ENOENT
        if p == '/dev/cmdline': return s.add(kind='bytes', data=s.cmdline, path=p)
        p = p.rstrip('/'); f = s.files.get(p, -1) if p else None
        if f == -1: return -ENOENT
        if flags & 0x10000: return s.add(kind='dir', path=p, names=['.', '..'] + sorted({q[len(p) + 1:].split('/')[0] for q in s.files if q.startswith(p + '/')} | ({'dev', 'tmp'} if not p else set()))) if f is None else -20
        if flags or f is None: s.bad('%s is opened in a strange way' % p); return -EINVAL
        return s.add(kind='bytes', data=f[0], path=p)
    def sys_close(s, fd, *_):
        f = s.fds.pop(ctypes.c_int(fd & 0xFFFFFFFF).value, None)
        if not f: s.bad('something is closed that is not open'); return -EBADF
        if f['kind'] == 'disk': f['disk'].opened -= 1
        if f.get('claim'): f['disk'].claimed = False
        return 0
    def file(s, fd, *kinds): f = s.fds.get(fd); s.bad('a file that is not open is used') if not f else None; return f if f and f['kind'] in kinds else None
    def sys_read(s, fd, p, n):
        f = s.file(fd, 'bytes', 'disk')
        if not f: return -EBADF
        if f['kind'] == 'disk':
            D = f['disk']
            if n % D.block or f['pos'] % D.block or not n: s.bad('a part of a sector is read'); return -EINVAL
            n = min(n, D.size - f['pos'])
            if s.short and n > D.block: n = s.rng.randrange(1, n // D.block + 1) * D.block
            d = D.read(f['pos'], n)
        else: d = f['data'][f['pos']:f['pos'] + n]
        ctypes.memmove(p, d, len(d)); f['pos'] += len(d); return len(d)
    def sys_write(s, fd, p, n):
        f = s.file(fd, 'disk'); D = f and f['disk']
        if not f: s.bad('something else than a drive is written'); return -EBADF
        if not f.get('claim'): s.bad('a drive is written that has not been claimed'); return -EROFS
        if n % D.block or f['pos'] % D.block or not n: s.bad('a part of a sector is written'); return -EINVAL
        if f['pos'] + n > D.size: s.bad('something is written behind the end'); return -EINVAL
        if s.short and n > D.block: n = s.rng.randrange(1, n // D.block + 1) * D.block
        d = ctypes.string_at(p, n); D.write(f['pos'], D.forgets(f['pos'], d) if D.forgets else d); f['pos'] += n; return n
    def sys_seek(s, fd, at, how):
        f = s.file(fd, 'bytes', 'disk'); at = ctypes.c_int64(at).value
        if not f or how: s.bad('a strange seek'); return -EINVAL
        if at < 0 or f['kind'] == 'disk' and at > f['disk'].size: s.bad('a place that does not exist: %x' % at); return -EINVAL
        f['pos'] = at; return at
    def info(s, p, f): ino = abs(hash(p)) & 0xFFFFFFFF; return struct.pack('<QQQqqIIII', ino, len(f[0]) if f else 0, 0, f[1] if f else 1000, f[1] if f else 1000, 1 if f else 2, 1, 0, 0)
    def sys_stat(s, p, out, _):
        p = s.text(p).rstrip('/'); f = s.files.get(p, -1) if p else None
        if f == -1: return -ENOENT
        ctypes.memmove(out, s.info(p, f), s.sizes[2]); return 0
    def sys_fstat(s, fd, out, _): f = s.file(fd, 'bytes'); d = b'' if not f or f['path'].startswith('/dev/') else f['data']; ctypes.memmove(out, struct.pack('<QQQqqIIII', 1, len(d), 0, 0, 0, 1 if d else 3, 1, 0, 0), s.sizes[2]); return 0
    def sys_readdir(s, fd, out, _):
        f = s.file(fd, 'dir')
        if not f: return -EBADF
        if f['pos'] == len(f['names']): return 0
        n = f['names'][f['pos']]; f['pos'] += 1; x = s.files.get(f['path'] + '/' + n) if n[0] != '.' else None
        d = struct.pack('<QQqI', 7, len(x[0]) if x else 0, 0, 1 if x else 2) + n.encode(); ctypes.memmove(out, d + b'\0', len(d) + 1); return 1
    def sys_clock(s, which, *_): return 1_700_000_000 if which else s.now
    def sys_random(s, p, n, _): ctypes.memmove(p, s.rng.randbytes(n), n); return n
    def sys_hwinfo(s, p, *_): ctypes.memset(p, 0, s.sizes[5]); ctypes.c_uint32.from_address(p + s.sizes[4]).value = s.live; return 0
    def sys_disk(s, what, a, b):
        if what == 0: [ctypes.memmove(a + i * ctypes.sizeof(Info), bytes(d.info()), ctypes.sizeof(Info)) for i, d in enumerate(s.disks[:b])]; return min(len(s.disks), b)
        if what == 1:
            D = next((d for d in s.disks if d.name == s.text(a)), None)
            if not D: return -ENODEV
            if D.claimed: return -EBUSY
            D.opened += 1; return s.add(kind='disk', disk=D)
        if what == 2:
            key, sectors, name, model, serial = struct.unpack('<QQ16s48s24s', ctypes.string_at(a, 104)); clean = lambda b: b.split(b'\0')[0].decode(); D = next((d for d in s.disks if d.name == clean(name)), None)
            if key != 0x65736172652D6F6B: s.bad('a claim without the key'); return -EINVAL
            if not D or (sectors, clean(model), clean(serial)) != (D.size // 512, D.model, D.serial): return -ENODEV
            if D.flags & 2: return -EPERM
            if D.flags & 1 or D.opened or D.claimed: return -EBUSY
            D.claimed = D.taken = True; D.opened += 1; return s.add(kind='disk', disk=D, claim=True)
        if what == 3:
            f = s.file(a, 'disk')
            if not f or not f.get('claim'): s.bad('saving without a claim'); return -EINVAL
            f['disk'].flush(); return 0
        if what == 4:
            key, guid, first = struct.unpack('<Q16sI', ctypes.string_at(a, 28)); s.startup = guid, first
            if any(d.claimed for d in s.disks): s.bad('the start is changed while a drive is claimed')
            return 0
        s.bad('disk: %d' % what); return -EINVAL
    # ---- what a scene does
    def install(s, disk, keep=True, first=True, model=None):
        """Play the whole installation -> struct job"""
        j = Job(); j.keep, j.first = keep, first; j.target.d = disk.info(); disk.begin(); p = s.edge.take(ctypes.sizeof(Job)); before = len(s.edge.used); ctypes.memmove(p, ctypes.addressof(j), ctypes.sizeof(Job)); s.count = s.asked = 0; s.startup = None
        if model: Job.from_address(p).target.d.model = model
        s.lib.shim_install(p); ctypes.memmove(ctypes.addressof(j), p, ctypes.sizeof(Job))
        if len(s.edge.used) != before: s.bad('%d blocks of memory are not given back' % (len(s.edge.used) - before)); [s.edge.give(q) for q in list(s.edge.used)[before:]]
        s.edge.give(p); s.bad('files are left open: %s' % list(s.fds.values())[:2]) if s.fds else None; s.fds = {}
        if not j.done: s.bad('it does not say that it is done')
        return j
    def finish(s, name): pass

def program(name=None, **options):
    """A scene: a function that plays the part of the kernel for one program or more."""
    def deco(f):
        def begin(m): m.play = lambda: (f(m), m.over())
        SCENES[name or f.__name__] = begin, options; return f
    return deco
