# Connecting a computer to the Tiny Mac

The Tiny Mac doesn't need a computer at all. Once it's on Wi-Fi it keeps its
own time and gets its own weather. A computer only adds the fun part: what
you're playing, the album art, the play/pause and skip buttons, and a screen
that dims along with yours.

There are three ways to hook one up. Pick whichever is least work for you.

## On a Mac

1. Open Terminal and paste this:

   ```sh
   curl -fsSL https://raw.githubusercontent.com/nomadsgalaxy/CYDMacPlus/main/mac/install.sh | sh
   ```

   It downloads the app from the newest
   [release](https://github.com/nomadsgalaxy/CYDMacPlus/releases), puts it in
   `~/Applications`, starts it and opens it again whenever you log in. A
   little computer shows up in the menu bar. The app isn't signed with an
   Apple Developer ID, but files curl downloads aren't quarantined, so macOS
   doesn't ask about it. Run the same line again to update.
2. Plug the Tiny Mac in with a USB cable that carries data.
3. Play something in Music or Spotify. macOS asks once whether Tiny Mac can
   control them. Say OK, since that's how it reads the song and how the
   buttons work.

That's it over USB. The app finds the board by itself.

To take it back out, run the same line with `sh -s -- --remove` in place of
the final `sh`. `--dry-run` shows what it would do without changing anything.

Rather download it yourself? `TinyMac-macOS.zip` is on every release. Because
a browser download is quarantined, the first open is right-click > **Open**,
then **Open** again (on macOS 15, System Settings > Privacy & Security >
**Open Anyway**). To build it yourself instead: `cd mac && ./build.sh` (needs
the Xcode command line tools, `xcode-select --install`).

**Without the cable:** open Settings from the menu bar icon, expand "Use
Wi-Fi instead of the cable", type your network and password and click Send
while it's still plugged in. Then unplug it and give it USB power from
anywhere. When the app sees it on the network, Settings shows **Pair**.
Click it, type the 6-digit code from the Tiny Mac's screen, and you're done.
The pairing lives in your Keychain, so you only do it once. If you plug the
cable back in, the app switches to USB on its own.

**Brightness:** the Tiny Mac follows your Mac's built-in screen, goes dim
when your Mac does, and turns down when the Mac sleeps or locks. If it's too
bright or too dim compared to your screen, change "Brighter / dimmer" on the
web page below. With your Mac at full brightness the Tiny Mac sits at 60%,
which saves power; set "Brightest" to 100% there if you'd like it to go to
full. External monitors aren't read yet, so on a desktop Mac it
only follows sleep and lock.

## On Linux

One line in a terminal:

```sh
curl -fsSL https://raw.githubusercontent.com/nomadsgalaxy/CYDMacPlus/main/linux/install.sh | sh
```

(or `./linux/install.sh` from a checkout of this repo).

That puts `tinymacd` in `~/.local/bin`, starts it as a systemd user service,
and asks for your password once to add a udev rule so you can open the USB
port without being in the `uucp` or `dialout` group (it also stops
ModemManager from poking at the board, which resets it).

It reads any player that speaks MPRIS: Spotify, Firefox and Chrome, mpv, VLC,
Rhythmbox, Elisa and so on. Plug the Tiny Mac in and play something. To see
what it's doing: `journalctl --user -u tinymac -f`.

**Without the cable:** set up Wi-Fi on the Tiny Mac (on its screen, or with
the web page below), then run `tinymacd pair` once and type the code from
its screen. The token goes in `~/.config/tinymac/tokens.json`.

**Brightness** comes from `/sys/class/backlight`, so it works on laptops.
On a desktop, `tinymacd --ddc` reads the monitor over DDC/CI if `ddcutil` is
installed and allowed to (it's slow, so it only checks once a minute). Lock
and idle come from logind.

What it needs: Python 3, `busctl` (comes with systemd) and, for Wi-Fi,
`avahi-browse`. Album art needs Pillow or ImageMagick, and it just skips the
art if neither is there. No pip installs.

To take it all back out: `./linux/install.sh --remove` from a checkout, or the
same curl line with `sh -s -- --remove` at the end.

## Without installing anything

**Just USB power.** Plug it into any charger. It shows the clock and the
weather over Wi-Fi, and Now Playing waits for something to play.

**The web page.** `web/index.html` sets everything the config file does
(Wi-Fi, weather town, units, brightness) without installing anything.

- Over USB: open the page in Chrome or Edge, click **Connect with USB** and
  pick the port. That's Web Serial, so Safari and Firefox can't do it.
- Over Wi-Fi: go to `http://tinymac.local` in any browser. The Tiny Mac
  Classic serves the page itself (from the firmware, so it's always the one
  that matches), along with where to get the app for your computer. You can
  also open the file from a checkout. It asks for the pairing code the first
  time. A copy on GitHub
  Pages can only use USB, because browsers won't let an HTTPS page talk to a
  plain-HTTP device on your network.

![The tinymac.local settings page before it's connected: a Tiny Mac Setup window with Connect with USB and Connect over Wi-Fi, and a Now Playing from Your Computer window with the install commands for a Mac and Linux.](screens/classic/settings-page.png)

**A one-liner.** The protocol is just lines of JSON, so you can push a song
from a shell:

```sh
stty -F /dev/ttyUSB0 115200 raw -echo -hupcl    # macOS: stty -f /dev/cu.usbserial-*
printf '{"type":"now","title":"Hello","artist":"from a shell","playing":true}\n' > /dev/ttyUSB0
```

Everything it understands is in [protocol.md](protocol.md).

## Trying it without a board

`tools/fake_device.py` pretends to be a Tiny Mac on a pseudo-terminal and on
port 8080, with pairing and everything. It prints the pairing codes and what
it receives, and you can type `p`, `n` or `b` to press its buttons.

```sh
python3 tools/fake_device.py --mdns           # then: tinymacd --serial /dev/pts/N
python3 tools/test_host.py                    # the whole Linux path, checked end to end
```
