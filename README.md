# Tiny Mac CYD

A gift for my brother: an ESP32-2432S028R "Cheap Yellow Display" in a mini compact-Macintosh case. It boots like a classic Mac, then shows what's playing on his Mac in a black-and-white System 7 window, with the time and date in the menu bar and the weather in a small window underneath. When nothing's playing for a couple of minutes, the little computer falls asleep and a clock drifts around the screen.

| Now Playing | Waiting for a computer | Starting up |
|---|---|---|
| ![The Now Playing window: a black-and-white sunset cover on the left, "Harbor Lights at Dusk" by The Small Hours with a progress bar at 1:49 and -2:11, and previous, pause and next buttons. Below it a Philadelphia weather window with a moon, 36° and clear, and a Wed, Thu, Fri forecast. The time is in the menu bar and a Trash sits on the desktop.](docs/screens/classic/now-playing.png) | ![The same window with no computer connected: a black record where the art goes, "Waiting for your Mac" with a line pointing to tinymac.local, and a clear night at 36° in Philadelphia with three days of forecast.](docs/screens/classic/waiting.png) | ![The Mac Plus starting from the System disk on the card: a "Welcome to Macintosh." box on the grey desktop.](docs/screens/classic/boot-welcome.png) |
| **The Finder** | **Wi-Fi setup** | **Touch check** |
| ![The Finder's desktop with File, Edit, View and Special menus, the System Tools disk at top right and the Trash at bottom right.](docs/screens/classic/finder.png) | ![The full-screen keyboard for typing a network name: a text box with Cancel, letter keys, shift, del, 123, space and Next.](docs/screens/classic/wifi-keyboard.png) | ![The Touch Screen window asking you to tap three circles, with Try Again and Looks Good buttons.](docs/screens/classic/touch-check.png) |
| **Bluetooth** | **Settings at tinymac.local** | **No disk** |
| ![The Bluetooth window listing a paired keyboard with a check mark, and Scan Again and Done buttons.](docs/screens/classic/bluetooth.png) | ![The tinymac.local settings page, styled like a classic Mac desktop: a Tiny Mac Setup window to connect over USB or Wi-Fi, and a Now Playing from Your Computer window with the install commands for a Mac and Linux.](docs/screens/classic/settings-page.png) | ![A grey desktop with a floppy disk and a question mark in the middle: there is no card to start the Mac from.](docs/screens/classic/no-disk.png) |
| **A Finder window** | | |
| ![The Finder with the System Tools disk open: a window showing the System Folder and Utilities Folder, 615K in disk and 164K available.](docs/screens/classic/finder-window.png) | | |

These come off a real board running the Classic firmware (0.1.16, and 0.1.17 for the two Finder shots): the Mac's screen read out of the emulator, the board's own screens read back from the panel, both doubled with no smoothing. The no-disk screen can't be read back while the card is out, so it's drawn on a computer by the same steps the firmware takes. The album art is the project's own test cover and the song is made up. I blanked the keyboard's Bluetooth address, and hid the Apple menu's logo on the settings page, which only a Mac's fonts can draw.

## What's in here

- `firmware/` is the PlatformIO project for the board (Arduino, LVGL 9.5, TFT_eSPI).
- `firmware-classic/` is the other firmware: a real Mac Plus emulator running classic Mac OS, with Now Playing as a Mac app. It needs your own Mac Plus ROM and System disk on a microSD card; nothing Apple-made comes with this project. See [`docs/sd-card.md`](docs/sd-card.md).
- `mac/` is the menu bar app for the Mac (Swift, macOS 14 or newer).
- `sim/` builds the board's UI on Linux or macOS so you can see and test it without hardware.
- `linux/` is the sidecar for Linux (one Python file, standard library only, MPRIS for now playing).
- `case/` is the printed case. [`case/PRINT.md`](case/PRINT.md) has the print settings, assembly and parts list. Besides the board and its cables, it takes four M3x6 thread-forming screws for plastic (pan or button head; plain M3 machine screws work too).
- `web/` is a setup page that works over USB (Web Serial) or Wi-Fi, no install needed.
- `tools/fake_mac.py` pretends to be the Mac app, for testing the simulator or a real board.
- `tools/fake_device.py` pretends to be the board, for testing the Mac and Linux apps; `tools/test_host.py` runs the Linux one against it.
- `docs/protocol.md` describes what a computer and the board say to each other, and `docs/connecting.md` is the quick guide for Mac, Linux and no-install setups.

The board setup, touch code and the Mac app's serial pattern come from [esp32-ai-monitor](https://github.com/tobymarks/esp32-ai-monitor) by Tobias Marks (MIT). The font is ChicagoFLF, which is public domain. The icons, screensaver and startup chime were made for this project, and there's no Apple ROM, system file or sound in here. Details are in `NOTICE`.

## Flashing the board

You need [PlatformIO](https://platformio.org/install/cli) and a USB cable that carries data.

```sh
cd firmware
pio run -t upload
pio device monitor     # optional: boot log and heap numbers
```

If the upload can't find the board, hold the BOOT button while it starts. On a Mac the board shows up as `/dev/cu.usbserial-*`, since macOS 14 has the CH340 driver built in.

That builds for the board I bought: the two-port "2USB" revision (USB-C and micro-USB side by side), which uses an ST7789 panel. If you've got the original micro-USB-only board with the ILI9341 panel, use `pio run -e esp32dev-ili9341 -t upload` instead.

A few settings in `firmware/platformio.ini` depend on the board and the case:

- `TINYMAC_ROTATION` is `1` or `3`. Both are landscape and they're 180° apart, so pick whichever puts the picture the right way up for where the USB port ends up. Touch follows automatically.
- `TINYMAC_INVERT` is `0` or `1`. Flip it if black and white come out swapped.
- `CHIME_VOLUME` (percent, default 45) if the startup chime is too loud or too quiet. Add it as `-D CHIME_VOLUME=30`.

## Installing the Mac app

Paste this into Terminal:

```sh
curl -fsSL https://raw.githubusercontent.com/nomadsgalaxy/CYDMacPlus/main/mac/install.sh | sh
```

That gets the app from the newest release, puts it in `~/Applications`, starts it and has it open when you log in. It isn't signed with an Apple Developer ID, and it doesn't need to be: curl downloads don't get quarantined, so Gatekeeper never asks. Run it again to update, or end it with `sh -s -- --remove` to take it all back out. More in [docs/connecting.md](docs/connecting.md).

## Building the Mac app

On a Mac with the Xcode command line tools (`xcode-select --install`):

```sh
cd mac
./build.sh
```

That gives you `mac/build/Tiny Mac.app`, built for Apple silicon and Intel and signed ad-hoc for local use. Drag it into Applications.

If you build it on one Mac and copy it to another, macOS will say it can't check the app the first time. Right-click it and choose Open, then Open again. You only have to do that once.

## Setting it up

This is the part for my brother.

1. Plug the Tiny Mac into your Mac with the USB cable.
2. Install the app with the line under "Installing the Mac app" above. A small computer icon shows up in the menu bar and the setup window opens.
3. Type your town for the weather, pick °F or °C, and choose when the screen should dim at night. Leave "Open Tiny Mac when I log in" on.
4. Click **Done**.
5. Play something in Music or Spotify. The first time, macOS asks whether Tiny Mac can control Music (and Spotify). Click OK, since that's how it reads the song and how the buttons on the Tiny Mac work.

If you'd rather not have the cable going to your Mac, open the setup window from the menu bar icon, expand "Use Wi-Fi instead of the cable", enter your Wi-Fi name and password, and click **Send to Tiny Mac** while it's still plugged in. After that it only needs power from any USB charger, as long as it's on the same Wi-Fi as your Mac.

## Using it

- Tap the album art, or the middle button, to play or pause.
- Swipe left for the next song and right for the previous one, or use the buttons.
- Hold your finger on the album art for a second to switch between black-and-white and colour art.
- Tap the logo in the corner to see the version, how it's connected and how much memory is free. Tap the box to close it.
- Touch the screen to wake it from the screensaver. It also wakes up on its own when music starts.

## Testing without a board

The simulator builds the same `app.cpp` against LVGL on your computer and renders into a framebuffer. `tools/fake_mac.py` drives it through the whole protocol: handshake, time, weather, a track with album art, every button, swipes, the colour toggle, night dimming, the screensaver, the About box and some junk input. It checks every reply and saves screenshots and the startup chime as a WAV file.

```sh
./tools/test_sim.sh      # needs PlatformIO, CMake, a C++ compiler and Pillow
```

Screenshots and `chime.wav` end up in `build/shots/`.

Here's what the simulator renders for the first firmware (`firmware/`):

| Boot | Welcome | Now Playing |
|---|---|---|
| ![The simulator's startup screen: a smiling computer icon on a grey desktop.](docs/screens/01_boot.png) | ![The simulator's welcome box, shown while it waits for a computer.](docs/screens/02_welcome.png) | ![The simulator's Now Playing window with black-and-white art, the track, a progress bar and three buttons, and a Philadelphia weather window under it.](docs/screens/04_main_bw.png) |
| **Colour art (hold the art)** | **About (tap the logo)** | **Screensaver** |
| ![The same window with the album art in colour.](docs/screens/05_main_color.png) | ![The simulator's About box with the version, the connection and free memory.](docs/screens/06_about.png) | ![The screensaver: a sleeping computer and a clock on a black screen.](docs/screens/07_screensaver.png) |

Once a board is plugged in, the same script can stand in for the Mac app so you can check the screen and buttons before the Mac side is involved:

```sh
pip install pyserial pillow
python3 tools/fake_mac.py demo --port /dev/ttyUSB0     # or --host tinymac.local over Wi-Fi
```

## Memory

The board has no PSRAM, so everything has to fit in the ESP32's own RAM. Here's where it stands:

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

So the app takes about 86 KB of heap on top of its static RAM. I expect around 100 KB of heap left over with the cable, and roughly half that with Wi-Fi on, but those two are estimates until it runs on a real board. The board prints the real numbers at boot (`[tinymac] fw 1.0.0, free heap …`) and every minute after (`[heap] …`), and sends them to the Mac in its `hello` reply.

## What still needs a real board

None of this has run on hardware yet. Here's what to check when the boards arrive:

1. **Orientation.** Which of `TINYMAC_ROTATION` 1 or 3 is right side up in the case, and which side the USB port ends up on.
2. **Panel and colours.** The default build is for the ST7789 panel on the 2USB board, with the settings esp32-ai-monitor confirmed on its ST7789 board (no inversion, BGR order). If the picture is garbled, try the `esp32dev-ili9341` build. If black and white are swapped, set `TINYMAC_INVERT=1`. If red and blue are swapped in colour album art, remove `TFT_RGB_ORDER=TFT_BGR`.
3. **Touch.** The calibration (`TOUCH_MIN/MAX_*` in `main.cpp`) and axis directions are from the reference project. Check that taps land on the buttons, that swipes register, and that holding the art for a second switches colour.
4. **Chime.** Volume, and whether the amp pops at the start or end. It plays through the DAC on GPIO 26 at 16 kHz.
5. **Backlight.** Whether 8% is comfortable at night and 80% is bright enough in the day. Both can be changed from the Mac (`config` frame) without reflashing.
6. **Heap.** Real free heap at boot, with art loaded, and with Wi-Fi on, plus the minimum after an evening of track changes. If it's tight, the first thing to shrink is the serial line buffer.
7. **Serial.** Whether opening the port from the Mac resets the board. The app waits 2.5 seconds before saying hello either way. Also how long a 15 KB art frame takes at 115200 baud (it should be about 1.3 seconds), and that nothing gets dropped while the screen redraws.
8. **Wi-Fi.** Joining the network, `tinymac.local` showing up on the Mac, reconnecting after a router restart, and the macOS local network permission prompt.
9. **The Mac app.** It has only been partly compile-checked on Linux (`Weather.swift` and `Settings.swift` type-check, and every file parses). It needs a first real build on a Mac, then the Automation prompts for Music and Spotify, album art from both players, the login item, and an install on my brother's Mac to see the Gatekeeper step.
10. **A long run.** Leave it on for a day with music playing on and off and make sure it doesn't reboot. The boot log would show it.

Known limits: titles in scripts outside Latin-1 (Japanese, for example) show blanks, since the font only has Western European characters. Internet radio has no duration, so the progress bar stays empty for it.
