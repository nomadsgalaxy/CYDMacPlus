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
    cfg.lat = p.getFloat("lat", NAN);
    cfg.lon = p.getFloat("lon", NAN);
    cfg.fahrenheit = p.getBool("fahr", true);
    cfg.utc_offset = p.getInt("utcoff", 0);
    p.end();
}

void net_save_wifi(const char *ssid, const char *pass)
{
    Preferences p;
    p.begin("net", false);
    p.putString("ssid", ssid);
    p.putString("pass", pass);
    p.putBool("skip", false);
    p.end();
    Serial.printf("[net] network \"%s\" saved\n", ssid);  // the password is never printed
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

void net_forget()
{
    Preferences p;
    p.begin("net", false);
    p.remove("ssid");
    p.remove("pass");
    p.putBool("setup", true);
    p.end();
    Serial.println("[net] network forgotten, restarting into Wi-Fi setup");
    delay(200);
    ESP.restart();
}

// Decides at power-up whether this is a setup boot.
bool net_wants_setup(bool boot_held)
{
    net_load_config();
    Preferences p;
    p.begin("net", false);
    bool flag = p.getBool("setup", false), skip = p.getBool("skip", false);
    if (flag) p.putBool("setup", false);  // one setup boot per request
    p.end();
    if (boot_held) Serial.println("[net] BOOT held: Wi-Fi setup");
    else if (flag) Serial.println("[net] setup requested");
    else if (cfg.ssid.isEmpty() && !skip) Serial.println("[net] no network saved: Wi-Fi setup");
    return boot_held || flag || (cfg.ssid.isEmpty() && !skip);
}

// ---------------------------------------------------------------- normal boot

void net_begin()
{
    if (cfg.ssid.isEmpty()) {
        WiFi.mode(WIFI_OFF);
        Serial.println("[net] no network saved, USB only");
        return;
    }
    if (WiFi.status() != WL_CONNECTED) {  // the wizard usually joined already
        WiFi.mode(WIFI_STA);
        WiFi.setHostname("tinymac");
        WiFi.begin(cfg.ssid.c_str(), cfg.pass.c_str());
    }
    WiFi.setSleep(true);  // modem sleep: less heat and fewer interrupts while the Mac runs
    WiFi.setAutoReconnect(true);
    state = NET_CONNECTING;
    start_ms = millis();
    Serial.printf("[net] joining \"%s\"\n", cfg.ssid.c_str());
}

NetState net_state() { return state; }

void net_status(char *ssid, size_t n, uint32_t *ip, int *rssi)
{
    snprintf(ssid, n, "%s", cfg.ssid.c_str());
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
             "&current=temperature_2m,weather_code,is_day&daily=temperature_2m_max,temperature_2m_min"
             "&timezone=auto&forecast_days=1%s",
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
        return;
    }
    if (state != NET_ONLINE) {
        state = NET_ONLINE;
        Serial.printf("[net] online: %s, signal %d dBm, heap free %u, largest %u\n",
                      WiFi.localIP().toString().c_str(), WiFi.RSSI(), (unsigned)ESP.getFreeHeap(),
                      (unsigned)ESP.getMaxAllocHeap());
        if (!ntp_started) {
            configTime(0, 0, "pool.ntp.org", "time.google.com");
            ntp_started = true;
        }
        if (!mdns_up && MDNS.begin("tinymac")) {
            MDNS.addService("tinymac", "tcp", 4242);
            server.begin();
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
    while (client && client.available()) bridge_feed((char)client.read(), true);
}

void net_save_place(const char *place, float lat, float lon, bool fahrenheit)
{
    Preferences p;
    p.begin("net", false);
    p.putString("place", place);
    p.putFloat("lat", lat);
    p.putFloat("lon", lon);
    p.putBool("fahr", fahrenheit);
    p.end();
    Serial.printf("[net] weather location %s (%.3f, %.3f), %s\n", place, lat, lon, fahrenheit ? "F" : "C");
}

// ---------------------------------------------------------------- config file
//
// tinymac.cfg, key=value lines, from the root of a microSD card or from the
// LittleFS partition (pio run -t uploadfs). Keys: wifi_ssid, wifi_pass,
// place, lat, lon, units (f or c), disk (real or fast). Unknown keys and
// lines starting with # are ignored.

static bool apply_config(Stream &f, const char *where)
{
    String ssid, pass, place, units, disk;
    float lat = NAN, lon = NAN;
    while (f.available()) {
        String line = f.readStringUntil('\n');
        line.trim();
        int eq = line.indexOf('=');
        if (line.startsWith("#") || eq < 1) continue;
        String k = line.substring(0, eq), v = line.substring(eq + 1);
        k.trim();
        v.trim();
        if (k == "wifi_ssid") ssid = v;
        else if (k == "wifi_pass") pass = v;
        else if (k == "place" || k == "location") place = v;
        else if (k == "lat") lat = v.toFloat();
        else if (k == "lon") lon = v.toFloat();
        else if (k == "units") units = v;
        else if (k == "disk") disk = v;
    }
    Serial.printf("[net] config file on %s: network \"%s\"%s\n", where, ssid.c_str(), pass.length() ? ", password set" : "");
    if (ssid.length()) net_save_wifi(ssid.c_str(), pass.c_str());
    if (!isnan(lat) && !isnan(lon)) net_save_place(place.c_str(), lat, lon, units != "c");
    if (disk.length()) {
        Preferences p;
        p.begin("tmclassic", false);
        p.putBool("fastdisk", disk == "fast");
        p.end();
    }
    return ssid.length() > 0;
}

#include <FS.h>
#include <LittleFS.h>
#include <SD.h>

// True when a config file named a network; it's applied to NVS either way.
bool net_read_config_file()
{
    bool ok = false;
    // microSD: VSPI pins on this board. The touch controller's SPI host isn't
    // started yet, so the card can borrow it for this one read.
    SPIClass sd_spi(HSPI);
    sd_spi.begin(18, 19, 23, 5);
    if (SD.begin(5, sd_spi, 4000000)) {
        File f = SD.open("/tinymac.cfg");
        if (f) ok = apply_config(f, "microSD"), f.close();
        SD.end();
    }
    sd_spi.end();
    if (!ok && LittleFS.begin(false, "/littlefs", 5, "config")) {
        File f = LittleFS.open("/tinymac.cfg");
        if (f) ok = apply_config(f, "flash"), f.close();
        LittleFS.end();
    }
    if (ok) net_load_config();
    return ok;
}
