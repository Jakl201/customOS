# Bringing programs from other systems

Many C and C++ programs without a window can be compiled as they are. Large ones such as VLC, GIMP and Firefox cannot run yet. The second half of this page lists what is missing for each of them and in which order it can be done.

## What is there

The library follows standard C and a part of POSIX. The headers are in `/sys/sdk/include`:

| Area | Headers |
|---|---|
| Standard C | `assert ctype errno fenv float inttypes limits locale math setjmp signal stdint stdio stdlib string time uchar wchar wctype` |
| Files | `dirent fcntl libgen poll unistd sys/ioctl sys/select sys/stat sys/statvfs sys/types sys/time` |
| Processes and threads | `pthread sched spawn sys/wait` |
| Memory | `sys/mman` |
| Terminal, language, sound | `termios langinfo sys/soundcard` |
| C++, with `tools/xevcc.py` only | all of standard C++23 that libc++ 23 has, see [C++](#c) |
| Network and local sockets | `sys/socket sys/un sys/uio netinet/in netinet/tcp arpa/inet netdb` |

`printf`, `strtod` and the mathematics are complete and tested against an exact calculation (`tools/hwmodel/numbers_model.py`). The whole surface is tested by `tools/xcc/posix.c`, memory and local sockets by `tools/xcc/mapping.c`, wide characters and what else came with version 0.11 by `tools/xcc/wide.c`, time zones and Bessel functions by `tools/xcc/zones.c`.

These things are different:

| | |
|---|---|
| `fork` | returns `ENOSYS`. Use `posix_spawn`, `system` or `popen`. `execv` starts the program, waits for it and ends with its result. |
| Signals | `raise` and handlers for it inside one program. `kill` and `^C` end a program; there are no handlers for that, no `SIGCHLD`, no `alarm`. |
| Links | there are neither symbolic nor hard ones; `link` and `symlink` fail |
| `mmap`, `mprotect` | Memory is never writable and executable at the same time (`EACCES`); write first, then change it with `mprotect`. Shared memory is never executable. An application needs the permission `code` for `PROT_EXEC`. |
| Shared libraries | do not exist, and so there is no `dlopen`. Programs are linked statically for a fixed address. |
| Characters | Text is UTF-8 everywhere, also in the locale "C", the only one `setlocale` knows. `wchar_t` has 32 bits. `iconv` is missing. |
| `long double` | is the same as `double`, 64 bits. This is allowed, but other systems on these processors have 80. |
| Special files | no `mkfifo`; `pipe` works |
| Time zones | `TZ` takes the notation of POSIX (`CET-1CEST,M3.5.0,M10.5.0/3`). There is no database of places, so `Europe/Berlin` counts as UTC. Without `TZ` the zone is the one of the settings. |
| Sound | `/dev/audio` takes 48,000 frames per second, 16 bit, two channels. `ioctl(fd, SNDCTL_DSP_GETODELAY, &bytes)` tells what has not been played yet. |
| AVX | The kernel keeps the registers of SSE only, so programs find no AVX. |
| Thread-local variables | with `tools/xevcc.py` only; `xcc` does not know them. `pthread_getspecific` works with both. |
| Local sockets | `SOCK_STREAM`, `SOCK_SEQPACKET`, and `SOCK_DGRAM` for `socketpair` only. A name is no file: it appears in no folder and is free again when its socket is closed. Only programs of the same user find it. One message holds at most 64 KB and 64 descriptors. |
| IPv6 | missing |
| Encryption (TLS) | `<tls.h>`, or the interface of Mbed TLS 4.1 directly (client only, TLS 1.2 and 1.3). The interface of OpenSSL is missing. |

These libraries of other projects are ready to use, with their usual headers: **zlib** 1.4, **libpng** 1.6.59, **libjpeg-turbo** 3.2.2 (the interface of libjpeg 6b, no TurboJPEG, no assembly) and **FreeType** 2.15.0 (TrueType, OpenType, Type 1, PCF and BDF; no WOFF2, no HarfBuzz). `-lz -lpng -ljpeg -lfreetype` may be said, but need not.

A source file includes either `<xev.h>`, `<gui.h>` or the POSIX headers such as `<unistd.h>`, because some names mean slightly different things. Standard C goes with both. A program that needs both has one file for the window and others for the rest.

## Two compilers

**`xcc` on Xevyron OS** compiles C11 without inline assembly, variable-length arrays, `<stdatomic.h>` and vectors.

**`tools/xevcc.py` on another computer** is clang with the headers and the library of Xevyron OS. It has everything clang has for C and C++, and its programs are as fast as clang makes them:

```powershell
python build.py
python tools/xevcc.py -o hello hello.c
python -m http.server
```

In a second window start Xevyron OS with `python run.py`. In its Terminal:

```sh
wget http://10.0.2.2:8000/hello
chmod 755 hello
./hello
```

It accepts the options of clang and ignores `-l…`, so a Makefile can use it: `make CC="python C:/os/tools/xevcc.py"`. For `configure` scripts and CMake name `x86_64-unknown-none-elf` as the target, say that programs cannot be run while configuring, and switch shared libraries off.

### C++

A file whose name ends in `.cpp`, `.cc`, `.cxx` or `.C` is compiled as C++, also together with files in C:

```powershell
python tools/xevcc.py -O2 -o hello hello.cpp part.c
```

The library is libc++ of LLVM 23 with libc++abi and libunwind, unchanged. Without `-std=` the language is C++23. Exceptions, `dynamic_cast`, threads, `thread_local`, atomics with waiting, streams, `<filesystem>`, `<format>`, `<print>`, `<regex>` and `<charconv>` work. An exception that nobody catches ends the program with its type and text.

| Different from other systems | |
|---|---|
| Missing | `import std`, time zones of `<chrono>`, parallel algorithms, `<stacktrace>` |
| Exceptions through functions in C | end the program, for example out of the function that `qsort` calls. Functions of the C library cannot be unwound. |
| Files of wide characters (`std::wfstream`) | cannot be moved to a place relative to the present one, because the characters in the file have different lengths |
| Memory | is given only when it is used for the first time. A program that uses more than there is ends with a segmentation fault and not with `std::bad_alloc`. |
| Windows | `gui.h` and `xev.h` are headers for C. Put the window into a file in C and call it through `extern "C"`. |

## Steps for a port

1. Compile one source file and look which headers are missing.
2. Switch off what the system lacks: shared libraries, translations, `fork`, IPv6. Most projects have options for that.
3. Compile the tests of the project as well and run them here. A program that starts is not yet a program that works.
4. Write an `app.conf` ([APPLICATIONS.md](APPLICATIONS.md)) that asks for as few permissions as possible.
   The groups `lib_*` in `tools/test_libraries.py` show how: they compile the test programs of four projects, run them in the system and take the expected results from the files of the projects.
5. Keep changes as patches against a named version, together with the licence. Offer them to the project if they are useful to others.
6. Make a package with `xpkg build`.

Names and logos of other projects belong to them. Mozilla, for example, does not allow a changed Firefox to be called Firefox without permission. A port that is not official needs a name of its own.

## Three examples

The folder `ports` has three complete ports. The sources of the projects are unchanged in `third_party`; `tools/packages.py` says how they are compiled and packed.

**Lua** needs nothing but standard C. The port is one `app.conf` with `command=lua` and the icon. Three functions were missing in the C library (`flockfile`, `funlockfile`, `getc_unlocked`); they are there now for everybody. `^C` ends Lua instead of interrupting the script, because there are no signals.

**Freedoom** is the engine doomgeneric with a window, keys, sound and music of its own:

| File | |
|---|---|
| `window.c` | `gui.h`: the window, the picture at 4:3, keys, messages. The game runs in a second thread, because it does not return from its main loop. |
| `game.c` | POSIX: starts the engine, its time, pause without focus, settings, files of the user |
| `sound.c` | Mixes effects and music and writes them to `/dev/audio` |
| `music.c` | Reads MIDI and MUS and plays them with FM synthesis, with the instruments in the game's own file |

It shows how to keep the two families of headers apart, how a game gets every key (`WIN_KEYS` and `on_key`), and how an application works with only one permission.

**Cinema** is a window around the libraries of FFmpeg:

| File | |
|---|---|
| `window.c` | `gui.h`: picture, controls, menus, full screen |
| `media.c` | POSIX and FFmpeg: one thread reads the file, one makes pictures, one makes sound. How much has been heard sets the pace for the pictures. |

FFmpeg has a large `configure` for Unix. It was run once on another computer; its result is in `third_party/config/ffmpeg`, so building needs neither it nor `make`. The parts in assembly are used up to SSE 4.2. FFmpeg's own test suite FATE has 2,895 tests that need no additional files. 2,885 were run on Xevyron OS and all of them pass, checked against the reference files of FFmpeg. The other ten were left out: nine compare text files with `sed`, one checks FFmpeg's source. The tests that need the collection of sample files (about 1 GB) were not run.

## VLC, GIMP and Firefox

None of the three runs on Xevyron OS, and no part of them is included.

What they need, and whether it is there:

| | VLC | GIMP | Firefox | Xevyron OS |
|---|---|---|---|---|
| C library, threads, sockets | yes | yes | yes | present, with the gaps above |
| C++ with exceptions and its library | yes | some | yes | present |
| Rust | no | no | yes | missing |
| Thread-local variables | yes | yes | yes | present |
| Files in memory (`mmap`), changing protection (`mprotect`) | yes | yes | yes | present |
| Code generated while running | no | no | for fast scripts | present, with the permission `code` |
| Shared libraries or everything linked in | plugins | plug-ins are programs | large parts | only linked in |
| Local sockets that pass descriptors | no | no | between its processes | present |
| Toolkit | Qt, or none for the command line | GTK, GEGL, Cairo, Pango and about 20 more libraries | GTK on other Unix systems, or a new connection to the window system | missing |
| Decoders | FFmpeg and others | PNG, JPEG, TIFF and others | brings its own | FFmpeg for films and music, PNG, JPEG, BMP |
| Encryption | for https | no | brings its own | present, for clients |
| Several processor cores | useful | useful | nearly necessary | programs and threads use all of them |
| Size of the volume and number of files | some 100 MB | some 100 MB | some 100 MB | 256 MB in the image for QEMU, 32,768 files |

Even with all of that they would be compiled on another computer: their build needs Python, Meson or `mach`, CMake and several gigabytes of memory.

### The order that makes sense

Each step is useful by itself, and each can be tested.

1. **Small libraries in C** – done in version 0.7: zlib, libpng, libjpeg-turbo without assembly, FreeType. Not one line of their sources had to be changed, and their own tests pass.
2. **Kernel** – done in version 0.10: files in memory, `mprotect` with the rule that nothing is writable and executable at the same time, thread-local variables, local sockets that pass descriptors. Larger volumes are still to come; they are needed when the first of the large programs is there.
3. **C++** – done in version 0.11: `libunwind`, `libc++abi` and `libc++` from LLVM, without a change in their sources, and what they needed in the C library: wide characters, exact condition variables, files in memory, times of files.
4. **FFmpeg** – done in version 0.12, without a change in its sources, and with it the player Cinema. After it **VLC** without Qt is possible: its core `libvlc`, plugins linked in, an output module for sound (`/dev/audio`) and one for pictures (a window of `gui.h`). This is the nearest of the three.
5. **GLib, Cairo, Pango, GTK** with a back end for the window system: the way to **GIMP**. GTK expects one back end per system, a clear but large task.
6. **TLS** – done in version 0.13 with Mbed TLS. **Rust with a target for Xevyron OS** is still missing: the way to **Firefox**. Projects of this size need a team for years; it has been done on other young systems with smaller browsers first.

What makes these ports hard is not the window system but the hundred libraries below them. For this reason the C library, the package format and the permissions came first.
