#!/bin/bash
# Builds the host simulator and runs the protocol/UI test against it.
# Screenshots and chime.wav land in build/shots/.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD="${BUILD:-$ROOT/build/sim}"
(cd "$ROOT/firmware" && pio pkg install >/dev/null)   # LVGL + ArduinoJson, same versions as the firmware
cmake -S "$ROOT/sim" -B "$BUILD" -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build "$BUILD" -j"$(nproc)" >/dev/null
python3 "$ROOT/tools/fake_mac.py" test --sim "$BUILD/tinymac_sim" --out "$ROOT/build/shots"
