"""The libraries of other projects in third_party: what is compiled, and how. Used by build.py and xevcc.py."""
import glob, os, re

T = 'third_party'
C = '-I%s/config' % T
Z = '-I%s/zlib' % T
FLAGS = '-target x86_64-unknown-none-elf -std=gnu17 -O2 -w -nostdlibinc -fno-pic -fno-stack-protector -fno-asynchronous-unwind-tables -fno-math-errno -ffp-contract=off -ffunction-sections -fdata-sections -D__xevyron__=1 -DXEV_USER -Isdk/libc -Iinclude'.split()
FT = 'autofit/autofit base/ftbase base/ftbbox base/ftbdf base/ftbitmap base/ftcid base/ftdebug base/ftfstype base/ftgasp base/ftglyph base/ftinit base/ftmm base/ftstroke base/ftsynth base/ftsystem base/fttype1 bdf/bdf bzip2/ftbzip2 cff/cff gzip/ftgzip lzw/ftlzw pcf/pcf psaux/psaux pshinter/pshinter psnames/psnames raster/raster sdf/sdf sfnt/sfnt smooth/smooth svg/svg truetype/truetype type1/type1'

def jpeg():
    """The sources of the library as its own CMakeLists.txt names them, with arithmetic coding and without assembly."""
    text = open(T + '/libjpeg-turbo/CMakeLists.txt', encoding='utf-8').read()
    return ['%s/libjpeg-turbo/%s' % (T, f) for f in re.search(r'set\(JPEG_SOURCES (src/jcapimin\.c[^)]*)\)', text)[1].split() + ['src/jaricom.c', 'src/jcarith.c', 'src/jdarith.c']]

# name: place of the library for xcc, others it needs, sources, flags
LIBRARIES = {
    'z': (0x14000000, [], sorted(f.replace('\\', '/') for f in glob.glob(T + '/zlib/*.c')), ['-DHAVE_UNISTD_H=1', Z]),
    'png': (0x15000000, ['z'], [f.replace('\\', '/') for f in sorted(glob.glob(T + '/libpng/png*.c')) if not f.endswith('pngtest.c')], [C, Z, '-I%s/libpng' % T]),
    'jpeg': (0x16000000, [], jpeg(), [C, '-I%s/libjpeg-turbo/src' % T, '-I%s/libjpeg-turbo/simd' % T]),
    'freetype': (0x17000000, ['z', 'png'], ['%s/freetype/src/%s.c' % (T, f) for f in FT.split()], ['-DFT2_BUILD_LIBRARY', '-DFT_CONFIG_MODULES_H="ftmodule.h"', '-DFT_CONFIG_OPTION_SYSTEM_ZLIB', '-DFT_CONFIG_OPTION_USE_PNG', '-I%s/freetype/include' % T, C, Z, '-I%s/libpng' % T]),
    'picture': (0x18000000, ['z', 'png', 'jpeg'], ['user/lib/picture/picture.c'], ['-fno-builtin', '-Iuser/lib', '-Iuser/lib/picture', C, Z, '-I%s/libpng' % T, '-I%s/libjpeg-turbo/src' % T]),
}

def headers():
    """What developers include -> where it is here."""
    h = {n: '%s/zlib/%s' % (T, n) for n in ('zlib.h', 'zconf.h')}
    h.update({n: '%s/libpng/%s' % (T, n) for n in ('png.h', 'pngconf.h')}); h.update({n: '%s/config/%s' % (T, n) for n in ('pnglibconf.h', 'jconfig.h')})
    h.update({n: '%s/libjpeg-turbo/src/%s' % (T, n) for n in ('jpeglib.h', 'jmorecfg.h', 'jerror.h')}); h['picture.h'] = 'user/lib/picture/picture.h'
    base = T + '/freetype/include/'
    for f in glob.glob(base + '**/*.h', recursive=True):
        n = os.path.relpath(f, base).replace('\\', '/')
        if '/internal/' not in n and not n.startswith('dlg'): h[n] = f.replace('\\', '/')
    h['freetype/config/ftmodule.h'] = T + '/config/ftmodule.h'
    return h

LICENSES = {'zlib.txt': T + '/zlib/LICENSE', 'libpng.txt': T + '/libpng/LICENSE', 'libjpeg-turbo.txt': T + '/libjpeg-turbo/LICENSE.md', 'libjpeg-ijg.txt': T + '/libjpeg-turbo/README.ijg', 'freetype.txt': T + '/freetype/docs/FTL.TXT', 'freetype-bdf.txt': T + '/freetype/src/bdf/README', 'freetype-pcf.txt': T + '/freetype/src/pcf/README', 'iwlwifi.txt': T + '/iwlwifi/LICENCE.iwlwifi_firmware'}
FIRMWARE = [T + '/iwlwifi/iwlwifi-cc-a0-77.ucode'] # programs for chips, in /sys/firmware
