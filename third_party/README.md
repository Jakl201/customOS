# Software of other projects

The files here are exactly those of the released archives. What Xevyron OS does not need was left out (build systems, assembly, other platforms); nothing was changed. What had to be set for Xevyron OS is in `config`, and `tools/libraries.py` says how they are compiled.

| Project | Version | Archive | SHA-256 | Licence |
|---|---|---|---|---|
| [zlib](https://zlib.net) | 1.4 | `zlib-1.4.tar.xz` | `4f11c512053d7bab8d9e9b89bde3575add3e4c50a383b42ef6cb837035fc5a7c` | [zlib](zlib/LICENSE) |
| [libpng](http://www.libpng.org/pub/png/libpng.html) | 1.6.59 | `libpng-1.6.59.tar.xz` | `d80dd2a38a37f803cb9b6ac7b14bd6e74ddc3b654780a8380bdf93523fdb4389` | [PNG Reference Library License 2](libpng/LICENSE) |
| [libjpeg-turbo](https://libjpeg-turbo.org) | 3.2.2 | `libjpeg-turbo-3.2.2.tar.gz` | `6d47c2b56790451c118a7a5d6a905c7a0f0ca51ba7adeaf5321f576d95ed385a` | [IJG](libjpeg-turbo/README.ijg) and [BSD](libjpeg-turbo/LICENSE.md) |
| [FreeType](https://freetype.org) | 2.15.0 | `freetype-2.15.0.tar.xz` | `93cd47eb719c325107f2d3cf087d06299e944c3b48a40b55537302304dea1dd5` | [FreeType License](freetype/docs/FTL.TXT) |

FreeType offers a choice between two licences; Xevyron OS uses the FreeType License. The checksums of the first three were compared with those the projects publish. For FreeType the archives of two official servers were the same; its signature was not checked.

`config` holds five small files that the build systems of the projects would generate: `pnglibconf.h` is the ready-made one of libpng, the three for libjpeg-turbo and `ftmodule.h` were written after the templates of the projects.

The pictures and fonts in `libpng/contrib`, `libjpeg-turbo/testimages` and `freetype/tests` are only for the tests and do not get into the system.

## A new version

Unpack the archive elsewhere, replace the files that are here, compare the files in `config` with the new templates, update this table, and run `python tools/test.py lib_zlib lib_png lib_png_valid lib_png_expand lib_png_simple lib_png_simple2 lib_jpeg lib_freetype pictures -j 6`.
