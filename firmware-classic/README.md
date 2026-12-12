# Tiny Mac Classic

This is the Tiny Mac running real classic Mac OS: a Mac Plus emulator (umac with the Musashi 68000 core) on the ESP32-2432S028R, booting System 3.2 from a microSD card, with touch as the mouse. It starts in Now Playing, a real Mac application that shows what's playing on your Mac, the album art, the weather and the time, and the Finder is one tap away. It's what the Tiny Mac runs now. The first firmware, `../firmware`, draws Now Playing itself with LVGL and has no Mac inside. Every release still builds both, and you can flash either one onto the board.

![Now Playing on the board: a dithered sunset cover, the track with a progress bar and three buttons, a Philadelphia weather window with today and a three-day forecast, the time in the menu bar and a Trash on the desktop.](../docs/screens/classic/now-playing.png)

It's still a 0.x project. What works and what doesn't is in [Status](#status).

## What you need

- PlatformIO, and Docker if you want to build the guest apps (Retro68).
- A **Mac Plus ROM, revision 3**: 131,072 bytes, checksum `4D1F8172` (the first four bytes of the file), MD5 `8a41e0754ffd1bb00d8183875c55164c` for the dump I tested. Revision 2 (`4D1EEAE1`) also works, because every byte the patches touch is the same. Apple never released these ROMs, so you need to dump your own.
- A **System 3.2 boot floppy**: a raw 800K image that starts with `LK`. I tested the "System Tools" disk from the System 3.2 / Finder 5.3 set.
- A **microSD card**, FAT32, for the System disk (and optionally settings and updates).

Neither file goes in this repo. Put them in `vendor/` (gitignored) or anywhere else and pass the paths.

## Building and flashing

```sh
cd firmware-classic
pio run -e classic512 -t upload              # the emulator
guest/build.sh                               # the Now Playing app (Docker)
tools/prepare_assets.py --env classic512 \
    --rom vendor/MacPlus.rom --disk vendor/System.dsk \
    --add "guest/build/NowPlaying/NowPlaying.bin=:System Folder:" \
    --remove ":System Folder:MiniFinder" --startup NowPlaying
cp vendor/MacPlus.rom /path/to/the/card/tinymac/macplus.rom
cp build/assets-classic512/tinymac.dsk /path/to/the/card/tinymac/system.dsk
```

Everything Apple-made comes from your microSD card, never from this repo: `/tinymac/macplus.rom` (checked, patched on the board and kept in its flash), `/tinymac/system.dsk` (the boot disk), and optionally `/tinymac/logo.png` or `logo.bmp`, `/tinymac.cfg` and `/update/`. The layout, the accepted ROM checksums and how to partition the card are in [`../docs/sd-card.md`](../docs/sd-card.md). The card is the Mac's floppy: with no ROM anywhere the screen shows a floppy with a blinking question mark (touch and hold for help), and with a ROM but no disk the Mac's own ROM shows it. Putting a card in starts the Mac, no restart needed. (`prepare_assets.py --flash` still writes a ROM straight to flash over USB, for development.)

There are two builds. `classic512` (the default) is a stock 512×342 Mac Plus, scaled down to the panel with anti-aliasing. `classic` patches the ROM to a 320×240 Mac drawn 1:1: everything is sharp, but windows and dialogs made for a 512×342 screen hang off the edge (the Control Panel, for one). Use the same `--env` for both commands.

`prepare_assets.py` checks the ROM's size and checksum, patches it on your computer with umac's own `rom.c` (screen size, RAM size, the floppy driver), writes it to the `macrom` partition with a header and a CRC-32 the board checks before it boots, and makes the disk image for the card with your apps on it.

`--startup NowPlaying` makes Now Playing the startup application. The System Tools disk from archive.org already has a startup app set, MiniFinder, through the Finder's Set Startup, which is a small patch in the System file that launches a named app whenever the Finder would start. The tool renames that record, and Now Playing turns it back to the Finder once it's running, so Quit and the close box go to the Finder as usual. The app has to be in the System Folder for this, which is what the `=:System Folder:` part of `--add` does. `--remove` deletes MiniFinder from the copy.

To switch to the first firmware, `cd ../firmware && pio run -t upload`. The two use different partition tables, so the upload replaces the whole layout. Coming back, flash the app and the ROM again.

## How it fits on the board

| | |
|---|---|
| CPU | Musashi 68000 on core 1. Core 0 draws the screen, reads touch and runs the serial bridge |
| Guest RAM | 128 KB by default, in 1 KB pages spread over whatever heap blocks the board can get (see below). Up to 2 MB with `ram`, paged to the card |
| Screen | `classic512`: anti-aliased to 320×240 (see below). `classic`: ROM patched to 320×240, drawn 1:1. Only rows that changed are sent to the panel |
| ROM | 128 KB, memory-mapped from the `macrom` partition |
| Disk | `/tinymac/system.dsk` on the microSD card, read and written a sector at a time, paced like a real floppy |
| Flash | two 1.875 MB app slots for updates (0x10000, 0x1F0000), ROM at 0x3D0000, settings LittleFS at 0x3F1000 (`../docs/partitions-ota.csv`) |

### RAM

The ESP32 here has no PSRAM. With Wi-Fi off, the Arduino core leaves about 256 KB of 8-bit RAM free at boot, but in pieces: the biggest is 110,580 bytes and the next is 94,196. umac wants guest RAM as one block, so even 128 KB didn't fit. Guest RAM is a table of 1 KB pages (`lib/umac/include/machw.h`) pointing into whatever blocks the board could get, and the framebuffer pages point into one contiguous buffer the display reads.

Measured on the board with all of the Mac's memory in the board's RAM (320×240 build, Wi-Fi off, 16 KB kept free for everything else):

| Guest RAM | Fits? | Heap left |
|---|---|---|
| 128 KB | yes | 129 KB free, largest 94 KB |
| 192 KB | yes | 62 KB free |
| 208 KB | yes | 46 KB free |
| 256 KB | no: 226 KB is the ceiling | |
| 512 KB | no | |

512 KB can't work: the chip only has 328 KB of data RAM in total, and the rest of the 520 KB is instruction RAM that only allows 32-bit accesses. Starting Wi-Fi costs another 49.5 KB, so with Wi-Fi the ceiling drops to about 175 KB.

A bigger Mac works by keeping its memory on the card instead, with only a cache of it in the board's RAM: `ram` and `ram_cache` in [Settings](#settings), and the details in [`../docs/sd-card.md`](../docs/sd-card.md) ("Paged guest RAM") and [`../docs/flash-and-ram.md`](../docs/flash-and-ram.md).

## The screen

The Mac Plus screen is 512×342 and the panel is 320×240. Each panel pixel is the exact share of black under it (a box filter at 1.6 source pixels across and 1.425 down), turned into a grey through a lookup table. Thin lines and 1-pixel text become grey instead of disappearing, which is what a plain nearest-neighbour shrink does to them (compare `fill` and `nearest` below). The curve is darkened (gamma 1.5) so text that only half-covers a pixel still reads. A gamma-correct average (0.45) looked washed out.

Views, switchable over serial with `{"type":"_view","mode":"fill"}` (and optional `gamma`, `contrast`):

| View | What it does |
|---|---|
| `fill` (default) | 0.625 across, 0.702 down, the whole panel. Text gets 12% more rows than `fit`, and round things look a little tall |
| `fit` | 0.625 both ways, 320×214 with black bands top and bottom |
| `nearest` | the same shrink without filtering, for comparison |
| `pan` | 1:1, a 320×240 window that scrolls when you drag at an edge |

Touch goes through the same transform, so a tap lands on the Mac pixel under your finger.

## Sound

The board's two-pin speaker header is driven by a small amp whose input is the ESP32's second DAC, on GPIO 26. The Mac's sound goes there the way a Mac Plus makes it: the hardware plays one byte of the sound buffer per scanline, 370 a frame at 60 frames a second, from 0x300 below the top of RAM (or the alternate buffer 0x5F00 below, when VIA PA3 is 0). VIA PA0-2 is the volume and PB7 turns sound off. So the startup beep, `SysBeep` and the Sound control panel all work without patching anything.

Once a frame, the emulator copies those 370 samples into a small queue, and a task on the other core plays them through I2S DMA into the DAC at 22,200 Hz, scaled by the Mac's volume (0-7) and the `volume` setting, under a ceiling set by `volume_max`: 1% of the DAC's range by default (v0.1.27), about 1.3 steps either side of the middle. Up to v0.1.23 the ceiling was 35%, near where the amp starts to clip, v0.1.24 had 10% and v0.1.25-0.1.26 had 2%. All of them were too loud for a board that restarts all day on a desk. At 1% the Mac's beeps at volume 7 are one or two steps either side, and at volume 3 one step.

The Mac's beeps are square waves around 600 Hz, and the speaker is loudest at 1.25-2.5 kHz, right where their 3rd, 5th and 7th harmonics land, so in v0.1.25 they came out shrill. Since v0.1.26 the player softens everything on the way: a 4th-order low-pass at 2.2 kHz (two float biquads) keeps the 3rd harmonic, which is most of what this speaker plays at all, and takes the 5th and up down 10-17 dB in simulation at the same loudness. Each sound also fades in and out over 8 ms, so it starts and ends at the middle level without a click. The result is rounded to the DAC, not noise-shaped: at 2 or 3 steps either side, shaped noise came out only 10-17 dB under the beep, which you'd hear as hiss. That coarse DAC is still the limit, and a resistor in the speaker lead (optional) is the real fix ([`../docs/hardware.md`](../docs/hardware.md#speaker)).

Two of the ROM's beeps are replaced by original sounds made for this speaker, in [`sounds/`](sounds/) with their generator: **Lantern** at power-on and **Nib** for SysBeep, the alert. The emulator counts `_SysBeep` traps (A9C8) while the trap still goes to the ROM, so a System that installs its own alert sounds (System 6) keeps them. The ROM's beep frames are dropped and the player plays the sound in their place, through the same low-pass. They play at the ceiling, scaled by `volume`. The Mac's own volume doesn't scale them, because at 2% of the DAC Nib at the Mac's volume 3 was barely a sound, but at the Mac's volume 0 the ROM makes no beep and nothing plays. They take 28 KB of flash. At the 1% default they're about as coarse as sound gets: Lantern is one step either side of the middle, on 19% of its samples, and Nib is one step on 5% of its samples, mostly its first 10 ms, so it's a soft tick more than a tock. `volume_max=0.02` doubles that, and the resistor makes it smooth.

Sound is centered just above 0 V, not on the middle of the DAC's range: just over the loudest swing `volume_max` allows, so 4 steps at the default 1% and 11 steps (0.14 V) at the 7% cap. The amp passes the DAC's DC level, so up to v0.1.28 the jump from 0 V to the middle (1.65 V) at the start of every sound thumped, and with the bigger speaker the one at power-on reset the board on a laptop's USB port, even when it was spread over 300 ms. Now the DAC rises from 0 V to that center once, over 300 ms along a raised cosine, before the Mac powers on, and stays there; between sounds I2S just repeats buffers of it. A 2nd-order high-pass at 400 Hz sits in front of the low-pass: the speaker plays almost nothing under 500 Hz, and low notes at a few DAC steps came out as ticking.

How loud it can go, measured with the medium speaker (a stress test on the RØDE stand mic and the laptop mic, 2026-12-12): the output stops growing at about ±10 DAC steps, 8% of the range. Full scale (±128) was only 0-2.5 dB louder than that from 400 Hz to 6 kHz, just more distorted. Raising `volume_max` also raises the DC center the sound sits on, and that lets the board's own noise into the speaker: at a center of 66 steps (`volume_max` 0.5) it clicks about 12 times a second, in step with the display's 30 frames per second, and it whines faintly at 1.5 kHz. So the rule for sounds is: master the files hot, with peaks near 0 dBFS so they use all 8 bits, and set loudness with `volume_max`, which scales them in float before the one rounding to the DAC. Quiet files at a high `volume_max` came out just as loud, with a noise floor 9-14 dB higher and a thump at every sound. The 7% cap sits just under where the amp runs out.

Getting the most out of 8 bits (2026-12-12, measured with audio-bench on the stand mic): at 7% a sound only spans about ±10 DAC steps, so the rounding error is a big share of it. Levels become DAC steps through a noise shaper at 44.4 kHz (each sample is sent twice, interpolated): its noise transfer function has a notch at 1.5 kHz, so the rounding noise lands under 800 Hz and over 3 kHz, where this speaker is deaf. Against plain rounding at 22.2 kHz it left 4-8 dB less noise in 1-2 kHz, with no more above 3 kHz; at 1% the old Lantern put 22% of its energy above 3 kHz, the new path 5%. Shaping at 22.2 kHz pushed 3-11 dB more hiss into 3-9 kHz, and TPDF dither only added hiss (17 dB of it at idle), so neither ships. Between sounds the DAC holds its center with I2S running, and after 30 s of quiet it parks at 0 V with I2S stopped. Holding, the board's own noise leaks into the speaker as a few quiet clicks a second (3.8/s inside the case at 1%); parked, almost none (0.3/s, none at 1 m). The ramp back up is a soft tick about 25 dB under the sound, so it only parks after a long quiet and the first sound after one pays for it; ramps move in quarter steps (a fixed 4-update pattern between two DAC steps, at 11 kHz and up). The board can't switch its amp off: GPIO 4, which enables the amp on some CYD revisions, changed nothing on this one. Ramps and the idle level are whole DAC steps and skip the shaper: run through it, the ramp came out as 300 ms of hiss before every sound. The ESP32's sigma-delta and LEDC PWM outputs can drive GPIO 26 too, but as a full 3.3 V carrier, about 25 times past the ±0.13 V where this amp runs out, so they'd need a filter on the board.

Lantern and Nib were rebuilt for the 1-2 kHz band (see [`sounds/`](sounds/)): each note is a few harmonics of a lower fundamental, mastered hot with a look-ahead compressor and limiter. At the same DAC peak, Lantern came out 5-10 dB louder than before and Nib 0-3.5 dB.

The emulator isn't always at full speed, so frames can come slower than the DAC plays them. The player holds the last frame for up to 10 frames, then goes quiet. In Now Playing, at about 90% speed, a beep is about 10% longer than on a real Mac. In a paging Finder, at 10-30%, it can be choppy.

What it costs, measured on my board:

- **RAM:** about 3.8 KB of heap (the I2S driver and its 768 bytes of DMA buffers, one 371-byte frame, a 3 KB task stack: 2 KB overflowed in `i2s_write` under the boot sound, which crashed every new firmware before it could report healthy, so updates over Wi-Fi rolled back). With the Mac's RAM on the card (`bluetooth=on`, or `ram` over 128K), sound starts before the Mac and that comes out of the page cache: 20 KB of cache instead of 24. In Now Playing with no Wi-Fi, that was about 61% of a Mac Plus with sound on and 63% with it off. A 128K Mac kept all in SRAM goes first, and sound only starts if at least 16 KB of heap is left after it.
- **CPU:** the hook on the Mac's core costs well under 0.1% (0.1-0.5 ms a second, logged as `[sound]` every 10 s). The player on the other core only runs while there's sound.
- **IRAM:** 520 bytes for the I2S interrupt. The Bluetooth build had no room left, so `cpu_read_instr_overlay` (only used for the first few ROM instructions after a reset) and two more 68000 handlers moved to flash there.

`sound=off` frees all of it at the next start.

## Touch

- Tap: the cursor jumps to your finger and clicks.
- Double-tap: a second tap within half a second and 12 pixels of the first lands exactly on the first, so the Mac sees a double-click even though the resistive panel never reports the same point twice.
- Press and move more than 6 pixels: a drag, with the button held.
- To calibrate, hold a finger on the screen while the board starts, or choose Calibrate Touch… from Now Playing's Touch menu: the touch check comes up, and Try Again there runs the calibration (press and hold each of five crosses). The fit is saved in NVS and both firmwares use it. The default is the calibration of my board (3.7 px average error).
- A 10 px border around the panel is stretched to reach the screen edge, so the menu bar and scroll bars are easy to hit.
- A finger keeps moving for about 100 ms after it lands, so the button waits for it to settle and clicks at the middle of where it settled. That's what keeps quick taps from turning into tiny drags.
- The Touch menu also has Trackpad Mode (slide to move the pointer, tap to click) and Pointer Above Finger.

The cursor is absolute: the firmware writes the Mac's low-memory mouse globals (`MTemp`, `RawMouse`, then `CrsrNew`), the same thing Mini vMac does, and the button goes through umac's VIA emulation.

## Talking to the real Mac

The board speaks protocol version 1 (`../docs/protocol.md`) over USB and the LAN, so the Mac and Linux apps and `tools/fake_mac.py demo` work unchanged. It keeps the latest track, album art, weather and time, and sends `cmd` lines back for play/pause, next and previous.

68k programs reach it through a mailbox at `0xF00000`. Write the command to `+0` and any request bytes to `+2`, then write the request length to `+1`, which runs the command. Read the status (`0` = ok) at `+0`, the reply length at `+1`, and the reply at `+2`. Only byte accesses work. Strings are MacRoman Pascal strings.

| Command | Reply |
|---|---|
| `0x00` ping | the request byte |
| `0x01` info | `'T' 'M'`, version 1, host seen (0/1) |
| `0x50` now playing | seq, playing, position (word, seconds), duration (word), title, artist, album, art seq (0 = no art for this track) |
| `0x51` weather | seq, valid, day, WMO code, temp, high, low (signed words), place, then the number of forecast days (0 to 3, missing before 0.1.15) and for each: WMO code, high, low |
| `0x52` time | ok, seconds since 1904 (long, local time) |
| `0x53` album art | request: chunk number. Reply: art seq, size, row bytes, chunk count, then up to 240 bytes of a 1-bit BitMap |
| `0x60` calibrate touch | the touch check, whose Try Again runs the 5-point calibration |
| `0x61` set touch | request: mode (0 direct, 1 trackpad), pointer offset in px |
| `0x62` get touch | mode, pointer offset |
| `0x58` send command | request byte 1 = play/pause, 2 = next, 3 = previous |

The board decodes album art itself: the host's JPEG goes through the ESP32 ROM's TJpgDec, is box-filtered to 128×128 (80×80 on the 320×240 build) and dithered to 1 bit with Atkinson's error diffusion, the way classic Mac art looked. That takes 32 ms, and only the 2 KB result is kept. `{"type":"_dither","mode":"floyd"}` switches to Floyd-Steinberg for comparison.

`guest/NowPlaying` is a Retro68 app that uses all this, laid out like the first Tiny Mac's screen: the art, title, artist and album, a progress bar with the time left, and three buttons in a Now Playing window, the weather in a window named after your town (drawn icons, the temperature, high and low, and the next three days), the time in the menu bar and a Trash on the desktop. It sets the Mac's clock from the real Mac. On the 512×342 build everything is drawn 1.6 times wider and 1.425 times taller than on the panel, because the panel squeezes the Mac by those amounts, so the art and icons come out square. It only redraws what changed, so nothing flickers. `guest/NowPlaying/mailbox.h` is the guest side of the mailbox.

## Debugging over serial

`tools/classic_ctl.py` drives the board from your computer. Opening the port resets the board, so each run is one boot.

```sh
tools/classic_ctl.py --port /dev/ttyUSB0 --log run.log script steps.txt
```

A script can `tap`, `doubletap`, `drag`, `wait`, take a `shot` (the guest framebuffer as a PNG, rendered the way the panel shows it), `shotall` (one frame in every view), take a `panelshot` (the panel's own memory, for the board's screens like the Wi-Fi wizard or the touch check), print `stats`, `feed` fake now-playing, art and weather data, set `playing on|off`, or `send` any JSON line. The board also prints `[mac] app "Finder"` whenever the running application changes, and a `[stats]` line every 10 seconds with guest speed, panel frame rate and free heap.

The screenshots in the top-level README were taken this way. A `shot` pauses the Mac for about 3 seconds, so taking them back to back slows the boot right down. Don't ask for a `panelshot` while the card is out: that crashes the board, because the panel read-back and the card check share the SPI bus.

With Wi-Fi up, the Mac running and album art loaded, about 25 KB of heap stays free (largest block 14 KB). An update stops the Mac and gives its 150 KB back first.

## Starting up

1. The first time, a touch check: tap the three circles and see where the dots land. Looks Good keeps the calibration (mine, by default), and Try Again runs the 5-point one.
2. With no network saved, a Wi-Fi wizard: pick your network (signal bars, padlocks), type the password on a full-screen keyboard, join, and type your town for the weather. Networks you join are remembered (up to five, shown with a check mark: tap one to join it again or forget it), and the strongest one in range is joined at start-up. The keyboard has 32 x 50 px keys, types a key when your finger lifts (so sliding off one cancels it), and shows the key under your finger above it. Shift once for a capital, twice quickly for caps lock, 123 and #+= for the rest. The password stays visible unless you tap Hide. "Use Phone" puts up a hotspot and a QR code instead, so you can type the password on your phone, and "Skip" carries on with USB only. Or skip the typing entirely: put `wifi_ssid` and `wifi_pass` in `tinymac.cfg` on the card. `../tools/touchsim/` tests all of this against recorded taps.
3. With a network saved, "Joining" until it connects (a tap skips to the Mac). If it can't join for 60 s, the wizard comes back.
4. The network, the address and `tinymac.local` for 10 seconds (a tap skips it), and a pointer to `http://tinymac.local`: the board serves the settings page (`../web/index.html`, embedded at build time by `tools/embed_web.py`) and says where to get the app for your computer.
5. The Mac boots from the card, timed like a Plus booting from its 800K drive (`disk=fast` skips the waiting), into Now Playing.

| Touch check | Wi-Fi keyboard | Bluetooth |
|---|---|---|
| ![The Touch Screen window: tap three circles, then Try Again or Looks Good.](../docs/screens/classic/touch-check.png) | ![The full-screen keyboard typing a network name, with Cancel and Next.](../docs/screens/classic/wifi-keyboard.png) | ![The Bluetooth window with a paired keyboard checked, and Scan Again and Done.](../docs/screens/classic/bluetooth.png) |

Press the B button briefly while the Mac runs for the second drive's disk list (`../docs/sd-card.md`, "A second disk"). Hold it for 3 seconds while it powers up to get back to the wizard, or use Network... in Now Playing's Touch menu.

## Settings

One table of keys (`src/config.cpp`) shared by `tinymac.cfg`, NVS and the `config` messages of `../docs/protocol.md`. `tinymac.cfg` is `key=value` lines (`#` starts a comment), read at power-up from the microSD card, or else from the `config` LittleFS partition (`data/tinymac.cfg`, then `pio run -t uploadfs`). The file wins over what's saved, and a key it doesn't mention stays as it was.

| Key | Values | Default |
|---|---|---|
| `name` | text | `Tiny Mac` |
| `wifi` | `on` or `off` (no Wi-Fi and no setup screen) | `on` |
| `wifi_ssid`, `wifi_pass` | text. The password is never shown or logged. Empty in `tinymac.cfg` means not set | |
| `ram` | the Mac's memory: `128K`, `256K`, `512K`, `1M`, `2M`. Over 128K is paged to the card (scratch partition or `/tinymac/scratch.bin`) | `128K`, or `2M` with `bluetooth=on` |
| `ram_cache` | KB of the Mac's RAM kept on the board, the rest paged to the card (`../docs/sd-card.md`, "Paged guest RAM"). 32 frees about 75 KB | `0` (all on the board) for a 128K Mac, `64` for a bigger one, `32` with `bluetooth=on` |
| `wifi2_ssid` ... `wifi5_ssid`, `wifi2_pass` ... `wifi5_pass` | up to four more networks. The strongest in range is joined | |
| `place`, `lat`, `lon` | the weather location | |
| `units` | `f` or `c` | `f` |
| `bluetooth` | `on` or `off`: the Bluetooth keyboard and mouse ([`../docs/keyboard.md`](../docs/keyboard.md)). Off gives Bluetooth's RAM to the Mac. Takes effect after a restart (the settings page restarts the board) | `off` |
| `disk` | `real` or `fast` floppy timing | `real` |
| `brightness_mode` | `host`, `auto` (light sensor) or `fixed` | `host` |
| `brightness`, `brightness_offset`, `brightness_min` | 0-1, -1-1, 0-1: the fixed level and the most host/auto go to, an offset, the floor | 0.6, 0, 0.05 |
| `night_dim` | `on` or `off`: half brightness 22:00-7:00 when no host says otherwise | `on` |
| `sound` | `on` or `off`: the Mac's sound on the speaker. Takes effect at the next start | `on` |
| `volume_max` | 0-0.07: the ceiling, the share of the DAC's range the loudest sound gets, peak to peak. 0.07 is as far as it goes: it's the loudest Anthony finds comfortable, and with the medium speaker the amp starts to compress at about 0.15. A soft limiter at 0.07 also catches the low-pass's overshoot. With the optional 47 ohm resistor in the speaker lead (`../docs/hardware.md`), 0.07 is as loud as the default | 0.01 |
| `volume` | 0-1: the loudest the speaker goes, at the Mac's volume 7, under `volume_max`, on a log curve: 1 is the whole ceiling, 0.5 is 15 dB down, just above 0 is 30 dB down, and 0 is silent. `sound=off` turns the speaker off completely, the startup beep included. The Sound control panel's setting scales it, and 0 is silent | 1 |

```
wifi_ssid=Home
wifi_pass=hunter22
place=Philadelphia
lat=39.95
lon=-75.17
```

## On the network

- NTP for the clock and Open-Meteo for the weather (plain HTTP), so both work without a Mac. A connected Tiny Mac app's own time and weather win.
- Port 80 speaks protocol v1 (`../docs/protocol.md`): `/api/status`, pairing with a 6-digit code shown along the bottom of the screen, `/api/config`, a WebSocket at `/ws`, and `POST /update` for a signed firmware. mDNS `_tinymac._tcp` on 80 with the TXT record. The older raw socket on 4242 still works.
- The backlight follows the host's `brightness` message, the light sensor, or a fixed level. The sensor also sees the backlight (1666 at 0% duty, 685 at 100% in a dark room), so auto mode subtracts that share.

## Updates

`lib/tinymac_update` takes a signed image from GitHub Releases, from `/update/` on the card at power-up, or pushed to `POST /update` with a pairing token. A new image that doesn't reach Now Playing or the Finder (or a minute of running, with no disk) within 120 s is rolled back. Releases are signed in CI with the key in `../keys/firmware-signing.pub.pem`, and the board refuses anything that isn't. How to update and how to make a release are in [`../docs/updating.md`](../docs/updating.md).

## Status

Measured on my board (ESP32-D0WD-V3, no PSRAM, 2USB revision, December 2026):

- Panel: answers RDDID with 81 81 B3 and 0xD3 with 0, so ST7789-compatible, not an ILI9341. The main firmware's ST7789/BGR settings are right.
- Boot: the wizard or "Joining" (Wi-Fi in 3-5 s), the address screen, then 13.6 s from the Mac's power-on to Now Playing with the modelled floppy (57 KB read, 34 seeks), or about 6 s with `disk=fast`.
- Speed: the 68000 runs at 60-110% of a Mac Plus (the emulator counts 8 cycles an instruction, so this is approximate). The panel gets 25-30 frames a second.
- Touch: my 5-point calibration has a 3.7 px average error. Taps, drags, double-clicks and menus work by finger.
- Proven over serial and the LAN: v1 hello, chunked album art with its CRC, config, pairing, the WebSocket, a 1.75 MB LAN update in 22 s and a forced rollback.

- The System disk on a real card, including pulling the card while the Mac runs, and a Bluetooth keyboard ([`../docs/keyboard.md`](../docs/keyboard.md)).

Not proven yet: an update from the card.

## Credits and licenses

- umac by Matt Evans (MIT), via Cydintosh's ESP32 fork by likeablob and rcarmo (MIT). The floppy driver in `disc.c` and `sonydrv.h` comes from Basilisk II (GPLv2), so this firmware as a whole is GPLv2. Details in `lib/umac/LICENSE.md`.
- Musashi 68000 core by Karl Stenerud (MIT).
- The touch read and panel setup are from `../firmware`, adapted from esp32-ai-monitor by Tobias Marks (MIT).
- No Apple ROM or system software is included.
