New since 0.1.0:

- F2 in the menu makes a Kickstart 2.04 or later open its boot screen ("Boot Menu" or "Early Startup Control") without the mouse buttons. The line `bootmenu` in `nugget.cfg` does the same for one ROM each time. It isn't available for entries that restart the Pi.
- F1 swaps DF0 with DF1, DF2 or DF3 for the ROM you start next.

F2 has only been tried in an emulator so far, with Kickstart 2.04, 3.0, 3.1 and 47.115 and a CaffeineOS ROM. The README describes both keys.

To update, replace `nugget.rom` on the SD card's boot partition and keep your own `nugget.cfg`. To install NuggetLoader for the first time, follow "Installation" in the README.

NuggetLoader has only been tested on an A500, and not yet with a graphics card (RTG) driver on HDMI. Starting a ROM without a Pi reboot depends on how Emu68 works internally, so a new Emu68 version may break it.

Amiga ROMs are not included.
