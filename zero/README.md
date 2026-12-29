# Raspberry Pi Zero W

A small Unix-like system: a shell, pipes, files in memory and on the SD card, and
programs written in ordinary C, each in memory of its own. They use musl, a C library made
for Linux, unchanged. It also has windows, in the style of 1992. The system uses the HDMI
screen, a USB keyboard and mouse, and the serial port.

- [STAGES.md](STAGES.md) explains how it was built, step by step, and what is missing.
- The code walkthrough shows how it works, one step at a time, with the source beside it:
  - [Part 1](https://ycw3.github.io/rpi-bare-metal-ai/zero/): the first version of the kernel
  - [Part 2](https://ycw3.github.io/rpi-bare-metal-ai/zero/system/): processes, files and a
    shell, up to stage 9
  - [Part 3](https://ycw3.github.io/rpi-bare-metal-ai/zero/musl/): the C library, signals and
    threads, stages 10 to 13
  - [Part 4](https://ycw3.github.io/rpi-bare-metal-ai/zero/windows/): the mouse and the
    windows, stages 14 to 20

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
sudo apt install make gcc qemu-system-arm gcc-arm-none-eabi gdb-multiarch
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

QEMU's SD card is `build/card.img`, which starts out with everything in `user/card/`.
It keeps its contents from one run to the next. Delete it to start over.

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

## Run on a real Zero W

1. Run `make sdcard`. The first time, this downloads the Pi's own firmware.
2. Copy everything in `build/sdcard/` to the top level of a FAT32 SD card.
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

## Layout

| Path | Contents |
|---|---|
| `arch/` | CPU-specific code: the entry point and ARM1176 helpers |
| `board/` | Drivers for this board: GPIO, UART, timer, LED, framebuffer, SD card, USB |
| `include/hal.h` | The interface between the drivers and everything else |
| `kernel/` | Everything else, including the text screen and font. It uses no board registers |
| `linker.ld` | Where the kernel's parts go in memory |
| `sdcard/config.txt` | Settings for the Pi's firmware |
| `user/` | Programs: each `.c` file becomes a command |
| `user/gui/` | The library for programs that have windows: drawing, buttons, menus, lists, text fields and dialogs |
| `user/win/` | The window server, which puts the windows of all programs on the screen |
| `user/files/`, `user/card/` | Files that are put into the kernel and on the card |
| `tools/` | Scripts and programs that the build uses |
| `third_party/` | FatFs, for the SD card's filesystem, and musl, the C library for programs |
| `docs/` | The code walkthrough: its four pages, what they share, and the script that builds them |
| `tests/` | The tests: `boot_test.py` and `gui_test.py` run the system in QEMU, the others run on your computer |

The drivers follow the
[BCM2835 peripherals datasheet](https://datasheets.raspberrypi.com/bcm2835/bcm2835-peripherals.pdf).

The fonts in `user/gui/fonts.c` are from the X Window System's 75 dpi fonts, by Adobe Systems
and Digital Equipment Corporation, under the license included in that file. The one in
`kernel/font.c` is [Spleen](https://github.com/fcambus/spleen) 8x16 by
Frederic Cambus, under the BSD 2-Clause license included in that file.
