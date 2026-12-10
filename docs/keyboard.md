# Bluetooth keyboard and mouse

The Tiny Mac Classic can use a Bluetooth keyboard and mouse, one of each at a time. It's off unless you turn it on, because the Bluetooth stack takes about 45 KB of the board's RAM that otherwise goes to the Mac.

## Turning it on

Put `bluetooth=on` in `tinymac.cfg` on the card, or set **Bluetooth keyboard and mouse** to on in the settings page ([`web/index.html`](../web/index.html), served at `http://tinymac.local`). The board sets Bluetooth's memory aside (or hands it to the Mac) when it starts, so a change takes effect after a restart: the settings page restarts it for you, and a change in `tinymac.cfg` counts at the next power-up. `bluetooth=off` puts it back.

Pairings stay in the board's own storage while Bluetooth is off, so turning it back on reconnects your keyboard without pairing again.

Up to v0.1.22 this was a separate firmware (`classic512-bt`). Boards running it update to the one `classic512` firmware like any other update, and come up with Bluetooth **off**, pairings kept: add `bluetooth=on` to keep using the keyboard.

## What you need

- A **Bluetooth LE** (Bluetooth Smart, "BLE") keyboard or mouse. Most made in the last few years are. Ones that only do classic Bluetooth won't show up.
- About 2 MB free on the card. With Bluetooth on, most of the Mac's memory is on the card (`ram_cache` 32): in `/tinymac/scratch.bin`, which the board makes itself, or in the scratch partition if the card has one ([sd-card.md](sd-card.md#partitions)).

Tested so far (December 2026): My BLE keyboard pairs, types and reconnects by itself after a restart. The keypad and the Shift-prefixed keypad keys were checked key by key in the Calculator desk accessory. A Bluetooth mouse hasn't been tried with real hardware yet: the mouse path was proven with an emulated one, `firmware-classic/tools/bt_test_mouse.py` running on a Linux laptop's Bluetooth (BlueZ), which paired, moved the pointer and opened the Apple menu with a click.

## Pairing

1. Put the keyboard or mouse in pairing mode (usually a button held for a few seconds until a light blinks).
2. On the Tiny Mac, press the **B** button on the back briefly, then **Bluetooth** (the button is only there with `bluetooth=on`).
3. It looks for keyboards and mice for a few seconds. Tap yours.
4. A keyboard: the screen shows a six-digit number. Type it on the keyboard and press Return. A mouse pairs by itself.

Paired devices have a check mark, and ones that are connected right now (which don't show up in a scan) are listed by address. Tap one to forget it. The Tiny Mac reconnects paired devices whenever they're on and in range (it checks every 15 seconds, so give a keyboard that's been asleep a moment).

Pairing isn't needed again after an update: the pairings are kept in the board's own storage, not on the card.

## The keys

The Mac Plus keyboard has fewer keys than today's, so:

| On your keyboard | On the Mac |
|---|---|
| ⌘ (Command), the Windows key, or Ctrl on a PC keyboard | Command |
| Option / Alt | Option |
| Shift, Caps Lock, letters, numbers, punctuation, Return, Tab, Space, Delete, the arrow keys | the same |
| The numeric keypad (digits, `.`, Enter, `+ - * / =`) | the Plus keypad's keys, and Num Lock is its Clear key |
| Escape | Command-period, the Mac's "stop" (Cancel in most dialogs) |
| Function keys | nothing |

The mouse moves the pointer, and any button is the Mac's one button.

## Settings

| Key | Values | Default |
|---|---|---|
| `bluetooth` | `on` or `off`. Takes effect after a restart | `off` |
| `ram_cache` | KB of the Mac's memory kept on the board | 32 with Bluetooth on. More doesn't fit |
| `ram` | the Mac's memory: `128K`, `256K`, `512K`, `1M` or `2M` | `2M` with Bluetooth on (it's on the card anyway), `128K` with it off |

## How fast

Measured on my board in December 2026 (v0.1.23, Wi-Fi joined, sound on, the 2 MB Mac):

| | Bluetooth off | Bluetooth on |
|---|---|---|
| Now Playing | 113% of a Mac Plus | 104% |
| Finder, idle | 105% | 14% |
| Finder, opening windows | 99-100% | 11% |
| The Mac's memory in the board's RAM | 64 KB | 23 KB |

With Bluetooth on, the Finder keeps going to the card for memory, because its working set doesn't fit in 23 KB. [flash-and-ram.md](flash-and-ram.md) has the numbers and why. Bluetooth's code still takes IRAM in both cases (it's linked in), but all of the 68000's hot instruction handlers fit next to it.
