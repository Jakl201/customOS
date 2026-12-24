"""The libraries of other projects in third_party: what is compiled, and how. Used by build.py and xevcc.py."""
import glob, os, re

T = 'third_party'
C = '-I%s/config' % T
Z = '-I%s/zlib' % T
FLAGS = '-target x86_64-unknown-none-elf -std=gnu17 -O2 -w -nostdlibinc -fno-pic -fno-stack-protector -fno-asynchronous-unwind-tables -fno-math-errno -ffp-contract=off -mlong-double-64 -ffunction-sections -fdata-sections -D__xevyron__=1 -DXEV_USER -Isdk/libc -Iinclude'.split()
FT = 'autofit/autofit base/ftbase base/ftbbox base/ftbdf base/ftbitmap base/ftcid base/ftdebug base/ftfstype base/ftgasp base/ftglyph base/ftinit base/ftmm base/ftstroke base/ftsynth base/ftsystem base/fttype1 bdf/bdf bzip2/ftbzip2 cff/cff gzip/ftgzip lzw/ftlzw pcf/pcf psaux/psaux pshinter/pshinter psnames/psnames raster/raster sdf/sdf sfnt/sfnt smooth/smooth svg/svg truetype/truetype type1/type1'

def jpeg():
    """The sources of the library as its own CMakeLists.txt names them, with arithmetic coding and without assembly."""
    text = open(T + '/libjpeg-turbo/CMakeLists.txt', encoding='utf-8').read()
    return ['%s/libjpeg-turbo/%s' % (T, f) for f in re.search(r'set\(JPEG_SOURCES (src/jcapimin\.c[^)]*)\)', text)[1].split() + ['src/jaricom.c', 'src/jcarith.c', 'src/jdarith.c']]

# its settings, and __unix__ because it asks so for clock_gettime() and gmtime_r()
MBED = ['-D__unix__=1', '-DMBEDTLS_CONFIG_FILE="xevyron_tls.h"', '-DTF_PSA_CRYPTO_CONFIG_FILE="xevyron_crypto.h"', '-I%s/config/mbedtls' % T] + ['-I%s/mbedtls/%s' % (T, d) for d in ('include', 'tf-psa-crypto/include', 'tf-psa-crypto/drivers/builtin/include')]
# name: place of the library for xcc, others it needs, sources, flags
LIBRARIES = {
    'z': (0x14000000, [], sorted(f.replace('\\', '/') for f in glob.glob(T + '/zlib/*.c')), ['-DHAVE_UNISTD_H=1', Z]),
    'png': (0x15000000, ['z'], [f.replace('\\', '/') for f in sorted(glob.glob(T + '/libpng/png*.c')) if not f.endswith('pngtest.c')], [C, Z, '-I%s/libpng' % T]),
    'jpeg': (0x16000000, [], jpeg(), [C, '-I%s/libjpeg-turbo/src' % T, '-I%s/libjpeg-turbo/simd' % T]),
    'freetype': (0x17000000, ['z', 'png'], ['%s/freetype/src/%s.c' % (T, f) for f in FT.split()], ['-DFT2_BUILD_LIBRARY', '-DFT_CONFIG_MODULES_H="ftmodule.h"', '-DFT_CONFIG_OPTION_SYSTEM_ZLIB', '-DFT_CONFIG_OPTION_USE_PNG', '-I%s/freetype/include' % T, C, Z, '-I%s/libpng' % T]),
    'picture': (0x18000000, ['z', 'png', 'jpeg'], ['user/lib/picture/picture.c'], ['-fno-builtin', '-Iuser/lib', '-Iuser/lib/picture', C, Z, '-I%s/libpng' % T, '-I%s/libjpeg-turbo/src' % T]),
}

LIBRARIES['mbedtls'] = (0x19000000, [], [f.replace('\\', '/') for f in sorted(glob.glob(T + '/mbedtls/**/*.c', recursive=True))] + ['user/lib/web/random.c'], MBED + ['-I%s/mbedtls/%s' % (T, d) for d in ('library', 'tf-psa-crypto/core', 'tf-psa-crypto/dispatch', 'tf-psa-crypto/drivers/builtin/src', 'tf-psa-crypto/platform', 'tf-psa-crypto/utilities', 'tf-psa-crypto/extras')])
LIBRARIES['web'] = (0x1A000000, ['mbedtls'], ['user/lib/web/http.c', 'user/lib/web/tls.c'], ['-fno-builtin', '-Iuser/lib', '-Iuser/lib/web'] + MBED)

# ---- C++: libunwind, libc++abi and libc++ of LLVM, together in one archive. xcc knows only C, so they are for tools/xevcc.py ----
L = T + '/llvm'
CXX_BASE = [f for f in FLAGS if f not in ('-std=gnu17', '-w', '-Isdk/libc', '-Iinclude', '-O2')]
def cxx_flags(root=''):
    """For every C++ source: the headers of the library before those of C, which do not know that they are read as C++."""
    inc = [x for d in ('/config/llvm', '/llvm/libcxx/include', '/llvm/libcxxabi/include', '/llvm/libunwind/include') for x in ('-isystem', root + T + d)]
    return ['-nostdinc++'] + inc + ['-idirafter', root + 'sdk/libc', '-idirafter', root + 'include'] + ['-fexceptions', '-frtti', '-faligned-allocation', '-fasynchronous-unwind-tables']
def cxx_sources():
    """What the CMakeLists.txt of the three projects name, for a system with threads, files and locales."""
    def named(path, *lists):
        text = open(path, encoding='utf-8').read()
        return [f for l in lists for f in re.search(l + r'\s([^)]*)\)', text)[1].split() if f.endswith(('.cpp', '.c', '.S'))]
    A = '(?s)%s.*?list\\(APPEND LIBCXX_SOURCES'
    cxx = named(L + '/libcxx/src/CMakeLists.txt', r'set\(LIBCXX_SOURCES', *[A % (r'if \(LIBCXX_ENABLE_%s\)' % n) for n in ('THREADS', 'RANDOM_DEVICE', 'LOCALIZATION', 'FILESYSTEM', 'NEW_DELETE_DEFINITIONS')])
    abi = named(L + '/libcxxabi/src/CMakeLists.txt', r'set\(LIBCXXABI_SOURCES') + ['cxa_exception.cpp', 'cxa_personality.cpp']
    lib = ['-O2', '-w', '-DNDEBUG', '-std=c++26', '-fvisibility=hidden', '-I%s/libcxx/src' % L] + cxx_flags()
    out = [('%s/libcxx/src/%s' % (L, f), lib + ['-D_LIBCPP_BUILDING_LIBRARY', '-DLIBCXX_BUILDING_LIBCXXABI', '-DLIBC_NAMESPACE=__llvm_libc_common_utils', '-I%s/libc' % L]) for f in cxx if f != 'atomic.cpp']
    out += [(T + '/config/llvm/futex/atomic.cpp', ['-I%s/config/llvm/futex' % T] + out[0][1])]
    out += [('%s/libcxxabi/src/%s' % (L, f), lib + ['-D_LIBCXXABI_BUILDING_LIBRARY', '-D_LIBCPP_BUILDING_LIBRARY']) for f in abi] # __cxa_thread_atexit is in user/lib/pthread.c
    under = ['-O2', '-w', '-DNDEBUG', '-D_LIBUNWIND_IS_BAREMETAL', '-funwind-tables', '-I%s/libunwind/include' % L]
    out += [(L + '/libunwind/src/libunwind.cpp', under + ['-std=c++17', '-fno-exceptions', '-fno-rtti', '-idirafter', 'sdk/libc', '-idirafter', 'include'])]
    out += [('%s/libunwind/src/%s' % (L, f), under + ['-std=c99', '-fexceptions', '-Isdk/libc', '-Iinclude']) for f in ('UnwindLevel1.c', 'UnwindLevel1-gcc-ext.c')]
    return [(s, CXX_BASE + f) for s, f in out + [('%s/libunwind/src/%s' % (L, f), under) for f in ('UnwindRegistersRestore.S', 'UnwindRegistersSave.S')]]

def headers():
    """What developers include -> where it is here."""
    h = {n: '%s/zlib/%s' % (T, n) for n in ('zlib.h', 'zconf.h')}
    h.update({n: '%s/libpng/%s' % (T, n) for n in ('png.h', 'pngconf.h')}); h.update({n: '%s/config/%s' % (T, n) for n in ('pnglibconf.h', 'jconfig.h')})
    h.update({n: '%s/libjpeg-turbo/src/%s' % (T, n) for n in ('jpeglib.h', 'jmorecfg.h', 'jerror.h')}); h['picture.h'] = 'user/lib/picture/picture.h'; h['tls.h'] = 'user/lib/web/tls.h'
    base = T + '/freetype/include/'
    for f in glob.glob(base + '**/*.h', recursive=True):
        n = os.path.relpath(f, base).replace('\\', '/')
        if '/internal/' not in n and not n.startswith('dlg'): h[n] = f.replace('\\', '/')
    h['freetype/config/ftmodule.h'] = T + '/config/ftmodule.h'
    return h

CERTIFICATES = T + '/certificates/cacert.pem' # the authorities that Mozilla trusts to vouch for servers
LICENSES = {'mbedtls.txt': T + '/mbedtls/LICENSE', 'certificates.txt': T + '/certificates/LICENSE', 'zlib.txt': T + '/zlib/LICENSE', 'libpng.txt': T + '/libpng/LICENSE', 'libjpeg-turbo.txt': T + '/libjpeg-turbo/LICENSE.md', 'libjpeg-ijg.txt': T + '/libjpeg-turbo/README.ijg', 'llvm.txt': T + '/llvm/libcxx/LICENSE.TXT', 'freetype.txt': T + '/freetype/docs/FTL.TXT', 'freetype-bdf.txt': T + '/freetype/src/bdf/README', 'freetype-pcf.txt': T + '/freetype/src/pcf/README', 'iwlwifi.txt': T + '/iwlwifi/LICENCE.iwlwifi_firmware'}
FIRMWARE = [T + '/iwlwifi/iwlwifi-cc-a0-77.ucode'] # programs for chips, in /sys/firmware
