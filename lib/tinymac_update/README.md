# tinymac_update

Firmware updates for the Tiny Mac: from GitHub Releases over HTTPS, from `/update/tinymac.bin` on the microSD card, and pushed over the LAN. The user-facing story is in [`docs/updating.md`](../../docs/updating.md), and the flash layout it needs is in [`docs/flash-layout.md`](../../docs/flash-layout.md).

- `src/tmu_core.*` is everything that doesn't touch hardware: reading the manifest and `.sig` files, the signature check, and streaming an image through SHA-256 into a sink. It's what the host tests cover.
- `src/tinymac_update.*` is the ESP32 side: the OTA slot as the sink, the HTTPS download, the SD card, the rollback timer and the web server handler.
- `src/tmu_pubkey.h` is the release public key (from `keys/`, written by `tools/release/make_signing_key.sh`), and `src/tmu_roots.h` holds the pinned CA roots (from `tools/release/gen_roots.sh`).

## How an update is checked

The release signs one short message per image with ECDSA P-256:

```
tinymac-fw1\n<target>\n<version>\n<size>\n<sha256 hex>\n<min_bootloader>\n
```

So a signature pins the bytes (through the hash and size) and also the build they're for and the version, which means a signed `classic` image can't go onto a `classic512` board, and the manifest's version can't be swapped. The board checks the signature, the target, the version (automatic updates only go forward), the bootloader generation and the size before it opens the OTA slot. It hashes while it writes, and only switches the boot partition when the hash matches and `esp_ota_end` accepts the image. ECDSA rather than Ed25519, because the mbedTLS 2.28 in the ESP32 Arduino core doesn't do Ed25519.

The first byte has to be `0xE9`, so a `-factory.bin` (which starts with padding) is rejected straight away.

## Host tests

```sh
lib/tinymac_update/test/run.sh
```

That builds mbedTLS 2.28 (the version the core ships) and fetches ArduinoJson once into `~/.cache/tinymac-update-test`, signs a fake image with `tools/release/make_manifest.py` and a fresh key, and runs the checks under ASan and UBSan: version ordering, parsing (including junk and oversize fields), signatures (wrong key, and each signed field changed), the policy checks (target, downgrade, bootloader, slot size), and streaming (a flipped byte, a wrong first byte, short and long images, a failing flash write). It runs in the Release workflow before anything is built.

## Putting it into firmware-classic

1. Switch to the partition table in `docs/partitions-ota.csv`, and move the System disk to the card (see `docs/flash-layout.md`). `tools/prepare_assets.py` needs the new `macrom` offset (0x3D0000) and size.
2. In `platformio.ini`, add `lib_extra_dirs = ../lib` to `[env]`.
3. Use `TINYMAC_FW_VERSION` and `TINYMAC_FW_TARGET` instead of `CLASSIC_FW_VERSION`. The release build passes both in, so guard any default with `#ifndef`.
4. In `setup()`, before `touch_begin()` and before the guest RAM is allocated:

   ```cpp
   tmu_config uc;
   uc.progress = draw_update_progress;     // a bar on the panel; it's called a lot, keep it cheap
   uc.pause = [](bool p) { mac_pause(p); };  // stop core 1 while flash is written
   tmu_begin(uc);                          // may install from SD and restart
   if (tmu_take_request()) {               // the user said yes to an update last boot
       net_begin();                        // wait for NET_ONLINE, then
       tmu_install();                      // restarts on success; on failure, carry on booting
   }
   ```

5. Call `tmu_mark_healthy()` once the Mac has booted and the panel and touch work, for example when `[mac] app "Finder"` or Now Playing first shows up. If it isn't called within `health_timeout_s` (120 s), the board rolls back.
6. To offer updates: `tmu_check()` with Wi-Fi up. It needs about 45 KB of heap, so with the emulator running it can return `TMU_ERR_NOMEM`. In that case either check at boot, before the guest RAM is allocated, or skip the check and call `tmu_request_update()`, which restarts and does the whole thing at boot. `tmu_get_status()` has the latest version and the release notes for a dialog.
7. LAN push: `tmu_serve(server, pairing_token)` on an Arduino `WebServer` (port 80), or feed `tmu_push_begin/write/end` from whatever server the LAN API ends up on.
8. Read `update_url=` from `tinymac.cfg` into `tmu_config.manifest_url` if you want boards to be pointable at a different release host.

Things only the board can tell us, which I haven't measured: the real TLS heap peak (the `tls_fits()` threshold is a guess), how long an OTA write pauses the emulator, and whether a mmapped ROM read during a flash erase on the other core behaves (ESP-IDF stalls the other core, so it should).
