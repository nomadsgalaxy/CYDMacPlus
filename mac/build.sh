#!/bin/bash
# Builds "Tiny Mac.app" (universal: Apple silicon + Intel) and signs it
# ad-hoc for local use. Needs the Xcode command line tools: xcode-select --install
#
# SIGN_ID="Apple Development: you@example.com" ./build.sh signs with a real
# certificate from your Keychain instead, which keeps the Automation and Local
# Network permissions from being asked again after every rebuild.
set -euo pipefail
cd "$(dirname "$0")"

OUT="build"
APP="$OUT/Tiny Mac.app"
rm -rf "$OUT"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"

SLICES=()
for ARCH in arm64 x86_64; do
  echo "Compiling ${ARCH}…"
  swiftc Sources/*.swift \
    -swift-version 5 \
    -target "$ARCH-apple-macosx14.0" \
    -framework AppKit -framework SwiftUI -framework Network -framework ServiceManagement \
    -framework IOKit -framework Security \
    -Osize -o "$OUT/TinyMac-$ARCH"
  SLICES+=("$OUT/TinyMac-$ARCH")
done
lipo -create -output "$APP/Contents/MacOS/TinyMac" "${SLICES[@]}"
rm "${SLICES[@]}"
cp Resources/Info.plist "$APP/Contents/"

# Ad-hoc signature: fine on the Mac that built it. Copied to another Mac through
# a browser download it needs a right-click > Open the first time; mac/install.sh
# uses curl, which doesn't quarantine it, so it just runs.
codesign --force --deep --sign "${SIGN_ID:--}" "$APP"
codesign --verify --verbose "$APP"
echo "Built $APP ($(du -sh "$APP" | cut -f1))"
