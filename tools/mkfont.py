#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""Turn the 8x8 VGA font of the Linux kernel (tools/font_8x8.c, an unchanged copy of
lib/fonts/font_8x8.c) into a plain C array.

usage: mkfont.py font_8x8.c <output.c>
"""
import re
import sys


def main():
    src, out = sys.argv[1], sys.argv[2]
    text = open(src, encoding="utf-8").read()
    start = text.index("fontdata_8x8")
    body = text[start:text.index("};", start)]
    # Drop comments (they hold the bit pictures and character names)
    body = re.sub(r"/\*.*?\*/", "", body, flags=re.S)
    values = [int(v, 16) for v in re.findall(r"0x[0-9a-fA-F]{2}\b", body)]
    if len(values) != 2048:
        sys.exit(f"mkfont: expected 2048 bytes, found {len(values)}")
    with open(out, "w", encoding="utf-8") as f:
        f.write("// SPDX-License-Identifier: GPL-2.0\n")
        f.write(f"/* Generated from {src} by mkfont.py: do not edit. */\n")
        f.write("#include <stdint.h>\n\n")
        f.write("const uint8_t font_8x8[256 * 8] = {\n")
        for i in range(0, 2048, 8):
            f.write("\t" + ", ".join(f"0x{v:02x}" for v in values[i:i + 8]) + ",\n")
        f.write("};\n")


if __name__ == "__main__":
    main()
