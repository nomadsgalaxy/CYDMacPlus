#!/bin/bash
# Builds "Tiny Mac.app" (universal: Apple silicon + Intel) and signs it
# ad-hoc for local use. Needs the Xcode command line tools: xcode-select --install
set -euo pipefail
cd "$(dirname "$0")"

OUT="build"
APP="$OUT/Tiny Mac.app"
rm -rf "$OUT"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"

SLICES=()
for ARCH in arm64 x86_64; do
  echo "Compiling $ARCH…"
  swiftc Sources/*.swift \
    -swift-version 5 \
    -target "$ARCH-apple-macosx14.0" \
    -framework AppKit -framework SwiftUI -framework Network -framework ServiceManagement \
    -O -o "$OUT/TinyMac-$ARCH"
  SLICES+=("$OUT/TinyMac-$ARCH")
done
lipo -create -output "$APP/Contents/MacOS/TinyMac" "${SLICES[@]}"
rm "${SLICES[@]}"
cp Resources/Info.plist "$APP/Contents/"

# Ad-hoc signature: fine on the Mac that built it. Copied to another Mac it
# needs a right-click > Open the first time (see the README).
codesign --force --deep --sign - "$APP"
codesign --verify --verbose "$APP"
echo "Built $APP"
