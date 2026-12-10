# The microSD card

The Tiny Mac Classic firmware is a Mac Plus without its ROM or its System disk. Apple never released either, so nothing Apple-made comes with this project: not in the repo, the releases or the web flasher. You put your own on a microSD card, and the card works like the Mac's floppy: no card (or one without a usable disk) shows the "insert a disk" screen, and putting a card in starts the Mac.

## What goes on it

Format the card FAT32 (the first partition, see [Partitions](#partitions) below).

| Path | What | Needed? |
|---|---|---|
| `/tinymac/macplus.rom` | your Mac Plus ROM | the first time |
| `/tinymac/system.dsk` | the boot disk: a raw 400K, 800K or 1.44 MB floppy image (it starts with the letters `LK`) | yes |
| `/tinymac/logo.png` or `logo.bmp` | your logo for the Tiny Mac's own screens | no |
| `/tinymac/disks/` | more disks for the second drive: `.dsk` or `.img` (raw), `.image` or `.dc42` (DiskCopy 4.2) | no |
| `/tinymac.cfg` | settings, `key=value` lines | no |
| `/update/tinymac.bin` and `tinymac.sig` | a signed firmware to install at power-up | no |

`/tinymac.dsk` at the top of the card also works as the boot disk, for cards made before the `tinymac` folder.

### The ROM

A Mac Plus ROM, exactly 131,072 bytes. Its first four bytes are a checksum of the rest, and the board checks both:

| Revision | Checksum |
|---|---|
| v3 (the last one, and the one this was tested with) | `4D1F8172` |
| v2 | `4D1EEAE1` |
| v1 | `4D1EEEE1` |

Before patching it for the Tiny Mac's screen and memory, the board also checks that every byte it changes holds what a Mac Plus ROM has there, so a ROM it can't handle is refused instead of turned into garbage. v3 and v2 pass that check. v1 hasn't been tried.

The first time the board boots with a good ROM it keeps a patched copy in its own flash (the `macrom` partition, which updates never touch). After that the card only needs the disk. If the card's ROM changes, the copy is replaced at the next power-up. With no ROM on the card and none in flash, the screen shows a floppy with a blinking question mark. Touch and hold it for a reminder of what the card needs.

![A grey desktop with a floppy disk and a question mark: nothing on the card to start the Mac from.](screens/classic/no-disk.png)

To dump your own ROM you need a Mac Plus (or its two ROM chips and an EPROM reader). The chips are byte-interleaved: one holds the even bytes, the other the odd ones.

### The disk

`/tinymac/system.dsk` is a raw floppy image (no DiskCopy header). I tested it with the System 3.2 / Finder 5.3 "System Tools" 800K disk. The disk is writable, so the Finder can save its desktop and you can save files. Every write goes straight to the card.

`firmware-classic/tools/prepare_assets.py` makes the disk for you from a stock System disk: it adds the Now Playing app, makes it the startup application, and writes `build/assets-classic512/tinymac.dsk`, which you copy to the card as `/tinymac/system.dsk`.

![The Mac starting from the card: "Welcome to Macintosh." on the grey desktop.](screens/classic/boot-welcome.png)

### Pulling the card

The card works like the Mac's floppy, so you can pull it while the Mac runs. The Tiny Mac notices within half a second and presses Command-Shift-1 for you, the Mac's own eject key: the Mac puts the disk away and keeps running from memory. When it needs the disk again, it asks the way a Plus would, "Please insert the disk: System Tools". Put the same card back and it carries on.

Anything the Mac writes while the card is out (it tidies the disk as it ejects it) waits in memory, up to 4 KB, and goes onto the card when it comes back. It's only written if it's the same disk, unchanged: same size, and its volume header exactly as the Mac left it. A different card, or the same one edited on a computer in the meantime, is never written, and the Mac keeps asking for its disk until you put the right one back or restart. The ROM copy in the board's flash isn't touched by any of this.

### A second disk

The Mac has a second floppy drive. Press the B button on the back (briefly) while the Mac runs, and a list of the disks in `/tinymac/disks/` comes up: tap one to put it in, Eject to take it out. If a disk is already in, the board presses Command-Shift-2, the Mac's eject key for that drive, and puts the new disk in once the Mac has let go of the old one. You can also eject it from the Finder. The disk in the drive goes back in at the next start-up.

The first time a writable disk goes in, the board copies it to `<name>.bak` next to it (a few seconds for an 800K disk), since the Mac can write anything onto it. DiskCopy 4.2 images go in read-only: writing to one would leave its checksum wrong. Copy a disk as a plain `.dsk` to write to it.

### The logo

Optional. A PNG (any kind, transparency counts as white) or an uncompressed BMP (1, 8, 24 or 32 bits), any size. It's shrunk to fit, keeping its shape, and turned black and white at half brightness, in two sizes: 16×16 for the title bars and 48×48 for the start-up screen. Simple, high-contrast shapes come out best. Without one, the Tiny Mac draws its own little compact-computer icon.

This is for the Tiny Mac's own screens (start-up, Wi-Fi setup, the insert-disk screen). The menu bar inside the Mac comes from your ROM and System, as it would on a real one.

### Settings

`/tinymac.cfg` holds `key=value` lines, and `#` starts a comment. The keys and their defaults are in `firmware-classic/README.md` ("Settings"). A key in the card's file wins over what the board has saved, and a key left empty (`wifi_ssid=`) counts as not set, so the board's saved value or the setup screen decides. `wifi=off` turns Wi-Fi off. It's the zero-typing way to set up Wi-Fi:

```
wifi_ssid=Home
wifi_pass=hunter22
wifi2_ssid=Work
wifi2_pass=correct-horse
place=Philadelphia
lat=39.95
lon=-75.17
```

The board remembers up to five networks (`wifi_ssid` to `wifi5_ssid`, each with its `_pass`). At start-up it joins the strongest one in range, and if the network drops for two minutes it looks again, so it follows you between home and work. Networks joined from the setup screen are added to the list (newest first, and the oldest drops off past five). There, saved networks have a check mark: tap one to join it without typing, or to forget it.

## Partitions

A plain card with one FAT32 partition works, paged guest RAM included: without a scratch partition the board makes `/tinymac/scratch.bin` (1 MB) and pages the Mac's memory there. It needs the file's clusters in one run, which a card fresh from a computer gives. On a crowded card that's been written and erased a lot, copy everything off and back. A scratch partition at the end does the same job and doesn't depend on that:

| | Type | Size | What |
|---|---|---|---|
| p1 | FAT32 (`0x0C`), label `TINYMAC` | the rest of the card | the files above |
| p2 | `0xDA` (non-FS data) | 64 MiB, at the end | scratch for guest RAM, never trusted, never needs formatting |

On Linux, with the card at `/dev/sdX` (this wipes it):

```sh
printf 'label: dos\n,-64MiB,c\n,,da\n' | sudo sfdisk /dev/sdX && sudo mkfs.vfat -F 32 -n TINYMAC /dev/sdX1
```

On macOS, with the card at `/dev/diskN` from `diskutil list` (this wipes it):

```sh
diskutil partitionDisk /dev/diskN MBR FAT32 TINYMAC R "Free Space" SCRATCH 64M
```

then set the second partition's type with `sudo fdisk -e /dev/diskN`, `setpid 2`, `DA`, `write`, `quit`.

### Paged guest RAM

With `ram_cache=32` (KB) in `tinymac.cfg`, the Mac's memory lives on the scratch partition (or file) and only 32 KB of it stays in the board's own RAM, plus the screen and the first 8 KB of the Mac's memory, which never leave. That frees about 75 KB of the board's RAM for other things (Bluetooth needs it). The Mac doesn't notice: once an app is running it hardly touches pages that aren't in RAM, so Now Playing runs at full speed. Launching an app is slower, about 20 seconds for the Finder instead of 10, while the pages it needs come off the card.

The catch: the Mac's memory is on the card, so pulling the card can't work like ejecting a floppy. Everything on the card is expendable: the Mac stops (like a real one losing its RAM) and the screen goes to the grey desktop with the blinking floppy, the same one a Mac with no startup disk shows. When the card goes back in and wakes up, the Tiny Mac restarts and boots the Mac from it. If the card answers but never finishes waking up (one did after a hand reinsert, and stayed that way), the screen says to unplug the Tiny Mac for a moment: the board can't switch the card's power itself. Nothing the board keeps is touched: the settings, the Wi-Fi networks, the touch calibration and the Bluetooth pairings are in the board's own flash, and a pull doesn't write to it. `ram_cache=0` (the default for a 128K Mac without Bluetooth) keeps everything in the board's RAM, and a pulled card ejects the disk instead.

`ram=2M` (or `1M`, `512K`, `256K`) gives the Mac more memory: a 1 MB Mac Plus is what the real one shipped with, and 2 MB is what people upgraded to. With `bluetooth=on` it's 2M unless `ram` says otherwise. Anything over 128K lives on the scratch partition or file (64 KB of it in the board's RAM unless `ram_cache` says otherwise), so it needs one of those. Without either, the Mac stays at 128K. Booting takes longer, because the Mac's ROM tests all of its memory and that memory is on the card: 36 s from the Mac's power-on to Now Playing at 2 MB, 21 s at 1 MB, 15 s at 128K. Then Now Playing runs as fast as ever.

