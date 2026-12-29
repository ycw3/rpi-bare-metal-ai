# MicroPython 1.22.1

By Damien George and others, https://micropython.org/. The license is in `LICENSE` inside the
archive (MIT). A few of the files in `lib/` have other licenses, which `LICENSE` lists.

`micropython_1.22.1+ds.orig.tar.xz` is the source code as Debian and Ubuntu use it. They have
left out some of the libraries that come with the original release, for other kinds of
computers. It comes from http://archive.ubuntu.com/ubuntu/pool/universe/m/micropython/, and its
SHA-256 checksum, which is in Ubuntu's signed list of packages, is
`9010972e1b14159263667010d293a4291e8b5b1d0b220295af4b72909816afd8`.

The build unpacks it in `build/micropython/source/`, applies `changes.patch`, and uses
MicroPython's own version for Unix, with the configuration in `variant/`. The changes are:

| File | Change | Why |
|---|---|---|
| `ports/unix/input.c` | Shows the prompt before waiting for input | musl doesn't do that by itself |
| `ports/unix/main.c` | Functions can call each other more than 1000 levels deep | The original allows about 150, or 70 if TinyCC has compiled it |

What is missing, compared to MicroPython on Linux:

- `_thread`, `socket`, `ssl`, `btree`, `ffi`, `termios` and `machine`
- the arrow keys and Tab at the prompt, because our terminal has no settings for that
- `@micropython.native` and `@micropython.viper`

## The source code on the card

MicroPython's Makefile runs Python scripts that generate some of the headers, so not all of the
work can be done on the Pi. `tools/collect_micropython.py` copies those headers and the source
code that our configuration uses to the card. It also makes `compile.txt`, which has the
options for `tcc` and the names of the source files.
