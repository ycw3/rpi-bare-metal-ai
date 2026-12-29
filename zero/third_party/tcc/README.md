# TinyCC 0.9.27

By Fabrice Bellard and others, https://bellard.org/tcc/. The license is in `COPYING` inside
the archive (LGPL 2.1).

`tcc_0.9.27+git20200814.62c30a4a.orig.tar.bz2` is the original source code, unchanged, as of
August 14, 2020. That is a little newer than the official release 0.9.27, and the version that
Ubuntu has. It comes from http://archive.ubuntu.com/ubuntu/pool/universe/t/tcc/, and its
SHA-256 checksum, which is in Ubuntu's signed list of packages, is
`d63c113bcdd657f51c8ee197a0b0a24203603313e19a52b5f678d40ab7f5df35`.

The build unpacks it in `build/tcc/source/`, applies `changes.patch`, and compiles it with
`config.h`, which says where things are on the card. The changes are:

| File | Change | Why |
|---|---|---|
| `arm-link.c` | Programs start at `0x40000000` | That is where the memory of programs is, see `arch/mmu.h` |
| `arm-gen.c` | `cmp` instructions always have zeros where others have the register for the result | Anything else isn't a valid instruction. QEMU refuses to run it |
| `libtcc.c` | `-static` is the default | There are no shared libraries |
| `libtcc.c`, `tccgen.c` | `wchar_t` is unsigned, and there is a `__builtin_alloca` | musl's headers expect both |
| `tcc.c` | `-run` makes a temporary file in `/tmp` and starts that | The original runs the program inside of the compiler, with a C library that nobody has prepared. That needs a shared library to work |

The options `-b` and `-bt`, which look for mistakes while a program runs, are left out.
Assembly inside of C code doesn't work, because this version has no assembler for ARM. Neither
do complex numbers, `<complex.h>`, which TinyCC doesn't have at all.
