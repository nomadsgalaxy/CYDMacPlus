# Flash and RAM on the Tiny Mac Classic

The 2USB CYD is an ESP32-D0WD-V3 with 4 MB of flash, 320 KB of RAM and no PSRAM. Here's where both go with the `classic512` build (December 2026), and what that leaves for new things like Bluetooth.

## What already lives on the card

The Mac's own software never touches the firmware: the ROM comes from `/tinymac/macplus.rom`, the System and the Now Playing app are on `/tinymac/system.dsk`, and the logo is `/tinymac/logo.png`. What's left in flash is almost all code.

## Flash

| Partition | Size | What |
|---|---|---|
| bootloader, partition table, NVS, otadata | 64 KB | |
| app0, app1 | 1.875 MB each | the firmware, A/B so an update can roll back |
| macrom | 132 KB | the patched ROM, executed in place |
| config | 60 KB | LittleFS for `tinymac.cfg` without a card |

That's the whole 4 MB, so the app slots can't grow while there are two of them.

Inside a 1.70 MB image:

| | Size |
|---|---|
| Code | about 1.20 MB: Wi-Fi 110 KB, mbedTLS 83 KB, lwIP 59 KB, the 68000's instruction handlers 150 KB, then Arduino, the IDF and the Tiny Mac's own code |
| 68000 opcode table | 136 KB (was 256 KB before December 2026; see below) |
| Other read-only data | about 240 KB |
| IRAM code | 101 KB |
| Built-in fonts, icons, the portal page | about 10 KB |

The fonts and icons stay built in: the screens that show up without a card (insert a disk, the Wi-Fi setup, the touch check) need them, and at under 1% of the image they're not worth a card round trip.

The ROM can't move to the card either. The 68000 runs it in place from memory-mapped flash; there's no RAM for a 128 KB copy, and the card is far too slow to fetch instructions from. The macrom partition is only written when the card's ROM (or the firmware's patches to it) change, never when a card is pulled.

**The opcode table.** Musashi, the 68000 core, decodes every instruction through a table with one entry per opcode: 65,536 function pointers, 256 KB. There are only 1,967 different handlers, so `tools/compact_jump_table.py` rewrites the table as the handlers once each plus a 16-bit index per opcode. That's 136 KB, and 123 KB back in each app slot.

**If that's not enough.** A small loader app plus one big app slot would give the firmware about 2.9 to 3.3 MB. Updates would be staged on the card and installed by the loader, with the previous image kept on the card for rollback. The loader has to carry Wi-Fi and TLS to stay recoverable without a computer, so it's about 700 KB, not tiny. It's a big change to the update path, so it waits until something actually needs the room.

## RAM

| | Free heap |
|---|---|
| At power-up | about 216 KB |
| After the card is mounted | about 205 KB |
| After Wi-Fi joins | about 155 KB (Wi-Fi takes about 51 KB) |
| After the Mac's 128 KB (its framebuffer is part of it) | about 24 KB |
| Running, with Wi-Fi, NTP, the weather and the LAN server | about 10 KB, largest block about 4.5 KB |

Static RAM (code data and buffers) is about 74 KB of the 320 KB.

## What Bluetooth has to work with

Flash is fine now: a BLE HID host (NimBLE plus the controller) is roughly 250 to 300 KB of code, and the image has about 265 KB of room after the table shrink. The loader layout would give a lot more.

RAM is the wall. The BLE controller and the NimBLE host need roughly 50 to 70 KB. With BT off, the IDF hands the controller's reserved RAM back to the heap, which is part of why the Mac fits at all. With Wi-Fi joined and the 128K Mac running there's about 10 KB left, so Bluetooth needs RAM freed first:

- **Paged guest RAM** (`ram_cache`, December 2026) puts the Mac's memory on the card's scratch partition with a smaller cache in SRAM. Measured with Wi-Fi joined, in Now Playing:

  | `ram_cache` | Free heap (largest block) | Page faults once running | Speed |
  |---|---|---|---|
  | 0 (all in SRAM) | 6 KB (4.6 KB) | none | 101% of a Plus |
  | 64 KB | 50 KB (47 KB) | 0/s | not re-measured* |
  | 48 KB | 67 KB (63 KB) | 0/s | not re-measured* |
  | 32 KB | 81 KB (78 KB) | 0/s | 101% |

  \* 64 and 48 KB were measured before the write-table change below, at 86 to 88% like everything else then; with no faults once running they should match the 32 KB row.

  Launching the Finder takes about 20 s with 32 KB instead of 10 s, while 30-ish pages a second come off the card. The cache counts against the 106 KB of the Mac's RAM outside the screen, so 96 KB saves only about 10 KB.

  The checks paging needs cost every memory access a little: about 7% of the Mac's speed (101% of a Plus, was about 110%), paged or not. Writes go through their own page table, so marking pages dirty costs nothing after a page's first write; a dirty bitmap updated on every write cost 20%.
- **Wi-Fi off while Bluetooth is on** frees about 51 KB. The fallback if paging isn't on.
