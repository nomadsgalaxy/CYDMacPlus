#!/usr/bin/env python3
"""An emulated BLE HID mouse for testing the Tiny Mac's Bluetooth host (the
-bt firmware) without a real one: a BlueZ GATT server and advertisement,
through Gio's D-Bus, on a Linux machine's Bluetooth. Not a real mouse.

  /usr/bin/python3 bt_test_mouse.py

It advertises as "TinyMac Mouse" (pair it from the Tiny Mac's Bluetooth
screen); once the board subscribes, it reads commands on stdin: "m dx dy"
move, "d"/"u" the button, "q" quit. It pairs Just Works (its own agent, no
dialog on the desktop); remove the board with bluetoothctl afterwards.
"""
import sys, threading
from gi.repository import Gio, GLib

BLUEZ = "org.bluez"
V = GLib.Variant
REPORT_MAP = bytes([0x05, 0x01, 0x09, 0x02, 0xA1, 0x01, 0x09, 0x01, 0xA1, 0x00, 0x05, 0x09, 0x19, 0x01, 0x29, 0x03,
                    0x15, 0x00, 0x25, 0x01, 0x95, 0x03, 0x75, 0x01, 0x81, 0x02, 0x95, 0x01, 0x75, 0x05, 0x81, 0x01,
                    0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x15, 0x81, 0x25, 0x7F, 0x75, 0x08, 0x95, 0x02, 0x81, 0x06,
                    0xC0, 0xC0])
ROOT, SVC, ADV, AGENT = "/tinymac/mouse", "/tinymac/mouse/svc0", "/tinymac/adv0", "/tinymac/agent"
CHRS = [  # path suffix, uuid, flags, value
    ("c0", "2a33", ["read", "notify"], bytes(3)),          # boot mouse input report
    ("c1", "2a4e", ["read", "write-without-response"], b"\x01"),
    ("c2", "2a4a", ["read"], b"\x11\x01\x00\x02"),
    ("c3", "2a4b", ["read"], REPORT_MAP),
    ("c4", "2a4c", ["write-without-response"], b""),
]
XML = {
    "om": """<node><interface name="org.freedesktop.DBus.ObjectManager"><method name="GetManagedObjects">
             <arg type="a{oa{sa{sv}}}" direction="out"/></method></interface></node>""",
    "chr": """<node><interface name="org.bluez.GattCharacteristic1">
             <method name="ReadValue"><arg type="a{sv}" direction="in"/><arg type="ay" direction="out"/></method>
             <method name="WriteValue"><arg type="ay" direction="in"/><arg type="a{sv}" direction="in"/></method>
             <method name="StartNotify"/><method name="StopNotify"/></interface></node>""",
    "props": """<node><interface name="org.freedesktop.DBus.Properties"><method name="GetAll">
             <arg type="s" direction="in"/><arg type="a{sv}" direction="out"/></method></interface></node>""",
    "adv": """<node><interface name="org.bluez.LEAdvertisement1"><method name="Release"/></interface></node>""",
    "agent": """<node><interface name="org.bluez.Agent1"><method name="Release"/><method name="Cancel"/>
             <method name="RequestConfirmation"><arg type="o" direction="in"/><arg type="u" direction="in"/></method>
             <method name="RequestAuthorization"><arg type="o" direction="in"/></method>
             <method name="AuthorizeService"><arg type="o" direction="in"/><arg type="s" direction="in"/></method>
             </interface></node>""",
}
iface = lambda k: Gio.DBusNodeInfo.new_for_xml(XML[k]).interfaces[0]

bus = Gio.bus_get_sync(Gio.BusType.SYSTEM)
notifying, regs = {}, []


def chr_props(suffix, uuid, flags):
    return {"Service": V("o", SVC), "UUID": V("s", uuid), "Flags": V("as", flags)}


def managed():
    objs = {SVC: {"org.bluez.GattService1": {"UUID": V("s", "1812"), "Primary": V("b", True)}}}
    for suffix, uuid, flags, _ in CHRS:
        objs[f"{SVC}/{suffix}"] = {"org.bluez.GattCharacteristic1": chr_props(suffix, uuid, flags)}
    return V("(a{oa{sa{sv}}})", (objs,))


def on_call(conn, sender, path, iface_name, method, params, inv):
    suffix = path.rsplit("/", 1)[-1]
    chr_ = next((c for c in CHRS if c[0] == suffix), None)
    if method == "GetManagedObjects":
        return inv.return_value(managed())
    if method == "GetAll" and path == ADV:
        return inv.return_value(V("(a{sv})", ({"Type": V("s", "peripheral"), "ServiceUUIDs": V("as", ["1812"]),
                                               "Appearance": V("q", 0x03C2), "LocalName": V("s", "TinyMac Mouse"),
                                               "Discoverable": V("b", True)},)))
    if method == "GetAll" and chr_:
        return inv.return_value(V("(a{sv})", (chr_props(*chr_[:3]),)))
    if method == "ReadValue" and chr_:
        return inv.return_value(V("(ay)", (chr_[3],)))
    if method == "StartNotify":
        notifying[path] = True
        print("[mouse] the board subscribed", flush=True)
    if method == "StopNotify":
        notifying[path] = False
    if method == "RequestConfirmation":
        print("[mouse] pairing (Just Works)", flush=True)
    inv.return_value(None)


def reg(path, key):
    regs.append(bus.register_object(path, iface(key), on_call, None, None))


reg(ROOT, "om")
for suffix, *_ in CHRS:
    reg(f"{SVC}/{suffix}", "chr")
    reg(f"{SVC}/{suffix}", "props")
reg(ADV, "adv")
reg(ADV, "props")
reg(AGENT, "agent")


def bluez(path, iface_name, method, args):
    return bus.call_sync(BLUEZ, path, iface_name, method, args, None, Gio.DBusCallFlags.NONE, 10000, None)


bluez("/org/bluez", "org.bluez.AgentManager1", "RegisterAgent", V("(os)", (AGENT, "NoInputNoOutput")))
loop = GLib.MainLoop()


def done(src, res, what):
    try:
        bus.call_finish(res)
        print(f"[mouse] {what}", flush=True)
    except GLib.Error as e:
        print(f"[mouse] {what} failed: {e.message}", flush=True)


def register():
    for what, path, i, m in (("GATT up", "/org/bluez/hci0", "org.bluez.GattManager1", "RegisterApplication"),
                             ("advertising", "/org/bluez/hci0", "org.bluez.LEAdvertisingManager1", "RegisterAdvertisement")):
        obj = ROOT if what == "GATT up" else ADV
        for attempt in range(5):  # the controller sometimes refuses (0x03): try again
            try:
                bluez(path, i, m, V("(oa{sv})", (obj, {})))
                print(f"[mouse] {what}", flush=True)
                break
            except GLib.Error as e:
                if "AlreadyExists" in e.message:
                    print(f"[mouse] {what} (already)", flush=True)
                    break
                print(f"[mouse] {what} failed ({e.message}), again", flush=True)
                import time; time.sleep(1)


threading.Thread(target=register, daemon=True).start()  # blocking calls off the main loop, so BlueZ's calls to us get answered

btn = [0]


def send(report):
    path = f"{SVC}/c0"
    print(f"[mouse] report {report.hex()} {'sent' if notifying.get(path) else 'not subscribed'}", flush=True)
    if notifying.get(path):
        bus.emit_signal(None, path, "org.freedesktop.DBus.Properties", "PropertiesChanged",
                        V("(sa{sv}as)", ("org.bluez.GattCharacteristic1", {"Value": V("ay", report)}, [])))
    return False


def stdin():
    for line in sys.stdin:
        f = line.split()
        if not f:
            continue
        if f[0] == "q":
            break
        if f[0] in "du":
            btn[0] = 1 if f[0] == "d" else 0
            GLib.idle_add(send, bytes([btn[0], 0, 0]))
        if f[0] == "m":
            GLib.idle_add(send, bytes([btn[0], int(f[1]) & 0xff, int(f[2]) & 0xff]))
    GLib.idle_add(loop.quit)


threading.Thread(target=stdin, daemon=True).start()
try:
    loop.run()
finally:
    for path, i, m, a in ((("/org/bluez/hci0", "org.bluez.LEAdvertisingManager1", "UnregisterAdvertisement", V("(o)", (ADV,)))),
                          (("/org/bluez/hci0", "org.bluez.GattManager1", "UnregisterApplication", V("(o)", (ROOT,)))),
                          (("/org/bluez", "org.bluez.AgentManager1", "UnregisterAgent", V("(o)", (AGENT,))))):
        try:
            bluez(path, i, m, a)
        except GLib.Error:
            pass
    print("[mouse] stopped", flush=True)
