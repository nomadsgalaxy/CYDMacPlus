#!/bin/sh
# Installs the Tiny Mac sidecar for this user: tinymacd in ~/.local/bin, a
# systemd --user service, and (with sudo) a udev rule for the USB port.
#   ./linux/install.sh            install and start
#   ./linux/install.sh --remove   undo all of it
# Without a checkout, straight from GitHub:
#   curl -fsSL https://raw.githubusercontent.com/nomadsgalaxy/CYDMacPlus/main/linux/install.sh | sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
if [ "${1:-}" != "--remove" ] && [ ! -f "$here/tinymacd.py" ]; then  # piped from curl: fetch the rest
    command -v curl >/dev/null || { echo "Needs curl." >&2; exit 1; }
    here=$(mktemp -d)
    trap 'rm -rf "$here"' EXIT
    for f in tinymacd.py tinymac.service 60-tinymac.rules; do
        curl -fsSL "https://raw.githubusercontent.com/nomadsgalaxy/CYDMacPlus/main/linux/$f" -o "$here/$f"
    done
fi
bin="$HOME/.local/bin/tinymacd"
unit="$HOME/.config/systemd/user/tinymac.service"
rule=/etc/udev/rules.d/60-tinymac.rules

if [ "${1:-}" = "--remove" ]; then
    systemctl --user disable --now tinymac.service 2>/dev/null || true
    rm -f "$bin" "$unit"
    [ -e "$rule" ] && sudo rm -f "$rule" && sudo udevadm control --reload
    echo "Removed. Pairing tokens are still in ~/.config/tinymac (delete it if you like)."
    exit 0
fi

command -v python3 >/dev/null || { echo "Needs python3." >&2; exit 1; }
command -v busctl >/dev/null || { echo "Needs busctl (systemd) for now playing." >&2; exit 1; }
mkdir -p "$(dirname "$bin")" "$(dirname "$unit")"
install -m 755 "$here/tinymacd.py" "$bin"
install -m 644 "$here/tinymac.service" "$unit"
if [ ! -e "$rule" ] || ! cmp -s "$here/60-tinymac.rules" "$rule"; then
    echo "Adding a udev rule for the USB port (asks for your password)."
    sudo install -m 644 "$here/60-tinymac.rules" "$rule" && sudo udevadm control --reload && sudo udevadm trigger -s tty \
        || echo "Skipped the udev rule. USB still works if you're in the uucp or dialout group."
fi
systemctl --user daemon-reload
systemctl --user enable --now tinymac.service
command -v avahi-browse >/dev/null || echo "No avahi-browse: Wi-Fi only finds tinymac.local, or use --host."
python3 -c 'import PIL' 2>/dev/null || command -v magick >/dev/null || command -v convert >/dev/null \
    || echo "No Pillow or ImageMagick: album art is skipped."
echo "Running. Logs: journalctl --user -u tinymac -f"
echo "On Wi-Fi without the cable? Pair once: tinymacd pair"
