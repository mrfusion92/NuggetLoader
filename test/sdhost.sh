#!/bin/sh
# SPDX-License-Identifier: GPL-2.0
# Test of the SD card reads with a made-up controller (sdhost_test.c); needs the m68k cross compiler and
# qemu-m68k (user mode).
#
# usage: test/sdhost.sh [-v]   -v shows the messages of NuggetLoader
set -eu
here=$(cd "$(dirname "$0")" && pwd)
CROSS=${CROSS:-m68k-linux-gnu-}
w=$(mktemp -d "${TMPDIR:-/tmp}/nugget-sdhost-XXXXXX")
trap 'rm -rf "$w"' EXIT
# -fno-builtin and lib.c: the ROM's own string functions
"${CROSS}gcc" -m68040 -O2 -static -fno-builtin -Wall -Wextra -DSDHOST_TEST -I"$here/../src" -o "$w/test" \
	"$here/sdhost_test.c" "$here/../src/fat.c" "$here/../src/lib.c" -Wl,--allow-multiple-definition
timeout 600 qemu-m68k -cpu m68040 "$w/test" "$@"
