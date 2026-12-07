// Bluetooth keyboard and mouse (the classic512-bt build, bt_keyboard=on): a
// BLE HID host on NimBLE. docs/keyboard.md.
//
// Devices are asked for the HID boot protocol, the fixed reports every BLE
// keyboard and mouse that can work in a BIOS supports (8 bytes of keyboard,
// 3 of mouse), so there's no report descriptor to parse. Pairing shows a
// passkey to type on the keyboard; bonds live in NVS, and paired devices are
// reconnected whenever they're in range, two at a time.
#ifdef TINYMAC_BT
#include <NimBLEDevice.h>
#include "classic.h"
#include "bt.h"
extern "C" {
#include "keymap.h"
}

static const NimBLEUUID HID("1812"), PROTOCOL_MODE("2A4E"), BOOT_KBD_IN("2A22"), BOOT_MOUSE_IN("2A33");

// ---------------------------------------------------------------- reports to the Mac

// HID usage (0x04-0x38, 0x39 caps lock) to the Mac Plus key; 0xff for none.
// The Plus has no Control or function keys; Escape and the arrows are below.
static const uint8_t usage_to_mac[0x3A] = {
    0xff, 0xff, 0xff, 0xff,                                                          // 00-03
    MKC_A, MKC_B, MKC_C, MKC_D, MKC_E, MKC_F, MKC_G, MKC_H, MKC_I, MKC_J, MKC_K,      // 04-0E
    MKC_L, MKC_M, MKC_N, MKC_O, MKC_P, MKC_Q, MKC_R, MKC_S, MKC_T, MKC_U, MKC_V,      // 0F-19
    MKC_W, MKC_X, MKC_Y, MKC_Z,                                                      // 1A-1D
    MKC_1, MKC_2, MKC_3, MKC_4, MKC_5, MKC_6, MKC_7, MKC_8, MKC_9, MKC_0,            // 1E-27
    MKC_Return, 0xff, MKC_BackSpace, MKC_Tab, MKC_Space,                             // 28-2C (29 Escape)
    MKC_Minus, MKC_Equal, MKC_LeftBracket, MKC_RightBracket, MKC_BackSlash, 0xff,    // 2D-32
    MKC_SemiColon, MKC_SingleQuote, MKC_Grave, MKC_Comma, MKC_Period, MKC_Slash,     // 33-38
    MKC_CapsLock,                                                                    // 39
};

static void key(uint8_t mac, bool down)
{
    uint8_t b = (mac << 1 | 1) | (down ? 0 : 0x80);
    classic_type_keys(&b, 1);
}

// The Plus keyboard's arrows and keypad send 0x79 first, then the key's byte
// (0x80 for a release); its = / * + keys are Shift (0x71) plus an arrow's
// byte. Checked one by one with the Calculator desk accessory. HID usages
// 0x4F-0x63 to the byte; 0x100 marks the Shift ones.
static uint16_t keypad_byte(uint8_t usage)
{
    static const uint16_t bytes[] = {
        0x05, 0x0D, 0x11, 0x1B,           // 4F-52: right, left, down, up
        0x0F, 0x11B, 0x105, 0x1D,         // 53-56: Num Lock (the Plus's Clear), /, *, -
        0x10D, 0x19, 0x27, 0x29,          // 57-5A: +, Enter, 1, 2
        0x2B, 0x2D, 0x2F, 0x31,           // 5B-5E: 3, 4, 5, 6
        0x33, 0x37, 0x39, 0x25,           // 5F-62: 7, 8, 9, 0
        0x03,                             // 63: .
    };
    if (usage == 0x67) return 0x111;  // =
    return usage >= 0x4F && usage <= 0x63 ? bytes[usage - 0x4F] : 0;
}

static bool keypad(uint8_t usage, bool down)
{
    uint16_t k = keypad_byte(usage);
    if (!k) return false;
    uint8_t b[4];
    int n = 0;
    if ((k & 0x100) && down) b[n++] = 0x71;  // Shift
    b[n++] = 0x79;
    b[n++] = (k & 0xff) | (down ? 0 : 0x80);
    if ((k & 0x100) && down) b[n++] = 0xF1;  // Shift up again
    classic_type_keys(b, n);
    return true;
}

// Escape has no Plus key: it's Command-period, the Mac's "stop".
static void escape()
{
    const uint8_t b[4] = {MKC_Command << 1 | 1, MKC_Period << 1 | 1, MKC_Period << 1 | 0x81, MKC_Command << 1 | 0x81};
    classic_type_keys(b, 4);
}

// One key going down or up, whatever kind it is.
static void usage_key(uint8_t u, bool down)
{
    if (keypad(u, down)) return;
    if (u == 0x29) {
        if (down) escape();
        return;
    }
    if (u >= 4 && u < sizeof(usage_to_mac) && usage_to_mac[u] != 0xff) key(usage_to_mac[u], down);
}

// Modifier bits: 0 Ctrl, 1 Shift, 2 Alt, 3 GUI, then the same on the right.
// Command is the Mac key or Control (for PC keyboards); Option is Alt.
static uint8_t mac_mods(uint8_t m)
{
    return ((m & 0x99) ? 1 : 0) | ((m & 0x22) ? 2 : 0) | ((m & 0x44) ? 4 : 0);  // 1 Command, 2 Shift, 4 Option
}

// A boot keyboard report: modifiers, reserved, up to 6 keys held. Typed as
// the difference from the last report.
static void keyboard_report(const uint8_t *r, size_t len)
{
    static uint8_t last[8];
    if (len < 8) return;
    uint8_t was = mac_mods(last[0]), now = mac_mods(r[0]);
    static const uint8_t mod_key[3] = {MKC_Command, MKC_Shift, MKC_Option};
    for (int i = 0; i < 3; i++)
        if ((was ^ now) & (1 << i)) key(mod_key[i], now & (1 << i));
    for (int i = 2; i < 8; i++)  // released: in the last report, not in this one
        if (last[i] >= 4 && !memchr(r + 2, last[i], 6)) usage_key(last[i], false);
    for (int i = 2; i < 8; i++)  // pressed
        if (r[i] >= 4 && !memchr(last + 2, r[i], 6)) usage_key(r[i], true);
    memcpy(last, r, 8);
}

// A boot mouse report: buttons, dx, dy (signed). Any button is the Mac's one.
static void mouse_report(const uint8_t *r, size_t len)
{
    static int last_btn = 0, logged = 0;
    if (logged < 5) logged++, Serial.printf("[bt] mouse report: %u bytes, %02x %02x %02x\n", (unsigned)len, r[0], len > 1 ? r[1] : 0, len > 2 ? r[2] : 0);
    if (len < 3) return;
    int btn = (r[0] & 7) ? 1 : 0;
    classic_mouse_rel((int8_t)r[1], (int8_t)r[2], btn != last_btn ? btn : -1);
    last_btn = btn;
}

// ---------------------------------------------------------------- connections

static uint32_t passkey;
static volatile bool pairing_done, pairing_ok;

class Callbacks : public NimBLEClientCallbacks {
    void onDisconnect(NimBLEClient *c, int reason) override
    {
        Serial.printf("[bt] %s disconnected (%d)\n", c->getPeerAddress().toString().c_str(), reason);
    }
    void onAuthenticationComplete(NimBLEConnInfo &info) override
    {
        pairing_ok = info.isEncrypted();
        pairing_done = true;
    }
};
static Callbacks callbacks;

// Connects (or reconnects) a HID device and subscribes to its boot report.
// False if it isn't a usable keyboard or mouse.
static bool attach(const NimBLEAddress &addr, BtKind *kind)
{
    NimBLEClient *c = NimBLEDevice::getClientByPeerAddress(addr);
    if (!c) c = NimBLEDevice::createClient(addr);
    if (!c) return false;
    c->setClientCallbacks(&callbacks, false);
    c->setConnectTimeout(5000);
    if (!c->isConnected() && !c->connect(addr)) return false;
    pairing_done = false;
    if (!c->secureConnection()) {  // pairs the first time (the passkey), or encrypts with the bond
        c->disconnect();
        return false;
    }
    NimBLERemoteService *hid = c->getService(HID);
    NimBLERemoteCharacteristic *kbd = hid ? hid->getCharacteristic(BOOT_KBD_IN) : nullptr;
    NimBLERemoteCharacteristic *mouse = hid ? hid->getCharacteristic(BOOT_MOUSE_IN) : nullptr;
    NimBLERemoteCharacteristic *mode = hid ? hid->getCharacteristic(PROTOCOL_MODE) : nullptr;
    if (!kbd && !mouse) {
        Serial.printf("[bt] %s has no boot keyboard or mouse report\n", addr.toString().c_str());
        c->disconnect();
        return false;
    }
    if (mode) mode->writeValue((uint8_t)0, false);  // boot protocol
    bool ok = kbd ? kbd->subscribe(true, [](NimBLERemoteCharacteristic *, uint8_t *d, size_t n, bool) { keyboard_report(d, n); })
                  : mouse->subscribe(true, [](NimBLERemoteCharacteristic *, uint8_t *d, size_t n, bool) { mouse_report(d, n); });
    if (kind) *kind = kbd ? BT_KEYBOARD : BT_MOUSE;
    Serial.printf("[bt] %s connected: %s%s\n", addr.toString().c_str(), kbd ? "keyboard" : "mouse", ok ? "" : " (no reports)");
    return ok;
}

// Paired devices that aren't connected: try them every 15 s (they sleep).
static void reconnect_task(void *)
{
    for (;;) {
        for (int i = 0; i < NimBLEDevice::getNumBonds(); i++) {
            NimBLEAddress a = NimBLEDevice::getBondedAddress(i);
            NimBLEClient *c = NimBLEDevice::getClientByPeerAddress(a);
            if ((!c || !c->isConnected()) && NimBLEDevice::getConnectedClients().size() < 2) attach(a, nullptr);
        }
        vTaskDelay(pdMS_TO_TICKS(15000));
    }
}

void bt_begin()
{
    NimBLEDevice::init("Tiny Mac");
    NimBLEDevice::setSecurityAuth(true, true, true);           // bond, passkey, secure connections
    NimBLEDevice::setSecurityIOCap(BLE_HS_IO_DISPLAY_ONLY);  // we show the passkey; the keyboard types it
    xTaskCreatePinnedToCore(reconnect_task, "bt", 4096, nullptr, 1, nullptr, 0);
    Serial.printf("[bt] up: %d paired; heap free %u largest %u\n", NimBLEDevice::getNumBonds(),
                  (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMaxAllocHeap());
}

// ---------------------------------------------------------------- for the pairing screen

int bt_scan(BtDevice *out, int max, uint32_t ms)
{
    NimBLEScan *scan = NimBLEDevice::getScan();
    scan->setActiveScan(true);
    NimBLEScanResults res = scan->getResults(ms, false);
    int n = 0;
    for (int i = 0; i < res.getCount() && n < max; i++) {
        const NimBLEAdvertisedDevice *d = res.getDevice(i);
        uint16_t app = d->getAppearance();
        bool hid = d->isAdvertisingService(HID) || (app >= 0x03C0 && app <= 0x03CF);
        if (!hid) continue;
        BtDevice &o = out[n++];
        snprintf(o.name, sizeof(o.name), "%s", d->getName().length() ? d->getName().c_str() : d->getAddress().toString().c_str());
        o.addr = d->getAddress();
        o.kind = app == 0x03C2 ? BT_MOUSE : app == 0x03C1 ? BT_KEYBOARD : BT_UNKNOWN;
        o.rssi = d->getRSSI();
        o.paired = NimBLEDevice::isBonded(o.addr);
    }
    // Paired devices the scan didn't see (connected ones don't advertise) are listed too, so they can be forgotten.
    for (int i = 0; i < NimBLEDevice::getNumBonds() && n < max; i++) {
        NimBLEAddress a = NimBLEDevice::getBondedAddress(i);
        bool listed = false;
        for (int j = 0; j < n && !listed; j++) listed = out[j].addr == a;
        if (listed) continue;
        BtDevice &o = out[n++];
        NimBLEClient *c = NimBLEDevice::getClientByPeerAddress(a);
        snprintf(o.name, sizeof(o.name), "%s %s", c && c->isConnected() ? "Connected" : "Paired", a.toString().c_str());
        o.addr = a, o.kind = BT_UNKNOWN, o.rssi = 0, o.paired = true;
    }
    Serial.printf("[bt] scan: %d devices seen, %d keyboards or mice\n", (int)res.getCount(), n);
    scan->clearResults();
    return n;
}

uint32_t bt_new_passkey()
{
    passkey = 100000 + esp_random() % 900000;
    NimBLEDevice::setSecurityPasskey(passkey);
    return passkey;
}

bool bt_pair(const BtDevice &d, BtKind *kind) { return attach(d.addr, kind); }

void bt_forget(const BtDevice &d)
{
    NimBLEClient *c = NimBLEDevice::getClientByPeerAddress(d.addr);
    if (c) c->disconnect();
    NimBLEDevice::deleteBond(d.addr);
    Serial.printf("[bt] forgot %s\n", d.name);
}

int bt_connected() { return NimBLEDevice::getConnectedClients().size(); }
#endif  // TINYMAC_BT
