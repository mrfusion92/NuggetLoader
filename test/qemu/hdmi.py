#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""The picture on the HDMI output in QEMU, read back as text (test/qemu/main.c, hdmi_test()).

usage: hdmi.py QMP_SOCKET SERIAL_LOG OUT_DIR WIDTH HEIGHT
"""
import json, os, re, socket, sys, time

sock, log, out, width, height = *sys.argv[1:4], *map(int, sys.argv[4:6])
here = os.path.dirname(os.path.realpath(__file__))
src = re.sub(r"/\*.*?\*/", "", open(here + "/../../tools/font_8x8.c", encoding="latin-1").read(), flags=re.S)
data = [int(x, 16) for x in re.findall(r"\b0x[0-9a-fA-F]{2}\b", src)][-2048:]
font = {}
for c in [*range(32, 127)]:
    font.setdefault(tuple(data[c * 8:c * 8 + 8]), chr(c))


def wait(text):
    end = time.time() + 20
    while time.time() < end:
        if os.path.exists(log) and text in open(log, "rb").read():
            return
        time.sleep(0.1)
    sys.exit(f"FAIL: HDMI: no {text} in the log")


def shot(name):
    s = socket.socket(socket.AF_UNIX)
    s.connect(sock)
    f = s.makefile("rw")
    f.readline()
    for cmd in ({"execute": "qmp_capabilities"}, {"execute": "screendump", "arguments": {"filename": name}}):
        f.write(json.dumps(cmd) + "\n")
        f.flush()
        while True:
            answer = json.loads(f.readline())
            if "error" in answer:
                sys.exit(f"FAIL: HDMI: {answer}")
            if "return" in answer:
                break
    s.close()
    d = open(name, "rb").read()
    m = re.match(rb"P6\s+(\d+)\s+(\d+)\s+255\s", d)
    if (int(m[1]), int(m[2])) != (width, height):
        sys.exit(f"FAIL: HDMI: the picture has {m[1]} x {m[2]}")
    d = d[m.end():]
    stride = (width * 3 + 3) & ~3  # QEMU leaves the padding of its rows in the file
    if len(d) != width * height * 3:
        d = b"".join(d[y * stride:y * stride + width * 3] for y in range(height))
    return d


wait(b"HDMI drawn")
time.sleep(0.5)
p = shot(os.path.abspath(out) + "/hdmi.ppm")
sx = width // 640
sy = min(height // 256, 2 * sx)
left, top = (width - 640 * sx) // 2 & ~1, (height - 256 * sy) // 2
pixel = lambda x, y: p[(y * width + x) * 3] > 90
rows = []
for r in range(32):
    text = ""
    for c in range(80):
        g = tuple(sum(pixel(left + (c * 8 + b) * sx + sx - 1, top + (r * 8 + l) * sy + sy - 1) << 7 - b for b in range(8))
                  for l in range(8))
        inverse = tuple(v ^ 255 for v in g)
        text += font.get(g) or ("_" if inverse == (0,) * 8 else font.get(inverse, "?"))
    rows.append(text.rstrip())
want = [f"Line {n}, before HDMI is there; the first ones scroll away" for n in range(10, 29)] + ["", ""]
want += ["    0123456789" + "_" * 54] + [""] * 8 + ["The last line scrolls", ""]
if rows != want:
    print("\n".join(rows))
    sys.exit("FAIL: HDMI: another text")
lit = sum(1 for i in range(0, len(p), 3) if p[i] > 90)
part = sum(1 for y in range(top, top + 256 * sy) for x in range(left, left + 640 * sx) if pixel(x, y))
if lit != part:
    sys.exit("FAIL: HDMI: something in the border")
wait(b"HDMI black")
time.sleep(0.3)
if any(shot(os.path.abspath(out) + "/hdmi-off.ppm")):
    sys.exit("FAIL: HDMI: not black at the end")
print(f"PASS: HDMI {width}x{height}")
