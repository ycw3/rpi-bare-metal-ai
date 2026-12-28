# Raspberry Pi Zero W

What works so far: running programs in memory of their own, taking turns, on top of
a kernel that prints to the HDMI screen and the serial port. [STAGES.md](STAGES.md)
explains how it was built, step by step.

The [code walkthrough](https://ycw3.github.io/rpi-bare-metal-ai/zero/) shows how it all
fits together, step by step.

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
| `make` | Builds `build/kernel.img` |
| `make run` | Runs it in QEMU: the screen in a window, the serial port in your terminal (Ctrl-C quits) |
| `make test` | Boots it in QEMU, checks the serial output and screen, and tests `kprintf` |
| `make debug` | Runs it in QEMU, paused; then use `make gdb` in a second terminal |
| `make sdcard` | Collects the files for a real Pi in `build/sdcard/` |
| `make where ADDR=0x...` | Shows which source line an address from a crash report is |
| `make docs` | Rebuilds the code walkthrough |

Type in the terminal, not in the QEMU window: the window acts as a USB keyboard,
which the kernel can't read yet.

QEMU's SD card is `build/card.img`, which starts out with everything in `user/card/`.
It keeps its contents from one run to the next. Delete it to start over.

## Run on a real Zero W

1. Run `make sdcard`. The first time, this downloads the Pi's own firmware.
2. Copy everything in `build/sdcard/` to the top level of a FAT32 SD card.
3. Connect a display to the mini HDMI port.
4. To type to the Pi, connect a **3.3 V** USB serial cable to the header:

   | Cable | Zero W |
   |---|---|
   | GND | Pin 6 |
   | RXD | Pin 8 (GPIO 14, the Pi's TX) |
   | TXD | Pin 10 (GPIO 15, the Pi's RX) |
   | 5V | Leave disconnected |

   Then open the serial port at 115200 baud. On a Mac, `ls /dev/cu.*` shows its
   name:

   ```bash
   screen /dev/cu.usbserial-0001 115200
   ```

5. Power on the Pi. The green LED should turn on and off every half second, and
   the boot messages should appear on the display and the serial port.

The serial cable is optional. If the LED doesn't blink steadily, the kernel isn't
running; check the files on the card first. If it blinks but the display is blank,
the `screen` line on the serial port says whether the kernel got a display.

## Layout

| Path | Contents |
|---|---|
| `arch/` | CPU-specific code: the entry point and ARM1176 helpers |
| `board/` | Drivers for this board: GPIO, UART, timer, LED, framebuffer |
| `include/hal.h` | The interface between the drivers and everything else |
| `kernel/` | Everything else, including the text screen and font. It uses no board registers |
| `linker.ld` | Where the kernel's parts go in memory |
| `sdcard/config.txt` | Settings for the Pi's firmware |
| `user/` | Programs, and the files that are put into the kernel and on the card |
| `tools/` | Scripts and programs that the build uses |
| `third_party/` | The FatFs library |
| `docs/` | The code walkthrough and the script that builds it |
| `tests/` | The QEMU boot test and the `kprintf` test |

The drivers follow the
[BCM2835 peripherals datasheet](https://datasheets.raspberrypi.com/bcm2835/bcm2835-peripherals.pdf).

The font in `kernel/font.c` is [Spleen](https://github.com/fcambus/spleen) 8x16 by
Frederic Cambus, under the BSD 2-Clause license included in that file.
