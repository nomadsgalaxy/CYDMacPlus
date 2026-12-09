#!/usr/bin/env python3
"""tinymacd: the Linux sidecar for the Tiny Mac (docs/protocol.md).

Reads what's playing from any MPRIS player (Spotify, browsers, mpv, …),
sends it to the Tiny Mac over USB or the LAN, and runs the buttons back.
It also mirrors the laptop's screen brightness.

Standard library only. D-Bus goes through `busctl` (part of systemd), mDNS
through `avahi-browse`, and album art gets resized by Pillow if it's
installed, else ImageMagick, else it's skipped.

  tinymacd                 run (what the systemd unit does)
  tinymacd pair [--host H] pair with a Tiny Mac on the LAN
  tinymacd status          find Tiny Macs and print what they say
  tinymacd send JSON       send one message and print the answers for 3 s
"""
import argparse
import base64
import glob
import hashlib
import http.client
import io
import json
import os
import queue
import shutil
import socket
import struct
import subprocess
import sys
import termios
import threading
import time
import urllib.request
import zlib

PROTO = 1
APP = "tinymac-linux/1.0"
CONF = os.path.join(os.environ.get("XDG_CONFIG_HOME") or os.path.expanduser("~/.config"), "tinymac")
TOKENS = os.path.join(CONF, "tokens.json")
ART_MAX = 12288
# What a board with Bluetooth can hold next to its JPEG decoder. The board
# dithers the cover to 1 bit, so quality 40 looks the same as 80 there.
ART_SMALL = 3072
CHUNK = 1536
MAX_DUR = 3 * 3600  # seconds; a longer track length is a bogus timeline
USB_MIN_UP = 60  # a USB link that dies sooner than this counts as flapping
USB_HOLD = 300  # then stay on the LAN this long
VERBOSE = False


def log(*a):
    print(time.strftime("%H:%M:%S"), *a, flush=True)


def dumps(obj):
    return json.dumps(obj, separators=(",", ":"), ensure_ascii=False)


# ---------------------------------------------------------------- websocket


def recv_exact(sock, n):
    buf = b""
    while len(buf) < n:
        part = sock.recv(n - len(buf))
        if not part:
            raise EOFError
        buf += part
    return buf


def ws_frame(payload, opcode=1, mask=True):
    head = bytes([0x80 | opcode])
    n = len(payload)
    m = 0x80 if mask else 0
    if n < 126:
        head += bytes([m | n])
    elif n < 65536:
        head += bytes([m | 126]) + struct.pack(">H", n)
    else:
        head += bytes([m | 127]) + struct.pack(">Q", n)
    if not mask:
        return head + payload
    key = os.urandom(4)
    return head + key + bytes(b ^ key[i & 3] for i, b in enumerate(payload))


def ws_read(sock):
    """One frame: (opcode, payload). Raises EOFError when the socket closes."""
    b0, b1 = recv_exact(sock, 2)
    n = b1 & 0x7F
    if n == 126:
        n = struct.unpack(">H", recv_exact(sock, 2))[0]
    elif n == 127:
        n = struct.unpack(">Q", recv_exact(sock, 8))[0]
    key = recv_exact(sock, 4) if b1 & 0x80 else None
    data = recv_exact(sock, n)
    if key:
        data = bytes(b ^ key[i & 3] for i, b in enumerate(data))
    return b0 & 0x0F, data


def ws_accept_key(key):
    return base64.b64encode(hashlib.sha1((key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").encode()).digest()).decode()


# ---------------------------------------------------------------- links


class Link:
    """A connection to the device. Messages land in self.inbox as dicts."""

    name = "?"

    def __init__(self):
        self.inbox = queue.Queue()
        self.alive = True
        self.lock = threading.Lock()
        threading.Thread(target=self._reader, daemon=True).start()

    def _line(self, raw):
        raw = raw.strip()
        if raw.startswith(b"{"):
            try:
                self.inbox.put(json.loads(raw))
                return
            except ValueError:
                pass
        if raw and VERBOSE:
            log(f"[{self.name} log]", raw.decode(errors="replace"))

    def _reader(self):
        try:
            self.read_loop()
        except (OSError, EOFError):
            pass
        self.alive = False

    def send(self, obj):
        if not self.alive:
            return
        try:
            with self.lock:
                self.write(dumps(obj).encode())
        except OSError:
            self.alive = False


class SerialLink(Link):
    name = "usb"

    def __init__(self, path):
        self.path = path
        self.fd = os.open(path, os.O_RDWR | os.O_NOCTTY)
        a = termios.tcgetattr(self.fd)
        a[0] = 0  # iflag: raw
        a[1] = 0  # oflag
        a[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
        a[3] = 0  # lflag: no echo, no canonical mode
        a[4] = a[5] = termios.B115200
        a[6][termios.VMIN], a[6][termios.VTIME] = 1, 0
        termios.tcsetattr(self.fd, termios.TCSANOW, a)
        termios.tcflush(self.fd, termios.TCIOFLUSH)
        super().__init__()

    def read_loop(self):
        buf = b""
        while True:
            part = os.read(self.fd, 4096)
            if not part:
                raise EOFError
            buf += part
            *lines, buf = buf.split(b"\n")
            for l in lines:
                self._line(l)
            if len(buf) > 65536:
                buf = b""

    def write(self, data):
        os.write(self.fd, data + b"\n")

    def close(self):
        self.alive = False
        try:
            os.close(self.fd)
        except OSError:
            pass


class TcpLink(Link):
    """Version 0 firmware: newline JSON over a raw socket on port 4242."""

    name = "lan"

    def __init__(self, host, port=4242):
        self.sock = socket.create_connection((host, port), timeout=5)
        self.sock.settimeout(None)
        super().__init__()

    def read_loop(self):
        buf = b""
        while True:
            part = self.sock.recv(4096)
            if not part:
                raise EOFError
            buf += part
            *lines, buf = buf.split(b"\n")
            for l in lines:
                self._line(l)

    def write(self, data):
        self.sock.sendall(data + b"\n")

    def close(self):
        self.alive = False
        try:
            self.sock.close()
        except OSError:
            pass


class WsLink(TcpLink):
    """Version 1: one JSON message per WebSocket text frame, on /ws."""

    def __init__(self, host, port=80):
        self.sock = socket.create_connection((host, port), timeout=5)
        key = base64.b64encode(os.urandom(16)).decode()
        self.sock.sendall((f"GET /ws HTTP/1.1\r\nHost: {host}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                           f"Sec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n\r\n").encode())
        head = b""
        while b"\r\n\r\n" not in head:
            part = self.sock.recv(1)
            if not part or len(head) > 4096:
                raise OSError("no WebSocket handshake")
            head += part
        if b" 101 " not in head.split(b"\r\n")[0] or ws_accept_key(key).encode() not in head:
            raise OSError("WebSocket refused: " + head.split(b"\r\n")[0].decode(errors="replace"))
        self.sock.settimeout(None)
        Link.__init__(self)

    def read_loop(self):
        while True:
            op, data = ws_read(self.sock)
            if op == 1:
                self._line(data)
            elif op == 9:
                with self.lock:
                    self.sock.sendall(ws_frame(data, 10))
            elif op == 8:
                raise EOFError

    def write(self, data):
        self.sock.sendall(ws_frame(data))


# ---------------------------------------------------------------- finding devices


def serial_ports():
    """CH340 ports (1a86:7523), the udev symlink first."""
    found = [p for p in ["/dev/tinymac"] if os.path.exists(p)]
    for tty in sorted(glob.glob("/sys/class/tty/ttyUSB*")):
        try:
            dev = os.path.realpath(os.path.join(tty, "device"))
            usb = os.path.dirname(dev)  # the interface's parent holds the ids
            ids = [open(os.path.join(usb, f)).read().strip() for f in ("idVendor", "idProduct")]
        except OSError:
            continue
        if ids == ["1a86", "7523"]:
            path = "/dev/" + os.path.basename(tty)
            if os.path.realpath("/dev/tinymac") != path:
                found.append(path)
    return found


def lan_devices(timeout=3):
    """[{host, port, id, proto, name}] from mDNS, via avahi-browse."""
    if not shutil.which("avahi-browse"):
        return []
    try:
        out = subprocess.run(["avahi-browse", "-rpt", "_tinymac._tcp"], capture_output=True, text=True,
                             timeout=timeout + 5).stdout
    except subprocess.TimeoutExpired:
        return []
    devs = {}
    for line in out.splitlines():
        f = line.split(";")
        if len(f) < 10 or f[0] != "=" or f[2] != "IPv4":
            continue
        txt = dict(t.strip('"').split("=", 1) for t in f[9].split('" "') if "=" in t)
        d = {"host": f[7], "port": int(f[8]), "name": txt.get("name", f[3]), "id": txt.get("id", f[7]),
             "proto": int(txt.get("proto", 0))}
        devs[d["id"]] = d
    return list(devs.values())


def http_json(host, port, method, path, body=None, token=None, timeout=5):
    c = http.client.HTTPConnection(host, port, timeout=timeout)
    headers = {"Content-Type": "application/json"}
    if token:
        headers["Authorization"] = "Bearer " + token
    c.request(method, path, dumps(body) if body is not None else None, headers)
    r = c.getresponse()
    data = r.read()
    c.close()
    try:
        return r.status, json.loads(data or b"{}")
    except ValueError:
        return r.status, {}


def load_tokens():
    try:
        with open(TOKENS) as f:
            return json.load(f)
    except (OSError, ValueError):
        return {}


def save_token(dev_id, token):
    tokens = load_tokens()
    tokens[dev_id] = token
    os.makedirs(CONF, exist_ok=True)
    fd = os.open(TOKENS + ".tmp", os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, "w") as f:
        json.dump(tokens, f)
    os.replace(TOKENS + ".tmp", TOKENS)


# ---------------------------------------------------------------- MPRIS


def busctl(*args, system=False):
    cmd = ["busctl", "--system" if system else "--user", "--json=short", *args]
    try:
        r = subprocess.run(cmd, capture_output=True, text=True, timeout=2)
    except (OSError, subprocess.TimeoutExpired):
        return None
    lines = r.stdout.split("\n") if not r.returncode else []
    out = [json.loads(l) for l in lines if l.strip()]  # get-property prints one line per property
    return (out[0] if len(out) == 1 else out) or None


def v(variant, default=None):
    return variant["data"] if isinstance(variant, dict) and "data" in variant else default


class Mpris:
    PATH = "/org/mpris/MediaPlayer2"
    IFACE = "org.mpris.MediaPlayer2.Player"

    def __init__(self):
        self.last = None  # bus name of the player on the device
        self.tracks = []  # every player with a track, from the last poll

    def players(self):
        r = busctl("call", "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "ListNames")
        return sorted(n for n in (r or {"data": [[]]})["data"][0] if n.startswith("org.mpris.MediaPlayer2."))

    def read(self, name):
        r = busctl("call", name, self.PATH, "org.freedesktop.DBus.Properties", "GetAll", "s", self.IFACE)
        if not r:
            return None
        p = r["data"][0]
        md = v(p.get("Metadata"), {})
        status = v(p.get("PlaybackStatus"), "Stopped")
        if status == "Stopped" or not v(md.get("xesam:title")):
            return None
        artist = v(md.get("xesam:artist"), [])
        return {
            "player": name,
            "title": v(md.get("xesam:title"), ""),
            "artist": ", ".join(artist) if isinstance(artist, list) else str(artist),
            "album": v(md.get("xesam:album"), ""),
            "dur": round(v(md.get("mpris:length"), 0) / 1e6, 1),
            "pos": round(v(p.get("Position"), 0) / 1e6, 1),
            "playing": status == "Playing",
            "art_url": v(md.get("mpris:artUrl"), ""),
            "vol": v(p.get("Volume")),
            "can": {"next": v(p.get("CanGoNext"), True), "prev": v(p.get("CanGoPrevious"), True),
                    "playpause": v(p.get("CanPause"), True) or v(p.get("CanPlay"), True)},
        }

    def current(self):
        tracks = [t for t in (self.read(n) for n in self.players()) if t]
        # A browser can show up twice: its own player (title only, " | YouTube Music" on it) and
        # plasma-browser-integration's copy with the artist, album and art. The fuller one wins.
        tracks.sort(key=lambda t: not (t["artist"] and t["album"]))
        self.tracks = tracks
        playing = [t for t in tracks if t["playing"]]
        pick = (playing or [t for t in tracks if t["player"] == self.last] or tracks or [None])[0]
        if pick:
            self.last = pick["player"]
            pick["pos"], pick["dur"] = self.timing(pick, tracks)
        return pick

    @staticmethod
    def same_track(a, b):
        return a["title"] in b["title"] or b["title"] in a["title"]

    @staticmethod
    def timing(track, tracks):
        """(pos, dur) from the most trustworthy player showing this track, or (0, 0) to hide
        the times. plasma-browser-integration reports a timeline hours long for YouTube Music,
        so the browser's own player (the less full twin) goes first."""
        twins = [t for t in tracks if t["player"] != track["player"] and Mpris.same_track(t, track)]
        cands = twins + [track]

        def plausible(t):
            return 0 < t["dur"] <= MAX_DUR

        def agrees(a, b):  # a length off by more than 5% from a more trusted twin's is suspect
            return not plausible(b) or abs(a["dur"] - b["dur"]) <= 0.05 * max(a["dur"], b["dur"])

        for i, c in enumerate(cands):
            if plausible(c) and 0 <= c["pos"] <= c["dur"] and all(agrees(c, o) for o in cands[:i]):
                return c["pos"], c["dur"]
        return 0, 0

    @staticmethod
    def control_player(cmd, track, tracks):
        """The fuller player can be one that can't skip (plasma-browser-integration says
        CanGoNext=false for YouTube Music), so send the button to a player showing the
        same track that can do it. Falls back to the shown player."""
        if not track:
            return None
        others = [t for t in tracks if t["player"] != track["player"]]
        same = [t for t in others if Mpris.same_track(t, track)]
        # Right after a skip the two copies can disagree on the title for a second or two,
        # so next a player in the same play state, then the shown one.
        alike = [t for t in others if t["playing"] == track["playing"]]
        return next((t["player"] for t in [track] + same + alike if t.get("can", {}).get(cmd, True)), track["player"])

    def command(self, cmd, track):
        name = self.control_player(cmd, track, self.tracks) or self.last
        if not name:
            return
        method = {"playpause": "PlayPause", "next": "Next", "prev": "Previous"}.get(cmd)
        if method:
            busctl("call", name, self.PATH, self.IFACE, method)
        elif cmd in ("vol_up", "vol_down") and track and track.get("vol") is not None:
            vol = min(1.0, max(0.0, track["vol"] + (0.05 if cmd == "vol_up" else -0.05)))
            busctl("set-property", name, self.PATH, self.IFACE, "Volume", "d", str(vol))


def fetch_art(url):
    """Raw image bytes from a file:// or http(s):// art URL."""
    if not url:
        return None
    try:
        if url.startswith("file://"):
            with open(urllib.request.url2pathname(url[7:]), "rb") as f:
                return f.read()
        if url.startswith(("http://", "https://")):
            with urllib.request.urlopen(url, timeout=5) as r:
                return r.read(2_000_000)
        if url.startswith("data:") and "base64," in url:
            return base64.b64decode(url.split("base64,", 1)[1])
    except (OSError, ValueError):
        return None
    return None


def to_jpeg(raw, size=120):
    """Centre-cropped square, baseline JPEG, under ART_MAX bytes."""
    try:
        from PIL import Image
    except ImportError:
        Image = None
    if Image:
        try:
            im = Image.open(io.BytesIO(raw)).convert("RGB")
        except Exception:
            return None
        s = min(im.size)
        im = im.crop(((im.width - s) // 2, (im.height - s) // 2, (im.width + s) // 2, (im.height + s) // 2))
        im = im.resize((size, size), Image.LANCZOS)
        best = None
        for q in (70, 60, 50, 40, 30):  # the first that's small, else the smallest
            out = io.BytesIO()
            im.save(out, "JPEG", quality=q, progressive=False, optimize=True)
            best = out.getvalue()
            if len(best) <= ART_SMALL:
                break
        return best if best and len(best) <= ART_MAX else None
    magick = shutil.which("magick") or shutil.which("convert")
    if not magick:
        return None
    best = None
    for q in (70, 50, 30):
        r = subprocess.run([magick, "-", "-resize", f"{size}x{size}^", "-gravity", "center", "-extent",
                            f"{size}x{size}", "-strip", "-interlace", "none", "-quality", str(q), "jpeg:-"],
                           input=raw, capture_output=True, timeout=10)
        if r.returncode == 0 and r.stdout:
            best = r.stdout
            if len(best) <= ART_SMALL:
                break
    return best if best and len(best) <= ART_MAX else None


# ---------------------------------------------------------------- brightness


class Brightness:
    """The laptop panel's brightness, and whether the screen is off or locked."""

    def __init__(self, ddc=False):
        self.panels = sorted(glob.glob("/sys/class/backlight/*"))
        self.ddc = ddc and shutil.which("ddcutil") and not self.panels
        self.ddc_level, self.ddc_at = None, 0
        self.session = None

    def level(self):
        for p in self.panels:
            try:
                cur = int(open(p + "/brightness").read())
                top = int(open(p + "/max_brightness").read())
                return (cur / top if top else 0.0), "builtin"
            except (OSError, ValueError):
                continue
        if self.ddc and time.time() - self.ddc_at > 60:  # DDC/CI takes ~100 ms per read, so rarely
            self.ddc_at = time.time()
            r = subprocess.run(["ddcutil", "getvcp", "10", "--brief"], capture_output=True, text=True, timeout=10)
            f = r.stdout.split()  # VCP 10 C <cur> <max>
            if len(f) >= 5 and f[3].isdigit() and int(f[4]):
                self.ddc_level = int(f[3]) / int(f[4])
        return (self.ddc_level, "external") if self.ddc_level is not None else (None, None)

    def screen(self):
        for p in self.panels:
            try:
                if int(open(p + "/bl_power").read()) != 0:
                    return "off"
            except (OSError, ValueError):
                pass
        if not self.session:
            r = busctl("get-property", "org.freedesktop.login1", "/org/freedesktop/login1/user/self",
                       "org.freedesktop.login1.User", "Display", system=True)
            self.session = r and r["data"][1] != "/" and r["data"][1]
        if self.session:
            r = busctl("get-property", "org.freedesktop.login1", self.session, "org.freedesktop.login1.Session",
                       "LockedHint", "IdleHint", system=True)
            if r and isinstance(r, list) and len(r) == 2:
                if v(r[0]):
                    return "locked"
                if v(r[1]):
                    return "dim"
        return "on"


# ---------------------------------------------------------------- the daemon


def handshake(link, token=None, wait=12.0, first_delay=0.0):
    """Says hello until the device answers. Returns its hello, or None."""
    hello = {"type": "hello", "proto": PROTO, "host": socket.gethostname(), "app": APP}
    if token:
        hello["token"] = token
    end = time.time() + wait
    time.sleep(first_delay)
    next_hello = 0
    while time.time() < end and link.alive:
        if time.time() >= next_hello:
            link.send(hello)
            next_hello = time.time() + 2
        try:
            m = link.inbox.get(timeout=0.2)
        except queue.Empty:
            continue
        if m.get("type") == "hello":
            return m
    return None


def connect(host=None, port=None, serial=None, usb=True):
    """USB first (unless usb=False), then the LAN. Returns (link, hello) or (None, None)."""
    if not host and (usb or serial):
        for path in [serial] if serial else serial_ports():
            try:
                link = SerialLink(path)
            except OSError as e:
                log(f"can't open {path}: {e}")
                continue
            hello = handshake(link, first_delay=2.5)  # opening the port resets the ESP32
            if hello:
                return link, hello
            link.close()
    if serial:
        return None, None
    tokens = load_tokens()
    if host:
        candidates = [{"host": host, "port": port or 80, "id": None, "proto": None}]
    else:
        candidates = lan_devices() or [{"host": "tinymac.local", "port": 80, "id": None, "proto": None}]
    for d in candidates:
        if d["proto"] is None:  # no mDNS TXT record to go on: ask the device
            try:
                _, st = http_json(d["host"], d["port"], "GET", "/api/status", timeout=3)
                d.update(id=st.get("id"), proto=st.get("proto", 1))
            except (OSError, http.client.HTTPException):
                d["proto"] = 0  # version 0 firmware has no HTTP
        token = tokens.get(d["id"])
        try:
            if d["proto"] >= 1:
                if not token:
                    log(f"found {d['name'] if 'name' in d else d['host']} at {d['host']}, not paired yet: run `tinymacd pair`")
                    continue
                link = WsLink(d["host"], d["port"])
            else:
                link = TcpLink(d["host"], d["port"] if d["port"] != 80 else 4242)
        except OSError:
            continue
        hello = handshake(link, token)
        if hello and hello.get("auth", True):
            return link, hello
        if hello:
            log(f"{d['host']} didn't accept our token: run `tinymacd pair` again")
        link.close()
    return None, None


class Daemon:
    def __init__(self, args):
        self.args = args
        self.mpris = Mpris()
        self.bright = Brightness(ddc=args.ddc)
        self.link = self.dev = None
        self.track = None
        self.art = {}  # art URL -> (id, jpeg)
        self.art_id = ""
        self.sent_now = None
        self.sent_now_at = 0
        self.sent_bright = None
        self.last_rx = self.last_hello = 0
        self.connected_at = 0
        self.usb_hold = 0  # skip USB until then: it keeps dropping out

    def caps(self):
        return self.dev.get("caps", []) if self.dev else []

    def proto(self):
        return self.dev.get("proto", 0) if self.dev else 0

    def run(self):
        next_try = next_poll = next_bright = next_usb_check = 0
        while True:
            now = time.time()
            if not self.link or not self.link.alive:
                if self.link:
                    log("lost the Tiny Mac")
                    self.link.close()
                    if self.link.name == "usb" and now - self.connected_at < USB_MIN_UP:
                        self.hold_usb(now)
                    self.link = None
                if now >= next_try:
                    want_usb = now >= self.usb_hold
                    self.link, self.dev = connect(self.args.host, self.args.port, self.args.serial, usb=want_usb)
                    if not self.link and not want_usb:  # no LAN either: a shaky USB beats nothing
                        self.link, self.dev = connect(self.args.host, self.args.port, self.args.serial)
                    next_try = now + 5
                    if want_usb and self.link and self.link.name == "lan" and serial_ports():
                        self.hold_usb(now)  # the port is there but didn't answer
                    if self.link:
                        self.connected_at = now
                        log(f"connected over {self.link.name}: {self.dev.get('name')} fw {self.dev.get('fw')} "
                            f"proto {self.proto()}, heap {self.dev.get('heap')}")
                        self.last_rx = self.last_hello = now
                        self.sent_now = self.sent_bright = None
                time.sleep(0.5)
                continue
            try:
                m = self.link.inbox.get(timeout=0.25)
                self.last_rx = time.time()
                self.handle(m)
            except queue.Empty:
                pass
            now = time.time()
            if now >= next_poll:
                next_poll = now + 1
                self.poll_player()
            if now >= next_bright and (self.proto() >= 1 and "brightness" in self.caps()):
                next_bright = now + 0.5  # also the debounce: at most twice a second
                self.poll_brightness()
            if now - self.last_hello > 30:
                self.last_hello = now
                self.link.send({"type": "hello", "proto": PROTO, "host": socket.gethostname(), "app": APP})
            if now - self.last_rx > 75:
                log("no answer for 75 s, reconnecting")
                self.link.close()
            if (self.link.name == "lan" and not self.args.host and not self.args.serial and now >= next_usb_check
                    and now >= self.usb_hold):
                next_usb_check = now + 10
                if serial_ports():
                    log("USB showed up, switching to it")
                    self.link.close()

    def hold_usb(self, now):
        # A board whose USB keeps re-enumerating (or power cycling) made us flap every few seconds.
        self.usb_hold = now + USB_HOLD
        log(f"USB isn't steady, staying on the LAN for {USB_HOLD // 60} min")

    def handle(self, m):
        t = m.get("type")
        if t == "cmd":
            log("button:", m.get("cmd"))
            self.mpris.command(m.get("cmd"), self.track)
            time.sleep(0.15)
            self.poll_player()
        elif t == "need_art":
            self.send_art(m.get("id"), int(m.get("off", 0)))
        elif t == "hello":
            self.dev = m
        elif t in ("error", "log", "ota"):
            log(f"device {t}:", m.get("msg", m))

    def poll_player(self):
        self.track = self.mpris.current()
        t = self.track
        if not t:
            msg = {"type": "now", "title": "", "playing": False}
        else:
            if t["art_url"] not in self.art:
                raw = fetch_art(t["art_url"])
                jpeg = to_jpeg(raw) if raw else None
                self.art = {t["art_url"]: (hashlib.sha1(jpeg).hexdigest()[:12], jpeg) if jpeg else ("", None)}
            self.art_id = self.art[t["art_url"]][0]
            msg = {"type": "now", "title": t["title"][:100], "artist": t["artist"][:100], "album": t["album"][:100],
                   "pos": t["pos"], "dur": t["dur"], "playing": t["playing"], "art": self.art_id,
                   "player": t["player"].rsplit(".", 1)[-1]}
        # Resend on change, and every 5 s while playing so the position stays honest.
        same = self.sent_now and {**self.sent_now, "pos": 0} == {**msg, "pos": 0}
        if not same or (msg["playing"] and time.time() - self.sent_now_at > 5):
            self.link.send(msg)
            self.sent_now, self.sent_now_at = msg, time.time()

    def send_art(self, art_id, off):
        jpeg = next((j for i, j in self.art.values() if i == art_id and j), None)
        if not jpeg:
            return  # not ours any more
        if self.proto() < 1:
            self.link.send({"type": "art", "id": art_id, "jpeg": base64.b64encode(jpeg).decode()})
            return
        self.link.send({"type": "art", "id": art_id, "size": len(jpeg), "crc": f"{zlib.crc32(jpeg):08x}",
                        "off": off, "data": base64.b64encode(jpeg[off:off + CHUNK]).decode()})

    def poll_brightness(self):
        level, source = self.bright.level()
        screen = self.bright.screen()
        if level is None:
            level, source = 1.0, "builtin"
        msg = {"type": "brightness", "level": round(level, 3), "source": source, "screen": screen}
        s = self.sent_bright
        if not s or s["screen"] != screen or abs(s["level"] - msg["level"]) >= 0.01:
            self.link.send(msg)
            self.sent_bright = msg


# ---------------------------------------------------------------- commands


def cmd_pair(args):
    devs = [{"host": args.host, "port": args.port or 80, "id": None}] if args.host else lan_devices()
    devs = [d for d in devs if d.get("proto", 1) >= 1] or [{"host": "tinymac.local", "port": 80, "id": None}]
    d = devs[0]
    me = socket.gethostname()
    try:
        st, r = http_json(d["host"], d["port"], "POST", "/api/pair", {"host": me})
    except OSError as e:
        sys.exit(f"can't reach a Tiny Mac at {d['host']}: {e}")
    if st != 202:
        sys.exit(f"{d['host']} said {st} {r}")
    code = input(f"Type the 6-digit code on the Tiny Mac's screen ({d['host']}): ").replace(" ", "")
    st, r = http_json(d["host"], d["port"], "POST", "/api/pair", {"host": me, "code": code})
    if st != 200 or "token" not in r:
        sys.exit(f"pairing failed: {st} {r.get('error', '')}")
    save_token(r["id"], r["token"])
    print(f"paired with {r['id']}. Token saved in {TOKENS}")


def cmd_status(args):
    for p in serial_ports():
        print(f"USB {p}")
    for d in ([{"host": args.host, "port": args.port or 80}] if args.host else lan_devices()):
        if d.get("proto") == 0:
            print(f"LAN {d['host']}:{d['port']} {d.get('name', '')} (old firmware, protocol 0: no status endpoint)")
            continue
        try:
            st, r = http_json(d["host"], d["port"], "GET", "/api/status")
            print(f"LAN {d['host']}:{d['port']} {dumps(r)}")
        except OSError as e:
            print(f"LAN {d['host']}:{d['port']} unreachable ({e})")


def cmd_send(args):
    link, hello = connect(args.host, args.port, args.serial)
    if not link:
        sys.exit("no Tiny Mac found")
    print(dumps(hello))
    link.send(json.loads(args.json))
    end = time.time() + 3
    while time.time() < end:
        try:
            print(dumps(link.inbox.get(timeout=0.2)))
        except queue.Empty:
            pass
    link.close()


def main():
    global VERBOSE
    ap = argparse.ArgumentParser(description="Tiny Mac sidecar for Linux")
    ap.add_argument("command", nargs="?", default="run", choices=["run", "pair", "status", "send"])
    ap.add_argument("json", nargs="?", help="for send: the message")
    ap.add_argument("--host", help="skip discovery: the Tiny Mac's address on the LAN")
    ap.add_argument("--port", type=int, help="with --host: 80 (default) or 4242 for old firmware")
    ap.add_argument("--serial", help="skip discovery: use this serial port only")
    ap.add_argument("--ddc", action="store_true", help="read an external monitor's brightness with ddcutil")
    ap.add_argument("-v", "--verbose", action="store_true", help="also print the device's log lines")
    args = ap.parse_args()
    VERBOSE = args.verbose
    if args.command == "pair":
        cmd_pair(args)
    elif args.command == "status":
        cmd_status(args)
    elif args.command == "send":
        cmd_send(args)
    else:
        log(f"{APP} starting")
        try:
            Daemon(args).run()
        except KeyboardInterrupt:
            pass


if __name__ == "__main__":
    main()
