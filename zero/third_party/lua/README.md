# Lua 5.4.6

By Roberto Ierusalimschy, Waldemar Celes and Luiz Henrique de Figueiredo at PUC-Rio in Brazil,
https://www.lua.org/. The license is at the end of `src/lua.h` inside the archive (MIT).

`lua5.4_5.4.6.orig.tar.gz` is the original release, unchanged. It comes from
http://archive.ubuntu.com/ubuntu/pool/main/l/lua5.4/, and its SHA-256 checksum, which is in
Ubuntu's signed list of packages, is
`7d5ea1b9cb6aa0b59ca3dde1c6adcb57ef83a1ba8e5432c0ecd06bf439b3ad88`.

The build unpacks it in `build/lua/source/`. The only option is `LUA_USE_POSIX`, which lets Lua
use what it finds on most Unix-like systems, such as `popen()`. Everything except for the
compiler `luac` goes on the card twice: as a command, compiled by GCC, and as source code that
you can compile on the Pi.

Next to the source code on the card is `compile.txt`, which isn't part of Lua. The `Makefile`
makes it from `LUA_FLAGS` and `LUA_FILES`. It has everything that `tcc` needs to know, so that
the command is only `tcc @compile.txt`.
