#!/usr/bin/env python3
"""Pretend to be the Tiny Mac app.

Two jobs:

  fake_mac.py test --sim build/tinymac_sim --out shots/
      Runs the host simulator through the whole protocol (boot, track + art,
      weather, buttons, swipes, night dimming, screensaver, About box),
      asserts on every reply, and saves screenshots. Exit code 0 = all good.

  fake_mac.py demo --port /dev/ttyUSB0        (or --host tinymac.local)
      Talks to a real board: sends the time, a weather report and a fake
      track with art, then prints whatever the board sends back (button
      presses, heap numbers). Handy before the Mac app is in the picture.

Needs Pillow; `demo --port` also needs pyserial.
"""
import argparse
import base64
import hashlib
import io
import json
import os
import socket
import subprocess
import sys
import time

from PIL import Image, ImageDraw


# ---------------------------------------------------------------- transports

class SimLink:
    def __init__(self, path):
        self.p = subprocess.Popen([path], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1)
        self.inbox = []

    def send(self, obj):
        self.p.stdin.write(json.dumps(obj, separators=(",", ":")) + "\n")
        self.p.stdin.flush()

    def ctl(self, obj):
        """Simulator control line; collects device replies until the _ok."""
        self.send(obj)
        while True:
            line = self.p.stdout.readline()
            if not line:
                raise RuntimeError("simulator exited")
            msg = json.loads(line)
            if msg.get("type") == "_ok":
                return
            self.inbox.append(msg)

    def close(self):
        self.send({"type": "_quit"})
        self.p.wait(timeout=5)


class SerialLink:
    def __init__(self, port):
        import serial  # pyserial
        self.s = serial.Serial(port, 115200, timeout=0.1)
        time.sleep(2.5)  # opening the port resets the ESP32; let it boot

    def send(self, obj):
        self.s.write((json.dumps(obj, separators=(",", ":")) + "\n").encode())

    def lines(self):
        for raw in self.s.readlines():
            yield raw.decode(errors="replace").strip()


class TcpLink:
    def __init__(self, host):
        self.s = socket.create_connection((host, 4242), timeout=5)
        self.s.settimeout(0.1)
        self.buf = b""

    def send(self, obj):
        self.s.sendall((json.dumps(obj, separators=(",", ":")) + "\n").encode())

    def lines(self):
        try:
            self.buf += self.s.recv(65536)
        except socket.timeout:
            pass
        *done, self.buf = self.buf.split(b"\n")
        for d in done:
            yield d.decode(errors="replace").strip()


# ---------------------------------------------------------------- test data

def test_art():
    """An original 120x120 'album cover': sunset over hills."""
    im = Image.new("RGB", (120, 120))
    d = ImageDraw.Draw(im)
    for y in range(120):
        d.line([(0, y), (119, y)], fill=(255 - y, 90 + y // 2, 140 + y // 2))
    d.ellipse([38, 30, 82, 74], fill=(255, 214, 90))
    d.polygon([(0, 95), (30, 70), (60, 92), (95, 64), (119, 82), (119, 119), (0, 119)], fill=(40, 60, 90))
    d.polygon([(0, 110), (40, 90), (80, 108), (119, 96), (119, 119), (0, 119)], fill=(20, 30, 50))
    out = io.BytesIO()
    im.save(out, "JPEG", quality=70)
    return out.getvalue()


ART = test_art()
ART_ID = hashlib.sha1(ART).hexdigest()[:12]
# Saturday 6 December 2026, 9:41 PM in New York (UTC-5)
EPOCH = 1796611260
OFFSET = -5 * 3600
TRACK = {"type": "now", "title": "Harbor Lights at Dusk", "artist": "The Small Hours",
         "album": "Night Ferry", "pos": 83.0, "dur": 241.0, "playing": True, "art": ART_ID}
WEATHER = {"type": "weather", "place": "Philadelphia", "temp": 41, "hi": 47, "lo": 33, "code": 2, "day": False}


# ---------------------------------------------------------------- sim test

class Fail(Exception):
    pass


def check(cond, what):
    print(("  ok   " if cond else "  FAIL ") + what)
    if not cond:
        raise Fail(what)


def run_test(sim_path, out):
    os.makedirs(out, exist_ok=True)
    sim = SimLink(sim_path)

    def shot(name):
        ppm = os.path.join(out, name + ".ppm")
        sim.ctl({"type": "_shot", "path": ppm})
        Image.open(ppm).save(os.path.join(out, name + ".png"))
        os.remove(ppm)

    def take(kind):
        found = [m for m in sim.inbox if m.get("type") == kind]
        sim.inbox = [m for m in sim.inbox if m.get("type") != kind]
        return found

    def tap(x, y, hold=80):
        sim.ctl({"type": "_press", "x": x, "y": y})
        sim.ctl({"type": "_advance", "ms": hold})
        sim.ctl({"type": "_release"})
        sim.ctl({"type": "_advance", "ms": 100})

    def swipe(x1, x2, y):
        steps = 8
        for i in range(steps + 1):
            sim.ctl({"type": "_press", "x": x1 + (x2 - x1) * i // steps, "y": y})
            sim.ctl({"type": "_advance", "ms": 20})
        sim.ctl({"type": "_release"})
        sim.ctl({"type": "_advance", "ms": 100})

    def cmds():
        return [m["cmd"] for m in take("cmd")]

    def feed(obj):
        sim.send(obj)
        sim.ctl({"type": "_advance", "ms": 20})

    try:
        print("boot")
        sim.ctl({"type": "_wav", "path": os.path.join(out, "chime.wav")})
        sim.ctl({"type": "_advance", "ms": 600})
        shot("01_boot")
        sim.ctl({"type": "_advance", "ms": 3000})
        shot("02_welcome")
        sim.ctl({"type": "_advance", "ms": 2000})
        shot("03_waiting")
        check(os.path.getsize(os.path.join(out, "chime.wav")) > 40000, "chime.wav written")

        print("handshake")
        feed({"type": "hello"})
        hello = take("hello")
        check(len(hello) == 1 and hello[0]["name"] == "Tiny Mac", "hello reply")

        print("time, weather, track")
        feed({"type": "time", "epoch": EPOCH, "offset": OFFSET})
        feed(WEATHER)
        feed(TRACK)
        need = take("need_art")
        check(len(need) == 1 and need[0]["id"] == ART_ID, "board asks for missing art")
        feed({"type": "art", "id": ART_ID, "jpeg": base64.b64encode(ART).decode()})
        feed(TRACK)
        check(not take("need_art"), "no second request once art is loaded")
        sim.ctl({"type": "_advance", "ms": 1000})
        shot("04_main_bw")
        sim.ctl({"type": "_mem"})
        mem = take("_mem")[0]
        print(f"  LVGL pool with art on screen: {mem['lv_total'] - mem['lv_free']} B used now, "
              f"{mem['lv_max_used']} B peak, of {mem['lv_total']} B (64-bit host, so a bit high)")
        check(mem["lv_free"] > 4096, "LVGL pool keeps 4 KB+ headroom")

        print("buttons and gestures")
        take("_backlight")
        tap(170, 162)            # prev button
        tap(226, 162)            # play/pause button
        tap(280, 162)            # next button
        check(cmds() == ["prev", "playpause", "next"], "prev / play-pause / next buttons")
        tap(75, 110)             # tap the art
        check(cmds() == ["playpause"], "tap on art = play/pause")
        swipe(250, 150, 80)
        check(cmds() == ["next"], "swipe left = next")
        swipe(150, 250, 80)
        check(cmds() == ["prev"], "swipe right = previous")
        feed(TRACK)  # the Mac reports the true state again

        print("colour toggle")
        tap(75, 110, hold=1200)  # long press on the art
        saved = take("_saved")
        check(saved and saved[-1]["color_art"] is True, "long press switches art to colour and saves it")
        check(cmds() == [], "long press doesn't also send play/pause")
        shot("05_main_color")
        tap(75, 110, hold=1200)
        take("_saved"); cmds()

        print("about box")
        tap(12, 8)
        shot("06_about")
        tap(160, 120)
        check(cmds() == [], "closing About sends nothing to the Mac")

        print("night dimming")
        take("_backlight")
        feed({"type": "time", "epoch": EPOCH + 2 * 3600, "offset": OFFSET})  # 11:41 PM
        bl = take("_backlight")
        check(bl and bl[-1]["pct"] == 8, "backlight drops to 8% after 10 PM")
        feed({"type": "time", "epoch": EPOCH - 12 * 3600, "offset": OFFSET})  # 9:41 AM
        bl = take("_backlight")
        check(bl and bl[-1]["pct"] == 80, "back to 80% in the morning")
        feed({"type": "time", "epoch": EPOCH, "offset": OFFSET})

        print("screensaver")
        stopped = dict(TRACK, playing=False)
        for _ in range(13):   # the Mac keeps talking every 10 s while paused
            feed(stopped)
            sim.ctl({"type": "_advance", "ms": 10000})
        sim.ctl({"type": "_advance", "ms": 1500})
        shot("07_screensaver")
        tap(100, 100)
        sim.ctl({"type": "_advance", "ms": 200})
        shot("08_after_saver")

        print("odd input")
        feed({"type": "art", "id": "bad", "jpeg": "this is not base64!"})
        feed({"type": "nonsense"})
        sim.send({"type": "now"})  # missing fields
        sim.p.stdin.write("not json at all\n")
        sim.ctl({"type": "_advance", "ms": 50})
        feed({"type": "hello"})
        check(len(take("hello")) == 1, "still answers after junk input")

        print("wifi + config")
        feed({"type": "wifi", "ssid": "HomeNet", "pass": "secret"})
        check(take("_wifi")[0]["ssid"] == "HomeNet" and take("wifi")[0]["ok"], "wifi credentials handed to platform")
        feed({"type": "config", "night_from": 21, "night_to": 6, "night_brightness": 0})
        check(take("_saved")[-1]["night_from"] == 21, "config saved")

        sim.close()
        print("\nAll checks passed.")
        return 0
    except Fail:
        sim.p.kill()
        return 1


# ---------------------------------------------------------------- demo

def run_demo(link):
    now = int(time.time())
    offset = -time.timezone if not time.daylight or not time.localtime().tm_isdst else -time.altzone
    link.send({"type": "hello"})
    link.send({"type": "time", "epoch": now, "offset": offset})
    link.send(WEATHER)
    start = time.time()
    playing = True
    print("Sending a fake track. Press the buttons on the screen; Ctrl-C to stop.")
    while True:
        pos = 83 + (time.time() - start if playing else 0)
        link.send(dict(TRACK, pos=pos, playing=playing))
        end = time.time() + 1
        while time.time() < end:
            for line in link.lines():
                if not line.startswith("{"):
                    if line:
                        print("  log:", line)
                    continue
                msg = json.loads(line)
                print("  board:", msg)
                if msg.get("type") == "need_art":
                    link.send({"type": "art", "id": ART_ID, "jpeg": base64.b64encode(ART).decode()})
                if msg.get("type") == "cmd" and msg["cmd"] == "playpause":
                    playing = not playing
            time.sleep(0.05)


def main():
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="mode", required=True)
    t = sub.add_parser("test")
    t.add_argument("--sim", required=True)
    t.add_argument("--out", default="shots")
    d = sub.add_parser("demo")
    d.add_argument("--port")
    d.add_argument("--host")
    a = ap.parse_args()
    if a.mode == "test":
        sys.exit(run_test(a.sim, a.out))
    link = SerialLink(a.port) if a.port else TcpLink(a.host or "tinymac.local")
    try:
        run_demo(link)
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
