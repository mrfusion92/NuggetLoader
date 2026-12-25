#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""Empty NUGGET.LOG for the SD card: 2 slots of 64 KB (see src/sdlog.c)."""
import sys

SLOT = 64 * 1024
NAMES = ["start", "start by DMA"]

out = b""
for i, name in enumerate(NAMES):
    text = b"#NUGGETLOADER\n(slot %d, %s: not written yet)\n" % (i, name.encode())
    out += text + b" " * (SLOT - len(text) - 1) + b"\n"
with open(sys.argv[1], "wb") as f:
    f.write(out)
