# Tiny Mac protocol

This is what a host (a Mac, a Linux box, a browser, a one-line script) and the
Tiny Mac say to each other. It's the single source of truth: the firmware, the
Mac and Linux sidecars, the web config page and `tools/fake_device.py` all
follow this file. When they disagree, this file wins and the others get fixed.

**Protocol version: 1.** The device puts it in its `hello` (`"proto":1`). A
device that sends no `proto` is version 0 (the firmware as of December 2026),
and the differences are listed in [Version 0](#version-0).

The short version: newline-terminated JSON objects, one per line, the same
messages over USB serial and over a WebSocket on the LAN. Every message has a
`type`. Unknown types and unknown fields are ignored on both sides, so new
fields can be added without bumping the version.

## Transports

### USB serial

The board's CH340 shows up as `/dev/ttyUSB*` on Linux and
`/dev/cu.usbserial-*` (or `cu.wchusbserial*`) on macOS. USB vendor:product
`1a86:7523`.

- **115200 baud, 8N1, no flow control.** One JSON object per line, ended by
  `\n`. A `\r` before it is ignored.
- Lines from the device that don't start with `{` are log output (boot
  messages, `[net] …`, `[stats] …`). Hosts ignore them or show them as logs.
- Opening the port toggles DTR/RTS, which can reset the ESP32 (it depends on
  the OS and the driver: on Linux the board sometimes keeps running). A host
  waits **2.5 s** after opening before its first `hello`, then repeats
  `hello` every 2 s until the device answers.
- USB needs no pairing. Whoever has the cable has the device.

**Why not 921600?** Measured on the board (classic firmware, December 6,
from Linux): a `hello` round trip takes 17–23 ms, and art lines of 5.0, 10.7
and 13.7 KB took 0.46, 0.96 and 1.23 s, which is the wire speed (0.44, 0.93
and 1.19 s at 10 bits a byte) plus a few ms. Nothing got dropped. Now-playing
updates are about 200 bytes a second, 2% of the link. The only big thing is
album art, once per track, and with the chunked transfer below it doesn't
block anything else. 921600 would cut a cover from about 1.5 s to 0.2 s, but
the ROM bootloader logs at 115200, CH340 clones vary at that speed, and
there's no flow control to catch a dropped byte while core 0 is drawing. So
it stays at 115200. If that ever changes, the device would advertise
`"baud":921600` in `hello` and switch after the host acknowledges; nothing
does that today.

### LAN

The device runs one small HTTP server on **port 80**:

| Path | Auth | What |
|---|---|---|
| `GET /api/status` | none | read-only health, see [Status](#status) |
| `POST /api/pair` | none | start or finish pairing, see [Pairing](#pairing-and-security) |
| `DELETE /api/pair` | token | forget the token used to call it |
| `GET /api/config` | token | the config, same as a `config` message |
| `POST /api/config` | token | change config keys, body is a `config` message |
| `GET /ws` | token in first message | WebSocket carrying the messages below |
| `GET /` | none | optional: the web config page (`web/index.html`), if the firmware embeds it |

- Tokens go in `Authorization: Bearer <token>` for HTTP. On the WebSocket
  the token goes in the host's first `hello` (browsers can't set headers on a
  WebSocket).
- Every response carries `Access-Control-Allow-Origin: *` and the device
  answers `OPTIONS` preflights with `Access-Control-Allow-Headers:
  Authorization, Content-Type` and `Access-Control-Allow-Private-Network: true`,
  so the web config page works from a `file://` or `http://` page.
- WebSocket: one text frame = one message, no trailing newline needed (a
  trailing `\n` is allowed). Frames from the host are masked, as the spec says.
  No fragmentation, no compression, no binary frames. Frames over 2,304 bytes
  are dropped. The device pings nothing; the host's `hello` every 30 s is the
  keepalive, and the device closes a socket that's been silent for 90 s.
- The device holds **one WebSocket at a time**. A new authenticated one
  replaces the old one (the old one gets a close frame with code 4000,
  "replaced"). An unauthenticated socket never replaces an authenticated one.
- HTTP bodies are at most 2 KB. One request at a time, `Connection: close`.

**mDNS:** `_tinymac._tcp` on port 80, host name `tinymac.local` (or
`tinymac-<id>.local` if there's more than one, see `id` below). TXT record:

| key | example | meaning |
|---|---|---|
| `proto` | `1` | protocol version |
| `fw` | `0.4.0` | firmware version |
| `id` | `a1b2c3` | last three bytes of the Wi-Fi MAC, hex. Stable, used to remember a device |
| `name` | `Tiny Mac` | what the user called it |

Hosts pick a device by `id` once paired, so a second Tiny Mac on the network
doesn't confuse them.

### Picking a transport

Sidecars try **USB first, then the LAN**: if a CH340 port exists and answers
`hello` within 12 s, use it. Otherwise browse `_tinymac._tcp` (falling back to
`tinymac.local`), connect to the paired `id`, or start pairing if there's no
token for it. If USB appears while on the LAN, switch to USB. One transport at
a time per host.

## Messages

Field types: `str` is UTF-8, `int`, `num` is a JSON number (int or float),
`bool`. "Optional" means a sender may leave it out and the receiver uses the
default.

Keep messages small. The device parses each one into a fixed 2 KB
ArduinoJson document, so a message over **2,304 bytes is dropped whole**
(art chunks are sized to fit). Strings the device shows get truncated on the
device to 63 bytes; hosts should trim titles to about 100 bytes before
sending, not more.

### Host → device

| type | fields | when |
|---|---|---|
| `hello` | `proto` (int, 1), `host` (str, a name for the host, e.g. `anthony-mbp`), `app` (str, e.g. `tinymac-linux/1.0`), `token` (str, LAN only), `logs` (bool, optional: send `log` messages over this link) | on connect, then every 30 s as a keepalive. The device answers every `hello` |
| `now` | `title`, `artist`, `album` (str), `pos`, `dur` (num, seconds), `playing` (bool), `art` (str, id, `""` = none), `player` (str, optional, e.g. `Spotify`), `vol` (num 0–1, optional) | on change and every 5 s while playing (every 1 s is fine too, the device doesn't care). `title:""` means nothing is playing. The device counts `pos` forward on its own |
| `art` | `id` (str), `size` (int, total JPEG bytes), `crc` (str, 8 hex digits, CRC-32 of the whole JPEG), `off` (int), `data` (str, base64 of bytes `off`…`off+n`) | only as an answer to `need_art`, one chunk per request |
| `brightness` | `level` (num 0–1), `source` (`builtin`, `external` or `ambient`), `screen` (`on`, `dim`, `off` or `locked`) | on connect and on change, at most twice a second |
| `time` | `epoch` (int, unix seconds), `offset` (int, seconds east of UTC) | optional. The device has NTP on Wi-Fi. If a host sends it, it overrides NTP for 10 minutes |
| `weather` | `place` (str), `temp`, `hi`, `lo` (int, in the device's units), `code` (int, WMO), `day` (bool), `days` (optional list of up to 3 `{code, hi, lo}`, tomorrow first) | optional. The device fetches Open-Meteo itself. A host's weather overrides it for 30 minutes. Without `days`, the board keeps the 3-day forecast it got from Open-Meteo |
| `config_get` | | asks for the config. Answer: `config` |
| `config` | any keys from [Config](#config) | sets those keys. Answer: `config` with every key, after saving |
| `log_level` | `on` (bool) | turns `log` messages on or off for this link |

### Device → host

| type | fields | when |
|---|---|---|
| `hello` | `proto` (int), `name` (str), `fw` (str), `id` (str), `caps` (list of str), `auth` (bool: this link may control the device; always true on USB), `heap`, `min_heap` (int, bytes), `art` (str, id of the art it has) | answer to every host `hello` |
| `cmd` | `cmd`: `playpause`, `next`, `prev`, `vol_up`, `vol_down` | the user pressed something. Volume only if the device has `vol` in `caps` |
| `need_art` | `id` (str), `off` (int, byte offset, 0 to start) | the last `now` named art the device doesn't have, or the next chunk of art in progress |
| `config` | every key in [Config](#config), with each password left out and `<key>_set` (bool) in its place (`wifi_pass_set`, `wifi2_pass_set`...) | answer to `config_get` and `config` |
| `error` | `for` (str, the type it's about), `msg` (str) | a message was understood but refused (bad key, not authorized) |
| `ota` | `state` (`none`, `idle`, `receiving`, `verifying`, `done`, `error`), `pct` (int), `msg` (str, optional) | when OTA state changes. `none` = this build can't update over the air |
| `log` | `msg` (str) | only on links that asked (`hello` with `logs:true`, or `log_level`). Over USB the plain-text lines are the log, so this is for the LAN |

`caps` lists what the device does, so hosts can skip what it doesn't:

| cap | meaning |
|---|---|
| `now` | shows now playing |
| `art` | wants album art (chunked, v1) |
| `cmd` | sends `cmd` |
| `vol` | sends `vol_up` / `vol_down` |
| `brightness` | follows `brightness` |
| `config` | answers `config_get` / `config` |
| `ota` | can update over the LAN |
| `wifi` | has Wi-Fi (NTP and weather of its own) |

### Album art

The device asks; the host never pushes art unasked.

1. The host sends `now` with `art: "<id>"`. The id is the first 12 hex digits
   of the JPEG's SHA-1, so the same picture always has the same id.
2. If the device doesn't have that id, it sends `need_art {id, off:0}`.
3. The host answers with one `art` chunk: at most **1,536 bytes** of JPEG
   (2,048 base64 characters), starting at `off`.
4. The device copies it into a buffer of `size` bytes (allocated on the first
   chunk, freed after decoding) and asks for the next `off`.
5. After the last chunk it checks the CRC-32. If it matches it decodes and
   stops asking. If it doesn't, it starts over once, then gives up on that id.
6. If a chunk doesn't arrive within 3 s the device asks for the same `off`
   again, up to 3 times. A `now` naming a different art id abandons the
   transfer.

The JPEG is baseline (not progressive), square, 120×120 or larger up to
160×160, at most **12,288 bytes**. The device decodes it with the ESP32 ROM's
TJpgDec, scales it and dithers it to 1 bit. A host that gets `need_art` for an
id it no longer has just ignores it.

Stop-and-wait looks slow, but the device's UART buffer is small and core 0 is
also drawing the screen, so a host that blasted 16 KB of base64 in one go
would lose bytes. One chunk is about 180 ms at 115200.

### Brightness

The host reports its own display; the device decides what to do with it.

- `level` is the host display's brightness, 0.0–1.0, read from the built-in
  panel (`builtin`), an external monitor over DDC/CI (`external`), or an
  ambient light sensor (`ambient`).
- `screen`: `on` normal; `dim` the host dimmed its display for idle; `off`
  the display is asleep; `locked` the session is locked or the screensaver is
  up.
- The device applies it only when `brightness_mode` is `host`:
  `backlight = clamp(level + brightness_offset, brightness_min, 1.0)`; for
  `dim` it uses half that, and for `off` or `locked` it goes to
  `brightness_min` (0 turns the backlight off). In `auto` the device uses its
  own light sensor (the CYD has an LDR on GPIO 34) and ignores `level` but
  still follows `off`/`locked`. In `fixed` it ignores the message.
- If the host disappears, the device goes back to its own setting after 60 s.

### Pairing and security

USB is trusted. The LAN isn't, so on the LAN:

- **Nothing but `GET /api/status` and `POST /api/pair` works without a
  token.** A WebSocket without a valid token in its `hello` gets a `hello`
  back with `auth:false` and everything else it sends is ignored. The device
  sends `cmd`, `config` and `log` only to authenticated links, so an
  unpaired client can't make the host skip tracks either.
- **Pairing:**
  1. Host: `POST /api/pair {"host":"anthony-laptop"}`. Device: `202
     {"pending":true,"ttl":120}`, and it shows a 6-digit code on its screen
     for 120 s ("Pair with anthony-laptop? 482 913").
  2. The user reads the code off the Tiny Mac and types it into the host.
  3. Host: `POST /api/pair {"host":"anthony-laptop","code":"482913"}`.
     Device: `200 {"token":"<32 hex>","id":"a1b2c3"}`, or `403` if the code
     is wrong. Five wrong codes end that pairing attempt.
  4. Host stores the token with the device `id` (Keychain on macOS,
     `~/.config/tinymac/tokens.json` mode 0600 on Linux, `localStorage` in the
     web page).
- The device keeps up to **4 tokens** in NVS (16 bytes each), oldest dropped
  first. Pairing over USB isn't needed; a USB host can send `config` with
  `forget_tokens: true` to clear them all.
- The sidecar trusts a device's `cmd` only on a link where the device proved
  it knows the token, which on the LAN means the link the sidecar opened with
  that token. A sidecar never listens on a port, so there's nothing on the
  host for anything else to talk to.
- There's no TLS: the ESP32 can't spare the ~40 KB of heap it costs next to
  the emulator. The token crosses the LAN in the clear, so someone already on
  the home network could sniff it and then control the Tiny Mac or skip
  tracks. That's the threat model: a home LAN, not a coffee shop. `wifi_pass`
  is write-only and never sent back.

### Status

`GET /api/status` (no auth), also useful for "is it there?":

```json
{"name":"Tiny Mac","fw":"0.4.0","proto":1,"id":"a1b2c3","uptime":5231,
 "heap":61234,"min_heap":48812,"wifi":{"ssid":"home","rssi":-58,"ip":"192.168.1.42"},
 "host":{"connected":true,"via":"usb"},"ota":"none"}
```

It deliberately doesn't include what's playing.

### Config

The same keys as `tinymac.cfg` (the `key=value` file on the microSD card or
LittleFS), so the file, the web page and the sidecars share one vocabulary.

| key | type | default | meaning |
|---|---|---|---|
| `name` | str | `Tiny Mac` | shown in mDNS and to hosts |
| `wifi_ssid` | str | | network to join. `""` turns Wi-Fi off |
| `wifi_pass` | str | | write-only |
| `wifi2_ssid` ... `wifi5_ssid`, `wifi2_pass` ... `wifi5_pass` | str | | more networks (Tiny Mac Classic); the strongest in range is joined |
| `place` | str | | weather place name, shown on screen |
| `lat`, `lon` | num | | weather location |
| `units` | `f` or `c` | `f` | temperature units |
| `disk` | `real` or `fast` | `real` | floppy speed in the emulator |
| `brightness_mode` | `host`, `auto` or `fixed` | `host` | see [Brightness](#brightness) |
| `brightness` | num 0–1 | `0.6` | the level in `fixed` mode, and the fallback |
| `brightness_offset` | num −1–1 | `0` | added to the host's level |
| `brightness_min` | num 0–1 | `0.05` | floor; 0 lets it turn the backlight off |
| `forget_tokens` | bool | | write-only, clears all LAN pairings |

A `config` message from a host sets any subset. The device answers with the
full `config` (or an `error` naming the bad key; it saves nothing if any key
is bad). Changing `wifi_ssid` or `wifi_pass` makes the device reconnect,
which drops a LAN link; the answer is sent first.

## No sidecar

Everything above is optional except `hello`. Without a host the device still
keeps time and weather over Wi-Fi. Pushing now playing by hand works too:

```sh
# USB, Linux (macOS: stty -f /dev/cu.usbserial-*, same idea)
stty -F /dev/ttyUSB0 115200 raw -echo -hupcl
printf '{"type":"now","title":"Hello","artist":"from a shell","playing":true}\n' > /dev/ttyUSB0
```

`-hupcl` keeps the board from resetting each time the shell closes the port
(the first open still resets it, so wait 3 s after the `stty`).

## Version 0

What the firmware spoke before this file (and what the classic firmware
still speaks until it's updated). Hosts detect it by `hello` without `proto`.

- LAN: a raw TCP socket on port **4242**, newline JSON, no HTTP, no pairing.
  mDNS `_tinymac._tcp` on 4242 with no TXT record.
- Art: one line, `{"type":"art","id":…,"jpeg":"<base64 of the whole JPEG>"}`,
  sent after `need_art {id}` (no `off`). The line can be 16 KB, so the device
  keeps an 18 KB line buffer.
- `wifi {ssid, pass}` instead of `config`, answered by `wifi {ok}`.
- The LVGL firmware (`firmware/`) also takes `config` with
  `day_brightness`, `night_brightness`, `night_from`, `night_to`,
  `color_art`.
- No `caps`, `id`, `brightness`, `config_get`, `error`, `ota` or `log`.

Sidecars still speak version 0 when the device does, so nothing breaks while
the firmware catches up.

## Firmware status

What the classic firmware (`firmware-classic/`) needs to get from version 0
to version 1, in order of value:

1. `hello` gets `proto`, `id`, `caps`, `auth`. Five lines.
2. Chunked art (`need_art` with `off`, `art` with `off`/`data`/`size`/`crc`),
   and the line buffer drops from 18 KB to 2.3 KB. The art buffer (≤12 KB) is
   only allocated during a transfer. This is a heap win of about 16 KB most
   of the time. It's the most urgent one: on the board on December 6, with Wi-Fi
   up, the heap was down to 7 KB free (largest block 4.6 KB) and every cover
   failed with "couldn't decode", even `fake_mac.py`'s 1.9 KB test JPEG. `Serial.setRxBufferSize(2560)` before `Serial.begin`, so one
   chunk fits while core 0 is drawing.
3. `brightness` and the `brightness_*` config keys.
4. `config_get` / `config` with the `tinymac.cfg` keys, replacing `wifi`
   (keep answering `wifi` for old hosts).
5. LAN: replace the raw socket on 4242 with the HTTP + WebSocket server on 80
   (handshake via mbedTLS SHA-1 and base64, both already in ROM), pairing with
   the code drawn over the emulator's screen, tokens in NVS, mDNS TXT record.
   Keep 4242 until the sidecars in the field are on version 1.
6. `log` over the WebSocket, and `ota: none` in status.

`tools/fake_device.py` implements all of version 1 and is the reference for
how each case should behave.
