# SPDX-License-Identifier: GPL-2.0
# NuggetLoader: ROM selector for PiStorm and Emu68. Needs a m68k GCC (Debian, Ubuntu: gcc-m68k-linux-gnu) and Python 3.
#
#   make                  $(OUT)/nugget.rom and the empty files nugget.log, nugget.sav and tryboot.txt
#   make dist             all of it in $(OUT)/NuggetLoader-$(VERSION).zip
#   make test             the SD card driver with a made-up card (needs qemu-user), NUGGET.CFG and the boot screen
#   make test-qemu EMU68=<Emu68.img, raspi64 build> DTB=<bcm2837-rpi-3-b.dtb>     card, DMA and ROM change
#   make test-fsuae KICKS="<Kickstart files>"                                     start and hand-over

OUT     ?= build
CROSS   ?= m68k-linux-gnu-
BAUD    ?= 115200
VERSION ?= $(shell git describe --always --dirty 2>/dev/null || echo unknown)
# only for test/fsuae/run.sh
DEFS    ?=

CFLAGS  = -m68040 -Os -ffreestanding -fno-pic -fno-builtin -nostdlib -fno-asynchronous-unwind-tables -fno-common \
          -Wall -Wextra --param=min-pagesize=0 -DNL_BAUD=$(BAUD) -DNL_VERSION='"$(VERSION)"' $(DEFS) -Isrc
SRCS    = start.S main.c romswap.c bootscreen.c tryboot.c config.c browse.c input.c lib.c serial.c screen.c hdmi.c console.c autoconfig.c fdt.c emu68.c sdhost.c fat.c sdlog.c mbox.c
OBJS    = $(patsubst %,$(OUT)/obj/%.o,$(SRCS)) $(OUT)/obj/font_8x8.c.o
LIBGCC := $(shell $(CROSS)gcc -m68040 -print-libgcc-file-name)

.DELETE_ON_ERROR:
.PHONY: all dist test test-qemu test-fsuae clean
all: $(OUT)/nugget.rom $(OUT)/nugget.log $(OUT)/tryboot.txt

$(OUT)/tryboot.txt: tools/mktryboot.py
	@mkdir -p $(OUT)
	python3 tools/mktryboot.py $@ $(OUT)/nugget.sav

$(OUT)/nugget.log: tools/mklogfile.py
	@mkdir -p $(OUT)
	python3 tools/mklogfile.py $@

$(OUT)/obj/font_8x8.c: tools/font_8x8.c tools/mkfont.py
	@mkdir -p $(@D)
	python3 tools/mkfont.py $< $@

$(OUT)/obj/font_8x8.c.o: $(OUT)/obj/font_8x8.c
	$(CROSS)gcc $(CFLAGS) -c -o $@ $<

$(OUT)/obj/%.c.o: src/%.c src/nl.h src/hw.h
	@mkdir -p $(@D)
	$(CROSS)gcc $(CFLAGS) -c -o $@ $<

$(OUT)/obj/%.S.o: src/%.S src/hw.h
	@mkdir -p $(@D)
	$(CROSS)gcc -m68040 -Isrc -c -o $@ $<

$(OUT)/nugget.elf: $(OBJS) rom.ld
	$(CROSS)ld -T rom.ld -Map $(OUT)/nugget.map -o $@ $(OBJS) $(LIBGCC)

$(OUT)/nugget.rom: $(OUT)/nugget.elf tools/mkrom.py
	$(CROSS)objcopy -O binary -j .text -j .data $< $(OUT)/nugget.bin
	@s=$$($(CROSS)nm -S $< | awk '/ rom_finish$$/ { print $$2 }'); [ -n "$$s" ] && [ $$((0x$$s)) -le 1024 ] || \
		{ echo "rom_finish is bigger than FINISH_SIZE"; exit 1; }
	python3 tools/mkrom.py $(OUT)/nugget.bin $@

dist: all
	python3 tools/mkdist.py $(OUT) $(VERSION)

test:
	@mkdir -p $(OUT)
	$(CC) -std=gnu17 -g -O1 -fno-builtin -Wall -Wextra -fsanitize=address,undefined -Isrc -o $(OUT)/config_test test/config_test.c src/config.c
	$(OUT)/config_test
	$(CC) -std=gnu17 -g -O1 -fno-builtin -Wall -Wextra -fsanitize=address,undefined -Isrc -o $(OUT)/bootscreen_test test/bootscreen_test.c src/bootscreen.c
	$(OUT)/bootscreen_test
	test/sdhost.sh

test-qemu:
	OUT=$(OUT)/test-qemu test/qemu/run.sh $(EMU68) $(DTB)

test-fsuae:
	OUT=$(OUT)/test-fsuae test/fsuae/run.sh $(KICKS)

clean:
	rm -rf $(OUT)
