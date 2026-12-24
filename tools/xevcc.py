#!/usr/bin/env python3
"""A compiler of C and C++ for programs of Xevyron OS that runs on another computer: clang, with the headers and the library of the system.

  python tools/xevcc.py -o hello hello.c words.c        a program
  python tools/xevcc.py -o hello hello.cpp              the same in C++, with exceptions and the whole standard library
  python tools/xevcc.py -c -Ithird_party -DNDEBUG a.c   only a.o

It is for sources that xcc cannot compile, and for speed. It understands the options of clang, so it can be the CC and the CXX of a Makefile. The language
of a file is known by its name (.c, .cpp, .cc, .cxx, .C) or by -x; without -std it is C17 or C++23. To bring a program over, run
"python -m http.server" here and "wget http://10.0.2.2:8000/hello" and "chmod 755 hello" in Xevyron OS.
Needs what build.py has built. The kernel wants programs that are linked for a fixed place; shared libraries do not exist."""
import glob, os, subprocess, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path[:0] = [ROOT, ROOT + '/tools']
HERE = os.getcwd()
import build                                    # goes to ROOT
import libraries
os.chdir(HERE)

FLAGS = ['-target', 'x86_64-unknown-none-elf', '-nostdlibinc', '-fno-pic', '-ftls-model=local-exec', '-fno-stack-protector', '-fno-asynchronous-unwind-tables', '-fno-math-errno', '-ffp-contract=off', '-mlong-double-64', '-ffunction-sections', '-fdata-sections',
         '-D__xevyron__=1', '-DXEV_USER']
OTHERS = [x for d in ('user/lib/picture', 'user/lib/web', 'third_party/config', 'third_party/zlib', 'third_party/libpng', 'third_party/libjpeg-turbo/src', 'third_party/freetype/include') for x in ('-idirafter', ROOT + '/' + d)] # the last ones: a project may bring its own
C_ONLY = ['-I' + ROOT + '/sdk/libc', '-I' + ROOT + '/user/lib', '-I' + ROOT + '/include'] + OTHERS
CXX_ONLY = libraries.cxx_flags(ROOT + '/') + OTHERS
CXX_NAMES = ('.cpp', '.cc', '.cxx', '.C', '.c++', '.cp', '.hpp', '.ii')
TAKES = {'-I', '-D', '-U', '-include', '-isystem', '-x', '-MF', '-MT', '-MQ', '-Xclang'}  # options whose value may be the next word

def library():
    o = sorted(glob.glob(build.OUT + '/obj/user/user_lib_*.o')) + [build.OUT + '/obj/user/lib_string.c.o']
    if len(o) < 5 or not os.path.exists(o[-1]): sys.exit('xevcc: the library has not been built. Run build.py first.')
    return o

def compile_link(args):
    out, only, flags, sources, objects, i = None, False, [], [], [], 0
    while i < len(args):
        a = args[i]
        if a == '-o': i += 1; out = args[i]
        elif a in ('-c', '-E', '-S', '-fsyntax-only'): only = a
        elif a in TAKES: flags += [a, args[i + 1]]; i += 1
        elif a.startswith('-l') or a.startswith('-L') or a in ('-static', '-pthread'): pass  # all of it is in the one library
        elif a.startswith('-'): flags.append(a)
        elif a.endswith(('.o', '.a')): objects.append(a)
        else: sources.append(a)
        i += 1
    kind = flags[flags.index('-x') + 1] if '-x' in flags else next((f[2:] for f in flags if f.startswith('-x')), None)
    def cc(source): # the headers differ
        cxx = kind.startswith('c++') if kind else source.endswith(CXX_NAMES)
        fits = [f for f in flags if not f.startswith('-std=') or ('++' in f) == cxx]  # one line for sources in both languages
        return [build.tool('clang')] + ([] if any(f.startswith('-O') for f in flags) else ['-O2']) + FLAGS + (([] if any(f.startswith('-std=') for f in fits) else ['-std=c++23']) + CXX_ONLY if cxx else C_ONLY) + fits
    if only:
        for s in sources:
            r = subprocess.call(cc(s) + [only] + (['-o', out] if out else []) + [s])
            if r: return r
        return 0
    if not sources and not objects: sys.exit(__doc__)
    made = []
    try:
        for n, s in enumerate(sources):
            o = '%s.%d.tmp.o' % (out or 'a.out', n); r = subprocess.call(cc(s) + ['-c', s, '-o', o])
            if r: return r
            made.append(o)
        return subprocess.call([build.tool('ld.lld'), '-T', ROOT + '/user/user.ld', '-z', 'max-page-size=4096', '--gc-sections', '--eh-frame-hdr', '-static', '-nostdlib', '--strip-debug', '-o', out or 'a.out'] + made + objects + library() + ['--start-group'] + sorted(glob.glob(build.OUT + '/obj/third/lib*.a')) + ['--end-group'])
    finally:
        for o in made: os.remove(o)

if __name__ == '__main__': sys.exit(compile_link(sys.argv[1:]))
