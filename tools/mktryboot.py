#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""Empty TRYBOOT.TXT and NUGGET.SAV for the card: marker and fixed size (see src/tryboot.c)."""
import sys

TEXT = b"# NuggetLoader boot file\n# Not written yet.\n"
with open(sys.argv[1], "wb") as f:
    f.write(TEXT + b"\n" * (16384 - len(TEXT)))
SAVE = b"# NuggetLoader last choice\n"
with open(sys.argv[2], "wb") as f:
    f.write(SAVE + b"\n" * (512 - len(SAVE)))
