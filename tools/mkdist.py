#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""The zip of a release: the files for the card in card/, README and licence beside it.

usage: mkdist.py BUILD_DIR VERSION
"""
import os, sys, zipfile

out, version = sys.argv[1:]
root = os.path.dirname(os.path.dirname(os.path.realpath(__file__)))
name = "NuggetLoader-" + version.removeprefix("v")
card = [(f"{out}/{f}", f) for f in ("nugget.rom", "nugget.log", "nugget.sav", "tryboot.txt")] + [(f"{root}/nugget.cfg", "nugget.cfg")]
with zipfile.ZipFile(f"{out}/{name}.zip", "w", zipfile.ZIP_DEFLATED) as z:
    for path, f in card:
        z.write(path, f"{name}/card/{f}")
    z.writestr(f"{name}/card/roms/", b"")
    for f in ("README.md", "LICENSE", "docs/logo.svg"):
        z.write(f"{root}/{f}", f"{name}/{f}")
print(f"{out}/{name}.zip")
