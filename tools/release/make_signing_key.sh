#!/bin/sh
# Makes the firmware signing key. Run it once, on a machine where `op` is
# signed in and `gh` can admin the repo:
#   1. generates an ECDSA P-256 key in a private temp dir,
#   2. stores the private key in 1Password (vault Agents,
#      "CYDMacPlus firmware signing key"),
#   3. sets the FIRMWARE_SIGNING_KEY Actions secret straight from 1Password,
#   4. writes the public key to keys/ and lib/tinymac_update/src/tmu_pubkey.h,
#   5. deletes the temp copy.
# The private key never touches stdout, the repo or the shell history.
# Pass --public-only to just regenerate the header from keys/.
set -eu
repo=$(cd "$(dirname "$0")/../.." && pwd)
pub="$repo/keys/firmware-signing.pub.pem"
item="CYDMacPlus firmware signing key"

write_header() {
    {
        echo "// The firmware signing public key, from keys/firmware-signing.pub.pem."
        echo "// Written by tools/release/make_signing_key.sh; don't edit by hand."
        echo "#pragma once"
        echo "static const char TMU_PUBKEY_PEM[] ="
        sed 's/.*/    "&\\n"/' "$pub"
        echo "    ;"
    } > "$repo/lib/tinymac_update/src/tmu_pubkey.h"
}

if [ "${1:-}" = "--public-only" ]; then write_header; exit 0; fi

if op item get "$item" --vault Agents >/dev/null 2>&1; then
    echo "1Password already has \"$item\". Delete it first if you really mean to rotate the key." >&2
    exit 1
fi
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
umask 077
openssl ecparam -name prime256v1 -genkey -noout -out "$tmp/key.pem"
openssl ec -in "$tmp/key.pem" -pubout -out "$pub" 2>/dev/null
op document create "$tmp/key.pem" --vault Agents --title "$item" --file-name firmware-signing.pem >/dev/null
rm -f "$tmp/key.pem"
op document get "$item" --vault Agents | gh secret set FIRMWARE_SIGNING_KEY --repo nomadsgalaxy/CYDMacPlus
write_header
echo "Done. Commit keys/firmware-signing.pub.pem and lib/tinymac_update/src/tmu_pubkey.h."
