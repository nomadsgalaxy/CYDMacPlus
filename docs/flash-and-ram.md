# Flash and RAM on the Tiny Mac Classic

The 2USB CYD is an ESP32-D0WD-V3 with 4 MB of flash, 320 KB of RAM and no PSRAM. Here's where both go with the `classic512` build (December 2026), how I made room for Bluetooth, and what that cost. The sections are in the order I did the work, so the later ones have the newer numbers.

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
| 68000 opcode table | 136 KB (256 KB before December 2026, see below) |
| Other read-only data | about 240 KB |
| IRAM code | 101 KB |
| Built-in fonts, icons, the portal page | about 10 KB |

The fonts and icons stay built in: the screens that show up without a card (insert a disk, the Wi-Fi setup, the touch check) need them, and at under 1% of the image they're not worth a card round trip.

The ROM can't move to the card either. The 68000 runs it in place from memory-mapped flash. There's no RAM for a 128 KB copy, and the card is far too slow to fetch instructions from. The macrom partition is only written when the card's ROM (or the firmware's patches to it) change, never when a card is pulled.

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

## What Bluetooth had to work with

This is the plan from before Bluetooth went in. The Bluetooth build (`classic512-bt`) ended up using paged guest RAM, and the sections after this one have what it measured.

Flash was fine: a BLE HID host (NimBLE plus the controller) is roughly 250 to 300 KB of code, and the image had about 265 KB of room after the table shrink. The loader layout would give a lot more.

RAM was the wall. The BLE controller and the NimBLE host need roughly 50 to 70 KB. With BT off, the IDF hands the controller's reserved RAM back to the heap, which is part of why the Mac fits at all. With Wi-Fi joined and the 128K Mac running there was about 10 KB left, so Bluetooth needed RAM freed first:

- **Paged guest RAM** (`ram_cache`, December 2026) puts the Mac's memory on the card's scratch partition with a smaller cache in SRAM. Measured with Wi-Fi joined, in Now Playing:

  | `ram_cache` | Free heap (largest block) | Page faults once running | Speed |
  |---|---|---|---|
  | 0 (all in SRAM) | 6 KB (4.6 KB) | none | 101% of a Plus |
  | 64 KB | 50 KB (47 KB) | 0/s | not re-measured* |
  | 48 KB | 67 KB (63 KB) | 0/s | not re-measured* |
  | 32 KB | 81 KB (78 KB) | 0/s | 101% |

  \* 64 and 48 KB were measured before the write-table change below, at 86 to 88% like everything else then. With no faults once running, they should match the 32 KB row.

  Launching the Finder takes about 20 s with 32 KB instead of 10 s, while 30-ish pages a second come off the card. The cache counts against the 106 KB of the Mac's RAM outside the screen, so 96 KB saves only about 10 KB.

  The checks paging needs cost every memory access a little: about 7% of the Mac's speed (101% of a Plus, was about 110%), paged or not. Writes go through their own page table, so marking pages dirty costs nothing after a page's first write. A dirty bitmap updated on every write cost 20%.
- **Wi-Fi off while Bluetooth is on** would free about 51 KB. That was the fallback if paging didn't work out.

## Moving more to the card (December 2026)

The question was whether more could live on the card. I measured the Bluetooth build (`classic512-bt`, the card's `ram=1M`) first:

| | Bluetooth build |
|---|---|
| Image | 1.79 MB of the 1.875 MB slot, 91 KB free (the normal build has 235 KB free) |
| Static RAM | 83 KB (normal build 73 KB) |
| Heap at power-up | 179 KB |
| After Wi-Fi joins | 114 KB |
| After Bluetooth starts | 85 KB |
| After the Mac (26 KB cache, 22 KB framebuffer, 10 KB page tables) | 23 KB |
| After mDNS and the LAN servers | 8 KB |
| Running | about 8.6 KB, lowest 1 to 1.5 KB |

**Nothing static is worth moving.** The fonts, icons, the portal page and the GitHub CA roots add up to about 25 KB, and all of it is read-only data in flash, which costs no RAM. On the card it would free a little flash and cost RAM to load back, which is backwards here. The ROM and the 68000's opcode table stay in flash too: the 68000 reads them all the time, and the card is far slower.

**The card already holds the thing that matters: the Mac's RAM.** That's where the time goes. In the Finder, the BT build was running at 5 to 9% of a Plus. The Finder's idle loop touches 29 pages (the system and application heaps, and the top of the stack), but only 18 of the 26 cache frames are free (8 are pinned low memory), so every lap faults. That's about 500 card reads a second, taking 800 ms of every second. Now Playing fits in the cache and runs at about 80% with no faults. A 128K Mac doesn't help: its Finder also runs 29 pages through a 32 KB cache, at 17%.

So I made the faults cheaper:

- The card runs at 20 MHz instead of 10. CRC is on, so a bad transfer is retried rather than used, and a card that won't start at 20 falls back to 10. The card's pins go through the GPIO matrix, which tops out around 26 MHz for reads, so 40 isn't an option.
- A page (two sectors) comes in with one multi-block read instead of two single ones.

Measured on the board, BT build, two runs each:

| | Before | After |
|---|---|---|
| Card time per page in | 1.43 ms | 0.91 ms |
| Finder, idle | 5 to 9% of a Plus | 13% |
| Now Playing | 78 to 80% | 80 to 84% |
| Mac power-on to Now Playing | 27.4 s | 21.6 to 22.3 s |
| Free heap running | 8.6 KB | 8.6 KB |
| Image | 1,875,104 B | 1,875,488 B |

The Finder is still slow at 13%. Stopping its faults would take about 12 KB more cache, and with Wi-Fi and Bluetooth both up there isn't 12 KB to give.

What didn't help, so it isn't in:

- **-O2 for `main.cpp` and `paging.cpp`** (everything at -O2 doesn't fit the slot: 1.98 MB). Now Playing went to 73 to 76%, the Finder stayed at 13%. The bigger code probably misses the flash cache more. Whatever holds the BT build at 80% isn't -Os, and it isn't paging either, since Now Playing has no faults. Bluetooth's interrupts and the flash bus it shares are the suspects. Not measured.

**The low heap mark is Wi-Fi, not the weather.** A failed-allocation hook showed the lowest points are the Wi-Fi driver's receive buffers (2,308 bytes each, up to 32 of them) taking whatever is free and dropping frames when there's nothing left, about 15 a second here. Every allocation in our code checks for failure, so it means dropped packets, not a crash. Arduino hard-codes the 32 dynamic buffers in `WiFiGeneric.cpp`, so capping them means initialising Wi-Fi ourselves.

## A 2 MB Mac on the Bluetooth build (December 2026)

The plan: give the Mac 2 MB, treat everything on the card as expendable, and make sure the Wi-Fi companion and `http://tinymac.local` work on the Bluetooth build.

The page tables were the problem. Each 1 KB page had two pointers (reads and writes) and a 2-byte frame number: 10 KB for 1 MB, 20 KB for 2 MB. Now each page has one 16-bit entry, a frame number plus a "mapped for reads" and a "mapped for writes" bit, and the frames are one small table of pointers (`umac_ram_map` and `umac_ram_frames` in `lib/umac/include/machw.h`). 2 MB costs 4 KB of tables. The extra lookup didn't cost speed: with the 128K Mac all in SRAM (ordinary build), Now Playing measured 82-83% against 72% before, the same day on the same board.

The memory that saved, and 8 KB more, now stays free for Wi-Fi: the Bluetooth build leaves the paging cache everything above 30 KB of free heap (it was 22). Wi-Fi needs it: with ~9 KB free, the driver had no buffers for incoming ACKs and every send stalled.

Measured on the board, Bluetooth build, Wi-Fi joined:

| | 1 MB, before | 2 MB, now |
|---|---|---|
| Cache in SRAM | 26 KB | 23 KB |
| Free heap, running | ~9 KB (lowest ~1 KB) | ~17.5 KB (lowest 2.7-3.2 KB) |
| `http://tinymac.local` (5.7 KB) | stalls after 1-3 KB | whole page in 0.6-1.5 s |
| Wi-Fi companion | 35 s to connect, then dropped, no art | connects in 1 s, art (2.9 KB) and brightness work |
| Now Playing | 80-90% | 90-91% |
| Finder, idle | 13% | 10-11% |
| Mac power-on to Now Playing | ~21.5 s | ~36 s |

So 2 MB costs the Finder a few points and the boot about 14 s. The boot time is the ROM testing all 2 MB, which here means a trip to the card for every page. Writing back only the pages that aren't all zeros didn't help, because the test writes patterns, not zeros.

Pulling the card with the Mac's memory on it (simulated with `{"type":"_card","out":true}`, which also fails the paging reads, while the Finder was paging): "The Card Is Out" came up, and when the card was back the board restarted into Now Playing. The same in Now Playing. NVS was read before and after: all 80 keys (settings, Wi-Fi, calibration, the pairing) had the same values. A real card pull still needs trying by hand.

The first real pull (v0.1.13, 2 MB, Bluetooth) showed "The Card Is Out" but never restarted when the card went back. The card itself was stuck: it answered CMD0, CMD8 and the OCR read, then said busy to every ACMD41, for 8 s and more and across resets, so the SD driver (which waits 1 s) never mounted it. Cutting the board's power for 40 minutes didn't wake it either. Taking the card out and pushing it back in firmly did, so it was the seating, not the card. What changed after that:

- The pull shows the grey desktop and blinking floppy, like the insert-disk screen, and so does a power-up with no card on the Bluetooth build (it used to stop with "Bluetooth keeps the Mac's memory on the card").
- While the card is out, the board looks for it with its own SPI commands at 400 kHz instead of `SD.begin()`, whose mount needs about 9 KB of heap in one piece that the Mac's paging and Wi-Fi may not leave. Two looks in a row that find the card awake, and the board restarts and boots the Mac from it.
- A card that answers but stays busy for 6 s gets "The card didn't wake up. Unplug Tiny Mac for a moment, then plug it in."
- `{"type":"_card","out":true}` now cuts the card's data line inside the ESP32 (it reads high, like an empty slot) instead of only setting a flag, so the SD driver meets what a real pull gives it.

Then three real pulls by hand, card out 10 s each time, all fine: in Now Playing, in the Finder (the pull came in the middle of a page read), and with the Linux companion connected over Wi-Fi. Each time the floppy came up within a few seconds, the card was seen awake 7-19 s after the pull (as soon as it was back in), the board restarted, Bluetooth came back with the pairing, the companion reconnected 10 s after the restart, and Now Playing was back 36 s after the Mac powered on.

Typing on the Bluetooth keyboard in the Finder lagged a second or more a key. The keys went to the Mac once per pass of the emulator loop, 100 ms of the Mac's time, which at the Finder's 10% is about 0.9 s, and a keystroke is two events (down and up). Now they go every 5 ms of the Mac's time. Measured with `{"type":"_keys","b":[...]}` (raw Plus keyboard bytes over USB), Finder idle at 10%:

| | before | now |
|---|---|---|
| a key event reaching the Mac | ~920 ms | 30-115 ms |
| five keystrokes typed quickly | 9.3 s | 0.9 s |

What's left is the Finder itself running at 10% while it pages. The BLE link adds at most one connection interval (about 50 ms).

## Making it faster (December 2026, v0.1.21)

Every number here is from the board (Wi-Fi joined, sound on, the 2 MB Mac, the same card), two runs each with the same script: Now Playing for a minute, Command-Q to the Finder, the Finder idle for a minute, then three rounds of selecting the disk, Command-O and Command-W. The speed is guest time over real time, as the stats line prints it.

**Bluetooth build:**

| | v0.1.20 | v0.1.21 |
|---|---|---|
| Now Playing | 63% | 99-101% |
| Finder, idle | 6% | 14% |
| Finder, opening windows | 4-5% | 11-12% |
| Mac power-on to Now Playing | 66-69 s | 45 s |
| Page cache | 20 KB | 23 KB |
| Lowest free heap | 2.0 KB | 5.9-6.9 KB |

**Normal build** (no Bluetooth, so a 64 KB cache and nothing pages once it's running):

| | v0.1.20 | v0.1.21 |
|---|---|---|
| Now Playing | 81% | 122% |
| Finder, idle | 79% | 113% |
| Finder, opening windows | 71% | 104% |
| Mac power-on to Now Playing | 65 s | 45 s |

Where the time went on the Bluetooth build, before:

| | Now Playing | Finder, idle |
|---|---|---|
| Waiting on the card (page faults and write-backs) | 9% | 88% |
| Flash cache misses (the 68000's handlers and the ROM run from flash) | about a quarter | (hidden behind the card) |
| Sound | under 0.1% | under 0.1% |
| The panel, Wi-Fi, Bluetooth, the LAN | on core 0, not the Mac's | |

What made the difference, in the order it went in:

- **Write-backs of unchanged pages are skipped.** A page is hashed when it's first written and again when it's evicted, and if it's back to what it was the card already has it. The Finder does that all the time: its write-backs went from 120 to under 50 a second.
- **A page is written with one command** (CMD25) instead of two single-block writes.
- **4 pinned pages, not 8.** The clock uses the other 4 better.
- **newlib out of IRAM.** Arduino's prebuilt SDK assumes PSRAM and puts all of libc in IRAM. `tools/iram_ld.py` links with a copy of its `sections.ld` that leaves the time, stdio and parsing code in flash: 11 KB of IRAM back, which put the 87 hot 68000 handlers the Bluetooth build had been running from flash back in IRAM.
- **An instruction-fetch window.** Opcode and immediate fetches read straight from a pointer to the ROM or to the RAM page under the PC, instead of the full memory decode and page lookup every time.
- **Flash at 80 MHz** instead of the board definition's 40, which took Now Playing from 76% to 100%. Still DIO: QIO bootloops this board's flash.
- **Smaller BLE pools** (2 connections, 8 ACL buffers, 8 msys blocks): 3.5 KB more heap after Bluetooth starts, so 23 KB of cache instead of 19, and the Finder went from 10% to 14%.
- **Arduino's Wi-Fi event task on core 0**, off the 68000's core.

What didn't help, so it isn't in:

- **The card at 40 MHz** (VSPI through the pins' own IO_MUX, the panel moved to HSPI). It mounted and ran fine, and changed nothing: a page still takes 0.94 ms. The time is the card's access latency and the driver's command overhead, not the clock.
- **Random replacement** instead of the clock: worse in the host bench (`tools/hostbench`), 4% in the Finder against 7%.
- **A compressed cache tier.** The Finder's hot pages are code and heap data that zlib only gets down to about 950 bytes of 1,024.
- **512-byte pages.** They'd only pay off near the Finder's working set (about 28 KB instead of 38), and the page map doubles to 8 KB.

**The Finder on the Bluetooth build is still slow** because its idle loop cycles through about 32 pages and the cache holds 19 of them, so a clock (or any LRU-like scheme) misses on nearly every lap. The bench puts the knee at about 36 KB of cache: below it the Finder stays around 10-20%, above it the Finder runs at Now Playing's speed. With Wi-Fi and Bluetooth both up there isn't 13 KB more to give. A 128K or 512K Mac doesn't change that much (its Finder loop is about the same size), so the 2 MB stays.

## Bluetooth as a setting (December 2026, v0.1.23)

Since v0.1.23 there's one `classic512` firmware with Bluetooth built in, and `bluetooth=on|off` in `tinymac.cfg` (or the settings page) switches it. It's off by default. One image instead of two was possible because the Bluetooth stack's RAM can be handed back at boot, and the flash and IRAM it takes either way were already paid for by the old Bluetooth build.

What `bluetooth=off` gets back, all at boot, right after `tinymac.cfg` is read:

- `esp_bt_mem_release()` gives the heap the BLE controller's reserved RAM, plus NimBLE's statics. `tools/iram_ld.py` links NimBLE-Arduino's `.bss`, `.data` and COMMON into the SDK's `_nimble_bss`/`_nimble_data` ranges, which is what that call releases. That's 5 KB that would otherwise stay put whether Bluetooth runs or not.
- NimBLE never starts, so there are no BLE pools, no host task and no reconnect task.
- The paging cache then gets the normal build's 64 KB instead of Bluetooth's 23 KB, and the Wi-Fi reserve goes back to 12 KB.

What stays the same either way: the image, 1,907,504 bytes of the 1,966,080-byte slot (57 KB free), and the IRAM the Bluetooth controller's code takes. The 68000's hot handlers all fit in IRAM next to it, so the CPU side is the same as the old Bluetooth build. Building `src/` at `-O2` left only 4 KB of the slot, and that image bootlooped before printing anything, so everything but the 68000 core stays `-Os`.

The memory can only be handed back before Bluetooth starts, and only once, so a change takes effect after a restart. The settings page restarts the board itself: the Mac finishes its slice, so no disk write is cut short, and Wi-Fi goes off before `ESP.restart()` (see "Card back" in the git log for why).

Measured on my board, same card, Wi-Fi joined, sound on, the 2 MB Mac, two runs each with the v0.1.21 script (Now Playing for a minute, Command-Q, the Finder idle for a minute, three rounds of selecting the disk, Command-O and Command-W). "Normal" is v0.1.22's `classic512`, the build with no Bluetooth at all, measured the same day:

| | v0.1.22 `classic512-bt` | v0.1.23, `bluetooth=on` | v0.1.23, `bluetooth=off` | v0.1.22 normal |
|---|---|---|---|---|
| Now Playing | 102% | 104% | 113% | 110% |
| Finder, idle | 14% | 14% | 105% | 107% |
| Finder, opening windows | 11% | 11% | 99-100% | 101% |
| Board power-up to the Mac's power-on | 23.5-23.8 s | 23.8-23.9 s | 19.9-22.7 s | 23.0 s |
| Mac power-on to Now Playing | 45.3 s | 45.4-45.6 s | 44.4 s | 43.9-44.3 s |
| Heap after `tinymac.cfg` | 177 KB (Bluetooth's held) | 177 KB | 223 KB | 226 KB at boot |
| Heap after the Mac | 30.8 KB | 30.7 KB | 55.6 KB | 56.3 KB |
| Page cache | 23 KB | 23 KB | 64 KB | 64 KB |
| Free heap, running | 13.7-16.6 KB | 14.2-17.4 KB | 41.0-41.5 KB | 41.7-42.2 KB |

Most of the time to the Mac's power-on is joining Wi-Fi, which varies by a few seconds a run. Now Playing has no page faults in any of these, so the 3% between `bluetooth=off` and the normal build is run to run, not paging. The doc's earlier 122% for the normal build was v0.1.21 on another day; it measured 110% today.

The cache stops at 64 KB with Bluetooth off, the same as the normal build. There's room for about 25 KB more, but nothing measured here would use it: the Finder's loop fits (the bench puts its knee at about 36 KB), and the rest stays free for Wi-Fi, TLS and the art.

With Bluetooth on, it pairs, reconnects after a restart, and a mouse moves the pointer (checked with `tools/bt_test_mouse.py`), and the pairings survived `off`, `on`, `off` again.
