#!/usr/bin/env python3
"""A pretend Tiny Mac that speaks docs/protocol.md, so host apps can be
tested without the board.

  tools/fake_device.py                       USB (a pty) + LAN on port 8080
  tools/fake_device.py --mdns                also advertise _tinymac._tcp (avahi-publish)
  tools/fake_device.py --proto 0             act like the old firmware (raw TCP on 4242)

It prints the pty path ("USB at /dev/pts/7") and everything it receives.
Type p, n, b, +, - and Enter to press play/pause, next, previous, volume.
Pairing codes are printed where the real device would draw them.

Standard library only. It reuses the WebSocket code in linux/tinymacd.py.
"""
import argparse
import base64
import json
import os
import secrets
import socket
import socketserver
import subprocess
import sys
import threading
import time
import tty
import zlib
from http.server import BaseHTTPRequestHandler

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "linux"))
from tinymacd import ws_accept_key, ws_frame, ws_read, dumps  # noqa: E402

MAX_MSG = 2304
ART_MAX = 12288
CONFIG_KEYS = {  # key: (type check, default)
    "name": (str, "Tiny Mac"), "wifi_ssid": (str, ""), "wifi_pass": (str, ""), "place": (str, ""),
    "lat": ((int, float), None), "lon": ((int, float), None), "units": (("f", "c"), "f"),
    "disk": (("real", "fast"), "real"), "brightness_mode": (("host", "auto", "fixed"), "host"),
    "brightness": ((int, float), 0.6), "brightness_offset": ((int, float), 0.0),
    "brightness_min": ((int, float), 0.05), "forget_tokens": (bool, None),
}
WRITE_ONLY = {"wifi_pass", "forget_tokens"}


def say(*a):
    print(time.strftime("%H:%M:%S"), *a, flush=True)


class PtyLink:
    kind = "usb"
    auth = True

    def __init__(self, dev):
        self.master, self.slave = os.openpty()
        tty.setraw(self.slave)  # kept open so the master never sees a hang-up
        self.path = os.ttyname(self.slave)
        self.dev = dev
        threading.Thread(target=self.reader, daemon=True).start()
        self.raw(b"[tinymac] fake device booting\n")

    def raw(self, data):
        os.write(self.master, data)

    def send(self, obj):
        self.raw(dumps(obj).encode() + b"\n")

    def reader(self):
        buf = b""
        while True:
            buf += os.read(self.master, 4096)
            *lines, buf = buf.split(b"\n")
            for line in lines:
                self.dev.receive(line, self)
            if len(buf) > 32768:  # v0 art lines can be 16 KB; anything longer is junk
                buf = b""


class SockLink:
    """A WebSocket (v1) or a raw line socket (v0)."""

    def __init__(self, sock, ws):
        self.sock, self.ws = sock, ws
        self.kind = "lan"
        self.auth = not ws  # v0 had no pairing
        self.lock = threading.Lock()

    def send(self, obj):
        data = dumps(obj).encode()
        try:
            with self.lock:
                self.sock.sendall(ws_frame(data, mask=False) if self.ws else data + b"\n")
        except OSError:
            pass

    def close(self, code=1000):
        try:
            if self.ws:
                self.sock.sendall(ws_frame(code.to_bytes(2, "big"), 8, mask=False))
            self.sock.close()
        except OSError:
            pass


class Device:
    def __init__(self, args):
        self.proto = args.proto
        self.id = args.id
        self.cfg = {k: d for k, (_, d) in CONFIG_KEYS.items() if k not in WRITE_ONLY}
        self.wifi_pass = ""
        self.tokens = []
        self.pairing = None  # dict(host, code, until, tries)
        self.have_art = ""
        self.rx = None  # art transfer in progress
        self.now = {}
        self.backlight = self.cfg["brightness"]
        self.ws = None
        self.started = time.time()
        self.lock = threading.RLock()
        self.usb = PtyLink(self)
        self.log = []  # every message received, for tests

    # ------------------------------------------------------------ helpers

    def hello(self, link):
        if self.proto < 1:
            return {"type": "hello", "name": "Tiny Mac", "fw": "fake-0", "heap": 120000, "min_heap": 90000,
                    "lv_free": 0, "art": self.have_art}
        return {"type": "hello", "proto": self.proto, "name": self.cfg["name"], "fw": "fake-1.0", "id": self.id,
                "caps": ["now", "art", "cmd", "vol", "brightness", "config", "wifi"], "auth": link.auth,
                "heap": 120000, "min_heap": 90000, "art": self.have_art}

    def config_msg(self):
        return {"type": "config", **self.cfg, "wifi_pass_set": bool(self.wifi_pass)}

    def host_link(self):
        """Where buttons go: USB if a host said hello there, else the paired socket."""
        if getattr(self.usb, "seen", False):
            return self.usb
        return self.ws if self.ws and self.ws.auth else None

    def press(self, cmd):
        link = self.host_link()
        if link:
            say(f"[button] {cmd} -> {link.kind}")
            link.send({"type": "cmd", "cmd": cmd})
        else:
            say(f"[button] {cmd}, but no host is connected")

    def set_config(self, msg):
        """Validates everything first, then applies. Returns an error string or None."""
        changes = {k: v for k, v in msg.items() if k != "type"}
        for k, val in changes.items():
            if k not in CONFIG_KEYS:
                return f"unknown key {k}"
            check = CONFIG_KEYS[k][0]
            ok = val in check if isinstance(check, tuple) and isinstance(check[0], str) else \
                isinstance(val, check) and not (check is not bool and isinstance(val, bool))
            if not ok:
                return f"bad value for {k}"
        for k, val in changes.items():
            if k == "wifi_pass":
                self.wifi_pass = val
            elif k == "forget_tokens":
                self.tokens = []
            else:
                self.cfg[k] = val
        say(f"[config] saved {sorted(changes)}")
        return None

    def apply_brightness(self, b):
        c = self.cfg
        if c["brightness_mode"] == "fixed":
            return
        screen = b.get("screen", "on")
        if screen in ("off", "locked"):
            level = c["brightness_min"]
        elif c["brightness_mode"] == "auto":
            return
        else:
            level = min(1.0, max(c["brightness_min"], float(b.get("level", 1)) * c["brightness"] + c["brightness_offset"]))
            if screen == "dim":
                level = max(c["brightness_min"], level / 2)
        if abs(level - self.backlight) > 0.001:
            self.backlight = level
            say(f"[backlight] {level:.2f} (host {b.get('source')} {b.get('level')}, {screen})")

    # ------------------------------------------------------------ art

    def want_art(self, art_id, link):
        if not art_id or art_id == self.have_art or (self.rx and self.rx["id"] == art_id):
            return
        if self.proto < 1:
            link.send({"type": "need_art", "id": art_id})
            return
        self.rx = {"id": art_id, "off": 0, "buf": None, "at": time.time(), "tries": 0, "link": link, "restarts": 0}
        link.send({"type": "need_art", "id": art_id, "off": 0})

    def art_chunk(self, m, link):
        rx = self.rx
        if self.proto < 1:
            jpeg = base64.b64decode(m.get("jpeg", ""))
            if jpeg[:2] == b"\xff\xd8":
                self.have_art = m["id"]
                say(f"[art] {m['id']} loaded, {len(jpeg)} bytes in one line")
            return
        if not rx or m.get("id") != rx["id"] or m.get("off") != rx["off"]:
            return
        size = int(m.get("size", 0))
        if not 0 < size <= ART_MAX:
            say(f"[art] refused: size {size}")
            self.rx = None
            return
        if rx["buf"] is None:
            rx["buf"], rx["size"], rx["crc"] = bytearray(), size, m.get("crc", "")
        rx["buf"] += base64.b64decode(m.get("data", ""))
        rx["off"], rx["at"], rx["tries"] = len(rx["buf"]), time.time(), 0
        if rx["off"] < rx["size"]:
            link.send({"type": "need_art", "id": rx["id"], "off": rx["off"]})
            return
        if f"{zlib.crc32(bytes(rx['buf'][:rx['size']])):08x}" == rx["crc"]:
            self.have_art = rx["id"]
            say(f"[art] {rx['id']} loaded, {rx['size']} bytes, CRC ok")
            self.rx = None
        elif rx["restarts"] < 1:
            say("[art] CRC mismatch, starting over")
            rx.update(off=0, buf=None, restarts=1)
            link.send({"type": "need_art", "id": rx["id"], "off": 0})
        else:
            say("[art] CRC mismatch twice, giving up")
            self.rx = None

    def tick(self):
        rx = self.rx
        if rx and time.time() - rx["at"] > 3:
            if rx["tries"] >= 3:
                say(f"[art] {rx['id']} timed out")
                self.rx = None
            else:
                rx["tries"] += 1
                rx["at"] = time.time()
                rx["link"].send({"type": "need_art", "id": rx["id"], "off": rx["off"]})

    # ------------------------------------------------------------ messages

    def receive(self, raw, link):
        raw = raw.strip()
        if not raw.startswith(b"{"):
            return
        if len(raw) > MAX_MSG and self.proto >= 1:  # v0 took 16 KB art lines
            say(f"[{link.kind}] dropped a {len(raw)}-byte message")
            return
        try:
            m = json.loads(raw)
        except ValueError:
            return
        with self.lock:
            self.handle(m, link)

    def handle(self, m, link):
        t = m.get("type", "")
        if t != "art":
            say(f"[{link.kind} rx]", dumps(m)[:160], "" if link.auth or t == "hello" else "(ignored: not paired)")
        if link.auth or t == "hello":
            self.log.append((link.kind, m))  # what the device accepted, for tests
        if t == "hello":
            if link.kind == "lan" and link.ws and not link.auth:
                link.auth = m.get("token") in self.tokens
                if link.auth:
                    if self.ws and self.ws is not link:
                        self.ws.close(4000)
                    self.ws = link
            if link.kind == "usb":
                link.seen = True
            link.send(self.hello(link))
            return
        if not link.auth:
            return  # an unpaired socket only gets hello answered
        if t == "now":
            self.now = m
            self.want_art(m.get("art", ""), link)
        elif t == "art":
            self.art_chunk(m, link)
        elif t == "brightness":
            self.apply_brightness(m)
        elif t == "config_get":
            link.send(self.config_msg())
        elif t == "config" and self.proto >= 1:
            err = self.set_config(m)
            link.send({"type": "error", "for": "config", "msg": err} if err else self.config_msg())
        elif t == "wifi":
            self.cfg["wifi_ssid"], self.wifi_pass = m.get("ssid", ""), m.get("pass", "")
            link.send({"type": "wifi", "ok": True})

    def status(self):
        return {"name": self.cfg["name"], "fw": "fake-1.0", "proto": self.proto, "id": self.id,
                "uptime": int(time.time() - self.started), "heap": 120000, "min_heap": 90000,
                "wifi": {"ssid": self.cfg["wifi_ssid"], "rssi": -55, "ip": "127.0.0.1"},
                "host": {"connected": bool(self.host_link()), "via": self.host_link().kind if self.host_link() else ""},
                "ota": "none"}

    def pair(self, body):
        p = self.pairing
        if "code" not in body:
            self.pairing = {"host": str(body.get("host", "?"))[:32], "code": f"{secrets.randbelow(10**6):06d}",
                            "until": time.time() + 120, "tries": 0}
            c = self.pairing["code"]
            say(f"[screen] Pair with {self.pairing['host']}?  {c[:3]} {c[3:]}")
            return 202, {"pending": True, "ttl": 120}
        if not p or time.time() > p["until"]:
            return 403, {"error": "no pairing in progress"}
        if str(body["code"]).replace(" ", "") != p["code"]:
            p["tries"] += 1
            if p["tries"] >= 5:
                self.pairing = None
            return 403, {"error": "wrong code"}
        self.pairing = None
        token = secrets.token_hex(16)
        self.tokens = (self.tokens + [token])[-4:]
        say(f"[pair] paired with {p['host']}")
        return 200, {"token": token, "id": self.id}


# ---------------------------------------------------------------- LAN


def make_http(dev, web_root):
    class H(BaseHTTPRequestHandler):
        def log_message(self, *a):
            pass

        def reply(self, code, obj=None, body=None, ctype="application/json"):
            data = body if body is not None else dumps(obj or {}).encode()
            self.send_response(code)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Access-Control-Allow-Origin", "*")
            self.send_header("Connection", "close")
            self.end_headers()
            self.wfile.write(data)

        def authed(self):
            h = self.headers.get("Authorization", "")
            return h.startswith("Bearer ") and h[7:] in dev.tokens

        def body(self):
            n = int(self.headers.get("Content-Length", 0))
            if n > 2048:
                return None
            try:
                return json.loads(self.rfile.read(n) or b"{}")
            except ValueError:
                return None

        def do_OPTIONS(self):
            self.send_response(204)
            self.send_header("Access-Control-Allow-Origin", "*")
            self.send_header("Access-Control-Allow-Methods", "GET, POST, DELETE")
            self.send_header("Access-Control-Allow-Headers", "Authorization, Content-Type")
            self.send_header("Access-Control-Allow-Private-Network", "true")
            self.send_header("Content-Length", "0")
            self.end_headers()

        def do_GET(self):
            if self.path == "/api/status":
                return self.reply(200, dev.status())
            if self.path == "/api/config":
                return self.reply(200, dev.config_msg()) if self.authed() else self.reply(401, {"error": "pair first"})
            if self.path == "/ws" and self.headers.get("Upgrade", "").lower() == "websocket":
                return self.websocket()
            if self.path in ("/", "/index.html") and web_root:
                with open(os.path.join(web_root, "index.html"), "rb") as f:
                    return self.reply(200, body=f.read(), ctype="text/html; charset=utf-8")
            self.reply(404, {"error": "not found"})

        def do_POST(self):
            b = self.body()
            if b is None:
                return self.reply(413 if int(self.headers.get("Content-Length", 0)) > 2048 else 400, {"error": "bad body"})
            if self.path == "/api/pair":
                with dev.lock:
                    return self.reply(*dev.pair(b))
            if self.path == "/api/config":
                if not self.authed():
                    return self.reply(401, {"error": "pair first"})
                with dev.lock:
                    err = dev.set_config(b)
                return self.reply(400, {"error": err}) if err else self.reply(200, dev.config_msg())
            self.reply(404, {"error": "not found"})

        def do_DELETE(self):
            if self.path == "/api/pair" and self.authed():
                dev.tokens.remove(self.headers["Authorization"][7:])
                return self.reply(200, {"ok": True})
            self.reply(401, {"error": "pair first"})

        def websocket(self):
            self.send_response(101)
            self.send_header("Upgrade", "websocket")
            self.send_header("Connection", "Upgrade")
            self.send_header("Sec-WebSocket-Accept", ws_accept_key(self.headers["Sec-WebSocket-Key"]))
            self.end_headers()
            self.wfile.flush()
            sock = self.connection
            sock.settimeout(90)  # silent for 90 s: gone
            link = SockLink(sock, ws=True)
            say("[lan] WebSocket open")
            try:
                while True:
                    op, data = ws_read(sock)
                    if op == 8:
                        break
                    if op == 9:
                        sock.sendall(ws_frame(data, 10, mask=False))
                    elif op == 1:
                        if len(data) > MAX_MSG:
                            say(f"[lan] dropped a {len(data)}-byte frame")
                            continue
                        dev.receive(data, link)
            except (OSError, EOFError):
                pass
            if dev.ws is link:
                dev.ws = None
            say("[lan] WebSocket closed")
            self.close_connection = True

    return H


class Server(socketserver.ThreadingMixIn, socketserver.TCPServer):
    allow_reuse_address = True
    daemon_threads = True


def serve_v0(dev, port):
    """Old firmware: raw newline JSON on a TCP port, one client."""
    srv = socket.socket()
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("", port))
    srv.listen(1)
    while True:
        s, addr = srv.accept()
        say(f"[lan] v0 client from {addr[0]}")
        link = SockLink(s, ws=False)
        dev.ws = link
        buf = b""
        try:
            while True:
                part = s.recv(4096)
                if not part:
                    break
                buf += part
                *lines, buf = buf.split(b"\n")
                for line in lines:
                    dev.receive(line, link)
        except OSError:
            pass
        dev.ws = None


def start(args):
    """Starts a device in the background. Returns it (tests use this)."""
    dev = Device(args)
    if args.proto >= 1:
        srv = Server(("", args.port), make_http(dev, args.web))
        threading.Thread(target=srv.serve_forever, daemon=True).start()
    else:
        threading.Thread(target=serve_v0, args=(dev, args.port), daemon=True).start()

    def ticker():
        while True:
            time.sleep(0.5)
            with dev.lock:
                dev.tick()

    threading.Thread(target=ticker, daemon=True).start()
    return dev


def parse(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", type=int, help="LAN port (default 8080, or 4242 with --proto 0)")
    ap.add_argument("--proto", type=int, default=1, choices=[0, 1])
    ap.add_argument("--id", default="fa4e01")
    ap.add_argument("--mdns", action="store_true", help="advertise with avahi-publish")
    ap.add_argument("--link", help="also make a symlink to the pty here")
    ap.add_argument("--web", default=os.path.join(HERE, "..", "web"), help="serve this folder's index.html at /")
    a = ap.parse_args(argv)
    a.port = a.port or (8080 if a.proto >= 1 else 4242)
    return a


def main():
    args = parse()
    dev = start(args)
    say(f"USB at {dev.usb.path}")
    if args.link:
        if os.path.islink(args.link):
            os.remove(args.link)
        os.symlink(dev.usb.path, args.link)
        say(f"USB also at {args.link}")
    say(f"LAN at http://127.0.0.1:{args.port}/" if args.proto >= 1 else f"LAN raw TCP on {args.port}")
    pub = None
    if args.mdns:
        txt = [] if args.proto < 1 else [f"proto={args.proto}", "fw=fake-1.0", f"id={args.id}", "name=Tiny Mac"]
        pub = subprocess.Popen(["avahi-publish", "-s", f"Tiny Mac fake {args.id}", "_tinymac._tcp", str(args.port),
                                *txt], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        say("advertising _tinymac._tcp")
    keys = {"p": "playpause", "n": "next", "b": "prev", "+": "vol_up", "-": "vol_down"}
    try:
        for line in sys.stdin:
            if line.strip() in keys:
                with dev.lock:
                    dev.press(keys[line.strip()])
    except KeyboardInterrupt:
        pass
    else:
        while True:  # stdin closed (running under a test or in the background)
            time.sleep(3600)
    finally:
        if pub:
            pub.terminate()


if __name__ == "__main__":
    main()
