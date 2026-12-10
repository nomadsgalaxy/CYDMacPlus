# Installing and updating the firmware

There are four ways firmware gets onto a Tiny Mac. The first install goes over USB from a browser. After that, the board updates itself over Wi-Fi from GitHub, from a file on the microSD card, or from your computer over the network.

Every update is signed. The board checks the signature against a public key built into the firmware before it writes a single byte, then checks the SHA-256 of everything it wrote before it switches over. If the new version doesn't come up healthy within two minutes, the board goes back to the version it was running before. The Mac ROM, the System disk, your Wi-Fi settings and the touch calibration are never part of an update, so they survive all of this.

All of this is for the Classic firmware, which has used this flash layout and the update library since the System disk moved to the card. On my board I've proven an update pushed over the LAN (1.75 MB in 22 s) and a forced rollback. An update from the card hasn't been tried on a board yet. The first firmware (`firmware/`) doesn't update itself: flash it over USB.

## First install, from the browser

1. Open the Tiny Mac flasher page in Chrome or Edge on a computer. (It's in `web/flash/` and gets built with every release. See [Hosting the flasher](#hosting-the-flasher).)
2. Plug the board in with a USB cable that carries data.
3. Pick the firmware, click **Connect**, and choose the serial port. If nothing shows up, hold BOOT on the back while you click Connect. Windows may need the CH340 driver first.
4. Say yes to erasing the device the first time. That clears out whatever was on the board, so the new partition table goes in clean.

The Classic firmware needs a Mac Plus ROM and a System disk. Neither one ships with the firmware, because Apple never released them. Copy yours to a FAT32 microSD card as `/tinymac/macplus.rom` and `/tinymac/system.dsk`, put the card in, and power up. Wi-Fi and the rest of the settings go in `/tinymac.cfg` on the same card, or you can set them up on the screen.

If you'd rather use the command line, every release also has a `tinymac-<build>-factory.bin` that goes at offset 0:

```sh
esptool.py --chip esp32 --port /dev/ttyUSB0 erase_flash
esptool.py --chip esp32 --port /dev/ttyUSB0 write_flash 0x0 tinymac-classic512-factory.bin
```

## Over Wi-Fi, from GitHub

Once the board is on Wi-Fi, it checks the `manifest.json` on the repo's `update-channel` release, which every tagged release overwrites with its own (GitHub's "latest release" link skips pre-releases, so it can't be used while versions are 0.x). When there's a newer version for its build, it offers the update on the screen with the release notes. Say yes and it restarts, downloads the new firmware before the Mac starts (the download needs memory the emulator is otherwise using), checks it, writes it to the spare slot and restarts into it.

The download is HTTPS only, and the board only trusts the certificate authorities GitHub actually uses (pinned in `lib/tinymac_update/src/tmu_roots.h`). Automatic updates only ever go forward. Going back to an older version is something you do on purpose, from the card or over the network.

To point a board somewhere other than GitHub, set the manifest URL in the firmware config (see the integration notes in `lib/tinymac_update/README.md`).

## From the microSD card

Good for a board with no Wi-Fi, or for going back to an older version.

1. From the release, download `tinymac-<build>.bin` and `tinymac-<build>.sig` for your build (`classic512` unless you changed it).
2. Copy them to the card as `/update/tinymac.bin` and `/update/tinymac.sig`.
3. Put the card in and restart the board.

It installs the update while it starts, then restarts into the new version. Afterwards the `.bin` is renamed to `tinymac.done`, or to `tinymac.bad` if something was wrong with it, and `/update/result.txt` says what happened. That way a bad file doesn't get retried on every boot.

The board refuses a file signed for a different build. Putting the `classic` image on a `classic512` board just gets you `tinymac.bad` and "update is for a different build".

The one exception is the old Bluetooth build. From v0.1.23 Bluetooth is a setting in `classic512` (`bluetooth=on`, see [keyboard.md](keyboard.md)), and each release also has `tinymac-classic512-bt.bin`: the same image, signed for boards still running `classic512-bt`. Once installed, a board asks for `classic512` updates. To go back to v0.1.22 or older from there, use that release's `classic512` files.

## From your computer, over the network

The board accepts an update pushed over the LAN at `POST /update`. It needs the board's pairing token, so nobody else on the network can push firmware to it:

```sh
curl -H "Authorization: Bearer $TOKEN" \
     -H "X-Tinymac-Sig: $(base64 < tinymac-classic512.sig | tr -d '\n')" \
     -F fw=@tinymac-classic512.bin \
     http://tinymac.local/update
```

That works the same on a Mac and on Linux. You get `installed, restarting` when it worked, or the reason it didn't (`wrong pairing token`, `signature check failed`, `download is corrupt`). The Mac's emulator pauses while the new firmware is written, which takes about half a minute.

## If an update goes wrong

- **The new version crashes or hangs.** The board restarts into the previous version on its own. A crash rolls back on the next boot, and a version that runs but never reports healthy rolls back after two minutes.
- **The download breaks off halfway.** Nothing changes. The new firmware goes into the spare slot, and the board only switches over once the whole file checks out.
- **Nothing boots at all.** Use the browser flasher again without erasing, and your ROM and settings stay where they are.

## Making a release

This part is for me.

1. Bump nothing by hand. The version comes from the tag.
2. `git tag -a v1.4.0` with the release notes as the tag message, then `git push origin v1.4.0`. The tag message becomes the release notes. Leave it empty and the release gets a title and the install lines for the computer apps.
3. The Release workflow runs the updater's tests, builds every firmware, signs them with the key in the `FIRMWARE_SIGNING_KEY` secret and publishes the release with the `.bin`, `.sig` and factory images, `manifest.json`, `SHA256SUMS` and the flasher as a zip. It copies `manifest.json` to the `update-channel` release, which is where boards look, and builds the Mac app on GitHub's macOS runner and attaches it as `TinyMac-macOS.zip`. Tags starting with `v0.`, or with a `-` in them, are marked as pre-releases.

To try the pipeline without releasing anything, run it from the Actions tab (it signs with a throwaway key and keeps the files as an artifact), or locally:

```sh
tools/release/build.sh v1.4.0 --dry-run    # everything lands in dist/
```

The signing key is an ECDSA P-256 key. The private half lives only in 1Password ("CYDMacPlus firmware signing key" in the Agents vault) and in the Actions secret. The public half is `keys/firmware-signing.pub.pem`, which is built into the firmware as `lib/tinymac_update/src/tmu_pubkey.h`. `tools/release/make_signing_key.sh` creates all of that in one go. Losing the private key means boards in the field can't take an over-the-air update anymore and have to be reflashed over USB once with firmware that has the new key in it.

## Hosting the flasher

ESP Web Tools needs the page and the `.bin` files on the same https site. The release zips that up as `tinymac-web-flasher.zip`. GitHub Pages can host it, but only for a public repo, or a private one on a paid plan. Any static host works too (Cloudflare Pages, for one).
