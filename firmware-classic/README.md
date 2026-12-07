# Tiny Mac Classic

This is the Tiny Mac running real classic Mac OS: a Mac Plus emulator (umac with the Musashi 68000 core) on the ESP32-2432S028R, booting System 3.2 from flash, with touch as the mouse. It starts in Now Playing, a real Mac application that shows what's playing on your Mac, the album art, the weather and the time, and the Finder is one tap away. It's a separate firmware from `../firmware`, which is still the shipping Tiny Mac app, and you can flash either one onto the board.

It's a prototype. What works and what doesn't is in [Status](#status).

## What you need

- PlatformIO, and Docker if you want to build the guest apps (Retro68).
- A **Mac Plus ROM, revision 3**: 131,072 bytes, checksum `4D1F8172` (the first four bytes of the file), MD5 `8a41e0754ffd1bb00d8183875c55164c` for the dump we tested. Revision 2 (`4D1EEAE1`) also works, because every byte the patches touch is the same. Apple never released these ROMs, so you need to dump your own.
- A **System 3.2 boot floppy**: a raw 800K image that starts with `LK`. We tested the "System Tools" disk from the System 3.2 / Finder 5.3 set.

Neither file goes in this repo. Put them in `vendor/` (gitignored) or anywhere else and pass the paths.

## Building and flashing

```sh
cd firmware-classic
pio run -e classic512 -t upload              # the emulator
guest/build.sh                               # the Now Playing app (Docker)
tools/prepare_assets.py --env classic512 \
    --rom vendor/MacPlus.rom --disk vendor/System.dsk \
    --add "guest/build/NowPlaying/NowPlaying.bin=:System Folder:" \
    --remove ":System Folder:MiniFinder" --startup NowPlaying \
    --flash /dev/ttyUSB0
```

There are two builds. `classic512` (the default) is a stock 512×342 Mac Plus, scaled down to the panel with anti-aliasing. `classic` patches the ROM to a 320×240 Mac drawn 1:1: everything is sharp, but windows and dialogs made for a 512×342 screen hang off the edge (the Control Panel, for one). Use the same `--env` for both commands.

`prepare_assets.py` checks the ROM's size and checksum, patches it on your computer with umac's own `rom.c` (screen size, RAM size, the floppy driver), copies apps onto a copy of the disk, and writes both to their flash partitions with a header and a CRC-32. The board checks the CRCs before it boots and tells you on screen if something's missing or damaged. Flash the ROM only (`--disk none`) and the Mac boots to the floppy with the blinking question mark.

`--startup NowPlaying` makes Now Playing the startup application. The System Tools disk from archive.org already has a startup app set, MiniFinder, through the Finder's Set Startup, which is a small patch in the System file that launches a named app whenever the Finder would start. The tool renames that record, and Now Playing turns it back to the Finder once it's running, so Quit and the close box go to the Finder as usual. The app has to be in the System Folder for this, which is what the `=:System Folder:` part of `--add` does. `--remove` deletes MiniFinder from the copy.

To go back to the regular Tiny Mac app, `cd ../firmware && pio run -t upload`. The two use different partition tables, so the upload replaces the whole layout.

## How it fits on the board

| | |
|---|---|
| CPU | Musashi 68000 on core 1. Core 0 draws the screen, reads touch and runs the serial bridge |
| Guest RAM | 128 KB, in 256-byte pages spread over three heap blocks (see below) |
| Screen | `classic512`: anti-aliased to 320×240 (see below). `classic`: ROM patched to 320×240, drawn 1:1. Only rows that changed are sent to the panel |
| ROM | 128 KB, memory-mapped from the `macrom` partition |
| Disk | memory-mapped from the `macdisk` partition, read-only |
| Flash | app 1.94 MB at 0x10000, ROM at 0x200000 (192 KB), disk at 0x230000 (1.69 MB, room for a 1.44 MB image), config LittleFS at 0x3E0000 (64 KB) |

### RAM

The ESP32 here has no PSRAM. With Wi-Fi off, the Arduino core leaves about 256 KB of 8-bit RAM free at boot, but in pieces: the biggest is 110,580 bytes and the next is 94,196. umac wants guest RAM as one block, so even 128 KB didn't fit. Guest RAM is now a table of 256-byte pages (`lib/umac/include/machw.h`) pointing into whatever blocks the board could get, and the framebuffer pages point into one contiguous buffer the display reads.

Measured on the board (320×240 build, Wi-Fi off, 16 KB kept free for everything else):

| Guest RAM | Fits? | Heap left |
|---|---|---|
| 128 KB | yes | 129 KB free, largest 94 KB |
| 192 KB | yes | 62 KB free |
| 208 KB | yes | 46 KB free |
| 256 KB | no: 226 KB is the ceiling | — |
| 512 KB | no | — |

512 KB can't work: the chip only has 328 KB of data RAM in total, and the rest of the 520 KB is instruction RAM that only allows 32-bit accesses. Starting Wi-Fi costs another 49.5 KB, so with Wi-Fi the ceiling drops to about 175 KB.

## The screen

The Mac Plus screen is 512×342 and the panel is 320×240. Each panel pixel is the exact share of black under it (a box filter at 1.6 source pixels across and 1.425 down), turned into a grey through a lookup table. Thin lines and 1-pixel text become grey instead of disappearing, which is what a plain nearest-neighbour shrink does to them (compare `fill` and `nearest` below). The curve is darkened (gamma 1.5) so text that only half-covers a pixel still reads; a gamma-correct average (0.45) looked washed out.

Views, switchable over serial with `{"type":"_view","mode":"fill"}` (and optional `gamma`, `contrast`):

| View | What it does |
|---|---|
| `fill` (default) | 0.625 across, 0.702 down, the whole panel. Text gets 12% more rows than `fit`; round things look a little tall |
| `fit` | 0.625 both ways, 320×214 with black bands top and bottom |
| `nearest` | the same shrink without filtering, for comparison |
| `pan` | 1:1, a 320×240 window that scrolls when you drag at an edge |

Touch goes through the same transform, so a tap lands on the Mac pixel under your finger.

## Touch

- Tap: the cursor jumps to your finger and clicks.
- Double-tap: a second tap within half a second and 12 pixels of the first lands exactly on the first, so the Mac sees a double-click even though the resistive panel never reports the same point twice.
- Press and move more than 6 pixels: a drag, with the button held.
- To calibrate, hold a finger on the screen (or hold BOOT) while the board starts, or choose Calibrate Touch… from Now Playing's Touch menu: press and hold each of five crosses. The fit is saved in NVS and both firmwares use it. The default is Anthony's calibration of his board (3.7 px average error).
- A 10 px border around the panel is stretched to reach the screen edge, so the menu bar and scroll bars are easy to hit.
- A finger keeps moving for about 100 ms after it lands, so the button waits for it to settle and clicks at the middle of where it settled. That's what keeps quick taps from turning into tiny drags.
- The Touch menu also has Trackpad Mode (slide to move the pointer, tap to click) and Pointer Above Finger.

The cursor is absolute: the firmware writes the Mac's low-memory mouse globals (`MTemp`, `RawMouse`, then `CrsrNew`), the same thing Mini vMac does, and the button goes through umac's VIA emulation.

## Talking to the real Mac

The board speaks the same JSON lines as the Tiny Mac app (`../docs/protocol.md`) over USB, so the Tiny Mac menu bar app and `tools/fake_mac.py demo` work unchanged. It keeps the latest track, weather and time, ignores album art, and sends `cmd` lines back for play/pause, next and previous.

68k programs reach it through a mailbox at `0xF00000`. Write the command to `+0` and any request bytes to `+2`, then write the request length to `+1`, which runs the command. Read the status (`0` = ok) at `+0`, the reply length at `+1`, and the reply at `+2`. Only byte accesses work. Strings are MacRoman Pascal strings.

| Command | Reply |
|---|---|
| `0x00` ping | the request byte |
| `0x01` info | `'T' 'M'`, version 1, host seen (0/1) |
| `0x50` now playing | seq, playing, position (word, seconds), duration (word), title, artist, album, art seq (0 = no art for this track) |
| `0x51` weather | seq, valid, day, WMO code, temp, high, low (signed words), place |
| `0x52` time | ok, seconds since 1904 (long, local time) |
| `0x53` album art | request: chunk number. Reply: art seq, size, row bytes, chunk count, then up to 240 bytes of a 1-bit BitMap |
| `0x60` calibrate touch | runs the 5-point calibration on the panel |
| `0x61` set touch | request: mode (0 direct, 1 trackpad), pointer offset in px |
| `0x62` get touch | mode, pointer offset |
| `0x58` send command | request byte 1 = play/pause, 2 = next, 3 = previous |

The board decodes album art itself: the host's JPEG goes through the ESP32 ROM's TJpgDec, is box-filtered to 128×128 (80×80 on the 320×240 build) and dithered to 1 bit with Atkinson's error diffusion, the way classic Mac art looked. That takes 32 ms, and only the 2 KB result is kept. `{"type":"_dither","mode":"floyd"}` switches to Floyd-Steinberg for comparison.

`guest/NowPlaying` is a Retro68 app that uses all this: art, title, artist and album, a progress bar, the three buttons, the weather and a clock, and it sets the Mac's clock from the real Mac. It only redraws what changed, so nothing flickers. `guest/NowPlaying/mailbox.h` is the guest side of the mailbox.

## Debugging over serial

`tools/classic_ctl.py` drives the board from your computer. Opening the port resets the board, so each run is one boot.

```sh
tools/classic_ctl.py --port /dev/ttyUSB0 --log run.log script steps.txt
```

A script can `tap`, `doubletap`, `drag`, `wait`, take a `shot` (the guest framebuffer as a PNG, rendered the way the panel shows it), `shotall` (one frame in every view), print `stats`, `feed` fake now-playing, art and weather data, set `playing on|off`, or `send` any JSON line. The board also prints `[mac] app "Finder"` whenever the running application changes, and a `[stats]` line every 10 seconds with guest speed, panel frame rate and free heap.

## Status

See the report in the task log; this section gets filled in as the prototype is measured.

## Credits and licenses

- umac by Matt Evans (MIT), via Cydintosh's ESP32 fork by likeablob and rcarmo (MIT). The floppy driver in `disc.c` and `sonydrv.h` comes from Basilisk II (GPLv2), so this firmware as a whole is GPLv2. Details in `lib/umac/LICENSE.md`.
- Musashi 68000 core by Karl Stenerud (MIT).
- The touch read and panel setup are from `../firmware`, adapted from esp32-ai-monitor by Tobias Marks (MIT).
- No Apple ROM or system software is included.
