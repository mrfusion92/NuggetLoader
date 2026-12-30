# Test of the menu on the Amiga

On the card only `TRYBOOT.TXT`, `NUGGET.LOG` and, with `default last`, `NUGGET.SAV` are written. Install as in `../README.md`, "Installation".

## Linux in the menu

Install NuggetLoader first, then run the installer of Chicken Linux (or its Update, when Linux is on the card already): it adds the entry to `NUGGET.CFG`.
`go-linux` in AmigaOS starts Linux directly while Linux was the last system started with a restart; otherwise it leads to the menu.

## Tests

| | Do | Expected |
|---|---|---|
| 1 | Switch on, press nothing | Menu, 5 seconds, then the default starts |
| 2 | Keyboard: cursor keys, Return, a digit | The bar moves, the countdown stops; the entry starts |
| 3 | Mouse: move, left button. Joystick in port 2: up, down, fire | The same |
| 4 | Start each ROM | It starts without a restart of the Pi |
| 5 | In AmigaOS restart by software | The same ROM again, without the menu |
| 6 | Ctrl-Amiga-Amiga | The menu |
| 7 | Start Linux; there `reboot`, then `go-amiga` | Linux again; the menu |
| 8 | F10: start a ROM from the folder `roms` | All your ROMs with their size; it starts |
| 9 | The same with a ROM whose name has a blank | It starts. If not, the firmware does not know short names: say so |
| 10 | An entry with a file that is not there | The reason under the menu, "Choose again" |
| 11 | Watch the HDMI output: menu, moving bar, countdown | The same text as on the Amiga screen, without delay, black when a ROM starts. Slow: send `nugget.log`, its lines `HDMI:` have the times |
| 12 | Start an AmigaOS with a graphics card driver (RTG) on HDMI | Its screen opens in the usual sizes. Compare with `initramfs` and the ROM itself |
| 13 | F1 several times | The line at the bottom goes through no swap, DF1, DF2, DF3; the countdown stops |
| 14 | F1 to DF1 with a second drive, a boot disk in it, start a Kickstart | The Pi restarts, the Kickstart boots from the external drive; after a restart by software too |
| 15 | Then Ctrl-Amiga-Amiga | The menu, with the swap of `config.txt` |
| 16 | `dtoverlay=swap_df0,with_df1` in `config.txt`, switch on | The menu says that DF0 and DF1 are swapped; a ROM starts without a restart of the Pi. F1 to "no swap": DF0 is the internal drive |
| 17 | F2, then start a Kickstart 2.04 or later | Its boot screen opens without the mouse buttons; after a restart by software too, not after Ctrl-Amiga-Amiga and a start without F2 |
| 18 | Move the bar to an entry with `option` or `boot`; press F1 on another one | The line for F2 disappears; it comes back with "no swap" |

## Start by DMA, without a restart of the Pi

NuggetLoader starts an Amiga ROM without a restart of the Pi. Linux and entries with `option` always need the restart.

| Shown | Meaning |
|---|---|
| "PASSED", then the ROM starts | It works. Restart AmigaOS by software too: the same ROM again |
| "PASSED", then red or black | The last step failed: switch off and on; an `option` line in its entry makes a ROM take the restart |
| "FAILED" or "not possible", then "Restarting the Pi" | The ROM starts with the restart; send the log |

Send `nugget.log`: its second half has the times. Switching off brings everything back.

## When something is wrong

| Shown | Meaning |
|---|---|
| Lines, garbage or a black screen, no text | Another file stands behind a comma in the `initramfs` line, or the firmware did not find `nugget.rom` |
| "Stopped" | The line above says why |
| The menu comes again after "Restarting the Pi" | The firmware does not read `tryboot.txt`: send `nugget.log` |
| Red background | Unexpected exception: photo |
| Menu on the Amiga screen, nothing on HDMI | `nugget.log` has a line `HDMI:` with the reason |

Go back: copy your old `config.txt` and `tryboot.txt` over the new ones.
