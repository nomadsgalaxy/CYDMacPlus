// The settings table. Every key lives in NVS as a string; tinymac.cfg lines
// (key=value) and {"type":"config_set"} messages go through config_set(),
// which checks the value first.
#include <FS.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <SD.h>
#include "config.h"

enum Kind { TEXT, SECRET, NUMBER, CHOICE };
struct Key {
    const char *key, *ns, *nvs;
    Kind kind;
    const char *choices;  // CHOICE: '|'-separated; NUMBER: "min|max"
    const char *help;
};

static const Key KEYS[] = {
    {"wifi_ssid", "net", "ssid", TEXT, nullptr, "Wi-Fi network name"},
    {"wifi_pass", "net", "pass", SECRET, nullptr, "Wi-Fi password (stored only, never shown or logged)"},
    {"place", "net", "place", TEXT, nullptr, "town name shown with the weather"},
    {"lat", "net", "lat", NUMBER, "-90|90", "latitude for the weather"},
    {"lon", "net", "lon", NUMBER, "-180|180", "longitude for the weather"},
    {"units", "net", "units", CHOICE, "f|c", "temperature units"},
    {"disk", "tmclassic", "disk", CHOICE, "real|fast", "floppy timing: like a real 800K drive, or no waiting"},
    {"brightness_mode", "disp", "bmode", CHOICE, "host|auto|fixed",
     "host: follow the Mac's brightness; auto: the light sensor; fixed: brightness"},
    {"brightness", "disp", "blevel", NUMBER, "0|100", "fixed brightness, percent"},
    {"brightness_offset", "disp", "boff", NUMBER, "-50|50", "added to the host or sensor level, percent"},
    {"brightness_min", "disp", "bmin", NUMBER, "0|50", "never dimmer than this unless the host sleeps, percent"},
    {"night_dim", "disp", "night", CHOICE, "on|off", "dim from 22:00 to 7:00 when nothing else sets brightness"},
};

static const Key *find(const char *key)
{
    for (const Key &k : KEYS)
        if (!strcmp(k.key, key)) return &k;
    return nullptr;
}

bool config_set(const char *key, const char *value)
{
    const Key *k = find(key);
    if (!k || strlen(value) > 63) return false;
    if (k->kind == NUMBER) {
        char *end;
        float v = strtof(value, &end), lo = atof(k->choices), hi = atof(strchr(k->choices, '|') + 1);
        if (end == value || *end || v < lo || v > hi) return false;
    } else if (k->kind == CHOICE) {
        String opts = String("|") + k->choices + "|";
        if (opts.indexOf(String("|") + value + "|") < 0) return false;
    }
    Preferences p;
    p.begin(k->ns, false);
    p.putString(k->nvs, value);
    p.end();
    Serial.printf("[config] %s = %s\n", key, k->kind == SECRET ? "(set)" : value);
    return true;
}

String config_get(const char *key)
{
    const Key *k = find(key);
    if (!k || k->kind == SECRET) return "";
    Preferences p;
    p.begin(k->ns, true);
    String v = p.getString(k->nvs, "");
    p.end();
    return v;
}

void config_to_json(JsonObject out)
{
    for (const Key &k : KEYS) {
        if (k.kind == SECRET) {
            Preferences p;
            p.begin(k.ns, true);
            out["wifi_pass_set"] = p.getString(k.nvs, "").length() > 0;
            p.end();
        } else {
            out[k.key] = config_get(k.key);
        }
    }
}

static bool apply(Stream &f, const char *where)
{
    bool network = false;
    int n = 0, bad = 0;
    while (f.available()) {
        String line = f.readStringUntil('\n');
        line.trim();
        int eq = line.indexOf('=');
        if (line.startsWith("#") || eq < 1) continue;
        String k = line.substring(0, eq), v = line.substring(eq + 1);
        k.trim();
        v.trim();
        if (k == "location") k = "place";  // also accepted
        if (config_set(k.c_str(), v.c_str())) n++, network |= k == "wifi_ssid" && v.length();
        else bad++, Serial.printf("[config] %s: ignored \"%s\"\n", where, k.c_str());
    }
    Serial.printf("[config] tinymac.cfg on %s: %d settings applied, %d ignored\n", where, n, bad);
    return network;
}

bool config_read_file()
{
    bool ok = false, found = false;
    // microSD: VSPI pins on this board. The touch controller's SPI host isn't
    // started yet, so the card can borrow it for this one read.
    SPIClass sd_spi(HSPI);
    sd_spi.begin(18, 19, 23, 5);
    if (SD.begin(5, sd_spi, 4000000)) {
        File f = SD.open("/tinymac.cfg");
        if (f) found = true, ok = apply(f, "microSD"), f.close();
        SD.end();
    }
    sd_spi.end();
    if (!found && LittleFS.begin(false, "/littlefs", 5, "config")) {
        File f = LittleFS.open("/tinymac.cfg");
        if (f) ok = apply(f, "flash"), f.close();
        LittleFS.end();
    }
    return ok;
}
