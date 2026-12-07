#!/usr/bin/env python3
"""Check, patch and flash the Mac ROM and boot disk for Tiny Mac Classic.

Neither file is in the repo. Put them in firmware-classic/vendor/ (gitignored)
or pass paths:

  tools/prepare_assets.py --env classic                    # check + build images
  tools/prepare_assets.py --env classic --flash /dev/ttyUSB0

  --rom   Mac Plus ROM, revision 3: 131072 bytes, checksum 4D1F8172
          (default vendor/MacPlus.rom)
  --disk  raw 400K/800K/1.4MB HFS or MFS boot floppy image, starting "LK"
          (default vendor/System.dsk)
          Use --disk none to boot the ROM alone (the Mac asks for a disk).
  --add   a MacBinary app to copy onto (a copy of) the disk, e.g.
          guest/build/NowPlaying/NowPlaying.bin (needs Docker: it uses the
          hfsutils in the Retro68 image). APP.bin=":System Folder:" puts it in
          that folder; a --startup app has to be in the System Folder. Repeatable.
  --remove  an HFS path to delete from the copy, e.g. ":System Folder:MiniFinder"
          (the archive.org System Tools 3.2 disk starts MiniFinder instead of
          the Finder; deleting it makes the Mac boot to the Finder). Repeatable.
  --startup the application the Mac launches at boot instead of the Finder,
          e.g. NowPlaying. Rewrites the disk's Set Startup record (which says
          MiniFinder on the System Tools 3.2 disk); Quit still goes to the Finder.

The ROM is patched on this computer with umac's own rom.c (screen size, RAM
size, the paravirtual floppy driver), so the board runs it straight from flash.
Output goes to build/assets-<env>/: macrom.bin (flashed by --flash) and
tinymac.dsk, which goes on the microSD card. macrom.bin carries a
small header the firmware checks (magic, size, CRC-32) before it boots.
"""
import argparse
import hashlib
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)

ENVS = {  # must match platformio.ini
    "classic": (320, 240, 128),
    "classic512": (512, 342, 128),
}
ROM_SIZE = 0x20000
PLUS_V3 = 0x4D1F8172
PLUS_V2 = 0x4D1EEAE1  # same patch sites as v3 (checked byte for byte), so umac's patches apply
MACROM_OFFSET = 0x3D0000  # partitions.csv (the OTA layout, docs/flash-layout.md)
MACROM_SIZE = 0x21000
DISK_MAX = 1440 * 1024  # the System disk lives on the microSD card now


def mac_rom_checksum(rom):
    """The 68000 ROM checksum: 32-bit sum of the big-endian words after the first 4 bytes."""
    words = struct.unpack(">%dH" % ((len(rom) - 4) // 2), rom[4:])
    return sum(words) & 0xFFFFFFFF


def check_rom(path):
    rom = open(path, "rb").read()
    if len(rom) != ROM_SIZE:
        sys.exit(f"{path}: {len(rom)} bytes, a Mac Plus ROM is exactly {ROM_SIZE}")
    stored = struct.unpack(">I", rom[:4])[0]
    computed = mac_rom_checksum(rom)
    print(f"ROM {path}: stored checksum {stored:08X}, computed {computed:08X}, sha256 {hashlib.sha256(rom).hexdigest()}")
    if stored not in (PLUS_V3, PLUS_V2):
        sys.exit(f"not a Mac Plus v3 ({PLUS_V3:08X}) or v2 ({PLUS_V2:08X}) ROM; those are the ones umac can patch")
    if stored == PLUS_V2:
        print("note: v2 ROM; v3 (4D1F8172) is the one umac is tested with")
    if computed != stored:
        sys.exit("checksum mismatch: the ROM dump is damaged (or byte-swapped)")
    return rom


def patch_rom(rom_path, w, h, mem, workdir):
    tool = os.path.join(workdir, "romtool")
    src = os.path.join(HERE, "romtool")
    inc = [f"-I{ROOT}/lib/umac/include", f"-I{ROOT}/lib/umac/src/musashi"]
    subprocess.run(["cc", "-O1", f"-DDISP_WIDTH={w}", f"-DDISP_HEIGHT={h}", f"-DUMAC_MEMSIZE={mem}", *inc,
                    f"{src}/romtool.c", f"{ROOT}/lib/umac/src/rom.c", "-o", tool], check=True)
    out = os.path.join(workdir, "patched.rom")
    subprocess.run([tool, rom_path, out], check=True)
    return open(out, "rb").read()


def check_disk(path):
    disk = open(path, "rb").read()
    if disk[:2] != b"LK":
        sys.exit(f"{path}: doesn't start with boot blocks ('LK'); strip any emulator header (DiskCopy 4.2 has 84 bytes)")
    if len(disk) % 512 or len(disk) > DISK_MAX:
        sys.exit(f"{path}: {len(disk)} bytes; want a multiple of 512, at most {DISK_MAX}")
    sig = disk[1024:1026]
    kind = {b"BD": "HFS", b"\xd2\xd7": "MFS"}.get(sig, "unknown")
    print(f"disk {path}: {len(disk)} bytes, {kind} volume, sha256 {hashlib.sha256(disk).hexdigest()}")
    return disk


def edit_disk(disk, apps, removes, workdir):
    """Copy MacBinary apps onto (and delete files from) an HFS image with the
    hfsutils in the Retro68 image."""
    img = os.path.join(workdir, "disk.img")
    open(img, "wb").write(disk)
    cmds = ["set -e", "hmount /w/disk.img"]
    for path in removes:
        cmds.append("hdel '%s'" % path.replace("'", ""))
    for i, app in enumerate(apps):
        app, _, dest = app.partition("=")  # APP.bin=:Folder: puts it in that folder
        shutil.copy(app, os.path.join(workdir, f"app{i}.bin"))
        cmds.append("hcopy -m /w/app%d.bin '%s'" % (i, (dest or ":").replace("'", "")))
    cmds += ["hls -l", "humount"]
    subprocess.run(["docker", "run", "--rm", "--user", f"{os.getuid()}:{os.getgid()}", "-v", f"{workdir}:/w",
                    "-e", "HOME=/w", "ghcr.io/autc04/retro68", "sh", "-c", "; ".join(cmds)], check=True)
    return open(img, "rb").read()


def set_startup(disk, name):
    """Point the Finder's "Set Startup" at another application.

    On the System Tools 3.2 disk, Set Startup lives as a small patch in the
    System file that launches a named app instead of the Finder at boot; the
    name is a length byte plus a 31-byte field padded with spaces, here
    "MiniFinder". The boot blocks' names don't do this on System 3.2 (tried).
    """
    new = name.encode("mac_roman")
    if not 0 < len(new) <= 31:
        sys.exit("--startup: the name must be 1 to 31 characters")
    old = re.compile(rb"\x0aMiniFinder {21}")
    hits = len(old.findall(disk))
    if not hits:
        sys.exit("--startup: no Set Startup record for MiniFinder on this disk")
    disk = old.sub(bytes([len(new)]) + new.ljust(31, b" "), disk)
    print(f"startup application: {name} ({hits} Set Startup records changed)")
    return disk


def self_test():
    rom = bytearray(ROM_SIZE)
    rom[4:8] = b"\x12\x34\xff\xff"
    assert mac_rom_checksum(bytes(rom)) == 0x1234 + 0xFFFF
    hdr = struct.pack("<8sII", b"TMACDSK1", 3, zlib.crc32(b"abc"))
    assert len(hdr) == 16 and zlib.crc32(b"abc") == 0x352441C2


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--env", choices=ENVS, default="classic")
    ap.add_argument("--rom", default=os.path.join(ROOT, "vendor", "MacPlus.rom"))
    ap.add_argument("--disk", default=os.path.join(ROOT, "vendor", "System.dsk"))
    ap.add_argument("--add", action="append", default=[], metavar="APP.bin")
    ap.add_argument("--startup", metavar="APP", help="app the Mac starts instead of the Finder (boot blocks)")
    ap.add_argument("--remove", action="append", default=[], metavar="HFS_PATH")
    ap.add_argument("--flash", metavar="PORT", help="write both partitions with esptool")
    ap.add_argument("--baud", default="460800")
    a = ap.parse_args()
    self_test()

    w, h, mem = ENVS[a.env]
    rom = check_rom(a.rom)
    disk = check_disk(a.disk) if a.disk != "none" else None
    out_dir = os.path.join(ROOT, "build", f"assets-{a.env}")
    os.makedirs(out_dir, exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        patched = patch_rom(a.rom, w, h, mem, tmp)
    if a.startup and disk is not None:
        disk = set_startup(disk, a.startup)
    if (a.add or a.remove) and disk is not None:
        with tempfile.TemporaryDirectory() as tmp:
            disk = edit_disk(disk, a.add, a.remove, tmp)
    changed = sum(1 for x, y in zip(rom, patched) if x != y)
    print(f"patched for {w}x{h}, {mem}K: {changed} bytes changed")

    rom_img = patched + struct.pack("<8sIIHHHH", b"TMACROM1", struct.unpack(">I", rom[:4])[0], zlib.crc32(patched), w, h, mem, 0)
    assert len(rom_img) <= MACROM_SIZE
    rom_bin = os.path.join(out_dir, "macrom.bin")
    open(rom_bin, "wb").write(rom_img)
    print(f"wrote {rom_bin} ({len(rom_img)} B)")
    if disk is not None:  # raw, no header: copy it to the root of a FAT32 microSD card
        disk_out = os.path.join(out_dir, "tinymac.dsk")
        open(disk_out, "wb").write(disk)
        print(f"wrote {disk_out} ({len(disk)} B): copy it to the root of the microSD card as tinymac.dsk")

    if a.flash:
        # PlatformIO's own esptool, so no separate install is needed.
        subprocess.run(["pio", "pkg", "exec", "--package", "platformio/tool-esptoolpy", "--", "esptool.py", "--chip", "esp32", "--port", a.flash, "--baud", a.baud, "write_flash",
                              hex(MACROM_OFFSET), rom_bin], check=True)


if __name__ == "__main__":
    main()
