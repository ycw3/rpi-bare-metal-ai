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
KERNEL_OBJECTS := $(patsubst %,$(BUILD)/%.o,$(SOURCES))
OBJECTS        := $(KERNEL_OBJECTS) $(BUILD)/user/ramdisk.S.o

.PHONY: all run debug gdb test test-boot test-gui test-printf test-path disasm sdcard docs where clean help

all: $(IMG)

$(IMG): $(ELF)
	$(CROSS)objcopy -O binary $< $@

$(ELF): $(OBJECTS) linker.ld
	$(CROSS)gcc $(LDFLAGS) -o $@ $(OBJECTS) -lgcc

# Only for these files. Programs have a rule of their own further down, and if this one
# matched them too, old versions of make would use it, because it comes first.
$(KERNEL_OBJECTS): $(BUILD)/%.o: % Makefile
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
# A USB keyboard and mouse, which are what you use when the window with the screen is active.
# The Pi has only one port, so they are behind a hub.
QEMUUSB    := -device usb-hub,port=1 -device usb-kbd,port=1.1,usb_version=1 \
              -device usb-mouse,port=1.2,usb_version=1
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

test: test-printf test-path test-boot test-gui

test-boot: $(IMG) $(CARD)
	$(PYTHON) tests/boot_test.py $(BUILD) $(QEMU) $(QEMUFLAGS)

test-gui: $(IMG) $(CARD)
	$(PYTHON) tests/gui_test.py $(BUILD) $(QEMU) $(QEMUFLAGS)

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

USER_CPUFLAGS := -mcpu=arm1176jzf-s -marm -mfloat-abi=soft

# musl, the C library for programs. This compiles the original source code, which takes a
# while but has to be done only once. Emptying MAKEFLAGS lets it use several jobs even if
# this make doesn't.
MUSL         := $(BUILD)/musl
MUSL_SOURCE  := third_party/musl/musl-1.2.6.tar.gz
MUSL_LIBRARY := $(MUSL)/lib/libc.a

$(MUSL_LIBRARY): $(MUSL_SOURCE)
	@echo "Building the C library. The first time takes about a minute."
	@rm -rf $(BUILD)/musl-build $(MUSL)
	@mkdir -p $(BUILD)/musl-build
	@tar -xzf $< -C $(BUILD)/musl-build --strip-components 1
	@cd $(BUILD)/musl-build && CC=$(CROSS)gcc CROSS_COMPILE=$(CROSS) \
		CFLAGS="$(USER_CPUFLAGS)" ./configure --target=arm-linux-musleabi \
		--prefix=$(CURDIR)/$(MUSL) --disable-shared > configure.log 2>&1
	@MAKEFLAGS= $(MAKE) -C $(BUILD)/musl-build -j 8 install > $(BUILD)/musl-build/make.log 2>&1 \
		|| { tail $(BUILD)/musl-build/make.log; exit 1; }
	@touch $@

# Programs. Each .c file in user/ is one. Those that are too large for that have a
# directory with their name. They are separate from the kernel: all they share with it is
# the list of system calls.
LARGE_PROGRAMS := win

# The compiler is made for programs without an operating system, and comes with another C
# library. -nostdinc and -nostdlib make it forget that one, so the headers, the code around
# main() and the library itself all have to be named here. -lgcc is the compiler's own
# library, for things that the CPU has no instruction for. -iquote is for the few headers
# that programs share with the kernel. Others have the same names as the C library's.
#
# -ffunction-sections and --gc-sections: leave out functions that aren't used.
PROGRAMS    := $(patsubst user/%.c,$(BUILD)/user/%.elf,$(wildcard user/*.c)) \
               $(patsubst %,$(BUILD)/user/%.elf,$(LARGE_PROGRAMS))
USER_CFLAGS := $(USER_CPUFLAGS) -std=gnu11 -O2 -g -Wall -Wextra -ffunction-sections \
               -nostdinc -isystem $(MUSL)/include \
               -isystem $(shell $(CROSS)gcc -print-file-name=include) -iquote include \
               -iquote user -MMD -MP

# What the programs with windows have in common. The linker takes only what a program uses.
# The text screen's font is the kernel's.
GUI_LIBRARY := $(BUILD)/user/gui/libgui.a
GUI_OBJECTS := $(patsubst %,$(BUILD)/%.o,$(wildcard user/gui/*.c)) $(BUILD)/user/gui/font.c.o

$(GUI_LIBRARY): $(GUI_OBJECTS)
	@rm -f $@
	$(CROSS)ar rcs $@ $^

$(BUILD)/user/gui/font.c.o: kernel/font.c Makefile $(MUSL_LIBRARY)
	@mkdir -p $(dir $@)
	$(CROSS)gcc $(USER_CFLAGS) -c $< -o $@

define LINK_PROGRAM
$(CROSS)gcc $(USER_CFLAGS) -nostdlib -static -T user/program.ld \
	-Wl,--build-id=none -Wl,--gc-sections -Wl,-z,noexecstack \
	-o $(@:.elf=.debug.elf) $(MUSL)/lib/crt1.o $(MUSL)/lib/crti.o $(filter %.c.o,$^) $(GUI_LIBRARY) \
	-Wl,--start-group $(MUSL_LIBRARY) -lgcc -Wl,--end-group $(MUSL)/lib/crtn.o
$(CROSS)strip -o $@ $(@:.elf=.debug.elf)
endef

$(BUILD)/user/%.elf: $(BUILD)/user/%.c.o $(GUI_LIBRARY) user/program.ld
	$(LINK_PROGRAM)

define LARGE_PROGRAM
$(BUILD)/user/$(1).elf: $(patsubst %,$(BUILD)/%.o,$(wildcard user/$(1)/*.c)) \
                        $(GUI_LIBRARY) user/program.ld
	$$(LINK_PROGRAM)

-include $(patsubst %,$(BUILD)/%.d,$(wildcard user/$(1)/*.c))
endef
$(foreach program,$(LARGE_PROGRAMS),$(eval $(call LARGE_PROGRAM,$(program))))

$(BUILD)/user/%.c.o: user/%.c Makefile $(MUSL_LIBRARY)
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

-include $(OBJECTS:.o=.d) $(PROGRAMS:.elf=.c.d) $(GUI_OBJECTS:.o=.d)
