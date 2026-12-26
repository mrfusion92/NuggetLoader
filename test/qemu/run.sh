#!/bin/sh
# SPDX-License-Identifier: GPL-2.0
# usage: OUT=DIR test/qemu/run.sh EMU68_IMG DTB      EMU68_IMG: Emu68 built for raspi64 without PiStorm, .img or .img.gz
# DTB: bcm2837-rpi-3-b.dtb of Linux. Needs qemu-system-aarch64, mkfs.fat and mtools.
set -eu
here=$(dirname "$(realpath "$0")")
[ $# = 2 ] || { sed -n 3,4p "$0"; exit 2; }
out=${OUT:-build/test-qemu}; src=$here/../../src; CROSS=${CROSS:-m68k-linux-gnu-}
mkdir -p "$out"
case $1 in *.gz) gunzip -c "$1" >"$out/Emu68.img" ;; *) cp "$1" "$out/Emu68.img" ;; esac
objs=
python3 "$here/../../tools/mkfont.py" "$here/../../tools/font_8x8.c" "$out/font_8x8.c"
for f in "$here/main.c" "$src"/romswap.c "$src"/tryboot.c "$src"/config.c "$src"/browse.c "$src"/sdlog.c "$src"/mbox.c "$src"/hdmi.c "$src"/screen.c "$out/font_8x8.c" "$src"/lib.c "$src"/fdt.c "$src"/emu68.c "$src"/sdhost.c "$src"/fat.c; do
	o=$out/$(basename "$f").o; objs="$objs $o"
	"${CROSS}gcc" -m68040 -O2 -ffreestanding -fno-pic -fno-builtin -nostdlib -fno-asynchronous-unwind-tables -Wall -Wextra \
		-I"$src" -c -o "$o" "$f"
done
"${CROSS}ld" -r -T "$here/probe.ld" -o "$out/test.elf" $objs
if "${CROSS}nm" -u "$out/test.elf" | grep .; then echo "undefined symbols"; exit 1; fi
python3 -I - "$out" <<'P'
import struct, sys
o = sys.argv[1] + "/"
def rom(size):
    d = bytearray((i * 7 + (i >> 8)) & 255 for i in range(size))
    struct.pack_into(">HHI", d, 0, 0x1111, 0x4ef9, 0xfc00d2)
    struct.pack_into(">6H", d, 0x400, 0x7002, 0x4e71, 0x4e71, 0x4e71, 0x4e71, 0x4e75)
    return d
r = rom(262144)
open(o + "NLTEST.ROM", "wb").write(r)
open(o + "SHORT.ROM", "wb").write(r[:-1])
s = bytearray(r); s[0::2], s[1::2] = r[1::2], r[0::2]
open(o + "SWAPPED.ROM", "wb").write(s)
open(o + "NOROM.ROM", "wb").write(bytes(524288))
b = bytearray((i * 5 + (i >> 9)) & 255 for i in range(2097152))
struct.pack_into(">HHI", b, 0, 0x1114, 0x4ef9, 0xf80400)		# as after a reset: from the first part
c = b"".join(b"\x23\xfc" + struct.pack("<I", x) + struct.pack(">I", 0xf2201000) for x in b"\nROMSTART\n")
b[0x180400:0x180400 + len(c) + 6] = c + bytes.fromhex("4e722700") + b"\x60\xfa"
open(o + "TWOMB.ROM", "wb").write(b)
P
rm -f "$out/sd.img"; mkfs.fat -F 32 -C "$out/sd.img" 65536 >/dev/null
truncate -s 2M "$out/BIG.ROM"
printf '# test\r\ntimeout 5\r\nrom Roms/kickstart-3.2-FOR-the-a500.rom   # 2 MB\r\nentry Linux\r\nboot NO/LINUX.TXT\r\n' >"$out/NUGGET.CFG"
printf 'kernel=Emu68\r\n#initramfs old\r\n initramfs nugget.rom\r\n[pi3]\r\narm_freq=1400\r\nramfsfile=x' >"$out/CONFIG.TXT"
python3 "$here/../../tools/mktryboot.py" "$out/TRYBOOT.TXT" "$out/NUGGET.SAV"
r=$out/tree; rm -rf "$r"; mkdir -p "$r/roms/sub folder"
cp "$out/BIG.ROM" "$r/roms/Kickstart-3.2-for-the-A500.rom"
cp "$out/NLTEST.ROM" "$r/roms/Kickstart 1.3 (A500)[!].rom"
cp "$out/NLTEST.ROM" "$r/roms/Kück.rom"
cp "$out/NLTEST.ROM" "$r/roms/sub folder/longnamed.rom"
cp "$out/NLTEST.ROM" "$r/roms/$(printf 'n%.0s' $(seq 100)).rom"
cp "$out/SHORT.ROM" "$r/roms/not a rom.rom"
cp "$out/NLTEST.ROM" "$r/roms/._kick.rom"
for i in $(seq 40); do : >"$r/roms/filler with a long name $i.txt"; done	# more than one cluster
cp "$out/NLTEST.ROM" "$r/roms/zlast.rom"
python3 "$here/../../tools/mklogfile.py" "$out/NUGGET.LOG"
mcopy -i "$out/sd.img" "$out/NUGGET.LOG" ::
LC_ALL=C.UTF-8 mcopy -s -i "$out/sd.img" "$r/roms" ::
rm "$out/BIG.ROM"
mcopy -i "$out/sd.img" "$out"/*.ROM "$out"/*.CFG "$out"/*.SAV "$out"/*.TXT ::
w=${HDMI_SIZE:-1920x1080}; h=${w#*x}; w=${w%x*}
q=$(mktemp -d); trap 'rm -rf "$q"' EXIT		# the path of a socket must be short
rm -f "$out/serial.log"
python3 -I "$here/hdmi.py" "$q/qmp" "$out/serial.log" "$out" "$w" "$h" & hdmi=$!
"$here/run-qemu.sh" "$out/serial.log" 16 qemu-system-aarch64 -M raspi3b -accel tcg,tb-size=64 -kernel "$out/Emu68.img" -dtb "$2" \
	-global bcm2835-fb.xres="$w" -global bcm2835-fb.yres="$h" -qmp unix:"$q/qmp",server=on,wait=off \
	-initrd "$out/test.elf" -drive if=sd,format=raw,file="$out/sd.img"
wait $hdmi || exit 1
grep -a -A30 "NuggetLoader ROM test" "$out/serial.log" || true
"$here/../check-log.sh" "$out/serial.log" "ROM test FAILED" "ROM test PASSED" "ROMSTART"
LC_ALL=C tr -cd '\n -~' <"$out/serial.log" | grep '^[0-9]*|' | sed 's/~[0-9]/~N/; s/n\{99\}/n/' >"$out/list.got" || true
cat >"$out/list.want" <<'L'
262144|roms/Kickstart 1.3 (A500)[!].rom|roms/KICKST~N.ROM
2097152|roms/Kickstart-3.2-for-the-A500.rom|roms/Kickstart-3.2-for-the-A500.rom
262144|roms/KCK.ROM|roms/KCK.ROM
262144|roms/nn.rom|roms/NNNNNN~N.ROM
262144|roms/sub folder/longnamed.rom|roms/SUBFOL~N/longnamed.rom
262144|roms/zlast.rom|roms/zlast.rom
L
diff "$out/list.want" "$out/list.got" || { echo "FAIL: folder roms"; exit 1; }
mcopy -n -o -i "$out/sd.img" ::TRYBOOT.TXT "$out/tryboot.got"
{ printf '# NuggetLoader boot file\n# Written at each start, do not edit.\n'
  printf 'kernel=Emu68\r\n#initramfs old\r\n[pi3]\r\narm_freq=1400\r\n\n[all]\ndtoverlay=swap_df0,with_df2\ninitramfs roms/Kickstart-3.2-for-the-A500.rom\n'; } >"$out/tryboot.want"
[ "$(wc -c <"$out/tryboot.got")" = 16384 ] && [ "$(cat "$out/tryboot.got")" = "$(cat "$out/tryboot.want")" ] ||
	{ echo "FAIL: TRYBOOT.TXT"; diff "$out/tryboot.want" "$out/tryboot.got"; exit 1; }
mcopy -n -o -i "$out/sd.img" ::NUGGET.LOG "$out/log.got"
python3 -I - "$out" <<'P'
import sys
new, old = (open(sys.argv[1] + "/" + f, "rb").read() for f in ("log.got", "NUGGET.LOG"))
text = b"#NUGGETLOADER\n" + b"B" * 10
if new != old[:65536] + text + b" " * (65535 - len(text)) + b"\n":
    sys.exit("FAIL: NUGGET.LOG")
P
if command -v fsck.fat >/dev/null; then fsck.fat -n "$out/sd.img" || exit 1; fi
echo "PASS: HDMI, ROM changed by DMA and TRYBOOT.TXT written in QEMU"
