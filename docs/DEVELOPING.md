# Developing for Xevyron OS

Programs are written, built, tested and debugged on Xevyron OS itself. Nothing has to be installed: compiler, debugger, headers, library, templates and examples are part of the system.

| Read next | |
|---|---|
| [APPLICATIONS.md](APPLICATIONS.md) | The folder of an application, `app.conf`, permissions, widgets, packages |
| [API.md](API.md) | What the library offers, with short examples |
| [PORTING.md](PORTING.md) | Bringing C programs from other systems, and what VLC, GIMP and Firefox would need |
| [DEBUG_FORMAT.md](DEBUG_FORMAT.md) | What the compiler writes down for debuggers |

## The first program

1. Open **Studio** from the applications.
2. Choose **Window**, give it a name, and press `Ctrl+R`.

The program is compiled and starts in its own window. Click beside a line to set a breakpoint and press `Ctrl+D` to run it in the debugger.

The same in the Terminal:

```sh
mkdir /home/Projects
cd /home/Projects
xdev new window "First Window"
cd "First Window"
xdev run
```

## The tools

| Tool | What it does |
|---|---|
| **Studio** | Files, editor, problems with their place, output and input of the program, debugger with variables and calls, search in the project and in the headers |
| `xdev` | The same steps in the Terminal: `new`, `build`, `run`, `test`, `debug`, `package`. `xdev new` lists templates and examples. |
| `xcc` | The compiler: `xcc main.c words.c -o words` |
| `xdb` | The debugger: `xdb ./words`, `xdb -p PID` |
| `xpkg` | Packages: `build`, `check`, `install`, `run`, `list`, `info`, `remove` |

`help NAME` explains each of them. On another computer, `tools/xevcc.py` compiles with clang, see [PORTING.md](PORTING.md#two-compilers).

A project is a folder:

```
First Window/
    app.conf        name, version, program, icon, permissions
    src/            *.c and *.h, compiled together
    test/           each *.c is a test: compiled with everything in src except main.c, fine if it ends with 0
    first-window    the program, once it has been built
```

`xdev package` writes a `.xvapp` file beside the folder of the project. A double-click on it shows what the application may do and installs it. Sources and tests are left out.

## The compiler

`xcc` translates C11 with the usual GNU extensions: statement expressions, `typeof`, designated initialisers with ranges, `__attribute__((packed, aligned, noreturn))`, `__atomic_*`. It translates all programs of the system, itself included, and the result does what the one of clang does.

It has these limits:

- no inline assembly, no variable-length arrays, no `_Complex`, no 128-bit integers, no `long double` with more digits than `double`, no `_Thread_local`
- alignment up to 16
- hardly any optimisation: arithmetic runs several times slower than with clang. Drawing, text and copying are in the library, which is optimised.
- it stops at the first mistake

`__XCC__` and `__xevyron__` are defined. C++ can be compiled on another computer, see [PORTING.md](PORTING.md#c). Rust cannot.

Every program contains the library, which makes the smallest one about 300 KB. zlib, libpng, libjpeg-turbo, FreeType and `<picture.h>` are added when a program calls them; no option is needed.

## The debugger

It works on programs `xcc` has compiled without `-s`: breakpoints, single steps, calls, variables with their parts, changing values, memory and registers. A crash inside the debugger stops at the line where it happened, with everything still visible. A crash outside of it leaves a report in `/var/crash`.

`user/lib/debug.h` is the same as a library, for tools of your own.

## Tests

```c
/* test/words.c */
#include <assert.h>
#include "words.h"
int main(void) { assert(count_words("one two") == 2); return 0; }
```

`xdev test` compiles and runs every file in `test/` and says which failed.

## Work on the system itself

The programs of Xevyron OS are in `user/apps` and `user/bin`, its library is in `user/lib`. They are built with clang on another computer, see [README](../README.md#build-it). [ARCHITECTURE.md](../ARCHITECTURE.md) describes how the parts work together.
