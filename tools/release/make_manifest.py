#!/usr/bin/env python3
"""Signs firmware images and writes manifest.json plus one .sig per image.

    make_manifest.py --version 1.4.0 --key signing.pem --pubkey keys/firmware-signing.pub.pem \
        --base-url https://github.com/nomadsgalaxy/CYDMacPlus/releases/download/v1.4.0 \
        --out dist classic512=dist/tinymac-classic512.bin classic=dist/tinymac-classic.bin

The signed message is the one lib/tinymac_update/src/tmu_core.cpp builds in
tmu_signed_message(); keep the two in step. Signing uses the openssl CLI, so
there's nothing to pip install. Every signature is checked against the
committed public key before anything is written, so a wrong secret fails the
build instead of shipping images no board will accept.
"""
import argparse, base64, hashlib, json, os, subprocess, sys, tempfile

MIN_BOOTLOADER = 1  # bump only when a release needs a USB reflash of the bootloader


def signed_message(target, version, size, sha_hex, min_bl):
    return f"tinymac-fw1\n{target}\n{version}\n{size}\n{sha_hex}\n{min_bl}\n".encode()


def openssl(args, data):
    return subprocess.run(["openssl", *args], input=data, capture_output=True, check=True).stdout


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--version", required=True)
    ap.add_argument("--key", required=True, help="PEM private key (ECDSA P-256)")
    ap.add_argument("--pubkey", required=True, help="committed PEM public key")
    ap.add_argument("--base-url", default="")
    ap.add_argument("--notes", default="")
    ap.add_argument("--out", required=True)
    ap.add_argument("images", nargs="+", help="target=path.bin")
    a = ap.parse_args()
    version = a.version.removeprefix("v")

    images = {}
    for spec in a.images:
        target, path = spec.split("=", 1)
        data = open(path, "rb").read()
        if not data or data[0] != 0xE9:
            sys.exit(f"{path}: not an ESP32 app image")
        sha = hashlib.sha256(data).hexdigest()
        msg = signed_message(target, version, len(data), sha, MIN_BOOTLOADER)
        sig = openssl(["dgst", "-sha256", "-sign", a.key], msg)
        with tempfile.NamedTemporaryFile() as f:
            f.write(sig), f.flush()
            if subprocess.run(["openssl", "dgst", "-sha256", "-verify", a.pubkey, "-signature", f.name],
                              input=msg, capture_output=True).returncode:
                sys.exit("signature doesn't verify with the committed public key: wrong signing key?")
        name = os.path.basename(path)
        entry = {"file": name, "size": len(data), "sha256": sha, "sig": base64.b64encode(sig).decode()}
        if a.base_url:
            entry["url"] = f"{a.base_url.rstrip('/')}/{name}"
        images[target] = entry

    os.makedirs(a.out, exist_ok=True)
    manifest = {"version": version, "min_bootloader": MIN_BOOTLOADER, "notes": a.notes, "images": images}
    with open(os.path.join(a.out, "manifest.json"), "w") as f:
        json.dump(manifest, f, indent=2)
    # A .sig is the manifest cut down to one image: what the SD card and the
    # LAN push carry next to the .bin.
    for target, entry in images.items():
        one = {**manifest, "images": {target: entry}}
        with open(os.path.join(a.out, os.path.splitext(entry["file"])[0] + ".sig"), "w") as f:
            json.dump(one, f, indent=2)
    print(f"signed {len(images)} image(s) for {version}")


if __name__ == "__main__":
    main()
