#!/bin/sh
# Builds the guest apps with Retro68 in Docker (ghcr.io/autc04/retro68).
# Output: guest/build/NowPlaying/NowPlaying.bin (MacBinary) and .dsk.
set -e
cd "$(dirname "$0")"
docker run --rm --user "$(id -u):$(id -g)" -v "$PWD":/src -w /src ghcr.io/autc04/retro68 sh -c '
  set -e
  mkdir -p build/NowPlaying && cd build/NowPlaying
  cmake ../../NowPlaying -DCMAKE_TOOLCHAIN_FILE=/Retro68-build/toolchain/m68k-apple-macos/cmake/retro68.toolchain.cmake >/dev/null
  make
'
ls -l build/NowPlaying/NowPlaying.bin build/NowPlaying/NowPlaying.dsk
