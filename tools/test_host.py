#!/usr/bin/env python3
"""End-to-end test of linux/tinymacd.py against tools/fake_device.py.

Runs a private D-Bus session with a fake MPRIS player on it (so your real
players aren't touched), then checks USB (a pty), the LAN (pairing and the
WebSocket) and version 0 firmware: now playing, chunked art with its CRC,
buttons, volume, brightness, config and the auth rules.

  python3 tools/test_host.py

Needs PyGObject for the fake player (python-gobject on Arch, python3-gi on
Debian) and Pillow for the test art. The sidecar itself needs neither.
"""
import json
import os
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "linux"))
sys.path.insert(0, HERE)

PLAYER_XML = """
<node><interface name="org.mpris.MediaPlayer2.Player">
  <method name="PlayPause"/><method name="Next"/><method name="Previous"/>
  <property name="PlaybackStatus" type="s" access="read"/>
  <property name="Metadata" type="a{sv}" access="read"/>
  <property name="Position" type="x" access="read"/>
  <property name="Volume" type="d" access="readwrite"/>
</interface></node>"""


def fake_player(art_path, log_path):
    """An MPRIS player on the session bus. Writes every call to log_path."""
    from gi.repository import Gio, GLib

    state = {"track": 0, "playing": True, "vol": 0.5}
    titles = ["Harbor Lights at Dusk", "Second Song"]

    def note(s):
        with open(log_path, "a") as f:
            f.write(s + "\n")

    def prop(name):
        if name == "PlaybackStatus":
            return GLib.Variant("s", "Playing" if state["playing"] else "Paused")
        if name == "Metadata":
            return GLib.Variant("a{sv}", {
                "xesam:title": GLib.Variant("s", titles[state["track"] % 2]),
                "xesam:artist": GLib.Variant("as", ["The Small Hours"]),
                "xesam:album": GLib.Variant("s", "Night Ferry"),
                "mpris:length": GLib.Variant("x", 241_000_000),
                "mpris:artUrl": GLib.Variant("s", "file://" + art_path),
            })
        if name == "Position":
            return GLib.Variant("x", 83_000_000)
        if name == "Volume":
            return GLib.Variant("d", state["vol"])

    def call(conn, sender, path, iface, method, params, inv):
        if method == "Next":
            state["track"] += 1
        elif method == "PlayPause":
            state["playing"] = not state["playing"]
        note(method)
        inv.return_value(None)

    def get(conn, sender, path, iface, name):
        return prop(name)

    def set_(conn, sender, path, iface, name, value):
        state["vol"] = value.unpack()
        note(f"Volume={state['vol']:.2f}")
        return True

    info = Gio.DBusNodeInfo.new_for_xml(PLAYER_XML).interfaces[0]
    bus = Gio.bus_get_sync(Gio.BusType.SESSION)
    bus.register_object("/org/mpris/MediaPlayer2", info, call, get, set_)
    Gio.bus_own_name_on_connection(bus, "org.mpris.MediaPlayer2.tinymactest", 0, None, None)
    note("ready")
    GLib.MainLoop().run()


class Fail(Exception):
    pass


def check(cond, what):
    print(("  ok   " if cond else "  FAIL ") + what, flush=True)
    if not cond:
        raise Fail(what)


def wait_for(pred, timeout=10):
    end = time.time() + timeout
    while time.time() < end:
        if pred():
            return True
        time.sleep(0.1)
    return False


def main():
    if len(sys.argv) == 4 and sys.argv[1] == "--player":
        return fake_player(sys.argv[2], sys.argv[3])

    from PIL import Image, ImageDraw
    import fake_device
    import tinymacd

    # Vivaldi + YouTube Music: plasma-browser-integration has the art but can't skip.
    pbi = {"player": "pbi", "title": "Song", "playing": True, "can": {"next": False, "prev": False, "playpause": True}}
    viv = {"player": "viv", "title": "Song | YouTube Music", "playing": True, "can": {"next": True, "prev": True, "playpause": True}}
    other = {"player": "mpv", "title": "Other", "playing": False, "can": {"next": True, "prev": True, "playpause": True}}
    pick = tinymacd.Mpris.control_player
    check(pick("next", pbi, [pbi, viv, other]) == "viv" and pick("prev", pbi, [pbi, viv]) == "viv",
          "next/prev go to the same track's player that can skip")
    check(pick("playpause", pbi, [pbi, viv]) == "pbi", "playpause stays on the shown player")
    check(pick("next", pbi, [pbi, dict(viv, title="Next Song"), other]) == "viv",
          "mid-skip title mismatch: a playing player that can skip")
    check(pick("next", pbi, [pbi, other]) == "pbi", "no capable twin: falls back to the shown player")

    # #82: plasma-browser-integration said 2:46:42 of 2:47:33 for a 2:54 song; Vivaldi's own player was right.
    timing = tinymacd.Mpris.timing
    pbi_t, viv_t = dict(pbi, pos=10002.5, dur=10053.3), dict(viv, pos=123.6, dur=174.3)
    check(timing(pbi_t, [pbi_t, viv_t, other]) == (123.6, 174.3), "timing comes from the browser's own player")
    check(timing(dict(pbi, pos=3, dur=4e4), [dict(pbi, pos=3, dur=4e4)]) == (0, 0), "a timeline over 3 h hides the times")
    check(timing(dict(pbi, pos=60, dur=200), [dict(pbi, pos=60, dur=200), dict(viv, pos=300, dur=174.3)]) == (0, 0),
          "no trusted twin, and the fuller player's length is over 5% off its twin's: hide the times")
    check(timing(dict(pbi, pos=60, dur=175), [dict(pbi, pos=60, dur=175), dict(viv, pos=300, dur=174.3)]) == (60, 175),
          "a twin with its position past the end loses to the other")
    check(timing(dict(other, pos=500, dur=174), [dict(other, pos=500, dur=174)]) == (0, 0),
          "a position past the length hides the times")

    tmp = tempfile.mkdtemp(prefix="tinymac-test-")
    os.environ["XDG_CONFIG_HOME"] = tmp  # tokens go here, not in ~/.config
    tinymacd.CONF = os.path.join(tmp, "tinymac")
    tinymacd.TOKENS = os.path.join(tinymacd.CONF, "tokens.json")

    # A 600x600 PNG, so the sidecar has to crop, shrink and re-encode it.
    art = os.path.join(tmp, "cover.png")
    im = Image.new("RGB", (600, 600))
    d = ImageDraw.Draw(im)
    for y in range(600):
        d.line([(0, y), (599, y)], fill=(255 - y // 3, 90 + y // 6, 140 + y // 6))
    d.ellipse([200, 150, 400, 350], fill=(255, 214, 90))
    rnd = __import__("random").Random(1)
    for _ in range(3000):  # texture, so the JPEG needs several chunks
        x, y = rnd.randrange(600), rnd.randrange(600)
        d.rectangle([x, y, x + 8, y + 8], fill=(rnd.randrange(256), rnd.randrange(256), rnd.randrange(256)))
    im.save(art)

    bus = subprocess.Popen(["dbus-daemon", "--session", "--nofork", "--print-address=1"],
                           stdout=subprocess.PIPE, text=True)
    os.environ["DBUS_SESSION_BUS_ADDRESS"] = bus.stdout.readline().strip()
    plog = os.path.join(tmp, "player.log")
    player = subprocess.Popen([sys.executable, __file__, "--player", art, plog])
    procs = [bus, player]
    try:
        check(wait_for(lambda: os.path.exists(plog)), "fake MPRIS player is up on a private bus")

        def player_calls():
            return open(plog).read().split()

        # ------------------------------------------------------------ USB, v1
        print("USB, protocol 1")
        dev = fake_device.start(fake_device.parse(["--port", "18080"]))
        args = type("A", (), {"host": None, "port": None, "serial": dev.usb.path, "ddc": False})
        daemon = tinymacd.Daemon(args)
        threading.Thread(target=daemon.run, daemon=True).start()

        def got(kind, pred=lambda m: True, via="usb"):
            return [m for k, m in dev.log if k == via and m.get("type") == kind and pred(m)]

        check(wait_for(lambda: got("hello"), 8), "sidecar says hello (after the 2.5 s reset wait)")
        check(got("hello")[0].get("proto") == 1, "hello carries proto 1")
        check(wait_for(lambda: got("now", lambda m: m["title"] == "Harbor Lights at Dusk")),
              "now playing arrives from MPRIS")
        now = got("now")[-1]
        check(now["artist"] == "The Small Hours" and now["dur"] == 241 and now["playing"], "artist, duration, playing")
        check(now["player"] == "tinymactest", "player name")
        check(wait_for(lambda: dev.have_art == now["art"] and now["art"]), "chunked art arrives and the CRC matches")
        chunks = got("art")
        check(len(chunks) >= 2 and all(len(json.dumps(c)) <= fake_device.MAX_MSG for c in chunks),
              f"art came in {len(chunks)} chunks, each under {fake_device.MAX_MSG} bytes")
        check(wait_for(lambda: got("brightness")), "brightness is sent on connect")
        b = got("brightness")[0]
        check(0 <= b["level"] <= 1 and b["screen"] in ("on", "dim", "off", "locked"), f"brightness {b}")

        with dev.lock:
            dev.press("next")
        check(wait_for(lambda: "Next" in player_calls()), "device next -> MPRIS Next")
        check(wait_for(lambda: got("now", lambda m: m["title"] == "Second Song")), "new track shows up")
        with dev.lock:
            dev.press("playpause")
        check(wait_for(lambda: "PlayPause" in player_calls()), "device playpause -> MPRIS PlayPause")
        check(wait_for(lambda: got("now", lambda m: not m["playing"])), "paused state shows up")
        with dev.lock:
            dev.press("vol_up")
        check(wait_for(lambda: "Volume=0.55" in player_calls()), "device vol_up -> MPRIS Volume 0.55")

        # A shell one-liner, no sidecar: the no-install path in the docs.
        os.system(f"printf '%s\\n' '{json.dumps({'type': 'now', 'title': 'From a shell', 'playing': True})}'"
                  f" > {dev.usb.path}")
        check(wait_for(lambda: got("now", lambda m: m["title"] == "From a shell")), "printf to the port works")

        # ------------------------------------------------------------ LAN, v1
        print("LAN, protocol 1")
        st, r = tinymacd.http_json("127.0.0.1", 18080, "GET", "/api/status")
        check(st == 200 and r["id"] == "fa4e01" and "now" not in r, "status works without a token and hides the track")
        st, _ = tinymacd.http_json("127.0.0.1", 18080, "GET", "/api/config")
        check(st == 401, "config needs a token")
        st, r = tinymacd.http_json("127.0.0.1", 18080, "POST", "/api/pair", {"host": "test"})
        check(st == 202 and dev.pairing, "pairing starts and shows a code")
        st, _ = tinymacd.http_json("127.0.0.1", 18080, "POST", "/api/pair", {"host": "test", "code": "000000"
                                   if dev.pairing["code"] != "000000" else "111111"})
        check(st == 403, "a wrong code is refused")
        st, r = tinymacd.http_json("127.0.0.1", 18080, "POST", "/api/pair", {"host": "test", "code": dev.pairing["code"]})
        check(st == 200 and len(r["token"]) == 32 and r["id"] == "fa4e01", "the right code gets a token")
        tinymacd.save_token(r["id"], r["token"])
        check(oct(os.stat(tinymacd.TOKENS).st_mode & 0o777) == "0o600", "token file is 0600")

        # An unpaired WebSocket gets hello back with auth false and nothing else works.
        bad = tinymacd.WsLink("127.0.0.1", 18080)
        hello = tinymacd.handshake(bad, "wrong-token", wait=3)
        check(hello and hello["auth"] is False, "wrong token: hello says auth false")
        bad.send({"type": "now", "title": "Intruder", "playing": True})
        bad.send({"type": "config", "name": "pwned"})
        time.sleep(0.5)
        check(not got("now", lambda m: m.get("title") == "Intruder", "lan") and dev.cfg["name"] == "Tiny Mac",
              "an unpaired socket can't set anything")
        with dev.lock:
            dev.press("next")  # USB host is still the one that gets buttons
        bad.close()

        # The same daemon logic over the LAN.
        link, hello = tinymacd.connect("127.0.0.1", 18080)
        check(link and link.name == "lan" and hello["auth"] is True, "paired WebSocket is accepted")
        link.send({"type": "config_get"})
        check(wait_for(lambda: not link.inbox.empty()), "config_get answered")
        cfg = link.inbox.get()
        check(cfg["type"] == "config" and "wifi_pass" not in cfg and cfg["brightness_mode"] == "host",
              "config comes back without the Wi-Fi password")
        link.send({"type": "config", "wifi_ssid": "home", "wifi_pass": "secret", "brightness_offset": -0.2})
        check(wait_for(lambda: not link.inbox.empty()), "config set answered")
        cfg = link.inbox.get()
        check(cfg["wifi_ssid"] == "home" and cfg["wifi_pass_set"] and cfg["brightness_offset"] == -0.2,
              "config saved, password write-only")
        link.send({"type": "config", "units": "kelvin"})
        check(wait_for(lambda: not link.inbox.empty()), "bad config answered")
        check(link.inbox.get()["type"] == "error", "a bad value gets an error")
        link.send({"type": "brightness", "level": 0.8, "source": "builtin", "screen": "on"})
        check(wait_for(lambda: abs(dev.backlight - 0.28) < 0.01), "backlight = host 0.8 x brightness 0.6 + offset -0.2")
        link.send({"type": "brightness", "level": 0.8, "source": "builtin", "screen": "locked"})
        check(wait_for(lambda: abs(dev.backlight - 0.05) < 0.01), "locked host -> brightness_min")
        st, r = tinymacd.http_json("127.0.0.1", 18080, "POST", "/api/config", {"x" * 3000: 1},
                                   token=tinymacd.load_tokens()["fa4e01"])
        check(st == 413, "an oversized HTTP body is refused")
        big = {"type": "now", "title": "x" * 3000}
        link.send(big)
        time.sleep(0.3)
        check(not got("now", lambda m: m.get("title", "").startswith("xxx"), "lan"), "a 3 KB message is dropped")
        link.close()

        # ------------------------------------------------------------ v0
        print("USB, protocol 0 (the firmware on the board today)")
        old = fake_device.start(fake_device.parse(["--proto", "0", "--port", "14242"]))
        link, hello = tinymacd.connect(serial=old.usb.path)
        check(link and "proto" not in hello, "old firmware answers hello without proto")
        d0 = tinymacd.Daemon(args)
        d0.link, d0.dev = link, hello
        d0.poll_player()

        def pump():  # the daemon's loop, by hand
            while not link.inbox.empty():
                d0.handle(link.inbox.get())
            return old.have_art

        check(wait_for(pump), "old firmware gets art as one line")
        link.close()
        print("LAN, protocol 0")
        link, hello = tinymacd.connect("127.0.0.1", 14242)
        check(link and link.name == "lan" and "proto" not in hello, "falls back to the raw socket")
        link.close()

        print("\nall good")
    except Fail:
        print("\nFAILED")
        return 1
    finally:
        for p in procs:
            p.terminate()
        subprocess.run(["rm", "-rf", tmp])
    return 0


if __name__ == "__main__":
    sys.exit(main())
