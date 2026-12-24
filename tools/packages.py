"""Applications of other projects that come with Xevyron OS as packages (.xvapp): what is compiled, how, and what goes into the package.
Their sources are unchanged in third_party, what connects them with Xevyron OS is in ports. Used by build.py."""
import glob, hashlib, os, re, struct

T = 'third_party'
DOOM = T + '/doomgeneric'
D = ['-I' + DOOM, '-Iports/freedoom', '-Iinclude', '-DDOOMGENERIC_RESX=320', '-DDOOMGENERIC_RESY=200', '-DNORMALUNIX', '-DLINUX', '-DFEATURE_SOUND', '-fno-strict-aliasing', '-fwrapv']

def doom():
    """The sources its Makefile names, without the connection to X11; mus2mid.c is used by sound.c."""
    names = re.search(r'^SRC_DOOM = (.*)$', open(DOOM + '/Makefile').read(), re.M)[1].split()
    return ['%s/%s.c' % (DOOM, n[:-2]) for n in names if n != 'doomgeneric_xlib.o'] + [DOOM + '/mus2mid.c']

FF = T + '/ffmpeg'
FC = T + '/config/ffmpeg'                       # what its configure has written, see third_party/README.md
F = ['-O3', '-std=c17', '-D_ISOC11_SOURCE', '-DHAVE_AV_CONFIG_H', '-I%s/compat/stdbit' % FF, '-I' + FC, '-I' + FF, '-I%s/zlib' % T, '-fno-signed-zeros', '-fomit-frame-pointer', '-mstack-alignment=16', '-Qunused-arguments']
def ffmpeg():
    """The sources its makefiles choose for this configuration."""
    for n in open(FC + '/sources.txt').read().split():
        yield ('%s/%s' % (FF, n), False, ['-I%s/' % FC, '-I%s/' % FF, '-I%s/%s/' % (FF, os.path.dirname(n)), '-Pconfig.asm'] if n.endswith('.asm') else F + ['-DBUILDING_' + n.split('/')[0][3:]])

FREEDOOM_NOTE = """Freedoom for Xevyron OS

This package contains the work of several projects:

  doomgeneric   the game, from the source code that id Software released in 1997, by way of Chocolate Doom.
                GNU General Public License, version 2. The text follows below.
                Unchanged files of https://github.com/ozkl/doomgeneric, commit e257a09527062bfb986b6e5e0780839b6cbd5b71
  Freedoom      levels, pictures, sounds and music (freedoom1.wad), version 0.13.0, https://freedoom.github.io
                Its licence and the names of those who made it follow below.
  Xevyron OS    what connects the two with the system (ports/freedoom), and the library of the system.
                For this program they may be used under the GNU General Public License, version 2 or later.

The complete source code of all of it, with everything needed to compile it, is at https://github.com/Jakl201/xevyronOS
under the tag of the version this package came with. Neither project has checked or approved this port.
"""
LUA_NOTE = """Lua for Xevyron OS

Unchanged source code of Lua, https://www.lua.org, compiled for Xevyron OS. Its licence:

"""
CINEMA_NOTE = """Cinema for Xevyron OS

This package contains the work of two projects:

  FFmpeg        reads the files and decodes picture and sound: libavformat, libavcodec, libswscale, libswresample and libavutil, version 9.1, https://ffmpeg.org
                GNU Lesser General Public License, version 2.1 or later. The text follows below. Nothing in it needs the GNU General Public License.
                Unchanged files of the release; those that were left out are not needed for this program.
  Xevyron OS    the window, the player around it (ports/cinema), and the library of the system.
                For your own use you may change this program, compile it again with another version of FFmpeg, and examine it for that purpose.

The complete source code of all of it, with everything needed to compile it and to link it with a changed FFmpeg, is at https://github.com/Jakl201/xevyronOS
under the tag of the version this package came with: third_party/ffmpeg, third_party/config/ffmpeg, ports/cinema. FFmpeg has neither checked nor approved this port.
"""
# folder in ports, sources: (file, one of ours?, flags), other files in the package: name -> file or text
PACKAGES = {
    'Freedoom': ('ports/freedoom', lambda: [(f, False, D + (['-Dsystem=port_system'] if f.endswith('/i_system.c') else [])) for f in doom() + ['ports/freedoom/game.c', 'ports/freedoom/sound.c', 'ports/freedoom/music.c']] + [('ports/freedoom/window.c', True, ['-Iports/freedoom'])],
                 {'freedoom1.wad': T + '/freedoom/freedoom1.wad', 'icon.png': 'ports/freedoom/icon.png'},
                 lambda: FREEDOOM_NOTE + ''.join('\n\n%s\n\n%s' % ('=' * 78, open(f, encoding='utf-8-sig').read()) for f in (DOOM + '/LICENSE', T + '/freedoom/COPYING.txt', T + '/freedoom/CREDITS.txt', T + '/freedoom/CREDITS-MUSIC.txt'))),
    'Cinema': ('ports/cinema', lambda: list(ffmpeg()) + [('ports/cinema/window.c', True, ['-Iports/cinema']), ('ports/cinema/media.c', True, ['-isystem', FC, '-isystem', FF])], {'icon.png': 'ports/cinema/icon.png'},
               lambda: CINEMA_NOTE + ''.join('\n\n%s\n\n%s' % ('=' * 78, open(f, encoding='utf-8').read()) for f in (FF + '/LICENSE.md', FF + '/COPYING.LGPLv2.1', FF + '/CREDITS'))),
    'Lua': ('ports/lua', lambda: [(f.replace('\\', '/'), False, ['-DLUA_USE_POSIX', '-I%s/lua/src' % T]) for f in sorted(glob.glob(T + '/lua/src/*.c')) if not f.endswith('luac.c')], {},
            lambda: LUA_NOTE + re.search(r'/\*{10,}\n(\* Copyright \(C\) 1994.*?)\*{10,}/', open(T + '/lua/src/lua.h').read(), re.S)[1].replace('* ', '')),
}
def sources(p): return p[1]()
def inputs(name):
    folder, _, files, _ = PACKAGES[name]
    return [folder + '/app.conf'] + list(files.values()) + {'Freedoom': [DOOM + '/LICENSE', T + '/freedoom/COPYING.txt', T + '/freedoom/CREDITS.txt', T + '/freedoom/CREDITS-MUSIC.txt'], 'Cinema': [FF + '/LICENSE.md', FF + '/COPYING.LGPLv2.1', FF + '/CREDITS'], 'Lua': [T + '/lua/src/lua.h']}[name]

def pack(files, path):
    """files: [(name, data, can be started)], app.conf first. The format is described in docs/APPLICATIONS.md."""
    body = b''.join(struct.pack('<HHI', len(n.encode()), run, len(d)) + n.encode() + d for n, d, run in files)
    with open(path + '.part', 'wb') as f: f.write(struct.pack('<4sIII', b'XAPP', 1, len(files), 0) + hashlib.sha256(body).digest() + body)
    os.replace(path + '.part', path)
def write(name, program, path):
    folder, _, files, note = PACKAGES[name]; conf = open(folder + '/app.conf', 'rb').read(); exe = re.search(rb'^exec=(.*)$', conf, re.M)[1].decode()
    pack([('app.conf', conf, 0), (exe, open(program, 'rb').read(), 1), ('LICENSE.txt', note().encode(), 0)] + [(n, open(f, 'rb').read(), 0) for n, f in files.items()], path)
