# Tiny Mac CYD

I built this as a gift for my brother: an ESP32-2432S028R "Cheap Yellow Display" in a little compact-Macintosh case. It runs a real Mac Plus emulator, boots classic Mac OS from a microSD card, and starts straight into Now Playing, a Mac app that shows what's playing on his computer. The album art is dithered to black and white the way a Plus would show it, the weather and a three-day forecast sit in a window underneath, and the time is in the menu bar. Quit the app and you're in the Finder.

| Now Playing | Waiting for a computer | Starting up |
|---|---|---|
| ![The Now Playing window: a black-and-white sunset cover on the left, "Harbor Lights at Dusk" by The Small Hours with a progress bar at 1:49 and -2:11, and previous, pause and next buttons. Below it a Philadelphia weather window with a moon, 36° and clear, and a Wed, Thu, Fri forecast. The time is in the menu bar and a Trash sits on the desktop.](docs/screens/classic/now-playing.png) | ![The same window with no computer connected: a black record where the art goes, "Waiting for your Mac" with a line pointing to tinymac.local, and a clear night at 36° in Philadelphia with three days of forecast.](docs/screens/classic/waiting.png) | ![The Mac Plus starting from the System disk on the card: a "Welcome to Macintosh." box on the grey desktop.](docs/screens/classic/boot-welcome.png) |
| **The Finder** | **Wi-Fi setup** | **Touch check** |
| ![The Finder's desktop with File, Edit, View and Special menus, the System Tools disk at top right and the Trash at bottom right.](docs/screens/classic/finder.png) | ![The full-screen keyboard for typing a network name: a text box with Cancel, letter keys, shift, del, 123, space and Next.](docs/screens/classic/wifi-keyboard.png) | ![The Touch Screen window asking you to tap three circles, with Try Again and Looks Good buttons.](docs/screens/classic/touch-check.png) |
| **Bluetooth** | **Settings at tinymac.local** | **No disk** |
| ![The Bluetooth window listing a paired keyboard with a check mark, and Scan Again and Done buttons.](docs/screens/classic/bluetooth.png) | ![The tinymac.local settings page, styled like a classic Mac desktop: a Tiny Mac Setup window to connect over USB or Wi-Fi, and a Now Playing from Your Computer window with the install commands for a Mac and Linux.](docs/screens/classic/settings-page.png) | ![A grey desktop with a floppy disk and a question mark in the middle: there is no card to start the Mac from.](docs/screens/classic/no-disk.png) |
| **A Finder window** | | |
| ![The Finder with the System Tools disk open: a window showing the System Folder and Utilities Folder, 615K in disk and 164K available.](docs/screens/classic/finder-window.png) | | |

These come off a real board running the Classic firmware (0.1.16, and 0.1.17 for the two Finder shots and the no-disk screen): the Mac's screen read out of the emulator and the board's own screens read back from the panel, both doubled with no smoothing. The no-disk screen can't be read back while the card is out, so it's drawn on a computer with the same steps the firmware takes. The album art is the project's own test cover and the song is made up. I blanked the keyboard's Bluetooth address, and hid the Apple menu's logo on the settings page, since only a Mac's fonts can draw it.

## What you need

- An ESP32-2432S028R. I built it around the two-port "2USB" revision (USB-C and micro-USB side by side) with the ST7789 panel.
- A microSD card, FAT32.
- Your own Mac Plus ROM and a System disk. Apple never released either, so nothing Apple-made comes with this project, not in the repo, the releases or the flasher. [`docs/sd-card.md`](docs/sd-card.md) has the checksums the board accepts and how to lay out the card.
- The printed case, if you want one. [`case/PRINT.md`](case/PRINT.md) has the print settings, assembly and parts list. Besides the board and its cables, it takes four M3x6 thread-forming screws for plastic (pan or button head; plain M3 machine screws work too).
- A USB cable that carries data, for the first install.
- A 5 V/1 A USB-A power supply and a USB-A to USB-C cable. USB-C chargers (PD bricks) may not turn the board on; [`docs/hardware.md`](docs/hardware.md) explains why and what to do.

## Getting it running

1. **Flash the firmware.** Every [release](https://github.com/nomadsgalaxy/CYDMacPlus/releases) has a factory image you can write with esptool, and a browser flasher you can host yourself. Both are in [`docs/updating.md`](docs/updating.md). Pick `classic512`. A Bluetooth keyboard and mouse are a setting, `bluetooth=on` ([`docs/keyboard.md`](docs/keyboard.md)). After this first install, the board updates itself over Wi-Fi.
2. **Make the card.** Copy your ROM to `/tinymac/macplus.rom` and the System disk to `/tinymac/system.dsk`. `firmware-classic/tools/prepare_assets.py` makes that disk from a stock System 3.2 disk, with Now Playing added and set as the startup app (see [`firmware-classic/README.md`](firmware-classic/README.md)).
3. **Power it up.** The first time, it asks you to tap three circles to check the touch screen, then walks you through joining Wi-Fi and typing your town for the weather. You can skip the typing by putting `wifi_ssid` and `wifi_pass` in `/tinymac.cfg` on the card.
4. **Install the app on your computer**, below, so it can show what you're playing.

Once it's on Wi-Fi, `http://tinymac.local` has a settings page (Wi-Fi, weather, brightness) and the install lines for a Mac and Linux.

## Now Playing from your computer

The Tiny Mac keeps its own time and weather over Wi-Fi. A computer adds the fun part: what you're playing, the album art, buttons that control your music, and a screen that dims along with yours.

On a Mac, paste this into Terminal:

```sh
curl -fsSL https://raw.githubusercontent.com/nomadsgalaxy/CYDMacPlus/main/mac/install.sh | sh
```

That gets the app from the newest release, puts it in `~/Applications`, starts it and has it open when you log in. It isn't signed with an Apple Developer ID, and it doesn't need to be: curl downloads don't get quarantined, so Gatekeeper never asks. Run it again to update, or end it with `sh -s -- --remove` instead of `sh` to take it all back out.

On Linux:

```sh
curl -fsSL https://raw.githubusercontent.com/nomadsgalaxy/CYDMacPlus/main/linux/install.sh | sh
```

That one reads any player that speaks MPRIS (Spotify, Firefox, Chrome, mpv, VLC and so on) and runs as a systemd user service. [`docs/connecting.md`](docs/connecting.md) has the details for both, plus Wi-Fi pairing and the ways to use it without installing anything.

### Setting it up on a Mac

This is the part for my brother.

1. Plug the Tiny Mac into your Mac with the USB cable.
2. Install the app with the Terminal line above. A small computer icon shows up in the menu bar and the setup window opens.
3. Type your town for the weather, pick °F or °C, and choose whether the screen should dim at night. Leave "Open Tiny Mac when I log in" on.
4. Click **Done**.
5. Play something in Music or Spotify. The first time, macOS asks whether Tiny Mac can control Music (and Spotify). Click OK, since that's how it reads the song and how the buttons on the Tiny Mac work.

If you'd rather not have the cable going to your Mac, open Settings from the menu bar icon, expand "Use Wi-Fi instead of the cable", enter your Wi-Fi name and password, and click **Send to Tiny Mac** while it's still plugged in. After that it only needs power from any USB charger. When the app sees it on the network, click **Pair** and type the 6-digit code from the Tiny Mac's screen. You only do that once.

## Using it

- Tap the three buttons under the song for previous, play/pause and next.
- Touch works like a mouse: tap to click, tap twice to double-click, press and move to drag.
- Choose Quit from the File menu to go to the Finder.
- Now Playing's Touch menu has Calibrate Touch…, Trackpad Mode (slide to move the pointer, tap to click), Pointer Above Finger, and Network… for the Wi-Fi details or to set it up again.
- Press the B button on the back briefly for the second floppy drive's disk list, and the Bluetooth pairing with `bluetooth=on`.
- Hold B for 3 seconds while it powers up to get back to the Wi-Fi setup, or hold a finger on the screen while it starts to calibrate the touch screen.
- With the Mac's memory all on the board (a 128K Mac, Bluetooth off), pulling the card works like ejecting a floppy, and the Mac asks for it back when it needs it. When the Mac's memory is on the card (more than 128K, or Bluetooth on), so it stops and starts over once the card is back. [`docs/sd-card.md`](docs/sd-card.md) has both.

## What's in here

- `firmware-classic/` is the firmware the board runs: a Mac Plus emulator (umac and the Musashi 68000 core) with Now Playing as a real Mac app. [`firmware-classic/README.md`](firmware-classic/README.md) covers building it, the screen, touch, settings and how it fits in memory.
- `firmware/` is the first firmware: Now Playing drawn directly with LVGL 9.5 and TFT_eSPI, no Mac inside. It's still built with every release. More [below](#the-first-firmware).
- `mac/` is the menu bar app for the Mac (Swift, macOS 14 or newer).
- `linux/` is the companion for Linux (one Python file, standard library only, MPRIS for now playing).
- `web/` is the settings page the board serves at `tinymac.local`, which also works over USB (Web Serial), and `web/flash/` is the browser flasher.
- `case/` is the printed case.
- `sim/` builds the first firmware's screen on Linux or macOS, so you can test it without hardware.
- `tools/fake_mac.py` pretends to be the Mac app, for testing the simulator or a real board. `tools/fake_device.py` pretends to be the board, for testing the Mac and Linux apps, and `tools/test_host.py` runs the Linux one against it.
- `docs/` has the protocol ([`protocol.md`](docs/protocol.md)), the card ([`sd-card.md`](docs/sd-card.md)), updates ([`updating.md`](docs/updating.md)), Bluetooth ([`keyboard.md`](docs/keyboard.md)) and where the flash and RAM go ([`flash-and-ram.md`](docs/flash-and-ram.md), [`flash-layout.md`](docs/flash-layout.md)).

The board setup, touch code and the Mac app's serial pattern come from [esp32-ai-monitor](https://github.com/tobymarks/esp32-ai-monitor) by Tobias Marks (MIT). The Classic firmware's emulator is umac by Matt Evans, by way of Cydintosh's ESP32 fork, with the Musashi 68000 core by Karl Stenerud, and its floppy driver comes from Basilisk II, which makes that firmware GPLv2. The font is ChicagoFLF, which is public domain. The icons, screensaver and startup chime were made for this project, and there's no Apple ROM, system file or sound in here. Details are in `NOTICE`.

## Building the Mac app

The release already has it, so you only need this if you want to change it. On a Mac with the Xcode command line tools (`xcode-select --install`):

```sh
cd mac
./build.sh
```

That gives you `mac/build/Tiny Mac.app`, built for Apple silicon and Intel and signed ad hoc for local use. Drag it into Applications.

If you build it on one Mac and copy it to another, macOS will say it can't check the app the first time. Right-click it and choose Open, then Open again. You only have to do that once.

## The first firmware

Before the Mac Plus emulator, the Tiny Mac was an LVGL app that drew a System 7 style Now Playing window itself. It's in `firmware/` and every release still builds it (`main` for the 2USB board, `main-ili9341` for the original one). It doesn't need a ROM or a card, but there's no Mac inside it either. It speaks version 0 of the protocol, which the Mac and Linux apps still handle ([`docs/protocol.md`](docs/protocol.md) lists the differences).

### Flashing it

You need [PlatformIO](https://platformio.org/install/cli) and a USB cable that carries data.

```sh
cd firmware
pio run -t upload
pio device monitor     # optional: boot log and heap numbers
```

If the upload can't find the board, hold the BOOT button while it starts. On a Mac the board shows up as `/dev/cu.usbserial-*`, since macOS 14 has the CH340 driver built in.

That builds for the two-port 2USB board with the ST7789 panel. If you've got the original micro-USB-only board with the ILI9341 panel, use `pio run -e esp32dev-ili9341 -t upload` instead. The two firmwares use different partition tables, so switching either way replaces the whole layout. Going back to Classic, flash it again and let the board copy the ROM off the card again.

A few settings in `firmware/platformio.ini` depend on the board and the case:

- `TINYMAC_ROTATION` is `1` or `3`. Both are landscape and they're 180° apart, so pick whichever puts the picture the right way up for where the USB port ends up. Touch follows automatically.
- `TINYMAC_INVERT` is `0` or `1`. Flip it if black and white come out swapped.
- `CHIME_VOLUME` (percent, default 45) if the startup chime is too loud or too quiet. Add it as `-D CHIME_VOLUME=30`.

### Using it

- Tap the album art, or the middle button, to play or pause.
- Swipe left for the next song and right for the previous one, or use the buttons.
- Hold your finger on the album art for a second to switch between black-and-white and colour art.
- Tap the logo in the corner to see the version, how it's connected and how much memory is free. Tap the box to close it.
- When nothing's playing for a couple of minutes, the little computer falls asleep and a clock drifts around the screen. Touch the screen to wake it. It also wakes up on its own when music starts.

### Testing without a board

The simulator builds the same `app.cpp` against LVGL on your computer and renders into a framebuffer. `tools/fake_mac.py` drives it through the whole protocol: handshake, time, weather, a track with album art, every button, swipes, the colour toggle, night dimming, the screensaver, the About box and some junk input. It checks every reply and saves screenshots and the startup chime as a WAV file.

```sh
./tools/test_sim.sh      # needs PlatformIO, CMake, a C++ compiler and Pillow
```

Screenshots and `chime.wav` end up in `build/shots/`.

Once a board is plugged in, the same script can stand in for the Mac app, so you can check the screen and buttons before the Mac side is involved. It works with either firmware:

```sh
pip install pyserial pillow
python3 tools/fake_mac.py demo --port /dev/ttyUSB0     # or --host tinymac.local over Wi-Fi
```

### Memory

The board has no PSRAM, so everything has to fit in the ESP32's own RAM. Here's where the first firmware stands:

| What | Size | How I know |
|---|---|---|
| Static RAM (globals) | 106.5 KB of 320 KB | `pio run` |
| …of which LVGL's own heap | 40 KB | `lv_conf.h` |
| …of which draw buffers | 12.8 KB | 2 × 320 × 10 px |
| LVGL heap used with art on screen | 20 KB now, 22.5 KB peak of 35 KB usable | measured in the simulator; it's 64-bit, so the board will use a bit less |
| Album art (120×120 RGB565) | 28.8 KB | allocated once at boot |
| Last art JPEG (kept for the colour toggle) | 12 KB | allocated once at boot |
| Serial line buffer | 18 KB | allocated once at boot |
| Icons | about 27 KB | allocated once at boot |

So the app takes about 86 KB of heap on top of its static RAM. I expect around 100 KB of heap left over with the cable, and roughly half that with Wi-Fi on, but those two are estimates until I measure them on the board. It prints the real numbers at boot (`[tinymac] fw 1.0.0, free heap …`) and every minute after (`[heap] …`), and sends them to the computer in its `hello` reply.

### What to check on the board

The Classic firmware already settled two things on the same board: the panel is an ST7789 and the first firmware's settings for it (no inversion, BGR order) are right, and the touch calibration both firmwares use is the one measured on my board. The rest still needs a look with the first firmware on it:

1. **Orientation.** Which of `TINYMAC_ROTATION` 1 or 3 is right side up in the case. Classic uses 1.
2. **Colours.** If red and blue are swapped in colour album art, remove `TFT_RGB_ORDER=TFT_BGR`. If the picture is garbled on another board, try the `esp32dev-ili9341` build.
3. **Touch.** That taps land on the buttons, that swipes register, and that holding the art for a second switches colour.
4. **Chime.** Volume, and whether the amp pops at the start or end. It plays through the DAC on GPIO 26 at 16 kHz.
5. **Backlight.** Whether 8% is comfortable at night and 80% is bright enough in the day. Both can be changed from the computer (`config` message) without reflashing.
6. **Heap.** Real free heap at boot, with art loaded, and with Wi-Fi on, plus the minimum after an evening of track changes. If it's tight, the first thing to shrink is the serial line buffer.
7. **Serial.** How long a 15 KB art frame takes at 115200 baud (it should be about 1.3 seconds), and that nothing gets dropped while the screen redraws.
8. **Wi-Fi.** Joining the network, `tinymac.local` showing up on the computer, reconnecting after a router restart, and the macOS local network permission prompt.
9. **A long run.** Leave it on for a day with music playing on and off and make sure it doesn't reboot. The boot log would show it.

Known limits: titles in scripts outside Latin-1 (Japanese, for example) show blanks, since the font only has Western European characters. Internet radio has no duration, so the progress bar stays empty for it.
