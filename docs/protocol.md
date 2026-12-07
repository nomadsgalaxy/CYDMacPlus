# Mac ↔ Tiny Mac protocol

One JSON object per line, `\n` at the end, both directions. Over USB it's
115200 8N1. Over Wi-Fi it's a TCP connection to port 4242 on the board, which
advertises itself as `_tinymac._tcp` (host name `tinymac.local`). The same
lines work on both.

The board also prints log lines that don't start with `{` (boot info, heap
reports). The Mac ignores those.

## Mac → board

| type | fields | notes |
|---|---|---|
| `hello` | | board answers with its own `hello` |
| `time` | `epoch` (unix seconds), `offset` (seconds east of UTC) | sent on connect and every 30 s; drives the clock and night dimming |
| `now` | `title`, `artist`, `album`, `pos`, `dur` (seconds), `playing`, `art` (id) | every second. Empty `title` = nothing playing. The board counts `pos` forward on its own between frames |
| `art` | `id`, `jpeg` (base64) | 120×120 baseline JPEG, at most 12 KB before base64. Sent when the art changes and whenever the board asks |
| `weather` | `place`, `temp`, `hi`, `lo`, `code` (WMO), `day` (bool) | every 15 minutes, from Open-Meteo |
| `config` | `day_brightness`, `night_brightness` (%), `night_from`, `night_to` (hour), `color_art` | any subset; the board saves it |
| `wifi` | `ssid`, `pass` | saved on the board, which then joins. Empty `ssid` turns Wi-Fi off |

## Board → Mac

| type | fields | notes |
|---|---|---|
| `hello` | `name`, `fw`, `heap`, `min_heap`, `lv_free`, `art` | free heap numbers in bytes; `art` is the id it has loaded |
| `cmd` | `cmd`: `playpause`, `next`, `prev` | buttons, tapping the art, swiping |
| `need_art` | `id` | the `now` frame named art the board doesn't have (after a reboot, say). Asked at most every 5 s per id |
| `wifi` | `ok` | reply to `wifi` |

The board drops any line over 18 KB, anything that isn't JSON, and unknown
types. `tools/fake_mac.py test` checks all of this against the simulator.
