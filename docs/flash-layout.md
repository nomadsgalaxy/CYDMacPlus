# Flash layout for updates

The CYD has 4 MB of flash. Over-the-air updates want two app slots, so a bad update can fall back to the one that worked, and that didn't leave room for everything the Classic firmware used to keep in flash. Something had to move. This is how I worked it out and what I picked. The table is [`partitions-ota.csv`](partitions-ota.csv), the same one as `firmware-classic/partitions.csv`, and the current sizes are in [`flash-and-ram.md`](flash-and-ram.md).

## What it has to hold

Measured on December 6, 2026, before the change:

| | Bytes |
|---|---|
| `classic512` at the time | 1,644,336 |
| the same with `lib/tinymac_update` linked in (HTTPS, SD, web server, OTA) | 1,717,760 (+73,424) |
| `classic` (320×240) with the updater | 1,713,552 |
| Mac Plus ROM with its header | 131,096 |
| System 3.2 boot floppy with its header | 823,296 |

## The layout: two app slots, ROM in flash, disk on the card

```
0x000000  bootloader, partition table
0x009000  nvs       20 KB
0x00E000  otadata    8 KB
0x010000  app0     1.875 MB  (1,966,080)
0x1F0000  app1     1.875 MB
0x3D0000  macrom   132 KB    (ROM + header, memory-mapped as today)
0x3F1000  config    60 KB    (LittleFS, tinymac.cfg)
```

- Each slot left 248,320 bytes (12.6%) free over that `classic512` build with the updater in it.
- Updates only ever write the spare app slot. `macrom`, `config` and NVS are never touched, so the ROM, Wi-Fi and touch calibration survive every update.
- The ROM stays memory-mapped from flash, since there's no RAM to hold 128 KB of it. `macrom` is 0x21000 rather than 0x30000 to fit the slots, and the ROM image is 0x20018, so it still fits.
- The System disk moved to the microSD card. That was the cost. umac's `disc_descr_t` takes `op_read`/`op_write` callbacks, so the firmware reads 512-byte sectors from the file on demand instead of mapping a partition, and as a bonus the disk is writable. The card has the ESP32's HSPI host to itself (CS 5, SCK 18, MISO 19, MOSI 23), apart from the panel's bus, and touch is bit-banged, so the card stays mounted while the Mac runs.
- `config` shrank from 64 KB to 60 KB. That's still 15 LittleFS blocks for a file that's a few hundred bytes.

When a build gets close to the slot, there's a cheap win before the layout has to change: `-O2` only on `lib/umac` (the 68000 core is the part that needs it) and `-Os` everywhere else. The `classic512` build already does that, since Bluetooth went into it.

## The alternative: keep the disk in flash, with a recovery app

If the disk has to stay in flash (no card), give up A/B and use a small factory app as the fallback:

```
0x010000  factory   1.06 MB  (recovery: Wi-Fi, SD and HTTPS updater only)
0x120000  ota_0     1.75 MB  (1,835,008: 117,248 free over 1,717,760)
0x2E0000  macrom    192 KB
0x310000  macdisk   832 KB   (an 800K floppy; no room for a 1.44 MB one)
0x3E0000  config    128 KB
```

The recovery app is an estimate: a bare Arduino build with Wi-Fi, TLS, SD, the web server and OTA came to 1,030,037 bytes, plus a few KB for text on the panel. The downsides: only 6% headroom in the main slot, a second firmware to build and maintain, and a failed update drops you into recovery rather than back to the version that worked.

I went with the first layout.

## Changing layouts

A board on the old table needs one USB flash with erase to get to this one (the web flasher, or `pio run -t erase` and then `pio run -t upload`), because the app and data partitions moved. After that, every update is over the air or from the card. The erase takes the ROM with it, so the board copies it from the card again at the next power-up (or write it with `tools/prepare_assets.py --flash`).
