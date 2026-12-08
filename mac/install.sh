#!/bin/sh
# Installs the Tiny Mac menu bar app for this user: the newest release's app in
# ~/Applications, plus a LaunchAgent that opens it when you log in.
#   curl -fsSL https://raw.githubusercontent.com/nomadsgalaxy/CYDMacPlus/main/mac/install.sh | sh
#   ... | sh -s -- --remove     take it all back out
#   ... | sh -s -- --dry-run    print what it would do, change nothing (works on Linux too)
# It isn't signed with an Apple Developer ID. Files curl downloads don't get the
# quarantine flag, so Gatekeeper never asks about it.
set -eu

repo=nomadsgalaxy/CYDMacPlus
app_id=com.nomadsgalaxy.tinymac
apps="$HOME/Applications"
app="$apps/Tiny Mac.app"
agent="$HOME/Library/LaunchAgents/$app_id.plist"

dry=""; remove=""
for a in "$@"; do
    case "$a" in
        --dry-run) dry=1 ;;
        --remove|--uninstall) remove=1 ;;
        *) echo "Unknown option: $a (use --remove or --dry-run)" >&2; exit 2 ;;
    esac
done

run() {  # prints instead of running in --dry-run
    if [ -n "$dry" ]; then echo "would run: $*"; else "$@"; fi
}

if [ -z "$dry" ] && [ "$(uname -s)" != Darwin ]; then
    echo "This is the Mac installer. On Linux use linux/install.sh." >&2; exit 1
fi
if [ -z "${HOME:-}" ] || [ "$HOME" = / ]; then echo "HOME isn't set." >&2; exit 1; fi
case "$HOME" in *[\&\<\>]*) echo "Can't write a LaunchAgent for a home folder with & < or > in it." >&2; exit 1 ;; esac
uid=$(id -u)

stop_app() {
    run launchctl bootout "gui/$uid/$app_id" 2>/dev/null || true
    run pkill -x TinyMac 2>/dev/null || true
}

if [ -n "$remove" ]; then
    stop_app
    run rm -f "$agent"
    run rm -rf "$app"
    echo "Removed. Your settings and Wi-Fi pairing are still there; to clear them too:"
    echo "  defaults delete $app_id; security delete-generic-password -s $app_id (once per paired Tiny Mac)"
    echo "If you'd turned on \"Open Tiny Mac when I log in\", that item may still be listed in"
    echo "System Settings > General > Login Items. It can't open anything now; remove it there if you like."
    exit 0
fi

command -v curl >/dev/null || { echo "Needs curl." >&2; exit 1; }

# releases/latest skips pre-releases, and every 0.x release is one, so take the
# newest release that has the Mac app attached.
echo "Looking for the newest Tiny Mac release..."
url=$(curl -fsSL "https://api.github.com/repos/$repo/releases?per_page=20" \
    | grep -o '"browser_download_url": *"[^"]*/TinyMac-macOS\.zip"' | head -n 1 | sed 's/.*"\(https[^"]*\)"$/\1/')
case "$url" in
    https://github.com/$repo/releases/download/*) ;;
    *) echo "Couldn't find TinyMac-macOS.zip in the releases. Nothing was changed." >&2; exit 1 ;;
esac
echo "Downloading $url"

if [ -n "$dry" ]; then
    echo "would unzip it, quit Tiny Mac if it's running and put the app at $app"
else
    tmp=$(mktemp -d)
    trap 'rm -rf "$tmp"' EXIT
    curl -fL --progress-bar "$url" -o "$tmp/app.zip"
    ditto -x -k "$tmp/app.zip" "$tmp/x"
    [ -x "$tmp/x/Tiny Mac.app/Contents/MacOS/TinyMac" ] \
        || { echo "The download doesn't look like the app. Nothing was changed." >&2; exit 1; }
    xattr -dr com.apple.quarantine "$tmp/x/Tiny Mac.app" 2>/dev/null || true
    stop_app
    mkdir -p "$apps"
    rm -rf "$app"
    mv "$tmp/x/Tiny Mac.app" "$app"
fi

# The agent goes through `open`, so it never starts a second copy next to the
# app's own "Open Tiny Mac when I log in" item.
plist="<?xml version=\"1.0\" encoding=\"UTF-8\"?>
<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">
<plist version=\"1.0\">
<dict>
	<key>Label</key><string>$app_id</string>
	<key>ProgramArguments</key>
	<array><string>/usr/bin/open</string><string>$app</string></array>
	<key>RunAtLoad</key><true/>
</dict>
</plist>"
if [ -n "$dry" ]; then
    echo "would write $agent:"; echo "$plist"
else
    mkdir -p "$(dirname "$agent")"
    printf '%s\n' "$plist" > "$agent"
fi
# bootout can take a moment to let go of the old one, so try twice.
run launchctl bootstrap "gui/$uid" "$agent" 2>/dev/null || { sleep 1; run launchctl bootstrap "gui/$uid" "$agent"; } || echo "Couldn't add the login item. Tiny Mac still runs now; turn on \"Open Tiny Mac when I log in\" in its setup window."
run open "$app"

[ -d "/Applications/Tiny Mac.app" ] && echo "There's an older copy in /Applications. Drag it to the Trash so you only have one."
cat <<EOF

Tiny Mac is running: look for the little computer in the menu bar. It opens by itself when you log in.
Next:
  - Plug the Tiny Mac in with a USB cable that carries data. The app finds it.
  - Or, on Wi-Fi, it finds it on the network. Click Pair in its Settings and type the 6-digit code from the Tiny Mac's screen.
  - Play something in Music or Spotify, and say OK when macOS asks if Tiny Mac can control it.
To remove it: curl -fsSL https://raw.githubusercontent.com/$repo/main/mac/install.sh | sh -s -- --remove
EOF
