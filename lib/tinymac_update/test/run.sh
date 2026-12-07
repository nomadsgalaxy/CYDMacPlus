#!/bin/sh
# Builds and runs the updater's host tests. Needs a C++17 compiler, curl and
# openssl. mbedTLS 2.28 (what the ESP32 core uses) and ArduinoJson are fetched
# once into the cache directory.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../../.." && pwd)
cache=${TMU_TEST_CACHE:-${XDG_CACHE_HOME:-$HOME/.cache}/tinymac-update-test}
mkdir -p "$cache"
if [ ! -f "$cache/mbedtls/library/libmbedcrypto.a" ]; then
    curl -sSL https://github.com/Mbed-TLS/mbedtls/archive/refs/tags/v2.28.8.tar.gz -o "$cache/mbedtls.tgz"
    echo "4fef7de0d8d542510d726d643350acb3cdb9dc76ad45611b59c9aa08372b4213  $cache/mbedtls.tgz" | sha256sum -c -
    rm -rf "$cache/mbedtls" && mkdir "$cache/mbedtls"
    tar -xzf "$cache/mbedtls.tgz" -C "$cache/mbedtls" --strip-components=1
    make -C "$cache/mbedtls/library" -j4 libmbedcrypto.a >/dev/null
fi
if [ ! -f "$cache/ArduinoJson.h" ]; then
    curl -sSL https://github.com/bblanchon/ArduinoJson/releases/download/v7.4.3/ArduinoJson-v7.4.3.h -o "$cache/ArduinoJson.h"
    echo "ab5fbb8268b846b5f4bc5a5fee11bb2c96f7b8b846f5bef6540afb6a9cc76a5b  $cache/ArduinoJson.h" | sha256sum -c -
fi

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
openssl ecparam -name prime256v1 -genkey -noout -out "$work/key.pem" 2>/dev/null
openssl ec -in "$work/key.pem" -pubout -out "$work/pub.pem" 2>/dev/null
openssl ecparam -name prime256v1 -genkey -noout 2>/dev/null | openssl ec -pubout -out "$work/other.pem" 2>/dev/null
# A fake app image: the ESP32 magic byte, then 300 KB of noise.
{ printf '\351'; head -c 300000 /dev/urandom; } > "$work/tinymac-classic512.bin"
python3 "$repo/tools/release/make_manifest.py" --version v1.4.0 --notes "test notes" \
    --key "$work/key.pem" --pubkey "$work/pub.pem" --base-url https://example.invalid/dl \
    --out "$work/dist" "classic512=$work/tinymac-classic512.bin"

c++ -std=c++17 -O1 -Wall -Wextra -fsanitize=address,undefined -Wno-maybe-uninitialized \
    -isystem "$cache" -isystem "$cache/mbedtls/include" \
    "$here/test_core.cpp" "$here/../src/tmu_core.cpp" "$cache/mbedtls/library/libmbedcrypto.a" -o "$work/test_core"
"$work/test_core" "$work/dist/manifest.json" "$work/tinymac-classic512.bin" "$work/pub.pem" "$work/other.pem"
# The per-image .sig must be readable the same way.
"$work/test_core" "$work/dist/tinymac-classic512.sig" "$work/tinymac-classic512.bin" "$work/pub.pem" "$work/other.pem"
