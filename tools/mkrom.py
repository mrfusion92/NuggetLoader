#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""Turn the linked NuggetLoader binary into a ROM file.

Layout of the last 24 bytes, as in Kickstart ROMs:
  size-24  checksum (sum of all longwords with end-around carry = 0xFFFFFFFF)
  size-20  ROM size
  size-16  words 0x0018..0x001F: autovector numbers (used by some 68000 boards)

The file has 2 MB: this image, two fillers, the image again. Emu68 then maps all places of a 2 MB ROM, which
src/romswap.c can fill.

usage: mkrom.py <input.bin> <output.rom>
"""
import struct
import sys


def checksum(data):
    s = 0
    for (v,) in struct.iter_unpack(">I", data):
        s += v
        if s > 0xFFFFFFFF:
            s = (s & 0xFFFFFFFF) + 1
    return s


def main():
    src, out = sys.argv[1], sys.argv[2]
    size = 512 * 1024
    data = bytearray(open(src, "rb").read())
    if len(data) > size - 24:
        sys.exit(f"mkrom: image is {len(data)} bytes, more than {size - 24}")
    data += b"\xff" * (size - 24 - len(data))
    data += struct.pack(">II", 0, size)
    data += b"".join(struct.pack(">H", v) for v in range(0x18, 0x20))
    data = data[:size]
    s = checksum(data)
    struct.pack_into(">I", data, size - 24, 0xFFFFFFFF - s)
    assert checksum(data) == 0xFFFFFFFF
    fill = b"NL2F" + b"\xff" * (size - 4)
    open(out, "wb").write(data + fill + fill + data)
    used = len(open(src, "rb").read())
    print(f"mkrom: {out}: 2 MB, {used} bytes used, "
          f"checksum {0xFFFFFFFF - s:08x}")


if __name__ == "__main__":
    main()
