# Software of other projects

The files here are exactly those of the released archives. What Xevyron OS does not need was left out (build systems, most assembly, other platforms); nothing was changed. What had to be set for Xevyron OS is in `config`, and `tools/libraries.py` says how they are compiled.

| Project | Version | Archive | SHA-256 | Licence |
|---|---|---|---|---|
| [zlib](https://zlib.net) | 1.4 | `zlib-1.4.tar.xz` | `4f11c512053d7bab8d9e9b89bde3575add3e4c50a383b42ef6cb837035fc5a7c` | [zlib](zlib/LICENSE) |
| [libpng](http://www.libpng.org/pub/png/libpng.html) | 1.6.59 | `libpng-1.6.59.tar.xz` | `d80dd2a38a37f803cb9b6ac7b14bd6e74ddc3b654780a8380bdf93523fdb4389` | [PNG Reference Library License 2](libpng/LICENSE) |
| [libjpeg-turbo](https://libjpeg-turbo.org) | 3.2.2 | `libjpeg-turbo-3.2.2.tar.gz` | `6d47c2b56790451c118a7a5d6a905c7a0f0ca51ba7adeaf5321f576d95ed385a` | [IJG](libjpeg-turbo/README.ijg) and [BSD](libjpeg-turbo/LICENSE.md) |
| [FreeType](https://freetype.org) | 2.15.0 | `freetype-2.15.0.tar.xz` | `93cd47eb719c325107f2d3cf087d06299e944c3b48a40b55537302304dea1dd5` | [FreeType License](freetype/docs/FTL.TXT) |
| [Program for Intel's Wi-Fi chip AX200](https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git) | `iwlwifi-cc-a0-77.ucode`, release/core74::3cda2a2c | the file itself | `19db22bb74427b2be3490ea3dcd19f1a4f1821233c9bfdec822be5a10cf8d335` | [Intel, binary form only](iwlwifi/LICENCE.iwlwifi_firmware) |
| [libc++, libc++abi, libunwind](https://libcxx.llvm.org), with some headers of LLVM's libc | 23.1.2 | commit `85ac560262434c9ccfc0c183ec22d4138ed647fb` of [llvm-project](https://github.com/llvm/llvm-project), fetched with Git | checked by Git | [Apache 2.0 with LLVM exceptions](llvm/libcxx/LICENSE.TXT) |
| [FFmpeg](https://ffmpeg.org) | 9.1 | `ffmpeg-9.1.tar.xz` | `1a4d394ae63d190a526cd052eb4415c156b5c5e2df37efab41a7de0b8fde2433` | [LGPL 2.1 or later](ffmpeg/COPYING.LGPLv2.1), see [below](#the-package-cinemaxvapp) |
| [Mbed TLS](https://www.trustedfirmware.org/projects/mbed-tls/) | 4.1.2 | `mbedtls-4.1.2.tar.bz2` | `392215e5e4846df04e2f4c4516079303bd73edde837d8f3e68fb4d4d7ddf0126` | [Apache 2.0](mbedtls/LICENSE) or GPL 2 or later |
| [Mozilla's list of authorities](https://github.com/certifi/python-certifi) | certifi 2026.06.17 | `certifi/cacert.pem` in the package | `bbc7e9c01d7551bb8a159b5dedd989b8ee3ce105aff522b68eb1b01bf854cab0` | [MPL 2.0](certificates/LICENSE) |
| [Lua](https://www.lua.org) | 5.5.1 | `lua-5.5.1.tar.gz` | `1c4b4068d67061f2a2231ad2b5422e77acea1487ea9890f6320af614f4373dce` | [MIT](lua/doc/readme.html) |
| [doomgeneric](https://github.com/ozkl/doomgeneric) | commit `e257a09` | archive of this commit from GitHub | `26f8f60daa6c6e4d3c01e5eac9fb700d592dede803d13ac848154ff356b2a2e7` | [GPL 2](doomgeneric/LICENSE) |
| [Freedoom](https://freedoom.github.io) | 0.13.0 | `freedoom-0.13.0.zip` | `3f9b264f3e3ce503b4fb7f6bdcb1f419d93c7b546f4df3e874dd878db9688f59` | [BSD](freedoom/COPYING.txt) |

FreeType offers a choice between two licences; Xevyron OS uses the FreeType License. Of the two of Mbed TLS it uses the Apache License. The checksums of zlib, libpng, libjpeg-turbo and Lua were compared with those the projects publish. For FreeType the archives of two official servers were the same; its signature was not checked. That of Freedoom is the one in the checksum file of the project; its signature was not checked either. doomgeneric has no releases and publishes no checksums. The signature of the FFmpeg archive was checked with the key of the project (`FCF9 86EA 15E6 E293 A564 4F10 B432 2F04 D676 58D8`).

The first four are part of the system, and so are Mbed TLS, the list of authorities and the program for the Wi-Fi chip. The library of C++ is not in the system; it becomes part of programs that `tools/xevcc.py` makes. Lua, FFmpeg, doomgeneric and Freedoom are not: they are in the packages `Lua.xvapp`, `Cinema.xvapp` and `Freedoom.xvapp`, which the user installs or does not.

`config/llvm` replaces what the build system of LLVM would generate (`__config_site`, `__assertion_handler`), says that waiting for an atomic variable uses a number of 32 bits, and gives `atomic.cpp` the two headers of Linux it asks for, with the calls of Xevyron OS behind them. Of LLVM only the folders `include` and `src` of the three libraries are here, and those files of `libc` that `<charconv>` uses. The tests of LLVM are not included; they were run once for version 0.11, see `DEVELOPMENT_LOG.md`.

`config/mbedtls` are two files with the settings of Mbed TLS: a client for TLS 1.2 and 1.3, no server, nothing that is out of date. They have names of their own, because Mbed TLS would otherwise take its defaults. The list of authorities should be replaced for every version of Xevyron OS that comes out much later.

The rest of `config` are five small files that the build systems of the projects would generate: `pnglibconf.h` is the ready-made one of libpng, the three for libjpeg-turbo and `ftmodule.h` were written after the templates of the projects.

The pictures and fonts in `libpng/contrib`, `libjpeg-turbo/testimages` and `freetype/tests` are only for the tests and do not get into the system.

## The program for the Wi-Fi chip

The AX200 is a computer of its own and has no memory that keeps its program, so every system has to bring it along. Intel publishes it in binary form only; there is no source. It runs on the chip and not on the processor, and is passed on exactly as Intel has released it, with its licence next to it and in `/sys/licenses/iwlwifi.txt`. Taking it apart is not allowed. Intel's additional permission to use its patents names operating systems under an open source licence; Xevyron OS has no licence yet.

## The package Freedoom.xvapp

doomgeneric is under the GNU General Public License, version 2, so the program in this package is as a whole. Its source is this repository: `third_party/doomgeneric`, `ports/freedoom`, `user/lib`, `include`, `sdk` and `tools/packages.py`. The parts of the library of Xevyron OS that are linked into it may be used under the GPL 2 as part of this program. This does not concern Xevyron OS itself or other programs. The licence texts are in the package.

## The package Cinema.xvapp

The libraries of FFmpeg in it are under the GNU Lesser General Public License, version 2.1 or later. Nothing that would bring in the GPL is switched on or included. The complete source of the program is this repository: `third_party/ffmpeg`, `third_party/config/ffmpeg`, `ports/cinema`, `user/lib`, `include`, `sdk` and `tools/packages.py`. Whoever wants another version of FFmpeg in it replaces the first folder and builds the package again. The licence texts are in the package. FFmpeg is a trademark of Fabrice Bellard; the project has neither checked nor approved this port.

`third_party/ffmpeg` has the files that this configuration compiles and what they include, 1,319 of them. `config/ffmpeg` is what FFmpeg's `configure` and its small generators wrote; the only change afterwards is that the names of folders of the computer it ran on were taken out. The decoders for HEVC and for AV1 are switched off: for HEVC several groups of patent holders ask for fees, and AV1 needs one more library. Some of the other formats may be covered by patents in some countries, too.

## A new version

Unpack the archive elsewhere, replace the files that are here, compare the files in `config` with the new templates, update this table, and run `python tools/test.py lib_zlib lib_png lib_png_valid lib_png_expand lib_png_simple lib_png_simple2 lib_jpeg lib_freetype pictures tls_servers tls_programs tls_viewer -j 5` or, for the packages, `ports_open ports_lua ports_game ports_sound cinema_plays cinema_sound cinema_trouble -j 4`.
