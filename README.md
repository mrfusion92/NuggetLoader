<p align="center">
  <img src="docs/logo.svg" alt="A golden nugget on a ROM chip" width="160">
</p>

# NuggetLoader

NuggetLoader is a boot menu for Amigas with a PiStorm and [Emu68](https://github.com/michalsc/Emu68). When you switch on the Amiga it
lists the ROMs on your SD card and starts the one you pick. The menu is on the Amiga screen and on the Pi's HDMI output.

It has only been tested on an A500. You need your own ROM files, for example Kickstart or DiagROM.

## Files

These go in the root of the SD card's boot partition, next to `config.txt`:

| File | What it is |
|---|---|
| `nugget.rom` | The loader |
| `nugget.cfg` | The menu entries, the default and the timeout |
| `roms/` | Your ROMs, each 256 KB, 512 KB, 1 MB or 2 MB |
| `tryboot.txt` | Boot settings for entries that reboot the Pi |
| `nugget.log` | Log of the last start |
| `nugget.sav` | The last ROM you chose, for `default last` |

The last three have no content yet, but they must be on the card. NuggetLoader can't create files. It checks the size and the first line of
these three before writing, so an empty file you make yourself won't work.

`config.txt` is only read, never changed.

## Installation

1. Make a copy of `config.txt`, and of `tryboot.txt` if you have one.
2. Copy everything in the `card` folder of the release to the boot partition.
3. Put your ROMs in `roms` and edit `nugget.cfg`.
4. Change the `initramfs` line in `config.txt` to `initramfs nugget.rom`. Don't add a second file after a comma: Emu68 then loads no ROM at all.

To remove it, put your old `config.txt` and `tryboot.txt` back.

## Using the menu

Move with the cursor keys, a mouse or a joystick in port 2. Return, the left mouse button or fire starts the ROM. Keys 1 to 9 start an
entry directly. F10 lists every ROM in `roms`, including those without an entry in `nugget.cfg`, and Esc goes back.

F1 swaps DF0 with DF1, DF2 or DF3 for the ROM you start next; see "Swapping DF0" below.

F2 makes the Kickstart open its boot screen; see "Boot screen" below.

If you restart AmigaOS, the same ROM starts again. Ctrl-Amiga-Amiga and a power cycle return to the menu.

## nugget.cfg

```
timeout 5
default last

entry Kickstart 3.1
rom roms/kick31.rom

entry DiagROM
rom roms/diagrom.rom
```

| Line | Meaning |
|---|---|
| `timeout N` | Start the default after N seconds. With 0 there is no menu unless you hold fire or the mouse button |
| `default X` | The name, file or number of an entry, or `last` |
| `entry NAME` | Begin a new entry |
| `rom FILE` | The ROM to start |
| `option TEXT` | An extra `config.txt` line for this ROM |
| `bootmenu` | Open the boot screen of this Kickstart |
| `boot FILE` | Use this file instead of `config.txt`; replaces `rom` |

## How it works

Emu68 runs whatever file is on the `initramfs` line as the Amiga's ROM, so NuggetLoader starts where Kickstart normally would. It has two ways
to start the ROM you choose.

Most ROMs start directly. NuggetLoader reads the file into fast RAM, then has the Pi's DMA controller copy it over the ROM that Emu68 loaded
at power-on. It compares the result with the original and resets the Amiga. The Pi stays on, and Emu68 keeps the settings it already has.

Entries with `option` or `boot` need new settings, and those are only read when the Pi boots. For these, NuggetLoader writes `tryboot.txt`
and reboots the Pi. The Pi firmware uses that file for one boot and then goes back to `config.txt`. This takes longer. It is also what
happens when a direct start fails.

## Swapping DF0

Emu68 can swap DF0 with another drive, for example to boot from an external one. In the menu, F1 goes through the choices: no swap, DF1, DF2,
DF3. The menu starts with the swap that is active now, normally the one in your `config.txt`.

Emu68 reads this setting only when the Pi boots. If you choose another swap, NuggetLoader therefore starts the ROM through `tryboot.txt`, with
the swap changed in that copy. If you leave it as it is, the ROM starts directly as usual.

The swap stays when you restart AmigaOS. Ctrl-Amiga-Amiga and a power cycle go back to the one in `config.txt`. F1 has no effect on `boot`
entries, which have their own settings. It needs Emu68's file `overlays/swap_df0.dtbo` on the card.

To always swap for one ROM, add `option dtoverlay=swap_df0,with_df1` to its entry. It replaces a swap in `config.txt`; a change with F1
replaces both.

## Boot screen

Kickstart 2.04 and later have a boot screen, "Boot Menu" or "Early Startup Control", that opens when you hold both mouse buttons at the
start. With F2 in the menu it opens without them. To open it always for one ROM, add the line `bootmenu` to its entry; F2 then turns it off.

NuggetLoader changes the Kickstart in memory for this, not the file. The screen therefore opens again when you restart AmigaOS, until
Ctrl-Amiga-Amiga or a power cycle. It was tried in an emulator with Kickstart 2.04 (37.175), 3.0 (39.106), 3.1 (40.68) and 47.115, and
with a CaffeineOS ROM (boot menu 44.9). A ROM without
the screen, or with one that NuggetLoader doesn't find, starts as usual, and `nugget.log` says so.

It doesn't work for entries that restart the Pi, because Emu68 then loads the ROM itself. The menu hides the F2 line for those, also while
F1 has chosen another swap.

## Settings for one ROM

```
entry Kickstart 1.3 without Zorro III
rom roms/kick13.rom
option dtoverlay=emu68,z3_disable
```

This ROM gets a copy of your `config.txt` with the `option` line added at the end. If the two disagree, the firmware and Emu68 decide. The
following comes from the Pi documentation and the Emu68 source, and not every case has been tried.

For a plain setting such as `arm_freq=1400`, the last line normally wins, so the `option` does.

Two `dtoverlay` lines are both applied. An `option` therefore can't undo `z3_disable` if `config.txt` already has it, and `pal` together with
`ntsc` is a bad idea. Loading the same overlay twice also resets the values you leave out. With `dtoverlay=emu68,ICNT=512` in `config.txt`, the
line above would lose the `ICNT` setting, so repeat it: `option dtoverlay=emu68,ICNT=512,z3_disable`.

Don't put `initramfs` in an `option`; NuggetLoader fills it in.

If a ROM needs a very different setup, copy `config.txt` to a new file, change it, set its `initramfs` line to the ROM, and point `boot` at it.
The file can be up to about 16 KB.

## If something goes wrong

If you see garbage or a black screen instead of the menu, check that `nugget.rom` is on the card and alone on the `initramfs` line.

When the menu stops with an error, the reason is on the screen. For anything else look in `nugget.log`. If HDMI stays blank, find the lines
that start with `HDMI:`.

## Building

On Debian or Ubuntu:

```
sudo apt install build-essential git python3 gcc-m68k-linux-gnu qemu-user
make
make test
```

The files for the card are then in `build`. `make dist` packs them into a zip. GitHub Actions builds and tests every push, and publishes a
release for each version tag.

`make test-qemu` and `make test-fsuae` test more in an emulator, but need Emu68 or your Kickstart files; the comments in the `Makefile` show how to
call them. `docs/A500-TEST.md` lists the checks to do on a real Amiga.

## Licence

GPL-2.0, see `LICENSE`. The font is from the Linux kernel.
