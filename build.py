#!/usr/bin/env python3
"""Xevyron OS build system: compiles loader, kernel and user programs, then assembles the disk image.

  python build.py            build everything (incremental) and update the disk image
  python build.py --fresh    recreate the disk image from scratch (drops user files)
  python build.py --iso      also write XevyronOS.iso, a live system that starts a real computer from a CD or a USB stick
  python build.py --clean    delete all build products
Needs only Python 3, clang/lld and nasm. Output goes to %LOCALAPPDATA%/XevyronOS (outside synced folders);
override with XEV_BUILD.
"""
import concurrent.futures, glob, os, re, shutil, subprocess, sys, time, threading

ROOT = os.path.dirname(os.path.abspath(__file__))
os.chdir(ROOT)
sys.path.insert(0, os.path.join(ROOT, 'tools'))
ISO = os.path.join(ROOT, 'XevyronOS.iso')
OUT = os.environ.get('XEV_BUILD') or os.path.join(os.environ.get('LOCALAPPDATA', ROOT + '/build'), 'XevyronOS')

def tool(name):
    p = shutil.which(name)
    if p: return p
    for pat in (os.path.expanduser('~/scoop/apps/*/current/bin/') + name + '.exe', os.path.expanduser('~/scoop/apps/*/current/') + name + '.exe',
                'C:/Program Files/LLVM/bin/' + name + '.exe', 'C:/Program Files/NASM/' + name + '.exe', 'C:/Program Files/qemu/' + name + '.exe'):
        hit = glob.glob(pat)
        if hit: return hit[0]
    sys.exit('error: %s not found; install LLVM and NASM (e.g. "scoop install llvm nasm qemu")' % name)

WARN = '-Wall -Wextra -Wshadow -Wno-unused-parameter -Wno-sign-compare -Wno-missing-field-initializers -Wno-address-of-packed-member'.split()
COMMON = '-std=gnu17 -ffreestanding -fno-builtin -fno-stack-protector -fno-strict-aliasing -O2 -g -Iinclude'.split() + WARN
LOADER = '-target x86_64-unknown-windows -fshort-wchar -mno-red-zone -mno-stack-arg-probe -mgeneral-regs-only'.split()
KERNEL = '-target x86_64-unknown-none-elf -mcmodel=kernel -mno-red-zone -mgeneral-regs-only -fno-pic -fno-omit-frame-pointer -fno-asynchronous-unwind-tables -Ikernel/include -Ilib'.split()
USER = '-target x86_64-unknown-none-elf -fno-pic -fno-asynchronous-unwind-tables -fno-math-errno -ffp-contract=off -mlong-double-64 -DXEV_USER -Iuser/lib -Iuser/lib/picture -Iuser/lib/web -Isdk/libc -ffunction-sections -fdata-sections'.split()

class Build:
    def __init__(self):
        self.jobs = []; self.rebuilt = 0; self.cc = tool('clang'); self.nasm = tool('nasm'); self.lld = tool('ld.lld'); self.link = tool('lld-link')

    def run(self, cmd):
        if sum(len(str(c)) + 3 for c in cmd) > 30000:                # Windows takes no longer ones; the names go into a file
            with open('%s/obj/names-%d.txt' % (OUT, threading.get_ident()), 'w', encoding='utf-8') as f: f.write('\n'.join('"%s"' % str(c).replace('\\', '/') for c in cmd[1:]))
            cmd = [cmd[0], '@' + f.name]
        r = subprocess.run(cmd, capture_output=True, text=True, encoding='utf-8', errors='replace')
        if r.returncode: raise RuntimeError(' '.join(map(str, cmd[:1] + cmd[-3:])) + '\n' + r.stdout + r.stderr)
        if r.stderr.strip(): print(r.stderr.strip())

    def stale(self, out, deps):
        if not os.path.exists(out): return True
        t = os.path.getmtime(out)
        return any(not os.path.exists(d) or os.path.getmtime(d) > t for d in deps)

    def obj(self, src, sub, flags):
        out = os.path.join(OUT, 'obj', sub, src.replace('/', '_').replace('\\', '_') + '.o')
        os.makedirs(os.path.dirname(out), exist_ok=True)
        self.jobs.append((src, out, flags))
        return out

    def compile_one(self, job):
        src, out, flags = job
        dep = out + '.d'; deps = [src, 'build.py']
        if os.path.exists(dep):
            deps += [d for d in re.sub(r'\\\r?\n', ' ', open(dep).read()).split(': ', 1)[-1].replace('\\ ', '\0').split() if d]
        if not self.stale(out, deps) and os.path.exists(dep): return False
        if src.endswith('.asm'):
            self.run([self.nasm, '-f', 'elf64'] + (flags if src.startswith('third_party/') else ['-g', '-F', 'dwarf']) + ['-MD', dep, '-o', out, src])
        else:
            self.run([self.cc] + flags + ['-MD', '-MF', dep, '-c', src, '-o', out])
        return True

    def compile_all(self):
        jobs, self.jobs = self.jobs, []; errors = []
        with concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as ex:
            for f in [ex.submit(self.compile_one, j) for j in jobs]:
                try: self.rebuilt += f.result()
                except RuntimeError as e: errors.append(str(e))
        if errors: sys.exit('\n'.join(errors) + '\nbuild failed: %d file(s)' % len(errors))

    def ld(self, cmd, out, deps):
        if self.stale(out, deps):
            self.run(cmd); self.rebuilt += 1

def test_image(path, people=({},), **conf):
    """A new disk image from what has been built, with neutral settings and without any user data. people: the accounts, see mkimage.person"""
    import mkimage
    mkimage.build(OUT, OUT + "/loader.efi", OUT + "/kernel.elf", OUT + "/root", fresh=True, image=path, people=people, conf={"keymap": "us", "timezone": "0", "theme": "dark", "timesync": "off", **(conf or {"autologin": "user", "sudo": "nopassword"})})

def live_iso(path, conf=None, words=None):
    """The live system as an ISO image. conf: settings for it, instead of those of this computer. words: for boot.cfg"""
    import mkimage, mkiso
    mkiso.build(path, OUT + '/loader.efi', OUT + '/kernel.elf', OUT + '/root', conf or {'setup': 'account', 'keymap': mkimage.host_keymap(), 'timezone': mkimage.host_timezone(), 'clock': mkimage.host_clock()}, words or mkiso.LIVE)

def sdk_files(to):
    """The headers, templates and examples for developers."""
    want = {'include/' + n: 'user/lib/' + n for n in ('xev.h', 'gfx.h', 'gui.h', 'code.h', 'debug.h', 'project.h')}
    want.update({'include/xevyron/' + os.path.basename(f): f for f in glob.glob('include/xevyron/*.h') if os.path.basename(f) not in ('boot.h', 'novafs.h', 'splash.h', 'init.h')})
    want.update({os.path.relpath(f, 'sdk').replace('\\', '/'): f for d in ('include', 'templates', 'examples') for f in glob.glob('sdk/%s/**/*' % d, recursive=True) if os.path.isfile(f)})
    import libraries
    want.update({'include/' + n: f for n, f in libraries.headers().items()})
    want.update({'include/' + os.path.relpath(f, 'sdk/libc').replace('\\', '/'): f for f in glob.glob('sdk/libc/**/*.h', recursive=True)})
    for name, src in want.items():
        out = to + '/' + name
        if not os.path.exists(out) or open(out, 'rb').read() != open(src, 'rb').read(): os.makedirs(os.path.dirname(out), exist_ok=True); shutil.copyfile(src, out)
    for d, _, files in os.walk(to):
        for f in files:
            name = os.path.relpath(os.path.join(d, f), to).replace('\\', '/')
            if name not in want and not name.startswith('lib/'): os.remove(os.path.join(d, f))

def main():
    if '--clean' in sys.argv:
        for d in ('obj', 'gen', 'root', 'loader.efi', 'kernel.elf'):
            p = os.path.join(OUT, d)
            shutil.rmtree(p, ignore_errors=True) if os.path.isdir(p) else os.path.exists(p) and os.remove(p)
        return
    whole, step = map(int, re.search(r'XEV_VERSION "Xevyron OS (\d+)\.(\d+)', open('kernel/include/net.h').read()).groups()); number = int(re.search(r'XEV_VERSION_NUMBER (\d+)', open('user/lib/xev.h').read())[1])
    if number != whole * 1000 + step: sys.exit('error: XEV_VERSION_NUMBER in user/lib/xev.h is %d, but the version in kernel/include/net.h is %d.%d' % (number, whole, step))
    t0 = time.time(); b = Build(); gen = os.path.join(OUT, 'gen'); root = os.path.join(OUT, 'root')
    for d in (gen, root + '/bin', root + '/apps', root + '/sys/fonts', root + '/sys/skel/Music'): os.makedirs(d, exist_ok=True)

    import novafont
    fonts = {k: os.path.join(root, 'sys/fonts', k + '.nvf') for k in novafont.FACES}
    fsrc = ['tools/novafont.py', 'assets/fonts/sans.json', 'assets/fonts/mono.json']
    if b.stale(gen + '/font8x16.h', fsrc) or any(b.stale(p, fsrc) for p in fonts.values()):
        open(gen + '/font8x16.h', 'w').write(novafont.kernel_header())
        for k, p in fonts.items(): open(p, 'wb').write(novafont.pack(novafont.FACES[k]()))
    if b.stale(root + '/sys/fonts/OFL.txt', ['assets/fonts/OFL.txt']): shutil.copyfile('assets/fonts/OFL.txt', root + '/sys/fonts/OFL.txt') # the licence stays with the typeface
    for f in os.listdir(root + '/sys/fonts'):
        if f[:-4] not in fonts and f != 'OFL.txt': os.remove(root + '/sys/fonts/' + f)

    import melody
    shutil.rmtree(root + '/home', ignore_errors=True); music = root + '/sys/skel/Music/Xevyron Morning.wav'
    if b.stale(music, ['tools/melody.py']): open(music, 'wb').write(melody.wav())

    loader = [b.obj('boot/loader.c', 'boot', COMMON + LOADER + ['-I' + gen])]
    ksrc = sorted(glob.glob('kernel/**/*.c', recursive=True) + glob.glob('kernel/**/*.asm', recursive=True)) + ['lib/string.c']
    kobj = [b.obj(s.replace('\\', '/'), 'kernel', COMMON + KERNEL + ['-I' + gen]) for s in ksrc]
    ulib = [b.obj(s.replace('\\', '/'), 'user', COMMON + USER) for s in sorted(glob.glob('user/lib/*.c') + glob.glob('user/lib/*.asm')) + ['lib/string.c']]
    progs = []
    for kind in ('bin', 'apps'):
        for s in sorted(glob.glob('user/%s/*.c' % kind)):
            progs.append((kind, os.path.basename(s)[:-2], [b.obj(s.replace('\\', '/'), 'user', COMMON + USER)]))
        for d in sorted(glob.glob('user/%s/*/' % kind)): # multi-file programs live in a directory
            srcs = sorted(glob.glob(d + '*.c'))
            if srcs: progs.append((kind, os.path.basename(d.rstrip('/\\')), [b.obj(s.replace('\\', '/'), 'user', COMMON + USER) for s in srcs]))
    import libraries
    third = {n: [b.obj(s, 'third', libraries.FLAGS + fl) for s in src] for n, (_, _, src, fl) in libraries.LIBRARIES.items()} # of other projects; each becomes an archive, so programs take only what they call
    third['c++'] = [b.obj(s, 'third', f) for s, f in libraries.cxx_sources()]
    import packages
    ports = {n: [b.obj(s, 'ports', COMMON + USER + f if own else f if s.endswith('.asm') else libraries.FLAGS + f) for s, own, f in packages.sources(p)] for n, p in packages.PACKAGES.items()} # applications of others, see ports/
    b.compile_all()

    efi = OUT + '/loader.efi'; kern = OUT + '/kernel.elf'
    b.ld([b.link, '/subsystem:efi_application', '/entry:efi_main', '/nodefaultlib', '/out:' + efi] + loader, efi, loader)
    b.ld([b.lld, '-T', 'kernel/kernel.ld', '-z', 'max-page-size=4096', '--gc-sections', '-static', '-nostdlib', '-o', kern] + kobj, kern, kobj + ['kernel/kernel.ld'])
    archives = []
    for n, objs in third.items():
        a = '%s/obj/third/lib%s.a' % (OUT, n); archives.append(a)
        if b.stale(a, objs + ['tools/libraries.py']):
            if os.path.exists(a): os.remove(a)
            b.run([tool('llvm-ar'), 'rcs', a] + objs)
    for kind, name, objs in progs:
        out = '%s/%s/%s' % (root, kind, name); dbg = OUT + '/obj/user/' + name + '.elf'
        b.ld([b.lld, '-T', 'user/user.ld', '-z', 'max-page-size=4096', '--gc-sections', '-static', '-nostdlib', '-o', dbg] + objs + ulib + ['--start-group'] + archives + ['--end-group'], dbg, objs + ulib + archives + ['user/user.ld'])
        if b.stale(out, [dbg]): b.run([tool('llvm-objcopy'), '--strip-all', dbg, out])
    lib = root + '/sys/sdk/lib/xev.lib'; os.makedirs(os.path.dirname(lib), exist_ok=True) # what programs of xcc are linked with
    b.ld([b.lld, '-T', 'sdk/xev.ld', '-z', 'max-page-size=4096', '-static', '-nostdlib', '-o', lib] + ulib, lib, ulib + ['sdk/xev.ld'])
    for n, (base, needs, _, _) in libraries.LIBRARIES.items(): # the same for these: each has its own place in memory
        l = '%s/sys/sdk/lib/%s.lib' % (root, n); under = [root + '/sys/sdk/lib/%s.lib' % x for x in ['xev'] + needs]
        script = '%s/obj/third/%s.ld' % (OUT, n); text = open('sdk/lib.ld').read().replace('BASE;', '%#x;' % base)
        if not os.path.exists(script) or open(script).read() != text: open(script, 'w', newline='\n').write(text)
        b.ld([b.lld, '-T', script, '-z', 'max-page-size=4096', '-static', '-nostdlib', '--strip-debug', '-o', l] + ['--just-symbols=' + x for x in under] + third[n], l, third[n] + under + [script])
    text = '# name, then the others it needs. xcc takes what a program calls\n' + ''.join(' '.join([n] + l[1]) + '\n' for n, l in libraries.LIBRARIES.items())
    open(root + '/sys/sdk/lib/libs.list', 'w', newline='\n').write(text)
    os.makedirs(root + '/sys/licenses', exist_ok=True)
    for n, f in libraries.LICENSES.items(): shutil.copyfile(f, root + '/sys/licenses/' + n)
    os.makedirs(root + '/sys/firmware', exist_ok=True)
    for f in libraries.FIRMWARE: shutil.copyfile(f, root + '/sys/firmware/' + os.path.basename(f))
    shutil.copyfile(libraries.CERTIFICATES, root + '/sys/certificates.pem')
    sdk_files(root + '/sys/sdk')
    os.makedirs(root + '/sys/packages', exist_ok=True)
    for n, objs in ports.items():
        dbg = '%s/obj/ports/%s.elf' % (OUT, n); exe = '%s/obj/ports/%s' % (OUT, n); out = '%s/sys/packages/%s.xvapp' % (root, n)
        b.ld([b.lld, '-T', 'user/user.ld', '-z', 'max-page-size=4096', '--gc-sections', '-static', '-nostdlib', '-o', dbg] + objs + ulib + ['--start-group'] + archives + ['--end-group'], dbg, objs + ulib + archives + ['user/user.ld'])
        if b.stale(exe, [dbg]): b.run([tool('llvm-objcopy'), '--strip-all', dbg, exe])
        if b.stale(out, [exe, 'tools/packages.py'] + packages.inputs(n)): packages.write(n, exe, out)
    for f in os.listdir(root + '/sys/packages'):
        if f[:-6] not in ports: os.remove(root + '/sys/packages/' + f)
    for kind in ('bin', 'apps'): # drop programs whose source is gone
        for f in os.listdir(root + '/' + kind):
            if f not in [p[1] for p in progs if p[0] == kind]: os.remove('%s/%s/%s' % (root, kind, f))

    import imagelock, mkimage
    before = os.path.join(os.path.dirname(OUT), 'NovaOS', 'novaos.img') # from before the system got its new name
    if not os.environ.get('XEV_BUILD') and os.path.exists(before) and not os.path.exists(OUT + '/xevyron.img') and '--fresh' not in sys.argv:
        with imagelock.ImageLock(before, 'take over the old image'): shutil.copyfile(before, OUT + '/xevyron.img.part'); os.replace(OUT + '/xevyron.img.part', OUT + '/xevyron.img')
        print('your files from NovaOS were taken over; the old image stays at ' + before)
    with imagelock.ImageLock(OUT + '/xevyron.img', 'update the image'): mkimage.build(OUT, efi, kern, root, fresh='--fresh' in sys.argv)
    if '--iso' in sys.argv: live_iso(ISO); print('live system: %s, %.1f MB' % (ISO, os.path.getsize(ISO) / 1e6))
    print('built %d file(s) in %.1fs -> %s' % (b.rebuilt, time.time() - t0, os.path.join(OUT, 'xevyron.img')))

if __name__ == '__main__': main()
