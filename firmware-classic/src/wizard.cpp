// The Wi-Fi wizard: native screens drawn straight to the panel before the Mac
// starts, so it has the whole heap. Pick a network from a list, type the
// password on a full-screen keyboard (or on a phone, through the Tiny Mac's
// own hotspot), join, pick a town for the weather, then show the address for
// 10 seconds.
#include <HTTPClient.h>
#include <memory>
#include <Preferences.h>
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <qrcode.h>
#include <ArduinoJson.h>
#include "classic.h"
#include "net.h"
#include "wizard.h"
#include "card.h"
#include "keyboard.h"
#include "touch.h"
#include "bt.h"

static TFT_eSPI *tft;
static const int W = 320, H = 240;

// ---------------------------------------------------------------- drawing

// A classic window filling the screen, with the logo at the left of its
// striped title bar.
void wizard_window(TFT_eSPI &t, const char *title)
{
    t.fillScreen(TFT_WHITE);
    t.drawRect(0, 0, W, H, TFT_BLACK);
    for (int y = 4; y <= 16; y += 2) t.drawFastHLine(4, y, W - 8, TFT_BLACK);  // striped title bar
    int tw = t.textWidth(title, 2) + 16;
    t.fillRect((W - tw) / 2, 2, tw, 17, TFT_WHITE);
    t.setTextColor(TFT_BLACK, TFT_WHITE);
    t.drawCentreString(title, W / 2, 3, 2);
    t.fillRect(6, 2, LOGO_SMALL + 4, 17, TFT_WHITE);
    logo_draw(t, 8, 2, false);
    t.drawFastHLine(0, 20, W, TFT_BLACK);
}

static void window(const char *title) { wizard_window(*tft, title); }

struct Button {
    int x, y, w, h;
    const char *label;
    bool hit(int px, int py) const { return px >= x && px < x + w && py >= y && py < y + h; }
};

static void button(const Button &b, bool bold = false, bool pressed = false)
{
    tft->fillRoundRect(b.x, b.y, b.w, b.h, 7, pressed ? TFT_BLACK : TFT_WHITE);
    tft->drawRoundRect(b.x, b.y, b.w, b.h, 7, TFT_BLACK);
    if (bold) tft->drawRoundRect(b.x - 3, b.y - 3, b.w + 6, b.h + 6, 9, TFT_BLACK);  // the default button
    tft->setTextColor(pressed ? TFT_WHITE : TFT_BLACK);
    tft->drawCentreString(b.label, b.x + b.w / 2, b.y + (b.h - 16) / 2, 2);
}

static void bars(int x, int y, int rssi)
{
    int n = rssi > -55 ? 4 : rssi > -65 ? 3 : rssi > -75 ? 2 : 1;
    for (int i = 0; i < 4; i++) {
        int h = 4 + i * 3;
        if (i < n) tft->fillRect(x + i * 5, y + 13 - h, 3, h, TFT_BLACK);
        else tft->drawRect(x + i * 5, y + 13 - h, 3, h, TFT_BLACK);
    }
}

static void padlock(int x, int y)
{
    tft->drawRoundRect(x + 1, y, 7, 8, 3, TFT_BLACK);
    tft->fillRect(x, y + 5, 9, 7, TFT_BLACK);
}

// ---------------------------------------------------------------- touch

// Waits for a tap; returns false on timeout. The same touch tracking as the
// keyboard (keyboard.cpp: the landing and lift trimmed off, pressure
// hysteresis), tested in tools/touchsim/. Keeps the serial bridge going so
// test hooks (injected touches, panel dumps) work.
static bool tap(int *x, int *y, uint32_t timeout_ms = 0)
{
    TouchTrack t = {};
    uint32_t t0 = millis();
    for (;;) {
        bridge_poll();
        wizard_service();
        int sx, sy;
        bool ok;
        int z = classic_touch_z(&sx, &sy, &ok);
        if (tt_feed(t, z, sx, sy, ok, x, y) == TT_UP && *x >= 0) return true;
        if (timeout_ms && millis() - t0 > timeout_ms && !t.contact) return false;
        delay(10);
    }
}

// ---------------------------------------------------------------- keyboard

// One character on a key or the preview. Font 4 draws ` as a degree sign and
// ' as a curly quote (font 2 too); a password needs the exact character, so
// those three are drawn as plain strokes. y is the top of a font 4 line.
static void draw_char(char ch, int cx, int y)
{
    char buf[2] = {ch, 0};
    uint16_t col = tft->textcolor;
    if (ch == '\'') {
        tft->fillRect(cx - 1, y + 3, 3, 9, col);
    } else if (ch == '"') {
        tft->fillRect(cx - 5, y + 3, 3, 9, col);
        tft->fillRect(cx + 3, y + 3, 3, 9, col);
    } else if (ch == '`') {
        for (int i = 0; i < 3; i++) tft->drawLine(cx - 3 + i, y + 3, cx + 2 + i, y + 9, col);
    } else {
        tft->drawCentreString(buf, cx, y, 4);
    }
}

// A key, drawn like a key cap: a rounded box inside its touch area (the touch
// areas tile the screen; the gaps are only drawn).
static void draw_cap(const Keyboard &k, const KbKey &c, bool pressed, const char *ok_label, const char *cancel_label)
{
    int x = c.x + 1, y = c.y + 2, w = c.w - 2, h = c.h - 4;
    bool on = pressed || (c.kind == KB_SHIFT && (k.shift || k.caps));
    tft->fillRect(c.x, c.y, c.w, c.h, TFT_WHITE);
    tft->fillRoundRect(x, y, w, h, 5, on ? TFT_BLACK : TFT_WHITE);
    tft->drawRoundRect(x, y, w, h, 5, TFT_BLACK);
    if (!on) tft->drawFastHLine(x + 3, y + h, w - 6, TFT_BLACK);  // a little depth under the cap
    tft->setTextColor(on ? TFT_WHITE : TFT_BLACK);
    const char *label = c.label;
    if (c.kind == KB_OK) label = ok_label;
    if (c.kind == KB_CANCEL) label = cancel_label;
    if (c.kind == KB_SHOW) label = k.show ? "Hide" : "Show";
    if (c.kind == KB_SHIFT && k.caps) label = "CAPS";
    if (c.kind == KB_CHAR) {
        draw_char(k.page == 0 && (k.shift || k.caps) ? toupper(c.ch) : c.ch, c.x + c.w / 2, c.y + (c.h - 26) / 2);
    } else {
        tft->drawCentreString(label, c.x + c.w / 2, c.y + (c.h - 16) / 2, 2);
    }
}

// The title (small, over the field) and the field itself, between Cancel and Show.
static void draw_field(const Keyboard &k, const char *title)
{
    const int fx = 68, fw = W - 136;
    tft->fillRect(fx - 2, 0, fw + 4, KB_KEYS_Y - 2, TFT_WHITE);
    tft->setTextColor(TFT_BLACK, TFT_WHITE);
    String t = title;
    while (t.length() && tft->textWidth(t, 1) > fw) t.remove(t.length() - 1);
    tft->drawCentreString(t, W / 2, 2, 1);
    tft->drawRect(fx, 12, fw, 24, TFT_BLACK);
    String shown = k.text;
    if (!k.show) shown = String("********************************************************************").substring(0, k.len);
    while (shown.length() && tft->textWidth(shown, 2) > fw - 10) shown.remove(0, 1);  // show the end
    tft->drawString(shown, fx + 4, 16, 2);
    tft->drawFastVLine(fx + 5 + tft->textWidth(shown, 2), 15, 18, TFT_BLACK);  // cursor
}

static void draw_keys(const Keyboard &k, const char *ok_label, const char *cancel_label)
{
    const KbKey *keys;
    int n = kb_keys(k, &keys);
    for (int i = 0; i < n; i++)
        if (keys[i].kind != KB_SHOW || k.secret) draw_cap(k, keys[i], false, ok_label, cancel_label);
    tft->drawFastHLine(0, KB_KEYS_Y - 2, W, TFT_BLACK);
}

struct Rect {
    int x, y, w, h;
    bool meets(const KbKey &c) const { return c.x < x + w && x < c.x + c.w && c.y < y + h && y < c.y + c.h; }
};

// The pressed key and, for characters, a bigger copy of it above the finger
// (which hides the key itself). Returns the area to repaint afterwards.
static Rect show_preview(const Keyboard &k, const KbKey &c, const char *ok_label, const char *cancel_label)
{
    draw_cap(k, c, true, ok_label, cancel_label);
    if (c.kind != KB_CHAR) return {c.x, c.y, c.w, c.h};
    Rect r = {c.x + c.w / 2 - 24, c.y - 54, 48, 60};
    r.x = r.x < 0 ? 0 : r.x + r.w > W ? W - r.w : r.x;
    if (r.y < 0) r.y = 0;
    tft->fillRoundRect(r.x, r.y, r.w, r.h, 8, TFT_WHITE);
    tft->drawRoundRect(r.x, r.y, r.w, r.h, 8, TFT_BLACK);
    tft->drawRoundRect(r.x + 1, r.y + 1, r.w - 2, r.h - 2, 7, TFT_BLACK);
    tft->setTextColor(TFT_BLACK);
    draw_char(k.page == 0 && (k.shift || k.caps) ? toupper(c.ch) : c.ch, r.x + r.w / 2, r.y + 17);
    return {r.x, r.y, r.w, c.y + c.h - r.y};
}

static void repaint(const Keyboard &k, const Rect &r, const char *title, const char *ok_label, const char *cancel_label)
{
    const KbKey *keys;
    int n = kb_keys(k, &keys);
    if (r.y < KB_KEYS_Y) draw_field(k, title);
    for (int i = 0; i < n; i++)
        if (r.meets(keys[i]) && (keys[i].kind != KB_SHOW || k.secret)) draw_cap(k, keys[i], false, ok_label, cancel_label);
    if (r.y < KB_KEYS_Y) tft->drawFastHLine(0, KB_KEYS_Y - 2, W, TFT_BLACK);
}

// The full-screen keyboard. The text stays visible unless Hide is tapped
// (it's a home gadget, and a typo you can see is a typo you can fix). Keys
// type when the finger lifts, so sliding off one cancels it. Returns false
// on Cancel.
bool wizard_keypad(const char *title, String &text, bool secret, const char *ok_label, const char *cancel_label)
{
    std::unique_ptr<Keyboard> kp(new Keyboard);  // heap, not a static: the Mac needs the RAM later
    Keyboard &k = *kp;
    kb_begin(k, text.c_str(), secret);
    tft->fillScreen(TFT_WHITE);
    draw_keys(k, ok_label, cancel_label);
    draw_field(k, title);
    const KbKey *keys;
    Rect shown = {0, 0, 0, 0};
    bool has_preview = false;
    for (;;) {
        bridge_poll();
        wizard_service();
        int sx, sy;
        bool ok;
        int z = classic_touch_z(&sx, &sy, &ok);
        uint8_t page = k.page;
        bool shift = k.shift, caps = k.caps, show = k.show;
        KbEvent e = kb_feed(k, z, sx, sy, ok, millis());
        if (e == KB_NONE) {
            delay(10);
            continue;
        }
        if (e == KB_DONE || e == KB_CANCELLED) {
            text = k.text;
            Serial.printf("[wizard] keyboard: %s, %d characters\n", e == KB_DONE ? ok_label : cancel_label, k.len);
            kb_free();
            return e == KB_DONE;
        }
        kb_keys(k, &keys);
        if (page != k.page || shift != k.shift || caps != k.caps) {
            draw_keys(k, ok_label, cancel_label);  // a new page, or the letters change case
            has_preview = false;
        } else if (has_preview) {
            repaint(k, shown, title, ok_label, cancel_label);
            has_preview = false;
        }
        if (e == KB_TYPED || show != k.show) draw_field(k, title);
        if (e == KB_PREVIEW && k.preview >= 0) {
            shown = show_preview(k, keys[k.preview], ok_label, cancel_label);
            has_preview = true;
        }
        delay(10);
    }
}

// ---------------------------------------------------------------- screens

struct Net {
    String ssid;
    int rssi;
    bool open, saved;
};

static int scan(Net *nets, int max)
{
    window("Choose a Wi-Fi Network");
    tft->drawCentreString("Looking for networks...", W / 2, 110, 2);
    // A join still trying in the background (the saved network that just
    // timed out) makes the scan fail, which reads as no networks at all.
    WiFi.disconnect();
    int n = WiFi.scanNetworks(), count = 0;
    if (n <= 0) {  // straight after the phone hotspot the radio answers 0, not an error
        Serial.printf("[wizard] scan failed (%d), trying again\n", n);
        delay(500);
        n = WiFi.scanNetworks();
    }
    for (int i = 0; i < n && count < max; i++) {
        String s = WiFi.SSID(i);
        bool dup = s.isEmpty();
        for (int j = 0; j < count && !dup; j++) dup = nets[j].ssid == s;
        if (!dup) nets[count++] = {s, WiFi.RSSI(i), WiFi.encryptionType(i) == WIFI_AUTH_OPEN, false};
    }
    WiFi.scanDelete();
    String saved[NET_SAVED];
    int ns = net_saved(saved, nullptr);
    for (int i = 0; i < count; i++)
        for (int j = 0; j < ns; j++) nets[i].saved |= nets[i].ssid == saved[j];
    std::sort(nets, nets + count, [](const Net &a, const Net &b) { return a.rssi > b.rssi; });
    String list;  // in screen order, * for saved ones
    for (int i = 0; i < count; i++) list += (i ? ", " : "") + nets[i].ssid + (nets[i].saved ? "*" : "");
    Serial.printf("[wizard] found %d networks: %s\n", count, list.c_str());
    return count;
}

enum Pick { PICK_NET, PICK_OTHER, PICK_SKIP, PICK_RESCAN, PICK_PHONE };

// The first screen: the networks (5 to a page, strongest first), and the
// other ways in: a network that isn't listed, setting it up from a phone, or
// the card.
static Pick choose(Net *nets, int n, int *chosen)
{
    const int RH = 30, Y0 = 40;
    const Button rescan_b = {4, 200, 74, 36, "Rescan"}, other_b = {82, 200, 74, 36, "Other..."},
                 phone_b = {160, 200, 82, 36, "Use Phone"}, skip_b = {246, 200, 70, 36, "Skip"};
    // Up to 5 networks, or 4 and "More networks..." when there are more than 5.
    const int per = n > 5 ? 4 : 5;
    int page = 0;
    for (;;) {
        window("Choose a Wi-Fi Network");
        tft->setTextColor(TFT_BLACK, TFT_WHITE);
        tft->drawCentreString("Or put your Wi-Fi in tinymac.cfg on the card", W / 2, 22, 2);
        int rows = 0;
        for (; rows < per && page * per + rows < n; rows++) {
            const Net &e = nets[page * per + rows];
            int y = Y0 + rows * RH;
            String name = e.ssid;
            while (tft->textWidth(name, 2) > 222) name.remove(name.length() - 1);
            tft->drawString(name, 12, y + 7, 2);
            if (e.saved) {  // a check mark: this Tiny Mac knows the password
                tft->drawLine(242, y + 15, 246, y + 19, TFT_BLACK), tft->drawLine(246, y + 19, 254, y + 9, TFT_BLACK);
                tft->drawLine(242, y + 16, 246, y + 20, TFT_BLACK), tft->drawLine(246, y + 20, 254, y + 10, TFT_BLACK);
            }
            if (!e.open) padlock(262, y + 9);
            bars(278, y + 8, e.rssi);
            tft->drawFastHLine(6, y + RH - 1, W - 12, TFT_BLACK);
        }
        if (n > 5) {
            tft->drawString("More networks...", 12, Y0 + 4 * RH + 7, 2);
            tft->drawFastHLine(6, Y0 + 5 * RH - 1, W - 12, TFT_BLACK);
        }
        if (!n) tft->drawCentreString("No networks found", W / 2, 110, 2);
        tft->drawFastHLine(0, 194, W, TFT_BLACK);
        button(rescan_b);
        button(other_b);
        button(phone_b);
        button(skip_b);
        int x, y;
        tap(&x, &y);
        if (rescan_b.hit(x, y)) return PICK_RESCAN;
        if (other_b.hit(x, y)) return PICK_OTHER;
        if (phone_b.hit(x, y)) return PICK_PHONE;
        if (skip_b.hit(x, y)) return PICK_SKIP;
        int r = (y - Y0) / RH;
        if (y < Y0 || r > 4) continue;
        if (n > 5 && r == 4) {
            page = (page + 1) * per < n ? page + 1 : 0;
            continue;
        }
        if (r < rows) {
            *chosen = page * per + r;
            tft->fillRect(4, Y0 + r * RH, W - 8, RH - 1, TFT_BLACK);  // selection highlight
            tft->setTextColor(TFT_WHITE, TFT_BLACK);
            tft->drawString(nets[*chosen].ssid, 12, Y0 + r * RH + 7, 2);
            delay(150);
            return PICK_NET;
        }
    }
}

// ---------------------------------------------------------------- from a phone

// The Tiny Mac's own WPA2 hotspot, a QR code to join it, and a page (the
// captive portal) to type the home network's password on the phone's
// keyboard. Returns true once the Tiny Mac has joined; the hotspot is gone
// again either way.
static WebServer *portal;
static String portal_ssid, portal_pass, portal_status;
static bool portal_got;

static void draw_qr(const char *text, int x, int y, int box)
{
    static int qx, qy, qbox;
    qx = x, qy = y, qbox = box;
    esp_qrcode_config_t cfg = ESP_QRCODE_CONFIG_DEFAULT();
    cfg.max_qrcode_version = 6;
    cfg.qrcode_ecc_level = ESP_QRCODE_ECC_MED;
    cfg.display_func = [](esp_qrcode_handle_t q) {
        int n = esp_qrcode_get_size(q), m = qbox / (n + 4);  // a 2-module quiet zone all round
        int ox = qx + (qbox - n * m) / 2, oy = qy + (qbox - n * m) / 2;
        tft->fillRect(qx, qy, qbox, qbox, TFT_WHITE);
        for (int r = 0; r < n; r++)
            for (int c = 0; c < n; c++)
                if (esp_qrcode_get_module(q, c, r)) tft->fillRect(ox + c * m, oy + r * m, m, m, TFT_BLACK);
    };
    esp_qrcode_generate(&cfg, text);
}

// Wi-Fi QR codes escape \ ; , : and " with a backslash.
static String qr_escape(const String &s)
{
    String o;
    for (char c : s) {
        if (strchr("\\;,:\"", c)) o += '\\';
        o += c;
    }
    return o;
}

static String html_escape(const String &s)
{
    String o;
    for (char c : s) o += c == '<' ? "&lt;" : c == '>' ? "&gt;" : c == '&' ? "&amp;" : c == '"' ? "&quot;" : String(c);
    return o;
}

static void portal_page(Net *nets, int n)
{
    String h = F("<!doctype html><meta name=viewport content='width=device-width,initial-scale=1'>"
                 "<title>Tiny Mac Wi-Fi</title><style>body{font:17px -apple-system,sans-serif;margin:24px;max-width:420px}"
                 "input,select,button{font:inherit;width:100%;box-sizing:border-box;padding:10px;margin:6px 0 14px}"
                 "button{background:#000;color:#fff;border:0;border-radius:8px}</style>"
                 "<h2>Tiny Mac Wi-Fi</h2>");
    if (portal_status.length()) h += "<p><b>" + html_escape(portal_status) + "</b></p>";
    h += F("<form method=post action=/join><label>Network</label><select name=ssid>");
    for (int i = 0; i < n; i++)
        h += "<option" + String(nets[i].ssid == portal_ssid ? " selected" : "") + ">" + html_escape(nets[i].ssid) + "</option>";
    h += F("</select><label>Or another network</label><input name=other autocapitalize=off autocorrect=off>"
           "<label>Password</label><input name=pass type=text autocapitalize=off autocorrect=off autocomplete=off>"
           "<button>Join</button></form>");
    portal->send(200, "text/html", h);
}

static bool phone_setup(Net *nets, int n)
{
    // A fresh hotspot name and password each time; no 0/O or 1/l to misread.
    const char *pick = "abcdefghjkmnpqrstuvwxyz23456789";
    char ap_pass[9], ap_name[16];
    for (int i = 0; i < 8; i++) ap_pass[i] = pick[esp_random() % strlen(pick)];
    ap_pass[8] = 0;
    uint8_t mac[6];
    WiFi.macAddress(mac);
    snprintf(ap_name, sizeof(ap_name), "TinyMac-%02X%02X", mac[4], mac[5]);
    WiFi.mode(WIFI_AP_STA);
    WiFi.softAP(ap_name, ap_pass);  // WPA2 (a password is set)
    IPAddress ip = WiFi.softAPIP();
    DNSServer dns;
    dns.start(53, "*", ip);  // every name leads here, so the phone opens the page by itself
    WebServer server(80);
    portal = &server;
    portal_got = false;
    portal_status = "";
    server.on("/join", HTTP_POST, []() {
        portal_ssid = portal->arg("other").length() ? portal->arg("other") : portal->arg("ssid");
        portal_pass = portal->arg("pass");
        portal_got = portal_ssid.length() > 0;
        portal->send(200, "text/html",
                     "<!doctype html><meta name=viewport content='width=device-width,initial-scale=1'>"
                     "<p style='font:17px sans-serif;margin:24px'>Joining <b>" + html_escape(portal_ssid) +
                         "</b>... Watch the Tiny Mac's screen. If it can't join, this page comes back.</p>");
    });
    server.onNotFound([nets, n]() {  // captive-portal checks and everything else: the form
        if (portal->hostHeader() != WiFi.softAPIP().toString()) {
            portal->sendHeader("Location", "http://" + WiFi.softAPIP().toString() + "/");
            portal->send(302, "text/plain", "");
        } else {
            portal_page(nets, n);
        }
    });
    server.begin();
    Serial.printf("[wizard] phone setup: hotspot %s at %s\n", ap_name, ip.toString().c_str());

    auto screen = [&]() {
        window("Set Up from Your Phone");
        String qr = "WIFI:T:WPA;S:" + qr_escape(ap_name) + ";P:" + qr_escape(ap_pass) + ";;";
        draw_qr(qr.c_str(), 6, 26, 128);
        tft->setTextColor(TFT_BLACK, TFT_WHITE);
        tft->drawString("1. Scan the code with", 142, 30, 2);
        tft->drawString("   your phone's camera,", 142, 46, 2);
        tft->drawString("   or join:", 142, 62, 2);
        tft->drawString(ap_name, 158, 82, 2);
        tft->drawString(String("password ") + ap_pass, 158, 100, 2);
        tft->drawString("2. Pick your network on", 142, 124, 2);
        tft->drawString("   the page that opens", 142, 140, 2);
        tft->drawString("   (or go to " + ip.toString() + ")", 142, 156, 2);
    };
    screen();
    const Button cancel_b = {116, 200, 88, 34, "Cancel"};
    button(cancel_b);
    bool joined = false;
    TouchTrack t = {};
    for (;;) {
        dns.processNextRequest();
        server.handleClient();
        bridge_poll();
        wizard_service();
        int sx, sy, x, y;
        bool ok;
        int z = classic_touch_z(&sx, &sy, &ok);
        if (tt_feed(t, z, sx, sy, ok, &x, &y) == TT_UP && x >= 0 && cancel_b.hit(x, y)) break;
        if (portal_got) {
            portal_got = false;
            window("Joining");
            tft->drawCentreString(("Joining \"" + portal_ssid + "\"...").c_str(), W / 2, 100, 2);
            WiFi.begin(portal_ssid.c_str(), portal_pass.c_str());
            uint32_t t0 = millis();
            while (WiFi.status() != WL_CONNECTED && millis() - t0 < 20000) {
                dns.processNextRequest();
                server.handleClient();
                delay(10);
            }
            joined = WiFi.status() == WL_CONNECTED;
            Serial.printf("[wizard] phone setup: joining \"%s\": %s\n", portal_ssid.c_str(), joined ? "ok" : "failed");
            if (joined) {
                net_save_wifi(portal_ssid.c_str(), portal_pass.c_str());
                break;
            }
            WiFi.disconnect();
            portal_status = "Couldn't join \"" + portal_ssid + "\". Check the password and try again.";
            screen();
            button(cancel_b);
            tft->setTextColor(TFT_BLACK, TFT_WHITE);
            tft->drawCentreString("Couldn't join. Try again on your phone.", W / 2, 178, 2);
        }
        delay(5);
    }
    server.stop();
    dns.stop();
    portal = nullptr;
    portal_pass = "";
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_STA);
    return joined;
}

// A network this Tiny Mac already knows: join it with the saved password,
// or forget it.
enum Known { KNOWN_JOIN, KNOWN_FORGET, KNOWN_CANCEL };
static Known known(const String &ssid)
{
    window(ssid.c_str());
    tft->setTextColor(TFT_BLACK, TFT_WHITE);
    tft->drawCentreString("This Tiny Mac knows this network.", W / 2, 70, 2);
    const Button join_b = {16, 150, 90, 36, "Join"}, forget_b = {115, 150, 90, 36, "Forget"},
                 cancel_b = {214, 150, 90, 36, "Cancel"};
    button(join_b, true);
    button(forget_b);
    button(cancel_b);
    for (;;) {
        int x, y;
        tap(&x, &y);
        if (join_b.hit(x, y)) return KNOWN_JOIN;
        if (forget_b.hit(x, y)) return KNOWN_FORGET;
        if (cancel_b.hit(x, y)) return KNOWN_CANCEL;
    }
}

static bool join(const String &ssid, const String &pass)
{
    window("Joining");
    tft->drawCentreString(("Joining \"" + ssid + "\"...").c_str(), W / 2, 90, 2);
    WiFi.disconnect();
    WiFi.begin(ssid.c_str(), pass.c_str());
    uint32_t t0 = millis();
    int dots = 0;
    while (WiFi.status() != WL_CONNECTED && millis() - t0 < 20000) {
        tft->fillRect(100, 130, 120, 12, TFT_WHITE);
        for (int i = 0; i <= dots % 8; i++) tft->fillCircle(112 + i * 14, 136, 4, TFT_BLACK);
        dots++;
        for (int i = 0; i < 25; i++) bridge_poll(), wizard_service(), delay(10);
    }
    bool ok = WiFi.status() == WL_CONNECTED;
    Serial.printf("[wizard] joining \"%s\": %s\n", ssid.c_str(), ok ? "ok" : "failed");
    return ok;
}

static bool failed(const String &ssid)
{
    window("Couldn't Join");
    tft->setTextColor(TFT_BLACK, TFT_WHITE);
    tft->drawCentreString(("Couldn't join \"" + ssid + "\".").c_str(), W / 2, 70, 2);
    tft->drawCentreString("Check the password and try again.", W / 2, 92, 2);
    const Button again_b = {40, 150, 110, 32, "Try Again"}, other_b = {170, 150, 110, 32, "Other Network"};
    button(again_b, true);
    button(other_b);
    for (;;) {
        int x, y;
        tap(&x, &y);
        if (again_b.hit(x, y)) return true;
        if (other_b.hit(x, y)) return false;
    }
}

// Town for the weather: looked up with Open-Meteo's geocoding over the new
// connection. Fahrenheit for the US (and Liberia and Myanmar), Celsius elsewhere.
static void choose_place()
{
    String q;
    for (;;) {
        if (!wizard_keypad("Your Town, for the Weather", q, false, "Search", "Skip")) return;
        window("Looking It Up");
        tft->drawCentreString("Searching...", W / 2, 110, 2);
        String enc;
        for (char c : q) enc += isalnum((unsigned char)c) ? String(c) : String("%") + String((uint8_t)c, HEX);
        HTTPClient http;
        http.setTimeout(8000);
        http.useHTTP10(true);
        http.begin("http://geocoding-api.open-meteo.com/v1/search?count=5&language=en&name=" + enc);
        JsonDocument doc;
        if (http.GET() == 200) {
            JsonDocument filter;
            JsonObject f = filter["results"][0].to<JsonObject>();
            for (const char *k : {"name", "admin1", "country_code", "latitude", "longitude"}) f[k] = true;
            deserializeJson(doc, http.getStream(), DeserializationOption::Filter(filter));
        }
        http.end();
        JsonArray res = doc["results"];
        int n = res.size();
        window("Which One?");
        tft->setTextColor(TFT_BLACK, TFT_WHITE);
        if (!n) tft->drawCentreString("Nothing found. Try another spelling.", W / 2, 100, 2);
        for (int i = 0; i < n; i++) {
            String line = String((const char *)(res[i]["name"] | "")) + ", " + (const char *)(res[i]["admin1"] | "") +
                          " " + (const char *)(res[i]["country_code"] | "");
            tft->drawString(line, 12, 30 + i * 34, 2);
            tft->drawFastHLine(6, 52 + i * 34, W - 12, TFT_BLACK);
        }
        const Button back_b = {110, 206, 100, 28, "Back"};
        button(back_b);
        int x, y;
        tap(&x, &y);
        int i = (y - 24) / 34;
        if (y >= 24 && i < n && !back_b.hit(x, y)) {
            String cc = res[i]["country_code"] | "";
            net_save_place(res[i]["name"] | "", res[i]["latitude"] | 0.0f, res[i]["longitude"] | 0.0f,
                           cc == "US" || cc == "LR" || cc == "MM");
            return;
        }
        if (!n) continue;
    }
}

// The network, address and mDNS name for 10 seconds; a tap skips it.
void wizard_show_address()
{
    window("Connected");
    tft->setTextColor(TFT_BLACK, TFT_WHITE);
    tft->drawString("Network:", 30, 50, 2);
    tft->drawString(WiFi.SSID(), 120, 50, 2);
    tft->drawString("Address:", 30, 80, 2);
    tft->drawString(WiFi.localIP().toString(), 120, 74, 4);
    tft->drawString("Name:", 30, 114, 2);
    tft->drawString("tinymac.local", 120, 114, 2);
    tft->drawCentreString("Settings and the app for your computer:", W / 2, 136, 2);
    tft->drawCentreString("http://tinymac.local in a browser", W / 2, 152, 2);
    Serial.printf("[wizard] connected to \"%s\" as %s (tinymac.local)\n", WiFi.SSID().c_str(),
                  WiFi.localIP().toString().c_str());
    for (int s = 10; s > 0; s--) {
        char buf[48];
        snprintf(buf, sizeof(buf), "  Starting the Mac in %d...  ", s);
        tft->drawCentreString(buf, W / 2, 184, 2);
        int x, y;
        if (tap(&x, &y, 1000)) break;
    }
}

void wizard_run(TFT_eSPI &t)
{
    tft = &t;
    WiFi.mode(WIFI_STA);
    WiFi.setHostname("tinymac");
    Serial.printf("[wizard] start, heap free %u\n", (unsigned)ESP.getFreeHeap());
    static Net nets[24];
    for (;;) {
        int n = scan(nets, 24), chosen = -1;
        Pick p = choose(nets, n, &chosen);
        if (p == PICK_RESCAN) continue;
        if (p == PICK_PHONE) {
            if (!phone_setup(nets, n)) continue;
            net_load_config();
            if (isnan(cfg.lat)) choose_place();
            net_load_config();
            wizard_show_address();
            return;
        }
        if (p == PICK_SKIP) {
            Preferences pr;
            pr.begin("net", false);
            pr.putBool("skip", true);
            pr.end();
            Serial.println("[wizard] skipped: USB only");
            WiFi.mode(WIFI_OFF);
            return;
        }
        String ssid, pass;
        bool open = false;
        if (p == PICK_OTHER) {
            if (!wizard_keypad("Network Name", ssid, false, "Next", "Cancel") || ssid.isEmpty()) continue;
        } else {
            ssid = nets[chosen].ssid;
            open = nets[chosen].open;
            if (nets[chosen].saved) {
                Known k = known(ssid);
                if (k == KNOWN_CANCEL) continue;
                if (k == KNOWN_FORGET) {
                    net_forget_ssid(ssid.c_str());
                    continue;
                }
                String ss[NET_SAVED], ps[NET_SAVED];
                for (int i = 0, n = net_saved(ss, ps); i < n; i++)
                    if (ss[i] == ssid) pass = ps[i], open = true;  // no typing: straight to joining
            }
        }
        for (;;) {
            if (!open && !wizard_keypad(("Password for " + ssid).c_str(), pass, true, "Join", "Cancel")) break;
            if (join(ssid, pass)) {
                net_save_wifi(ssid.c_str(), pass.c_str());
                net_load_config();
                if (isnan(cfg.lat)) choose_place();
                net_load_config();
                wizard_show_address();
                return;
            }
            if (!failed(ssid)) break;
            if (p == PICK_NET) open = nets[chosen].open;  // a saved password that didn't work: type it this time
        }
    }
}

// Boot with a saved network: "Joining" until it connects (then the address
// screen) or 60 s pass. A tap skips straight to the Mac.
bool wizard_join_saved(TFT_eSPI &t)
{
    tft = &t;
    WiFi.mode(WIFI_STA);
    WiFi.setHostname("tinymac");
    window("Joining");
    tft->setTextColor(TFT_BLACK, TFT_WHITE);
    tft->drawCentreString("Tap to start the Mac without Wi-Fi", W / 2, 190, 2);
    String pass, ssid = net_best_saved(&pass);
    WiFi.begin(ssid.c_str(), pass.c_str());
    tft->drawCentreString(("Joining \"" + ssid + "\"...").c_str(), W / 2, 90, 2);
    Serial.printf("[wizard] joining saved network \"%s\"\n", ssid.c_str());
    uint32_t t0 = millis();
    int dots = 0;
    while (WiFi.status() != WL_CONNECTED) {
        if (millis() - t0 > 60000) {
            Serial.println("[wizard] saved network failed for 60 s");
            return false;
        }
        tft->fillRect(100, 130, 120, 12, TFT_WHITE);
        for (int i = 0; i <= dots % 8; i++) tft->fillCircle(112 + i * 14, 136, 4, TFT_BLACK);
        dots++;
        int x, y;
        if (tap(&x, &y, 250)) return true;  // carry on; net_poll keeps trying
    }
    Serial.printf("[wizard] joined in %u ms\n", (unsigned)(millis() - t0));
    wizard_show_address();
    return true;
}

// First boot (or after the calibration): Anthony's fit is the default, so
// most boards only need a check. Tap the circles; the dot shows where the
// Tiny Mac felt it. Looks Good keeps the calibration, Try Again redoes it
// with five targets. Left alone for a minute it carries on and asks again
// next time.
void wizard_touch_check(TFT_eSPI &t)
{
    tft = &t;
    const Button again_b = {24, 198, 124, 36, "Try Again"}, good_b = {172, 198, 124, 36, "Looks Good"};
    const int tx[3] = {50, 160, 270}, ty = 120;
    for (;;) {
        window("Touch Screen");
        tft->setTextColor(TFT_BLACK, TFT_WHITE);
        tft->drawCentreString("Tap each circle. The dot shows where", W / 2, 34, 2);
        tft->drawCentreString("the Tiny Mac felt your finger.", W / 2, 52, 2);
        for (int i = 0; i < 3; i++) tft->drawCircle(tx[i], ty, 14, TFT_BLACK), tft->drawCircle(tx[i], ty, 3, TFT_BLACK);
        button(again_b);
        button(good_b, true);
        Serial.println("[touch] check screen");
        int x, y;
        for (;;) {
            if (!tap(&x, &y, 60000)) {
                Serial.println("[touch] check: no answer, asking again next boot");
                return;
            }
            if (good_b.hit(x, y)) {
                touch_save_cal();
                Serial.println("[touch] check: looks good, saved");
                return;
            }
            if (again_b.hit(x, y)) break;
            tft->fillCircle(x, y, 3, TFT_BLACK);
            Serial.printf("[touch] check: tap at %d,%d\n", x, y);
        }
        touch_calibrate(t, 0);
    }
}

// A title and one line, for a moment.
void wizard_message(TFT_eSPI &t, const char *title, const char *text)
{
    tft = &t;
    window(title);
    tft->setTextColor(TFT_BLACK, TFT_WHITE);
    tft->drawCentreString(text, W / 2, 110, 2);
}

// The second drive's disks (/tinymac/disks/), Chooser style: tap one to put
// it in. Eject takes the disk out (when there is one). Returns false on
// Cancel; *name is "" for Eject.
bool wizard_disk_picker(TFT_eSPI &t, bool full, String *name)
{
    tft = &t;
    static String names[40];
    int n = card_list_disks(names, 40);
    Serial.printf("[disk] picker: %d disk images\n", n);
    const int RH = 30, Y0 = 40, per = n > 5 ? 4 : 5;
    // A Bluetooth button only with bluetooth=on: with it off, the stack's RAM is the Mac's.
    const Button bt_b = {112, 200, 96, 36, "Bluetooth"};
    const Button eject_b = bt_on ? Button{8, 200, 96, 36, "Eject"} : Button{40, 200, 110, 36, "Eject"};
    const Button cancel_b = bt_on ? Button{216, 200, 96, 36, "Cancel"} : Button{170, 200, 110, 36, "Cancel"};
    int page = 0;
    for (;;) {
        window("Second Disk");
        tft->setTextColor(TFT_BLACK, TFT_WHITE);
        tft->drawCentreString(n ? "Tap a disk to put it in the second drive" : "No disks in /tinymac/disks on the card",
                              W / 2, 22, 2);
        int rows = 0;
        for (; rows < per && page * per + rows < n; rows++) {
            int y = Y0 + rows * RH;
            String s = names[page * per + rows];
            while (tft->textWidth(s, 2) > W - 24) s.remove(s.length() - 1);
            tft->drawString(s, 12, y + 7, 2);
            tft->drawFastHLine(6, y + RH - 1, W - 12, TFT_BLACK);
        }
        if (n > 5) {
            tft->drawString("More disks...", 12, Y0 + 4 * RH + 7, 2);
            tft->drawFastHLine(6, Y0 + 5 * RH - 1, W - 12, TFT_BLACK);
        }
        tft->drawFastHLine(0, 194, W, TFT_BLACK);
        if (full) button(eject_b);
        if (bt_on) button(bt_b);
        button(cancel_b, !full);
        int x, y;
        if (!tap(&x, &y, 60000)) return false;  // left alone: back to the Mac
        if (cancel_b.hit(x, y)) return false;
        if (bt_on && bt_b.hit(x, y)) {
            *name = WIZARD_BLUETOOTH;
            return true;
        }
        if (full && eject_b.hit(x, y)) {
            *name = "";
            return true;
        }
        int r = (y - Y0) / RH;
        if (y < Y0 || r > 4) continue;
        if (n > 5 && r == 4) {
            page = (page + 1) * per < n ? page + 1 : 0;
            continue;
        }
        if (r < rows) {
            *name = names[page * per + r];
            tft->fillRect(4, Y0 + r * RH, W - 8, RH - 1, TFT_BLACK);
            tft->setTextColor(TFT_WHITE, TFT_BLACK);
            tft->drawString(*name, 12, Y0 + r * RH + 7, 2);
            delay(150);
            return true;
        }
    }
}

#ifdef TINYMAC_BT
// Bluetooth, Chooser style: the keyboards and mice in range, paired ones
// checked. Tap a new one to pair it (a keyboard shows a number to type on
// it), a paired one to forget it.
void wizard_bluetooth(TFT_eSPI &t)
{
    tft = &t;
    static BtDevice devs[8];
    const int RH = 30, Y0 = 40;
    const Button again_b = {40, 200, 110, 36, "Scan Again"}, done_b = {170, 200, 110, 36, "Done"};
    for (;;) {
        window("Bluetooth");
        tft->setTextColor(TFT_BLACK, TFT_WHITE);
        tft->drawCentreString("Looking for keyboards and mice...", W / 2, 110, 2);
        int n = bt_scan(devs, 5, 4000);
        String list;
        for (int i = 0; i < n; i++) list += (i ? ", " : "") + String(devs[i].name) + (devs[i].paired ? "*" : "");
        Serial.printf("[bt] found %d: %s\n", n, list.c_str());
        window("Bluetooth");
        tft->setTextColor(TFT_BLACK, TFT_WHITE);
        tft->drawCentreString(n ? "Tap one to pair it (or forget it)" : "None in range. Put it in pairing mode.", W / 2,
                              22, 2);
        for (int i = 0; i < n; i++) {
            int y = Y0 + i * RH;
            String nm = devs[i].name;
            while (tft->textWidth(nm, 2) > 190) nm.remove(nm.length() - 1);
            tft->drawString(nm, 12, y + 7, 2);
            const char *kind = devs[i].kind == BT_KEYBOARD ? "keyboard" : devs[i].kind == BT_MOUSE ? "mouse" : "";
            tft->drawRightString(kind, 290, y + 7, 2);
            if (devs[i].paired) {  // the check mark, as for Wi-Fi
                tft->drawLine(296, y + 15, 300, y + 19, TFT_BLACK), tft->drawLine(300, y + 19, 308, y + 9, TFT_BLACK);
                tft->drawLine(296, y + 16, 300, y + 20, TFT_BLACK), tft->drawLine(300, y + 20, 308, y + 10, TFT_BLACK);
            }
            tft->drawFastHLine(6, y + RH - 1, W - 12, TFT_BLACK);
        }
        tft->drawFastHLine(0, 194, W, TFT_BLACK);
        button(again_b);
        button(done_b, true);
        int x, y;
        for (;;) {
            if (!tap(&x, &y, 120000) || done_b.hit(x, y)) return;
            if (again_b.hit(x, y)) break;
            int r = (y - Y0) / RH;
            if (y < Y0 || r >= n) continue;
            BtDevice &d = devs[r];
            if (d.paired) {
                window(d.name);
                tft->setTextColor(TFT_BLACK, TFT_WHITE);
                tft->drawCentreString("This Tiny Mac is paired with it.", W / 2, 70, 2);
                const Button forget_b = {40, 150, 110, 36, "Forget"}, cancel_b = {170, 150, 110, 36, "Cancel"};
                button(forget_b);
                button(cancel_b, true);
                for (;;) {
                    tap(&x, &y);
                    if (forget_b.hit(x, y)) bt_forget(d);
                    if (forget_b.hit(x, y) || cancel_b.hit(x, y)) break;
                }
                break;
            }
            uint32_t pk = bt_new_passkey();
            window("Pairing");
            tft->setTextColor(TFT_BLACK, TFT_WHITE);
            tft->drawCentreString(String("Pairing with ") + d.name + "...", W / 2, 40, 2);
            tft->drawCentreString("A keyboard: type this, then Return:", W / 2, 80, 2);
            char num[8];
            snprintf(num, sizeof(num), "%06u", (unsigned)pk);
            tft->drawCentreString(num, W / 2, 110, 4);
            tft->drawCentreString("A mouse: just a moment.", W / 2, 160, 2);
            BtKind kind;
            bool ok = bt_pair(d, &kind);
            Serial.printf("[bt] pairing %s: %s\n", d.name, ok ? "ok" : "failed");
            wizard_message(t, ok ? "Paired" : "Couldn't Pair",
                           ok ? (String(d.name) + (kind == BT_KEYBOARD ? ": type away" : ": move it")).c_str()
                              : "Put it in pairing mode and try again.");
            delay(2500);
            break;
        }
    }
}
#endif
