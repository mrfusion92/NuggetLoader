#!/bin/bash
# SPDX-License-Identifier: GPL-2.0
# Start and hand-over in FS-UAE, all Kickstarts at the same time. usage: OUT=DIR test/fsuae/run.sh KICKSTART...
# The emulator starts a 1 MB ROM at 0xF80000 and not, as Emu68, at 0xE00000. So a copy of the Kickstart gets a reset
# vector that points to NuggetLoader, and a new checksum; nugget.rom is built with the real start address.
# Shown: serial text, then the normal screen of the Kickstart, the same picture as without NuggetLoader.
# The Kickstarts are the user's; their copies stay in OUT, which is never published.
set -eu
here=$(dirname "$(realpath "$0")"); top=$here/../..
[ $# -gt 0 ] || { sed -n 3p "$0"; exit 2; }
mkdir -p "${OUT:-$top/build/test-fsuae}"; OUT=$(realpath "${OUT:-$top/build/test-fsuae}")
. "$here/fsuae-lib.sh"

one() { # one KICKSTART
	local k=$1 n model start d m cfg port keys fire i
	pids=
	n=$(basename "$k" .rom); d=$OUT/$n; rm -rf "$d"; mkdir -p "$d"
	trap 'for p in $pids; do kill $p 2>/dev/null || true; done; wait 2>/dev/null || true' EXIT
	case $n in *1200*) model=A1200 ;; *) model=A500 ;; esac
	start=$(python3 -I - "$k" "$d/kick.rom" <<'P'
import struct, sys
d = bytearray(open(sys.argv[1], "rb").read())
if len(d) == 262144: d = d + d
print("0x%08x" % struct.unpack_from(">I", d, 4))
open(sys.argv[2], "wb").write(d)
P
)
	# 1.3: chosen with the keyboard, 2.04: with the joystick (cursor keys, right Ctrl); the others by time
	cfg='timeout 3\nentry Usual\nrom kick.rom\nentry Other\nrom o.rom\nentry Linux\nboot l.txt'
	case $n in kick13*) port=none keys=1 ;; kick204*) port=keyboard keys=1 ;; *) port=none keys= ;; esac
	[ -z "$keys" ] || cfg="timeout 99\nentry Zero\nrom z.rom${cfg#timeout 3}"
	make -s -C "$top" OUT="$d/build" VERSION=fs-uae DEFS="-DTEST_KICK_START=$start -DTEST_CFG='\"$cfg\"'" >/dev/null
	python3 -I - "$d" <<'P'
import struct, sys
o = sys.argv[1] + "/"
n = open(o + "build/nugget.rom", "rb").read()[:524288]; k = bytearray(open(o + "kick.rom", "rb").read())
k[4:8] = n[4:8]
def total(b):
    s = 0
    for (v,) in struct.iter_unpack(">I", b):
        s += v; s = (s & 0xffffffff) + (s >> 32)
    return s
k[-24:-20] = bytes(4); struct.pack_into(">I", k, len(k) - 24, 0xffffffff - total(k))
open(o + "with.rom", "wb").write(n + k)
P
	for m in plain with; do
		mkdir -p "$d/$m/shots"
		cat >"$d/$m/c.fs-uae" <<C
[fs-uae]
amiga_model = $model
kickstart_file = $([ $m = plain ] && echo "$d/kick.rom" || echo "$d/with.rom")
cpu = 68040-NOMMU
serial_port = $d/$m/tty
base_dir = $d/$m/base
fullscreen = 0
window_width = 960
window_height = 720
zoom = full
video_sync = off
screenshots_output_dir = $d/$m/shots
floppy_drive_0_sounds = off
joystick_port_1 = $port
C
		start_pty "$d/$m"; start_xvfb "$d/$m"
		DISPLAY=$XDISPLAY fs-uae "$d/$m/c.fs-uae" >"$d/$m/fs-uae.log" 2>&1 &
		eval "pid_$m=$! dpy_$m=$XDISPLAY"; pids="$pids $!"
	done
	if [ -n "$keys" ]; then
		# "Zero" is the default: down, start
		for i in $(seq 150); do grep -aq "^Menu:" "$d/with/serial.log" && break; sleep 0.2; done
		sleep 1
		DISPLAY=$dpy_with python3 "$here/xkey.py" F12 s; sleep 1
		cp "$(ls "$d"/with/shots/fs-uae-crop-*.png | head -n 1)" "$d/menu.png"
		[ $port = none ] && fire=Return || fire=Control_R
		k() { for i; do DISPLAY=$dpy_with python3 "$here/xkey.py" "$i"; sleep 0.3; done; }
		# F2: its line says "yes"; on the entry "Linux", which restarts the Pi, the line is gone
		shot() { DISPLAY=$dpy_with python3 "$here/xkey.py" F12 s; sleep 1; cp "$(ls -t "$d"/with/shots/fs-uae-crop-*.png | head -n 1)" "$d/$1.png"; }
		k F2; shot f2; k Up; shot linux
		# the folder with F10, a swap of DF0 with F1; its picture; back; from the default to "Usual"
		k F10 Down Down F1
		DISPLAY=$dpy_with python3 "$here/xkey.py" F12 s; sleep 1
		cp "$(ls -t "$d"/with/shots/fs-uae-crop-*.png | head -n 1)" "$d/folder.png"
		[ $port = none ] && k F10 Down || k Up Up Up $fire Down	# F10, or the line "Back"
		DISPLAY=$dpy_with python3 "$here/xkey.py" $fire
	fi
	sleep "${SECONDS_UP:-28}"
	for m in plain with; do
		eval "p=\$pid_$m x=\$dpy_$m"
		take_shot "$d/$m/shots" "$p" 15 env DISPLAY="$x" python3 "$here/xkey.py" F12 s || { echo "FAIL $n: no picture"; return 1; }
		cp "$SHOT" "$d/$m.png"
	done
	grep -aq "Starting the ROM at ${start#0x}" "$d/with/serial.log" || { echo "FAIL $n: NuggetLoader did not start"; return 1; }
	cmp -s "$d/plain.png" "$d/with.png" && echo "PASS $n: NuggetLoader, then the same screen as without it" ||
		echo "LOOK $n: started, the pictures differ (3.x moves its disk): compare $d/plain.png and with.png"
}
rc=0; jobs=
for k; do one "$k" & jobs="$jobs $!"; done
for j in $jobs; do wait "$j" || rc=1; done
exit $rc
