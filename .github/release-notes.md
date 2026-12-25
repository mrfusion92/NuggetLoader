The first release. NuggetLoader is a boot menu for Amigas with a PiStorm and Emu68.

To install it, copy the contents of `card` to the SD card's boot partition, add your ROMs to `roms`, edit `nugget.cfg` and put `initramfs nugget.rom` in `config.txt`. The README has the details.

It has only been tested on an A500, and not yet with a graphics card (RTG) driver on HDMI. Starting a ROM without a Pi reboot depends on how Emu68 works internally, so a new Emu68 version may break it.

Amiga ROMs are not included.
