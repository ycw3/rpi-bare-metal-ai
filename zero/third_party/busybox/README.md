# vi from BusyBox 1.36.1

By Sterling Huxley and many others, https://busybox.net/. The license is in
`LICENSE` (GPL, version 2 only). It also applies to the files here that are ours, because they
become part of the same program.

BusyBox is one program with hundreds of small ones in it. We only want one of them, so this is
not all of BusyBox:

| File | What it is |
|---|---|
| `vi.c`, `read_key.c` | The original files `editors/vi.c` and `libbb/read_key.c`, unchanged |
| `changes.patch` | What the build changes in them. See below |
| `libbb.h`, `support.c` | Ours. The few functions and settings that `vi.c` needs from the rest of BusyBox |
| `highlight.h`, `highlight.c` | Ours. Colors for C, Lua and Python |
| `exrc` | The settings that `vi` starts with. It is `/sd/.exrc` on the card |

The original files come from `busybox_1.36.1.orig.tar.bz2` in
http://archive.ubuntu.com/ubuntu/pool/main/b/busybox/. Its SHA-256 checksum, which is in Ubuntu's
signed list of packages, is
`b8cc24c9574d809e7279c3be349795c5d5ceb6fdf19ca709f80cde50e47de314`.

The changes are:

| File | Change | Why |
|---|---|---|
| `vi.c` | Each character on the screen has a color, and `:set nosyntax` turns that off | The original has only one color |
| `read_key.c` | After the Escape key, only `[` can start a special key | If you typed fast after Escape, the original took that for a key that it doesn't know, and nothing happened |

What this `vi` doesn't have, compared to larger ones: regular expressions (it searches for exactly
what you type), selecting text with `v`, and showing two files at the same time.
