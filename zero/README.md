# Raspberry Pi Zero W

What works so far: booting to C, `kprintf` and input over the serial port, the
microsecond timer, and a blinking activity LED.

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
| `make run` | Runs it in QEMU, with the serial port in your terminal (Ctrl-C quits) |
| `make test` | Boots it in QEMU and checks the output, and tests `kprintf` |
| `make debug` | Runs it in QEMU, paused; then use `make gdb` in a second terminal |
| `make sdcard` | Collects the files for a real Pi in `build/sdcard/` |

## Run on a real Zero W

1. Run `make sdcard`. The first time, this downloads the Pi's own firmware.
2. Copy everything in `build/sdcard/` to the top level of a FAT32 SD card.
3. Connect a **3.3 V** USB serial cable to the header:

   | Cable | Zero W |
   |---|---|
   | GND | Pin 6 |
   | RXD | Pin 8 (GPIO 14, the Pi's TX) |
   | TXD | Pin 10 (GPIO 15, the Pi's RX) |
   | 5V | Leave disconnected |

4. Open the serial port at 115200 baud. On a Mac, `ls /dev/cu.*` shows its name:

   ```bash
   screen /dev/cu.usbserial-0001 115200
   ```

5. Power on the Pi. The green LED should turn on and off every half second, and
   the boot message should appear.

The LED works without the serial cable. If it doesn't blink steadily, the kernel
isn't running; check the files on the card first.

## Layout

| Path | Contents |
|---|---|
| `arch/` | CPU-specific code: the entry point and ARM1176 helpers |
| `board/` | Drivers for this board: GPIO, UART, timer, LED |
| `include/hal.h` | The interface between the drivers and everything else |
| `kernel/` | Everything else. It uses no board registers |
| `linker.ld` | Where the kernel's parts go in memory |
| `sdcard/config.txt` | Settings for the Pi's firmware |
| `tests/` | The QEMU boot test and the `kprintf` test |

The drivers follow the
[BCM2835 peripherals datasheet](https://datasheets.raspberrypi.com/bcm2835/bcm2835-peripherals.pdf).
