# What the Unix version of MicroPython should be built with. These parts need something that our
# system doesn't have, or are for other kinds of computers.

PROG = micropython

# Python code that becomes part of the program. This needs another compiler, so asyncio is on
# the card instead.
FROZEN_MANIFEST =

MICROPY_PY_BTREE = 0
MICROPY_PY_FFI = 0
MICROPY_PY_SOCKET = 0
MICROPY_PY_SSL = 0
MICROPY_PY_TERMIOS = 0
MICROPY_PY_THREAD = 0
MICROPY_USE_READLINE = 0
MICROPY_VFS_FAT = 0
MICROPY_VFS_LFS1 = 0
MICROPY_VFS_LFS2 = 0

# Compressing the error messages. The compiler has to find each one in a list while it compiles,
# and TinyCC can't do that.
MICROPY_ROM_TEXT_COMPRESSION = 0
