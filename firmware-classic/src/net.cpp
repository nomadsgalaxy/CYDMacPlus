// Wi-Fi for Tiny Mac Classic.
//
// Normal boot: join the saved network, get the time from NTP and the weather
// from Open-Meteo (plain HTTP, no TLS to keep RAM free for the Mac), and
// accept the Tiny Mac app on TCP port 4242, advertised as _tinymac._tcp, the
// same as the main firmware.
//
// Setup (no network saved, BOOT held 3 s, Network... on the Mac, or the saved
// network failing for 60 s) is the on-screen wizard in wizard.cpp, which runs
// before the emulator starts. Credentials live only in NVS and are never
// printed.
#include <ESPmDNS.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <WiFi.h>
#include <ArduinoJson.h>
#include <time.h>
#include "classic.h"
#include "net.h"
#include "tinymac_update.h"
#include "config.h"

static NetState state = NET_OFF;
static uint32_t start_ms;
static WiFiServer server(4242);
static WiFiClient client;
static bool mdns_up = false, ntp_started = false;
static uint32_t last_weather_ms = 0;
static bool weather_ok = false;

NetConfig cfg;

void net_load_config()
{
    Preferences p;
    p.begin("net", true);
    cfg.ssid = p.getString("ssid", "");
    cfg.pass = p.getString("pass", "");
    cfg.place = p.getString("place", "");
    String lat = p.getString("lat", ""), lon = p.getString("lon", "");
    cfg.lat = lat.length() ? lat.toFloat() : NAN;
    cfg.lon = lon.length() ? lon.toFloat() : NAN;
    cfg.fahrenheit = p.getString("units", "f") != "c";
    cfg.utc_offset = p.getInt("utcoff", 0);
    p.end();
    // Wi-Fi's transmit bursts (~240 mA at the default 19.5 dBm) are the
    // biggest spikes a weak USB supply sees. 15 dBm costs ~4.5 dB of range.
    static bool hooked = false;
    if (!hooked) {
        hooked = true;
        auto lower = [](arduino_event_id_t, arduino_event_info_t) { WiFi.setTxPower(WIFI_POWER_15dBm); };
        WiFi.onEvent(lower, ARDUINO_EVENT_WIFI_STA_START);
        WiFi.onEvent(lower, ARDUINO_EVENT_WIFI_AP_START);
    }
}

// Up to NET_SAVED networks, newest first. The first keeps the original NVS
// keys (ssid, pass), so a board that knew one network still knows it; the
// others are ssid1/pass1 to ssid4/pass4 (wifi2_ssid... in tinymac.cfg).
static String slot(const char *k, int i) { return i ? String(k) + i : String(k); }

int net_saved(String *ssids, String *passes)
{
    Preferences p;
    p.begin("net", true);
    int n = 0;
    for (int i = 0; i < NET_SAVED; i++) {
        if (!p.isKey(slot("ssid", i).c_str())) continue;  // getString logs an error for a missing key
        String s = p.getString(slot("ssid", i).c_str(), "");
        if (s.isEmpty()) continue;
        ssids[n] = s;
        if (passes) passes[n] = p.getString(slot("pass", i).c_str(), "");
        n++;
    }
    p.end();
    return n;
}

static void write_saved(const String *ssids, const String *passes, int n)
{
    Preferences p;
    p.begin("net", false);
    for (int i = 0; i < NET_SAVED; i++) {
        if (i < n) {
            p.putString(slot("ssid", i).c_str(), ssids[i]);
            p.putString(slot("pass", i).c_str(), passes[i]);
        } else {
            p.remove(slot("ssid", i).c_str());
            p.remove(slot("pass", i).c_str());
        }
    }
    p.end();
}

// Saves (or updates) a network as the newest; the oldest drops off past NET_SAVED.
void net_save_wifi(const char *ssid, const char *pass)
{
    String ss[NET_SAVED + 1], ps[NET_SAVED + 1];
    int n = net_saved(ss + 1, ps + 1), m = 1;
    ss[0] = ssid, ps[0] = pass;
    for (int i = 1; i <= n; i++)
        if (ss[i] != ssid) ss[m] = ss[i], ps[m] = ps[i], m++;
    write_saved(ss, ps, m < NET_SAVED ? m : NET_SAVED);
    Preferences p;
    p.begin("net", false);
    p.putBool("skip", false);
    p.end();
    Serial.printf("[net] saved \"%s\" (%d network%s known)\n", ssid, m < NET_SAVED ? m : NET_SAVED, m == 1 ? "" : "s");
    net_load_config();
}

void net_forget_ssid(const char *ssid)
{
    String ss[NET_SAVED], ps[NET_SAVED];
    int n = net_saved(ss, ps), m = 0;
    for (int i = 0; i < n; i++)
        if (ss[i] != ssid) ss[m] = ss[i], ps[m] = ps[i], m++;
    write_saved(ss, ps, m);
    Serial.printf("[net] forgot \"%s\"\n", ssid);
    net_load_config();
}

// The saved network to join: with one saved, that one; with more, the one
// with the strongest signal in a scan (or the newest if none is in range).
// Fills in its password.
String net_best_saved(String *pass)
{
    String ss[NET_SAVED], ps[NET_SAVED];
    int n = net_saved(ss, ps), best = 0, best_rssi = -1000;
    if (!n) return "";
    if (n > 1) {
        WiFi.disconnect();  // a join still trying makes the scan fail
        int found = WiFi.scanNetworks();
        for (int j = 0; j < found; j++)
            for (int i = 0; i < n; i++)
                if (WiFi.SSID(j) == ss[i] && WiFi.RSSI(j) > best_rssi) best = i, best_rssi = WiFi.RSSI(j);
        WiFi.scanDelete();
        Serial.printf("[net] %d saved networks; %s\n", n,
                      best_rssi > -1000 ? ("the strongest in range is \"" + ss[best] + "\"").c_str() : "none in range");
    }
    *pass = ps[best];
    return ss[best];
}

void net_request_setup()
{
    Preferences p;
    p.begin("net", false);
    p.putBool("setup", true);
    p.end();
    Serial.println("[net] restarting into Wi-Fi setup");
    delay(200);
    ESP.restart();
}

void net_forget()  // every saved network
{
    write_saved(nullptr, nullptr, 0);
    Preferences p;
    p.begin("net", false);
    p.putBool("setup", true);
    p.end();
    Serial.println("[net] network forgotten, restarting into Wi-Fi setup");
    delay(200);
    ESP.restart();
}

// Decides at power-up whether this is a setup boot.
static bool wifi_off() { return config_get("wifi") == "off"; }

bool net_wants_setup(bool boot_held)
{
    net_load_config();
    if (wifi_off() && !boot_held) {
        Serial.println("[net] wifi=off: no Wi-Fi");
        return false;
    }
    Preferences p;
    p.begin("net", false);
    bool flag = p.getBool("setup", false), skip = p.getBool("skip", false);
    if (flag) p.putBool("setup", false);  // one setup boot per request
    p.end();
    if (boot_held) Serial.println("[net] BOOT held: Wi-Fi setup");
    else if (flag) Serial.println("[net] setup requested");
    String ss[NET_SAVED];
    bool none = !net_saved(ss, nullptr);
    if (!boot_held && !flag && none && !skip) Serial.println("[net] no network saved: Wi-Fi setup");
    return boot_held || flag || (none && !skip);
}

// ---------------------------------------------------------------- normal boot

void net_begin()
{
    String ss[NET_SAVED];
    if (!net_saved(ss, nullptr) || wifi_off()) {
        WiFi.mode(WIFI_OFF);
        Serial.println("[net] no network saved, USB only");
        return;
    }
    if (WiFi.status() != WL_CONNECTED) {  // the wizard usually joined already
        WiFi.mode(WIFI_STA);
        WiFi.setHostname("tinymac");
        String pass, ssid = net_best_saved(&pass);
        WiFi.begin(ssid.c_str(), pass.c_str());
    }
    WiFi.setSleep(true);  // modem sleep: less heat and fewer interrupts while the Mac runs
    WiFi.setAutoReconnect(true);
    state = NET_CONNECTING;
    start_ms = millis();
    Serial.println("[net] joining");
}

NetState net_state() { return state; }

void net_status(char *ssid, size_t n, uint32_t *ip, int *rssi)
{
    snprintf(ssid, n, "%s", state == NET_ONLINE ? WiFi.SSID().c_str() : cfg.ssid.c_str());
    *ip = state == NET_ONLINE ? (uint32_t)WiFi.localIP() : 0;
    *rssi = state == NET_ONLINE ? WiFi.RSSI() : 0;
}

bool net_client_connected() { return client && client.connected(); }

void net_send_line(const char *json)
{
    client.print(json);
    client.print('\n');
}

static void fetch_weather()
{
    if (isnan(cfg.lat)) return;
    char url[320];
    snprintf(url, sizeof(url),
             "http://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
             "&current=temperature_2m,weather_code,is_day&daily=temperature_2m_max,temperature_2m_min,weather_code"
             "&timezone=auto&forecast_days=4%s",
             cfg.lat, cfg.lon, cfg.fahrenheit ? "&temperature_unit=fahrenheit" : "");
    HTTPClient http;
    http.setTimeout(8000);
    http.useHTTP10(true);  // no chunked encoding, so the stream is plain JSON
    if (!http.begin(url)) return;
    int code = http.GET();
    if (code != 200) {
        Serial.printf("[net] weather: HTTP %d\n", code);
        http.end();
        return;
    }
    JsonDocument filter;
    filter["utc_offset_seconds"] = true;
    filter["current"]["temperature_2m"] = true;
    filter["current"]["weather_code"] = true;
    filter["current"]["is_day"] = true;
    filter["daily"]["temperature_2m_max"] = true;
    filter["daily"]["temperature_2m_min"] = true;
    filter["daily"]["weather_code"] = true;
    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, http.getStream(), DeserializationOption::Filter(filter));
    http.end();
    if (err) {
        Serial.printf("[net] weather: %s\n", err.c_str());
        return;
    }
    Weather w = {};
    w.valid = true;
    w.temp = lroundf(doc["current"]["temperature_2m"] | 0.0f);
    w.code = doc["current"]["weather_code"] | 0;
    w.day = (doc["current"]["is_day"] | 1) != 0;
    w.hi = lroundf(doc["daily"]["temperature_2m_max"][0] | 0.0f);
    w.lo = lroundf(doc["daily"]["temperature_2m_min"][0] | 0.0f);
    for (int i = 1; i <= 3 && doc["daily"]["weather_code"][i].is<int>(); i++, w.ndays++) {
        w.days[i - 1].code = doc["daily"]["weather_code"][i];
        w.days[i - 1].hi = lroundf(doc["daily"]["temperature_2m_max"][i] | 0.0f);
        w.days[i - 1].lo = lroundf(doc["daily"]["temperature_2m_min"][i] | 0.0f);
    }
    int32_t off = doc["utc_offset_seconds"] | cfg.utc_offset;
    if (off != cfg.utc_offset) {
        cfg.utc_offset = off;
        Preferences p;
        p.begin("net", false);
        p.putInt("utcoff", off);
        p.end();
    }
    bridge_set_net_weather(w, cfg.place.c_str());
    weather_ok = true;
    Serial.printf("[net] weather for %s: %d, code %d, high %d, low %d (Open-Meteo), heap free %u\n",
                  cfg.place.c_str(), w.temp, w.code, w.hi, w.lo, (unsigned)ESP.getFreeHeap());
}

void net_poll()
{
    if (state == NET_OFF) return;
    if (WiFi.status() != WL_CONNECTED) {
        if (state == NET_ONLINE) {
            state = NET_CONNECTING;
            start_ms = millis();
            Serial.println("[net] lost the network, rejoining");
        }
        // Down for 2 minutes with more than one network saved: maybe we've
        // moved (home and work), so join the strongest saved one in range.
        String ss[NET_SAVED];
        if (millis() - start_ms > 120000 && net_saved(ss, nullptr) > 1) {
            String pass, ssid = net_best_saved(&pass);
            WiFi.begin(ssid.c_str(), pass.c_str());
            start_ms = millis();
        }
        return;
    }
    if (state != NET_ONLINE) {
        state = NET_ONLINE;
        Serial.printf("[net] online: %s, signal %d dBm, transmit %.1f dBm, heap free %u, largest %u\n",
                      WiFi.localIP().toString().c_str(), WiFi.RSSI(), WiFi.getTxPower() / 4.0f, (unsigned)ESP.getFreeHeap(),
                      (unsigned)ESP.getMaxAllocHeap());
        if (!ntp_started) {
            configTime(0, 0, "pool.ntp.org", "time.google.com");
            ntp_started = true;
        }
        if (!mdns_up && MDNS.begin("tinymac")) {
            // protocol v1: HTTP + WebSocket on 80, with a TXT record. The raw
            // v0 socket on 4242 keeps listening for older sidecars.
            MDNS.addService("tinymac", "tcp", 80);
            MDNS.addServiceTxt("tinymac", "tcp", "proto", "1");
            MDNS.addServiceTxt("tinymac", "tcp", "fw", TINYMAC_FW_VERSION);
            MDNS.addServiceTxt("tinymac", "tcp", "id", bridge_device_id());
            MDNS.addServiceTxt("tinymac", "tcp", "name", bridge_device_name().c_str());
            server.begin();
            lan_begin();
            mdns_up = true;
        }
        last_weather_ms = millis() - 15 * 60000 + 3000;  // first fetch in 3 s
    }
    static bool time_logged = false;
    time_t now = time(nullptr);
    if (now > 1700000000) {
        static uint32_t last_set = 0;
        if (!time_logged || millis() - last_set > 60000) {
            last_set = millis();
            bridge_set_net_time((int64_t)now + cfg.utc_offset);
            if (!time_logged) Serial.printf("[net] NTP time %lld (UTC offset %d s)\n", (long long)now, cfg.utc_offset);
            time_logged = true;
        }
    }
    if (millis() - last_weather_ms > 15 * 60000) {
        last_weather_ms = millis();
        fetch_weather();
    }
    if (server.hasClient()) {
        if (client) client.stop();
        client = server.available();
        client.setNoDelay(true);
        Serial.printf("[net] Tiny Mac app connected from %s\n", client.remoteIP().toString().c_str());
    }
    while (client && client.available()) bridge_feed((char)client.read(), LINK_TCP);
}

void net_save_place(const char *place, float lat, float lon, bool fahrenheit)
{
    char buf[24];
    config_set("place", place);
    snprintf(buf, sizeof(buf), "%.4f", lat);
    config_set("lat", buf);
    snprintf(buf, sizeof(buf), "%.4f", lon);
    config_set("lon", buf);
    config_set("units", fahrenheit ? "f" : "c");
}

void net_forget_tokens()
{
    Preferences p;
    p.begin("pair", false);
    p.clear();
    p.end();
    Serial.println("[net] all LAN pairings forgotten");
}
