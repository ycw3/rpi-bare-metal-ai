# Bare-metal kernel for the Raspberry Pi Zero W. Run "make help" for targets.
# Kept compatible with GNU Make 3.81, the version macOS ships.

CROSS  ?= arm-none-eabi-
QEMU   ?= qemu-system-arm
PYTHON ?= python3
HOSTCC ?= cc
GDB    ?= $(shell command -v $(CROSS)gdb 2>/dev/null || echo gdb-multiarch)

BUILD := build
ELF   := $(BUILD)/kernel.elf
IMG   := $(BUILD)/kernel.img

# -mno-unaligned-access: with the MMU off, unaligned accesses fault on the real
#   CPU. QEMU allows them, so tests would not catch it.
# -mfloat-abi=soft: the floating-point unit is off until something enables it.
# -fno-strict-aliasing: lets the kernel look at the same memory as different types,
#   which it does all the time.
# -fno-tree-loop-distribute-patterns: stops GCC from turning the loop inside
#   memset() into a call to memset().
CPUFLAGS := -mcpu=arm1176jzf-s -marm -mfloat-abi=soft -mno-unaligned-access
# The assembler files are run through the C preprocessor too, so they can share
# headers with the C code.
CFLAGS   := $(CPUFLAGS) -std=gnu11 -O2 -g -Wall -Wextra -ffreestanding \
            -fno-strict-aliasing -fno-tree-loop-distribute-patterns -I. -Iinclude -MMD -MP
LDFLAGS  := $(CPUFLAGS) -nostdlib -static -T linker.ld -Wl,--build-id=none

SOURCES := $(wildcard arch/*.S arch/*.c board/*.c kernel/*.c) \
           third_party/fatfs/ff.c third_party/fatfs/ffunicode.c
OBJECTS := $(patsubst %,$(BUILD)/%.o,$(SOURCES)) $(BUILD)/user/ramdisk.S.o

.PHONY: all run debug gdb test test-boot test-printf test-path disasm sdcard docs where clean help

all: $(IMG)

$(IMG): $(ELF)
	$(CROSS)objcopy -O binary $< $@

$(ELF): $(OBJECTS) linker.ld
	$(CROSS)gcc $(LDFLAGS) -o $@ $(OBJECTS) -lgcc

$(BUILD)/%.o: % Makefile
	@mkdir -p $(dir $@)
	$(CROSS)gcc $(CFLAGS) -c $< -o $@

# An SD card for QEMU, with everything in user/card on it. It keeps its contents from
# one run to the next. Delete it to start over.
CARD       := $(BUILD)/card.img
CARD_FILES := $(wildcard user/card/*)

$(BUILD)/make_card: tools/make_card.c $(wildcard third_party/fatfs/*)
	@mkdir -p $(BUILD)
	$(HOSTCC) -std=gnu11 -Wall -Wextra -DFF_USE_MKFS=1 -I. -o $@ \
		tools/make_card.c third_party/fatfs/ff.c third_party/fatfs/ffunicode.c

$(CARD): $(BUILD)/make_card $(CARD_FILES)
	$(BUILD)/make_card create $@ $(foreach f,$(CARD_FILES),$(notdir $(f))=$(f))

# Loads the image at 0x8000 and starts it there, as the Pi's firmware does. The
# usual "-kernel kernel.img" would treat it as Linux and load it at 0x10000.
QEMUFLAGS := -M raspi0 -device loader,file=$(IMG),addr=0x8000,cpu-num=0 \
             -monitor none -serial stdio
# A USB keyboard, which is what you type on when the window with the screen is active.
QEMUUSB    := -device usb-kbd,usb_version=1
# The size of the pretend HDMI display.
QEMUSCREEN := -global bcm2835-fb.xres=1280 -global bcm2835-fb.yres=720
QEMUCARD   := -drive file=$(CARD),if=sd,format=raw

run: $(IMG) $(CARD)
	@echo "Type here or in the QEMU window. Press Ctrl-C here to quit."
	$(QEMU) $(QEMUFLAGS) $(QEMUSCREEN) $(QEMUUSB) $(QEMUCARD)

debug: $(IMG) $(CARD)
	@echo "Paused at the first instruction. Run 'make gdb' in another terminal."
	$(QEMU) $(QEMUFLAGS) $(QEMUSCREEN) $(QEMUUSB) $(QEMUCARD) -s -S

gdb: $(ELF)
	$(GDB) $(ELF) -ex "target remote :1234"

test: test-printf test-path test-boot

test-boot: $(IMG) $(CARD)
	$(PYTHON) tests/boot_test.py $(BUILD) $(QEMU) $(QEMUFLAGS)

# Runs on this computer, not the Pi: compares our printf with the C library's.
test-printf:
	@mkdir -p $(BUILD)
	$(HOSTCC) -std=gnu11 -Wall -Wextra -Iinclude -o $(BUILD)/printf_test \
		tests/printf_test.c kernel/printf.c
	$(BUILD)/printf_test

test-path:
	@mkdir -p $(BUILD)
	$(HOSTCC) -std=gnu11 -Wall -Wextra -fno-builtin -Iinclude -o $(BUILD)/path_test \
		tests/path_test.c kernel/path.c
	$(BUILD)/path_test

disasm: $(ELF)
	$(CROSS)objdump -d -S $< > $(BUILD)/kernel.asm
	@echo "Wrote $(BUILD)/kernel.asm"

# Programs. Each .c file in user/ is one. They are separate from the kernel: all they
# share with it is the list of system calls. They use newlib, the C library that comes
# with the compiler.
#
# -ffunction-sections and --gc-sections: leave out functions that aren't used.
PROGRAMS       := $(patsubst user/%.c,$(BUILD)/user/%.elf,$(wildcard user/*.c))
USER_CFLAGS    := -mcpu=arm1176jzf-s -marm -mfloat-abi=soft -std=gnu11 -O2 -g \
                  -Wall -Wextra -ffunction-sections -Iinclude -Iuser/lib -MMD -MP
USER_LIBRARY   := $(patsubst %,$(BUILD)/user/%.o,$(wildcard user/lib/*.S user/lib/*.c))

$(BUILD)/user/%.elf: $(BUILD)/user/user/%.c.o $(USER_LIBRARY) user/program.ld
	$(CROSS)gcc $(USER_CFLAGS) -nostartfiles -static -T user/program.ld \
		-Wl,--build-id=none -Wl,--gc-sections -o $(@:.elf=.debug.elf) \
		$< $(USER_LIBRARY) -lm
	$(CROSS)strip -o $@ $(@:.elf=.debug.elf)

$(BUILD)/user/%.o: % Makefile
	@mkdir -p $(dir $@)
	$(CROSS)gcc $(USER_CFLAGS) -c $< -o $@

# The files that the kernel starts with: the programs in /bin, everything in
# user/files, and an empty /tmp.
RAMDISK_FILES := $(wildcard user/files/*)
RAMDISK_ITEMS := bin/ tmp/ $(foreach p,$(PROGRAMS),bin/$(basename $(notdir $(p)))=$(p)) \
                 $(foreach f,$(RAMDISK_FILES),$(notdir $(f))=$(f))

$(BUILD)/ramdisk.tar: $(PROGRAMS) $(RAMDISK_FILES) tools/make_tar.py Makefile
	$(PYTHON) tools/make_tar.py $@ $(RAMDISK_ITEMS)

$(BUILD)/user/ramdisk.S.o: user/ramdisk.S $(BUILD)/ramdisk.tar
	$(CROSS)gcc $(CFLAGS) -c $< -o $@

.SECONDARY:

# Turns an address from a crash report into a line of source code.
where: $(ELF)
	$(CROSS)addr2line -f -p -e $< $(ADDR)

# The Pi's own firmware, which loads kernel.img. It is closed source, so it is
# downloaded rather than committed.
FIRMWARE_TAG := 1.20260915
FIRMWARE_URL := https://raw.githubusercontent.com/raspberrypi/firmware/$(FIRMWARE_TAG)/boot
FIRMWARE     := $(addprefix $(BUILD)/firmware/,bootcode.bin start.elf fixup.dat)

$(BUILD)/firmware/%:
	@mkdir -p $(dir $@)
	curl -fL --retry 3 -o $@.part $(FIRMWARE_URL)/$*
	@mv $@.part $@

sdcard: $(IMG) $(FIRMWARE)
	@mkdir -p $(BUILD)/sdcard
	cp $(IMG) $(FIRMWARE) sdcard/config.txt $(CARD_FILES) $(BUILD)/sdcard/
	@echo "Copy everything in $(BUILD)/sdcard/ to a FAT32 SD card."

# The code walkthrough, served by GitHub Pages from ../docs.
docs:
	$(PYTHON) docs/build.py

clean:
	rm -rf $(BUILD)

help:
	@echo "make          build build/kernel.img"
	@echo "make run      run it in QEMU"
	@echo "make test     run all tests"
	@echo "make debug    run it in QEMU, paused, waiting for 'make gdb'"
	@echo "make disasm   write the annotated assembly to build/kernel.asm"
	@echo "make where ADDR=0x8000   show the source line for a crash address"
	@echo "make sdcard   collect the files for a real Pi in build/sdcard/"
	@echo "make docs     rebuild the code walkthrough in ../docs/zero/"
	@echo "make clean    delete build/"

-include $(OBJECTS:.o=.d) $(USER_LIBRARY:.o=.d) $(PROGRAMS:$(BUILD)/user/%.elf=$(BUILD)/user/user/%.c.d)
