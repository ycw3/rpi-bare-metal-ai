# Raspberry Pi Zero W

A small Unix-like system: a shell, pipes, files in memory and on the SD card, and
programs written in ordinary C, each in memory of its own. They use musl, a C library made
for Linux, unchanged. It also has windows, in the style of 1992, and an editor, a C compiler, Lua
and MicroPython, so you can write programs on the Pi itself. The system uses the HDMI screen, a
USB keyboard and mouse, and the serial port.

- [STAGES.md](STAGES.md) explains how it was built, step by step, and what is missing.
- The code walkthrough shows how it works, one step at a time, with the source beside it:
  - [Part 1](https://ycw3.github.io/rpi-bare-metal-ai/zero/): the first version of the kernel
  - [Part 2](https://ycw3.github.io/rpi-bare-metal-ai/zero/system/): processes, files and a
    shell, up to stage 9
  - [Part 3](https://ycw3.github.io/rpi-bare-metal-ai/zero/musl/): the C library, signals and
    threads, stages 10 to 13
  - [Part 4](https://ycw3.github.io/rpi-bare-metal-ai/zero/windows/): the mouse and the
    windows, stages 14 to 20
  - [Part 5](https://ycw3.github.io/rpi-bare-metal-ai/zero/programming/): an editor, a C compiler,
    Lua and Python, stages 21 to 24

## Set up

On a Mac:

```bash
brew install qemu
```

```bash
brew install --cask gcc-arm-embedded
```

On Ubuntu or Debian:

```bash
sudo apt install make gcc patch bzip2 xz-utils python3 qemu-system-arm gcc-arm-none-eabi gdb-multiarch
```

## Build and run

Run these from this directory:

| Command | What it does |
|---|---|
| `make` | Builds `build/kernel.img`. The first time, this takes a minute longer, for the C library |
| `make run` | Runs it in QEMU: the screen in a window, the serial port in your terminal (Ctrl-C quits) |
| `make test` | Boots it in QEMU and tests everything from the screen to the windows |
| `make debug` | Runs it in QEMU, paused; then use `make gdb` in a second terminal |
| `make sdcard` | Collects the files for a real Pi in `build/sdcard/` |
| `make where ADDR=0x...` | Shows which source line an address from a crash report is |
| `make docs` | Rebuilds the code walkthrough |

You can type in the terminal, which is the serial port, or in the QEMU window, which is
a USB keyboard and mouse. Click in the window to give it the mouse. QEMU shows the keys that
give it back in the window's title.

QEMU's SD card is `build/card.img`, which starts out with everything in `user/card/`, the editor,
the C compiler, Lua and MicroPython. It keeps its contents from one run to the next, except that
`make` replaces the files that came from here when they have changed. Delete it to start over.

### Windows

Type `win`. The Program Manager opens, with icons for the other programs. When you close it,
the text screen comes back.

| Program | What it does |
|---|---|
| `progman` | The Program Manager. `user/files/progman.ini` says what it shows |
| `winfile` | The File Manager |
| `notepad` | Edits text files |
| `terminal` | A shell in a window |
| `doodle` | Draws with the mouse |

Alt+Tab switches between windows, Alt+F4 closes one, and Alt with an underlined letter opens a
menu. To resize a window, drag its border. The serial port keeps working as a text terminal
all the time.

### Programs written on the Pi

[Lua](https://www.lua.org/) and [MicroPython](https://micropython.org/), a small version of
Python, are easy to start with. `lua` or `micropython` alone lets you try things out, until you
press Ctrl-D. To run a script:

```bash
lua /sd/queens.lua
micropython /sd/words.py /sd/readme.txt
```

Both have a prompt for one line at a time. In MicroPython, the arrow keys bring back what you
typed before, and Tab completes names.

`import` finds modules in the directory of the program and in `/sd/lib/micropython`. Python
programs get 1 MB of memory. For more, use `micropython -X heapsize=16M`.

The C compiler is [TinyCC](https://bellard.org/tcc/). It's on the SD card, with the C library
and its headers. To compile a program and then run it:

```bash
cd /sd
tcc -o primes primes.c
./primes 100
```

`tcc -run primes.c 100` does both at once. If you put a program in `/sd/bin`, its name becomes a
command. What is only in memory, such as everything in `/tmp`, is gone when you turn off the Pi.

### Editing files

`vi` is an editor for the terminal, with colors for C, Lua and Python. There is also Notepad, if
you use the windows.

```bash
vi /sd/primes.c
```

In `vi`, most keys are commands. To type text, press `i` first, and Escape when you are done:

| Keys | What they do |
|---|---|
| `i`, `o` | Type text here, or in a new line below. Escape ends that |
| Arrow keys, `0`, `$`, `w`, `G`, `gg` | Go to the start or end of the line, the next word, the end or start of the file |
| `x`, `dd`, `yy`, `p` | Delete a character or a line, copy a line, and paste below |
| `u`, `.` | Undo, and repeat the last change |
| `/text`, `n` | Search, and find the next one |
| `:%s/old/new/g` | Replace everywhere |
| `:w`, `:q`, `:wq`, `:q!` | Save, leave, both, or leave without saving |
| `:!tcc -run %` | Run the file. `%` is its name. For the others, `:!lua %` or `:!micropython %` |

The settings are in `/sd/.exrc`: new lines are indented like the one before, and the Tab key adds
spaces, up to a multiple of 4. For Makefiles, which need real tabs, use `:set noexpandtab`.

### Compiling more on the Pi

The library for programs with windows isn't on the card, so those still have to be compiled on
your computer.

For something larger, compile Lua itself. This makes another copy of it in the same directory:

```bash
cd /sd/lua
tcc @compile.txt
./lua
```

The same works in `/sd/micropython`, which makes `./micropython`, and in `/sd/vi`.

`@compile.txt` means "the rest of the command is in this file". It has the options and the names
of all source files, which would be too long for a line in the shell. `make` writes these files
when it collects what goes on the card, so you'll find them in directories such as
`build/card/lua/`, but not in this repository. To see one on the Pi, type
`cat compile.txt`.

## Run on a real Zero W

1. Run `make sdcard`. The first time, this downloads the Pi's own firmware.
2. Copy everything in `build/sdcard/`, with its directories, to the top level of a FAT32 SD
   card.
3. Connect a display to the mini HDMI port.
4. Connect a USB keyboard to the micro-USB port marked **USB**, the one closer to the
   middle of the board. This takes an adapter from micro-USB to a normal USB socket, often
   called an "OTG" adapter. The other port, marked **PWR IN**, is for power. To use a mouse
   too, connect both to a USB hub.
5. Power on the Pi. The green LED should turn on and off every half second, and the boot
   messages and a prompt should appear. Type `help` for a list of commands.

Programs can change what is on the card, so use one with nothing important on it.

### If something doesn't work

| What you see | What it means |
|---|---|
| The LED doesn't blink steadily | The kernel isn't running. Check the files on the card |
| The LED blinks fast | The kernel crashed. The screen says why |
| `usb     nothing is plugged in` | Check the adapter, and that it's the right port. You can plug the keyboard in while the Pi is on |
| `usb     ... is not a keyboard or mouse` | It found something else, or one that doesn't support the simple "boot" protocol |
| `usb     ... failed: ...` | Something is there, but the driver couldn't talk to it. The number says what the controller reported |

Bluetooth keyboards and mice don't work. Wireless ones with a USB receiver should.

### The serial port

This is optional, but it lets you copy what the Pi prints. Connect a **3.3 V** USB serial
cable to the header:

| Cable | Zero W |
|---|---|
| GND | Pin 6 |
| RXD | Pin 8 (GPIO 14, the Pi's TX) |
| TXD | Pin 10 (GPIO 15, the Pi's RX) |
| 5V | Leave disconnected |

Then open it at 115200 baud. On a Mac, `ls /dev/cu.*` shows its name:

```bash
screen /dev/cu.usbserial-0001 115200
```

The Pi can't know how large the window on your computer is. For programs that use all of it, such
as `vi`, it assumes the size of its own screen. If that looks wrong, type `resize`, which asks your
terminal for its size. This also helps in `make run`, whose screen has 160 columns and 45 rows.
`resize 0 0` goes back to the Pi's screen.

## Layout

| Path | Contents |
|---|---|
| `arch/` | CPU-specific code: the entry point, the MMU, the floating-point unit and other ARM1176 helpers |
| `board/` | Drivers for this board: GPIO, UART, timer, LED, framebuffer, SD card, USB, random numbers |
| `include/hal.h` | The interface between the drivers and everything else |
| `kernel/` | Everything else, including the text screen and font. It uses no board registers |
| `linker.ld` | Where the kernel's parts go in memory |
| `sdcard/config.txt` | Settings for the Pi's firmware |
| `user/` | Programs: each `.c` file becomes a command |
| `user/gui/` | The library for programs that have windows: drawing, buttons, menus, lists, text fields and dialogs |
| `user/win/` | The window server, which puts the windows of all programs on the screen |
| `user/files/`, `user/card/` | Files that are put into the kernel and on the card |
| `tools/` | Scripts and programs that the build uses |
| `third_party/` | FatFs, for the SD card's filesystem, musl, the C library for programs, and TinyCC, Lua, MicroPython and `vi`, which run on the Pi |
| `docs/` | The code walkthrough: its five pages, what they share, and the script that builds them |
| `tests/` | The tests: `boot_test.py` and `gui_test.py` run the system in QEMU, the others run on your computer |

The drivers follow the
[BCM2835 peripherals datasheet](https://datasheets.raspberrypi.com/bcm2835/bcm2835-peripherals.pdf).

The fonts in `user/gui/fonts.c` are from the X Window System's 75 dpi fonts, by Adobe Systems
and Digital Equipment Corporation, under the license included in that file. The one in
`kernel/font.c` is [Spleen](https://github.com/fcambus/spleen) 8x16 by
Frederic Cambus, under the BSD 2-Clause license included in that file.
