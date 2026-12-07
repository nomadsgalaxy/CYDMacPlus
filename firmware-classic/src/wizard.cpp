// The Wi-Fi wizard: native screens drawn straight to the panel before the Mac
// starts, so it has the whole heap. Pick a network from a list, type the
// password on a T9 keypad, join, pick a town for the weather, then show the
// address for 10 seconds.
#include <HTTPClient.h>
#include <Preferences.h>
#include <WiFi.h>
#include <ArduinoJson.h>
#include "classic.h"
#include "net.h"
#include "wizard.h"
#include "card.h"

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

// Waits for a tap (or a long press); returns false on timeout. Keeps the
// serial bridge going so test hooks (injected touches, panel dumps) work.
static bool tap(int *x, int *y, uint32_t timeout_ms = 0, const Button *flash = nullptr, int nflash = 0)
{
    uint32_t t0 = millis();
    int good = 0, bad = 0, xs[32], ys[32], n = 0;
    for (;;) {
        bridge_poll();
        wizard_service();
        int sx, sy;
        bool down = classic_touch_sample(&sx, &sy);
        if (down) {
            good++, bad = 0;
            if (good > 2 && n < 32) xs[n] = sx, ys[n] = sy, n++;  // the first readings are the noisiest
        } else if (good) {
            if (++bad >= 2) {
                if (n) {
                    std::sort(xs, xs + n);
                    std::sort(ys, ys + n);
                    *x = xs[n / 2], *y = ys[n / 2];
                    return true;
                }
                good = bad = 0;
            }
        }
        if (timeout_ms && millis() - t0 > timeout_ms && !good) return false;
        delay(10);
    }
}

// ---------------------------------------------------------------- T9 keypad

enum Mode { LOWER, UPPER, DIGITS, SYMBOLS };
static const char *MODE_LABEL[] = {"abc", "ABC", "123", "#+="};
static const char *LETTERS[10] = {" 0", ".,-_@'!?1", "abc2", "def3", "ghi4", "jkl5", "mno6", "pqrs7", "tuv8", "wxyz9"};
static const char *SYMBOLS_[10] = {" ", ".,?!", "@#$", "%&*", "-_+", "=/\\", "()[]", "{}<>", ":;'\"", "~`^|"};

static const char *group(Mode m, int k, char *buf)
{
    if (m == DIGITS) {
        buf[0] = '0' + k, buf[1] = 0;
        return buf;
    }
    if (m == SYMBOLS) return SYMBOLS_[k];
    strcpy(buf, LETTERS[k]);
    if (m == UPPER)
        for (char *p = buf; *p; p++) *p = toupper(*p);
    return buf;
}

// Key grid: 3 columns x 4 rows on the left, buttons on the right.
static const int KX = 6, KY = 58, KW = 70, KH = 36, KG = 4;
static Button key_btn(int i)  // i: 0..11 in reading order (1 2 3 / 4 5 6 / 7 8 9 / mode 0 del)
{
    return {KX + (i % 3) * (KW + KG), KY + (i / 3) * (KH + KG), KW, KH, ""};
}

static void draw_key(int i, Mode m, bool pressed = false)
{
    Button b = key_btn(i);
    tft->fillRoundRect(b.x, b.y, b.w, b.h, 6, pressed ? TFT_BLACK : TFT_WHITE);
    tft->drawRoundRect(b.x, b.y, b.w, b.h, 6, TFT_BLACK);
    tft->setTextColor(pressed ? TFT_WHITE : TFT_BLACK);
    char buf[12], label[16];
    if (i == 9) snprintf(label, sizeof(label), "%s", MODE_LABEL[(m + 1) % 4]);
    else if (i == 11) snprintf(label, sizeof(label), "<del");
    else {
        int k = i == 10 ? 0 : i + 1;
        const char *g = group(m, k, buf);
        if (m == DIGITS) snprintf(label, sizeof(label), "%s", g);
        else if (k == 0) snprintf(label, sizeof(label), "space");
        else if (m == SYMBOLS) snprintf(label, sizeof(label), "%s", g);
        else snprintf(label, sizeof(label), "%d %.*s", k, (int)strlen(g) - 1, g);
    }
    tft->drawCentreString(label, b.x + b.w / 2, b.y + 10, 2);
}

static void draw_field(const String &text, bool masked, bool show_last)
{
    tft->fillRect(8, 26, W - 16, 26, TFT_WHITE);
    tft->drawRect(8, 26, W - 16, 26, TFT_BLACK);
    String shown = text;
    if (masked) {
        shown = "";
        for (size_t i = 0; i < text.length(); i++) shown += (show_last && i == text.length() - 1) ? text[i] : '*';
    }
    while (shown.length() && tft->textWidth(shown, 2) > W - 32) shown.remove(0, 1);  // show the end
    tft->setTextColor(TFT_BLACK, TFT_WHITE);
    tft->drawString(shown, 14, 31, 2);
    int cx = 14 + tft->textWidth(shown, 2);
    tft->drawFastVLine(cx + 1, 30, 18, TFT_BLACK);  // cursor
}

// Returns false on Cancel. `secret` adds a Show/Hide toggle and masks input.
bool wizard_keypad(const char *title, String &text, bool secret, const char *ok_label, const char *cancel_label)
{
    window(title);
    Mode mode = LOWER;
    bool show = !secret;
    const Button show_b = {232, 58, 82, 36, "Show"}, cancel_b = {232, 138, 82, 36, cancel_label},
                 ok_b = {232, 178, 82, 36, ok_label};
    auto redraw = [&]() {
        for (int i = 0; i < 12; i++) draw_key(i, mode);
        if (secret) button({show_b.x, show_b.y, show_b.w, show_b.h, show ? "Hide" : "Show"});
        tft->setTextColor(TFT_BLACK, TFT_WHITE);
        tft->fillRect(232, 100, 82, 30, TFT_WHITE);
        tft->drawCentreString(MODE_LABEL[mode], 273, 106, 2);
        button(cancel_b);
        button(ok_b, true);
    };
    redraw();
    draw_field(text, !show, false);
    int last_key = -1;
    uint32_t last_ms = 0;
    size_t cycle = 0;
    for (;;) {
        int x, y;
        bool got = tap(&x, &y, 1000);
        bool pending = last_key >= 0 && millis() - last_ms < 900;
        if (!got) {  // the multi-tap window ran out: the letter is final
            if (last_key >= 0 && !pending) {
                last_key = -1;
                draw_field(text, !show, false);
            }
            continue;
        }
        if (ok_b.hit(x, y)) return true;
        if (cancel_b.hit(x, y)) return false;
        if (secret && show_b.hit(x, y)) {
            show = !show;
            button({show_b.x, show_b.y, show_b.w, show_b.h, show ? "Hide" : "Show"});
            draw_field(text, !show, false);
            continue;
        }
        for (int i = 0; i < 12; i++) {
            if (!key_btn(i).hit(x, y)) continue;
            draw_key(i, mode, true);
            delay(60);
            draw_key(i, mode);
            if (i == 9) {  // next mode
                mode = (Mode)((mode + 1) % 4);
                last_key = -1;
                redraw();
            } else if (i == 11) {  // backspace
                if (text.length()) text.remove(text.length() - 1);
                last_key = -1;
            } else if (text.length() < 63) {
                char buf[12];
                const char *g = group(mode, i == 10 ? 0 : i + 1, buf);
                size_t n = strlen(g);
                if (i == last_key && pending && n > 1) {  // same key again: next letter in place
                    cycle = (cycle + 1) % n;
                    text.setCharAt(text.length() - 1, g[cycle]);
                } else {
                    cycle = 0;
                    text += g[0];
                }
                last_key = n > 1 ? i : -1;
                last_ms = millis();
            }
            draw_field(text, !show, true);
            break;
        }
    }
}

// ---------------------------------------------------------------- screens

struct Net {
    String ssid;
    int rssi;
    bool open;
};

static int scan(Net *nets, int max)
{
    window("Choose a Wi-Fi Network");
    tft->drawCentreString("Looking for networks...", W / 2, 110, 2);
    int n = WiFi.scanNetworks(), count = 0;
    for (int i = 0; i < n && count < max; i++) {
        String s = WiFi.SSID(i);
        bool dup = s.isEmpty();
        for (int j = 0; j < count && !dup; j++) dup = nets[j].ssid == s;
        if (!dup) nets[count++] = {s, WiFi.RSSI(i), WiFi.encryptionType(i) == WIFI_AUTH_OPEN};
    }
    WiFi.scanDelete();
    std::sort(nets, nets + count, [](const Net &a, const Net &b) { return a.rssi > b.rssi; });
    Serial.printf("[wizard] found %d networks\n", count);
    return count;
}

enum Pick { PICK_NET, PICK_OTHER, PICK_SKIP, PICK_RESCAN };

static Pick choose(Net *nets, int n, int *chosen)
{
    const int ROWS = 6, RH = 30, Y0 = 24;
    const Button rescan_b = {6, 212, 70, 24, "Rescan"}, other_b = {82, 212, 88, 24, "Other..."},
                 skip_b = {176, 212, 82, 24, "Skip"}, more_b = {264, 212, 50, 24, "More"};
    int page = 0;
    for (;;) {
        window("Choose a Wi-Fi Network");
        for (int r = 0; r < ROWS && page * ROWS + r < n; r++) {
            const Net &e = nets[page * ROWS + r];
            int y = Y0 + r * RH;
            tft->setTextColor(TFT_BLACK, TFT_WHITE);
            String name = e.ssid;
            while (tft->textWidth(name, 2) > 240) name.remove(name.length() - 1);
            tft->drawString(name, 12, y + 7, 2);
            if (!e.open) padlock(262, y + 9);
            bars(278, y + 8, e.rssi);
            tft->drawFastHLine(6, y + RH - 1, W - 12, TFT_BLACK);
        }
        if (!n) tft->drawCentreString("No networks found", W / 2, 100, 2);
        tft->drawFastHLine(0, 207, W, TFT_BLACK);
        button(rescan_b);
        button(other_b);
        button(skip_b);
        if (n > ROWS) button(more_b);
        int x, y;
        tap(&x, &y);
        if (rescan_b.hit(x, y)) return PICK_RESCAN;
        if (other_b.hit(x, y)) return PICK_OTHER;
        if (skip_b.hit(x, y)) return PICK_SKIP;
        if (n > ROWS && more_b.hit(x, y)) {
            page = (page + 1) * ROWS < n ? page + 1 : 0;
            continue;
        }
        int r = (y - Y0) / RH;
        if (y >= Y0 && r < ROWS && page * ROWS + r < n) {
            *chosen = page * ROWS + r;
            tft->fillRect(4, Y0 + r * RH, W - 8, RH - 1, TFT_BLACK);  // selection highlight
            tft->setTextColor(TFT_WHITE, TFT_BLACK);
            tft->drawString(nets[*chosen].ssid, 12, Y0 + r * RH + 7, 2);
            delay(150);
            return PICK_NET;
        }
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
    Serial.printf("[wizard] connected to \"%s\" as %s (tinymac.local)\n", WiFi.SSID().c_str(),
                  WiFi.localIP().toString().c_str());
    for (int s = 10; s > 0; s--) {
        char buf[48];
        snprintf(buf, sizeof(buf), "  Starting the Mac in %d...  ", s);
        tft->drawCentreString(buf, W / 2, 170, 2);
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
    WiFi.begin(cfg.ssid.c_str(), cfg.pass.c_str());
    window("Joining");
    tft->setTextColor(TFT_BLACK, TFT_WHITE);
    tft->drawCentreString(("Joining \"" + cfg.ssid + "\"...").c_str(), W / 2, 90, 2);
    tft->drawCentreString("Tap to start the Mac without Wi-Fi", W / 2, 190, 2);
    Serial.printf("[wizard] joining saved network \"%s\"\n", cfg.ssid.c_str());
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
