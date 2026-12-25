#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""Send a key chord to the X display in $DISPLAY with the XTest extension
(ctypes, no extra packages). Keys are X keysym names, pressed in order and
released in reverse order.

usage: xkey.py F12 s        (FS-UAE: save a screenshot)
"""
import ctypes
import os
import sys
import time


def main():
    x11 = ctypes.CDLL("libX11.so.6")
    xtst = ctypes.CDLL("libXtst.so.6")
    x11.XOpenDisplay.restype = ctypes.c_void_p
    x11.XOpenDisplay.argtypes = [ctypes.c_char_p]
    x11.XStringToKeysym.restype = ctypes.c_ulong
    x11.XStringToKeysym.argtypes = [ctypes.c_char_p]
    x11.XKeysymToKeycode.restype = ctypes.c_ubyte
    x11.XKeysymToKeycode.argtypes = [ctypes.c_void_p, ctypes.c_ulong]
    x11.XFlush.argtypes = [ctypes.c_void_p]
    x11.XCloseDisplay.argtypes = [ctypes.c_void_p]
    xtst.XTestFakeKeyEvent.argtypes = [ctypes.c_void_p, ctypes.c_uint,
                                       ctypes.c_int, ctypes.c_ulong]

    dpy = x11.XOpenDisplay(os.environ["DISPLAY"].encode())
    if not dpy:
        sys.exit("xkey: cannot open display")
    codes = []
    for name in sys.argv[1:]:
        code = x11.XKeysymToKeycode(dpy, x11.XStringToKeysym(name.encode()))
        if not code:
            sys.exit(f"xkey: unknown key {name}")
        codes.append(code)
    for code in codes:
        xtst.XTestFakeKeyEvent(dpy, code, 1, 0)
        x11.XFlush(dpy)
        time.sleep(0.1)
    for code in reversed(codes):
        xtst.XTestFakeKeyEvent(dpy, code, 0, 0)
        x11.XFlush(dpy)
        time.sleep(0.1)
    x11.XCloseDisplay(dpy)


if __name__ == "__main__":
    main()
