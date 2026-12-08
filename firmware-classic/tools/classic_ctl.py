#!/usr/bin/env python3
"""Talk to Tiny Mac Classic over USB serial: screenshots, touch, stats, host data.

  classic_ctl.py --port /dev/ttyUSB0 shot out.png [--view native|pan|fit]
  classic_ctl.py --port /dev/ttyUSB0 tap X Y          # LCD coordinates
  classic_ctl.py --port /dev/ttyUSB0 script steps.txt # one command per line, see below
  classic_ctl.py --port /dev/ttyUSB0 log SECONDS
  classic_ctl.py --port /dev/ttyUSB0 feed             # play the fake Mac: time, weather, a track

Script lines (blank and # lines are skipped):
  tap X Y | doubletap X Y | drag X1 Y1 X2 Y2 | wait SECONDS | shot FILE.png | stats
  reset (pulse EN, wait for boot) | feed (time, weather, a track with art) | playing on|off | send {json}

Opening the serial port resets the board, so every run starts from a fresh boot.
Touch is injected at the touch layer, after calibration: the same gesture code
handles it as a real finger (debounce, double-tap snap, drag, edge panning).
`shot` renders the guest framebuffer the way the panel shows it in that view.
Needs pyserial and Pillow. Every line from the board is echoed to stderr and
to --log if given, so a run leaves a complete serial log.
"""
import argparse
import base64
import json
import zlib
import os
import sys
import time

import serial
from PIL import Image

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools"))
from fake_mac import ART, ART_ID  # noqa: E402  the repo's fake Mac: an original 120x120 sunset cover

LCD_W, LCD_H = 320, 240


class Board:
    def __init__(self, port, logfile=None):
        # Opening the port resets the board through the CH340's auto-reset
        # lines, so each run is one boot: wait for the emulator to start.
        self.s = serial.Serial(port, 115200, timeout=0.05)
        self.log = open(logfile, "a") if logfile else None
        self.t0 = time.time()
        self.reset()

    def _emit(self, line):
        stamp = f"{time.time() - self.t0:8.2f} {line}"
        print(stamp, file=sys.stderr, flush=True)
        if self.log:
            self.log.write(stamp + "\n")
            self.log.flush()

    def readline(self):
        raw = self.s.readline()
        if not raw:
            return None
        return raw.decode(errors="replace").rstrip("\r\n")

    def pump(self, seconds, until=None):
        end = time.time() + seconds
        while time.time() < end:
            line = self.readline()
            if line is None:
                continue
            self._emit(line)
            if line.startswith('{"type":"need_art"'):
                self.serve_art(json.loads(line))
            if until and any(u in line for u in ([until] if isinstance(until, str) else until)):
                return line
        return None

    def serve_art(self, msg):
        """Protocol v1 art: one 1,536-byte chunk per need_art, with size and CRC."""
        if msg.get("id") != ART_ID or "off" not in msg:
            return
        off = int(msg["off"])
        self.send({"type": "art", "id": ART_ID, "size": len(ART), "crc": "%08x" % zlib.crc32(ART), "off": off,
                   "data": base64.b64encode(ART[off:off + 1536]).decode()})

    def send(self, obj):
        self.s.write((json.dumps(obj, separators=(",", ":")) + "\n").encode())

    def reset(self):
        self.s.dtr = False  # GPIO0 high: normal boot
        self.s.rts = True   # EN low
        time.sleep(0.1)
        self.s.rts = False
        if not self.pump(75, until=("Mac powered on", "[wizard] found", "[wizard] joining saved", "insert-disk screen", "STOP")):
            raise SystemExit("the board didn't start the emulator (see the log above)")

    def touch(self, x, y, down):
        self.send({"type": "_touch", "x": x, "y": y, "down": down})

    def tap(self, x, y, hold=0.12):
        self.touch(x, y, True)
        self.pump(hold)
        self.touch(x, y, False)
        self.pump(0.1)

    def doubletap(self, x, y):
        self.tap(x, y)
        self.pump(0.12)
        self.tap(x + 2, y + 1)  # a real finger never lands twice on the same pixel

    def drag(self, x1, y1, x2, y2, steps=12):
        self.touch(x1, y1, True)
        self.pump(0.15)
        for i in range(1, steps + 1):
            self.touch(x1 + (x2 - x1) * i // steps, y1 + (y2 - y1) * i // steps, True)
            self.pump(0.05)
        self.pump(0.15)
        self.touch(x2, y2, False)
        self.pump(0.1)

    def fbdump(self, tries=3):
        for i in range(tries):
            try:
                return self._fbdump()
            except (RuntimeError, ValueError) as e:  # a line another print cut into
                self._emit(f"[ctl] framebuffer dump failed ({e}), again")
        raise RuntimeError("no clean framebuffer dump")

    def _fbdump(self):
        self.send({"type": "_fbdump"})
        end = time.time() + 30
        header, chunks = None, []
        while time.time() < end:
            line = self.readline()
            if line is None:
                continue
            if line.startswith("FBDUMP"):
                header = line
                self._emit(line)
                continue
            if header and line == "FBEND":
                self._emit("FBEND")
                break
            if header and line.startswith("F") and line[1:5].isdigit() and line[5:6] == " ":
                chunks.append((int(line[1:5]), line[6:]))
            else:
                self._emit(line)
        if not header:
            raise RuntimeError("no FBDUMP from the board")
        f = header.split()
        meta = dict(kv.split("=", 1) for kv in f[3:])
        w, h = int(f[1]), int(f[2])
        want = (w * h // 8 + 47) // 48
        got = dict(chunks)
        if sorted(got) != list(range(want)):
            raise RuntimeError(f"framebuffer dump incomplete: {len(got)} of {want} lines")
        data = b"".join(base64.b64decode(got[i]) for i in range(want))
        if len(data) != w * h // 8:
            raise RuntimeError(f"framebuffer dump is {len(data)} bytes, want {w * h // 8}")
        return w, h, data, meta

    def feed(self):
        now = int(time.time())
        self.send({"type": "hello"})
        self.send({"type": "time", "epoch": now, "offset": -time.timezone if not time.daylight else -time.altzone})
        self.send({"type": "weather", "place": "Philadelphia", "temp": 54, "hi": 61, "lo": 44, "code": 2, "day": True})
        self.now(True)
        self.send({"type": "art", "id": ART_ID, "jpeg": base64.b64encode(ART).decode()})

    def now(self, playing, art=True):
        self.send({"type": "now", "title": "Café del Mar – Energy 52", "artist": "Energy 52",
                   "album": "Café del Mar Volumen Cuatro", "pos": 83, "dur": 245, "playing": playing,
                   "art": ART_ID if art else ""})


def taps(out, n_in):
    """Box-filter taps, as make_taps() in main.cpp."""
    step, res = n_in / out, []
    for o in range(out):
        a, b = o * step, (o + 1) * step
        k, ws = int(a), []
        while k < b - 1e-4 and len(ws) < 3 and k < n_in:
            ws.append(round((min(b, k + 1) - max(a, k)) / step * 256))
            k += 1
        ws[-1] += 256 - sum(ws)
        res.append((int(a), ws))
    return res


def render(w, h, data, view, vx=0, vy=0, gamma=1.0, contrast=1.0):
    """The guest framebuffer as the panel shows it (mirrors render_row in main.cpp)."""
    src = Image.frombytes("1", (w, h), bytes(b ^ 0xFF for b in data))  # Mac 1 = black
    if view == "native" or (w, h) == (LCD_W, LCD_H):
        return src.convert("RGB")
    if view == "pan":
        return src.crop((vx, vy, vx + LCD_W, vy + LCD_H)).convert("RGB")
    out_h = LCD_H if view == "fill" else (h * LCD_W + w // 2) // w
    top = 0 if view == "fill" else (LCD_H - out_h) // 2
    out = Image.new("RGB", (LCD_W, LCD_H))
    px = src.load()
    if view == "nearest":
        for oy in range(out_h):
            sy = (2 * oy + 1) * h // (2 * out_h)
            for x in range(LCD_W):
                g = 255 if px[(2 * x + 1) * w // (2 * LCD_W), sy] else 0
                out.putpixel((x, top + oy), (g, g, g))
        return out
    lut = []
    for c in range(257):
        v = 255 * (1 - c / 256) ** gamma
        v = min(255, max(0, 128 + (v - 128) * contrast))
        lut.append(round(v) & 0xF8)  # the panel is RGB565, 5 bits for red and blue
    cols, rows = taps(LCD_W, w), taps(out_h, h)
    for oy, (r0, rws) in enumerate(rows):
        for x, (c0, cws) in enumerate(cols):
            cov = 0
            for k, wy in enumerate(rws):
                hsum = sum(wx for j, wx in enumerate(cws) if px[c0 + j, r0 + k] == 0)
                cov += (hsum * wy + 128) >> 8
            g = lut[min(cov, 256)]
            out.putpixel((x, top + oy), (g, g, g))
    return out


def shot(board, path, view=None, scale=2):
    w, h, data, meta = board.fbdump()
    v = view or meta.get("view", "native")
    img = render(w, h, data, v, int(meta.get("vx", 0)), int(meta.get("vy", 0)),
                 float(meta.get("gamma", 1)), float(meta.get("contrast", 1)))
    img.resize((img.width * scale, img.height * scale), Image.NEAREST).save(path)
    if (w, h) != (LCD_W, LCD_H):  # also keep the whole guest screen
        full = render(w, h, data, "native")
        full.resize((w * scale, h * scale), Image.NEAREST).save(path.replace(".png", "-full.png"))
    board._emit(f"[ctl] saved {path} ({v}, guest {w}x{h}, cursor {meta.get('cursor')})")


def shot_all(board, prefix, scale=2):
    """One dump, rendered in every view, so comparisons show the same frame."""
    w, h, data, meta = board.fbdump()
    g, c = float(meta.get("gamma", 1)), float(meta.get("contrast", 1))
    for v in ("fit", "fill", "nearest", "native"):
        img = render(w, h, data, v, gamma=g, contrast=c)
        img.resize((img.width * scale, img.height * scale), Image.NEAREST).save(f"{prefix}-{v}.png")
    board._emit(f"[ctl] saved {prefix}-{{fit,fill,nearest,native}}.png (gamma {g}, contrast {c})")


def panel_shot(board, path, scale=2, tries=3):
    """What's really on the glass: the panel's memory read back over SPI."""
    for i in range(tries):
        try:
            return _panel_shot(board, path, scale)
        except (RuntimeError, ValueError) as e:  # a line another print cut into
            board._emit(f"[ctl] panel dump failed ({e}), again")
    raise RuntimeError("no clean panel dump")


def _panel_shot(board, path, scale):
    board.send({"type": "_paneldump"})
    end, rows, started = time.time() + 60, {}, False
    while time.time() < end:
        line = board.readline()
        if line is None:
            continue
        if line.startswith("PANELDUMP"):
            started = True
        elif line == "PANELEND":
            break
        elif started and line.startswith("P") and line[1:5].isdigit():
            # a log line from another task can land on the end of a row: keep the row's own base64
            rows[int(line[1:5])] = base64.b64decode(line[6:6 + (LCD_W * 2 + 2) // 3 * 4])
        else:
            board._emit(line)
    if sorted(rows) != list(range(LCD_H)):
        raise RuntimeError(f"panel dump incomplete: {len(rows)} rows")
    img = Image.new("RGB", (LCD_W, LCD_H))
    for y, raw in rows.items():
        for x in range(LCD_W):
            v = raw[2 * x] | raw[2 * x + 1] << 8  # TFT_eSPI hands back RGB565 in host order
            img.putpixel((x, y), ((v >> 11) << 3, ((v >> 5) & 63) << 2, (v & 31) << 3))
    img.resize((LCD_W * scale, LCD_H * scale), Image.NEAREST).save(path)
    board._emit(f"[ctl] saved {path} (panel memory)")


def run_script(board, path):
    for raw in open(path):
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        board._emit(f"[ctl] {line}")
        cmd, *a = line.split(None, 1)
        args = a[0].split() if a else []
        if cmd == "tap":
            board.tap(int(args[0]), int(args[1]))
        elif cmd == "doubletap":
            board.doubletap(int(args[0]), int(args[1]))
        elif cmd == "drag":
            board.drag(*map(int, args[:4]))
        elif cmd == "wait":
            board.pump(float(args[0]))
        elif cmd == "shot":
            shot(board, args[0], args[1] if len(args) > 1 else None)
        elif cmd == "panelshot":
            panel_shot(board, args[0])
        elif cmd == "shotall":
            shot_all(board, args[0])
        elif cmd == "stats":
            board.send({"type": "_stats"})
            board.pump(0.5)
        elif cmd == "reset":
            board.reset()
        elif cmd == "playing":
            board.now(args[0] == "on")
            board.pump(0.3)
        elif cmd == "feed":
            board.feed()
            board.pump(0.5)
        elif cmd == "send":
            board.send(json.loads(a[0]))
            board.pump(0.3)
        else:
            raise SystemExit(f"unknown script command: {line}")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", default="/dev/ttyUSB0")
    ap.add_argument("--log")
    ap.add_argument("cmd", choices=["shot", "tap", "script", "log", "feed"])
    ap.add_argument("args", nargs="*")
    ap.add_argument("--view", choices=["native", "pan", "fit", "fill", "nearest"])
    a = ap.parse_args()
    b = Board(a.port, a.log)
    if a.cmd == "shot":
        shot(b, a.args[0], a.view)
    elif a.cmd == "tap":
        b.tap(int(a.args[0]), int(a.args[1]))
    elif a.cmd == "script":
        run_script(b, a.args[0])
    elif a.cmd == "log":
        b.pump(float(a.args[0]))
    elif a.cmd == "feed":
        b.feed()
        b.pump(2)


if __name__ == "__main__":
    main()
