# Bluetooth keyboard and mouse

The Tiny Mac Classic can use a Bluetooth keyboard and mouse, one of each at a time. It's a separate firmware, **Tiny Mac Classic with Bluetooth** (`tinymac-classic512-bt.bin` in the releases, or that choice in the web flasher), because the Bluetooth stack takes room the ordinary firmware needs for the Mac.

## What you need

- A **Bluetooth LE** (Bluetooth Smart, "BLE") keyboard or mouse. Most made in the last few years are. Ones that only do classic Bluetooth won't show up.
- About 1 MB free on the card. The Bluetooth stack takes about 60 KB of the board's RAM, so the Bluetooth firmware keeps most of the Mac's memory on the card (`ram_cache` 32): in `/tinymac/scratch.bin`, which it makes itself, or in the scratch partition if the card has one ([sd-card.md](sd-card.md#partitions)).

Tested so far (December 2026): My BLE keyboard pairs, types and reconnects by itself after a restart. The keypad and the Shift-prefixed keypad keys were checked key by key in the Calculator desk accessory. A Bluetooth mouse hasn't been tried with real hardware yet: the mouse path was proven with an emulated one, `firmware-classic/tools/bt_test_mouse.py` running on a Linux laptop's Bluetooth (BlueZ), which paired, moved the pointer and opened the Apple menu with a click.

## Pairing

1. Put the keyboard or mouse in pairing mode (usually a button held for a few seconds until a light blinks).
2. On the Tiny Mac, press the **B** button on the back briefly, then **Bluetooth**.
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
| `bt_keyboard` | `on` or `off` | `on` (the Bluetooth firmware only) |
| `ram_cache` | KB of the Mac's memory kept on the board | 32 with Bluetooth. More doesn't fit |
| `ram` | the Mac's memory: `128K`, `256K`, `512K`, `1M` or `2M` | `2M` with Bluetooth (it's on the card anyway), `128K` without |

## How fast

With Bluetooth on and the 2 MB Mac, Now Playing runs at about 90% of a Mac Plus and the Finder at about 10% (it keeps going to the card for memory, and [flash-and-ram.md](flash-and-ram.md) has the numbers). The Bluetooth stack needed 6 KB of the fast internal memory the 68000's busiest instructions run from, so 83 of them (2.5% of what the Mac runs) run from flash instead, and the radio shares the flash cache with the Mac.
