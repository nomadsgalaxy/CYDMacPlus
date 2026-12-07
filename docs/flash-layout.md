# Flash layout for updates

The CYD has 4 MB of flash. Over-the-air updates want two app slots, so a bad update can fall back to the one that worked. That doesn't leave room for everything firmware-classic keeps in flash today, so something has to move. The proposed table is [`partitions-ota.csv`](partitions-ota.csv).

## What it has to hold

Measured on the `nomadsgalaxy/tiny-mac-run-real` branch, December 6:

| | Bytes |
|---|---|
| firmware-classic `classic512` today | 1,644,336 |
| the same with `lib/tinymac_update` linked in (HTTPS, SD, web server, OTA) | 1,717,760 (+73,424) |
| `classic` (320×240) with the updater | 1,713,552 |
| Mac Plus ROM with its header | 131,096 |
| System 3.2 boot floppy with its header | 823,296 |

## The proposal: two app slots, ROM in flash, disk on the card

```
0x000000  bootloader, partition table
0x009000  nvs       20 KB
0x00E000  otadata    8 KB
0x010000  app0     1.875 MB  (1,966,080)
0x1F0000  app1     1.875 MB
0x3D0000  macrom   132 KB    (ROM + header, memory-mapped as today)
0x3F1000  config    60 KB    (LittleFS, tinymac.cfg)
```

- Each slot leaves 248,320 bytes (12.6%) free over today's `classic512` build with the updater in it.
- Updates only ever write the spare app slot. `macrom`, `config` and NVS are never touched, so the ROM, Wi-Fi and touch calibration survive every update.
- The ROM stays memory-mapped from flash, since there's no RAM to hold 128 KB of it. `macrom` is 0x21000 rather than 0x30000 to fit the slots, and the ROM image is 0x20018, so it still fits.
- The System disk moves to the microSD card. That's the cost. umac's `disc_descr_t` already takes `op_read`/`op_write` callbacks, so the firmware reads 512-byte sectors from the file on demand instead of mapping the partition. As a bonus, the disk can be writable. The card is on VSPI (CS 5, SCK 18, MISO 19, MOSI 23), apart from the panel's bus. Today `net.cpp` borrows the HSPI host for it before touch starts, and that has to change to a dedicated host if the card stays mounted while the Mac runs.
- `config` shrinks from 64 KB to 60 KB. That's still 15 LittleFS blocks for a file that's a few hundred bytes.

If the build grows past the slot, there are cheap wins before the layout changes: `-O2` only on `lib/umac` (the 68000 core is the part that needs it) and `-Os` everywhere else, and dropping the web server if the LAN push moves onto the existing TCP 4242 link.

## Alternative: keep the disk in flash, with a recovery app

If the disk has to stay in flash (no card), give up A/B and use a small factory app as the fallback:

```
0x010000  factory   1.06 MB  (recovery: Wi-Fi, SD and HTTPS updater only)
0x120000  ota_0     1.75 MB  (1,835,008: 117,248 free over 1,717,760)
0x2E0000  macrom    192 KB
0x310000  macdisk   832 KB   (an 800K floppy; no room for a 1.44 MB one)
0x3E0000  config    128 KB
```

The recovery app is an estimate: a bare Arduino build with Wi-Fi, TLS, SD, the web server and OTA came to 1,030,037 bytes, plus a few KB for text on the panel. The downsides: only 6% headroom in the main slot, a second firmware to build and maintain, and a failed update drops you into recovery rather than back to the version that worked.

I'd go with the first layout.

## Changing layouts

Going from today's table to this one is a USB flash with erase (the web flasher or `pio run -t upload` after `pio run -t erase`), because the app and data partitions move. After that, every update is over the air or from the card. The ROM has to be written again after that one erase, from the card or with `tools/prepare_assets.py`.
