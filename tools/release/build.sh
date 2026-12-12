#!/bin/sh
# Builds every firmware, signs it and lays out a release in dist/:
#   tinymac-<target>.bin          the app, for OTA, the SD card and LAN push
#   tinymac-<target>.sig          its signature (the manifest cut to one image)
#   tinymac-<target>-factory.bin  bootloader + partition table + app, flashed at 0x0
#   manifest.json, SHA256SUMS, web/  (the browser flasher, ready to host)
#
#   tools/release/build.sh v1.4.0             signs with $FIRMWARE_SIGNING_KEY (PEM text)
#   tools/release/build.sh v1.4.0 --dry-run   signs with a throwaway key, for testing
#
# The GitHub Actions release runs exactly this; see .github/workflows/release.yml.
set -eu
repo=$(cd "$(dirname "$0")/../.." && pwd)
cd "$repo"
version=${1:?usage: build.sh vX.Y.Z [--dry-run]}
version=${version#v}
dry=${2:-}
case $version in [0-9]*.[0-9]*.[0-9]*) ;; *) echo "version must look like 1.2.3, got $version" >&2; exit 1 ;; esac
pio_dir=${PLATFORMIO_CORE_DIR:-$HOME/.platformio}
dist="$repo/dist"
rm -rf "$dist" && mkdir -p "$dist/web"

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
umask 077
pubkey="$repo/keys/firmware-signing.pub.pem"
if [ "$dry" = "--dry-run" ]; then
    openssl ecparam -name prime256v1 -genkey -noout -out "$tmp/key.pem" 2>/dev/null
    openssl ec -in "$tmp/key.pem" -pubout -out "$tmp/pub.pem" 2>/dev/null
    pubkey="$tmp/pub.pem"
    echo "dry run: signing with a throwaway key; no board will accept these images"
else
    : "${FIRMWARE_SIGNING_KEY:?set FIRMWARE_SIGNING_KEY, or pass --dry-run}"
    printf '%s\n' "$FIRMWARE_SIGNING_KEY" > "$tmp/key.pem"
    # The board checks against the header, the build against the PEM: they must agree.
    grep -v -- ----- "$pubkey" | while read -r line; do
        grep -qF "$line" lib/tinymac_update/src/tmu_pubkey.h || { echo "tmu_pubkey.h doesn't match $pubkey" >&2; exit 1; }
    done
fi
umask 022

# project  env  target
builds="firmware-classic classic512 classic512
firmware-classic classic classic
firmware esp32dev main
firmware esp32dev-ili9341 main-ili9341"

# esptool 4.8.1 from pip (CI installs it), or through uv if that's what's here.
esptool() {
    if python3 -c "import esptool" 2>/dev/null; then python3 -m esptool "$@"
    else uvx --from esptool==4.8.1 esptool.py "$@"; fi
}

echo "$builds" | while read -r proj env target; do
    if [ ! -d "$proj" ]; then echo "skipping $proj: not in this checkout"; continue; fi
    echo "== $proj -e $env ($target $version)"
    PLATFORMIO_BUILD_FLAGS="-DTINYMAC_FW_VERSION=\\\"$version\\\" -DTINYMAC_FW_TARGET=\\\"$target\\\" -DTINYMAC_GIT=\\\"$(git rev-parse --short HEAD)\\\"" \
        pio run -d "$proj" -e "$env" >"$tmp/build-$env.log" 2>&1 || { tail -40 "$tmp/build-$env.log"; exit 1; }
    grep -E "^(RAM|Flash):" "$tmp/build-$env.log" || true
    b="$proj/.pio/build/$env"
    cp "$b/firmware.bin" "$dist/tinymac-$target.bin"
    esptool --chip esp32 merge_bin \
        -o "$dist/tinymac-$target-factory.bin" --flash_mode dio --flash_freq 40m --flash_size 4MB \
        0x1000 "$b/bootloader.bin" 0x8000 "$b/partitions.bin" \
        0xe000 "$pio_dir/packages/framework-arduinoespressif32/tools/partitions/boot_app0.bin" \
        0x10000 "$b/firmware.bin" >/dev/null
    echo "$target=$dist/tinymac-$target.bin" >> "$tmp/images"
done
[ -s "$tmp/images" ] || { echo "nothing built" >&2; exit 1; }
# Boards on the old Bluetooth build (classic512-bt, up to v0.1.22) update to the
# one classic512 image, where Bluetooth is the card's bluetooth=on. Same bytes,
# signed for their target; once installed they ask for classic512 themselves.
if [ -f "$dist/tinymac-classic512.bin" ]; then
    cp "$dist/tinymac-classic512.bin" "$dist/tinymac-classic512-bt.bin"
    echo "classic512-bt=$dist/tinymac-classic512-bt.bin" >> "$tmp/images"
fi

notes=$(git tag -l --format='%(contents:subject)' "v$version" 2>/dev/null || true)
python3 tools/release/make_manifest.py --version "$version" --key "$tmp/key.pem" --pubkey "$pubkey" \
    --base-url "https://github.com/nomadsgalaxy/CYDMacPlus/releases/download/v$version" \
    --notes "${notes:-Tiny Mac $version}" --out "$dist" $(cat "$tmp/images")

# The browser flasher: the page plus one ESP Web Tools manifest per build.
cp web/flash/index.html "$dist/web/"
for f in "$dist"/tinymac-*-factory.bin; do
    target=$(basename "$f" -factory.bin); target=${target#tinymac-}
    cp "$f" "$dist/web/"
    cat > "$dist/web/manifest-$target.json" <<JSON
{
  "name": "Tiny Mac ($target)",
  "version": "$version",
  "new_install_prompt_erase": true,
  "builds": [{"chipFamily": "ESP32", "parts": [{"path": "tinymac-$target-factory.bin", "offset": 0}]}]
}
JSON
done
(cd "$dist" && sha256sum tinymac-*.bin manifest.json > SHA256SUMS)
ls -l "$dist"
