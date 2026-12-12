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
    const char *def;  // what an unset key means (docs/protocol.md)
};

// docs/protocol.md, Config. Defaults are applied by the readers.
#ifdef TINYMAC_SOUND_TEST
#define VOLUME_MAX_RANGE "0|1"  // stress-test builds only
#else
#define VOLUME_MAX_RANGE "0|0.07"
#endif

static const Key KEYS[] = {
    {"name", "net", "name", TEXT, nullptr, "shown in mDNS and to hosts (default Tiny Mac)", "Tiny Mac"},
    {"wifi", "net", "wifi", CHOICE, "on|off", "off: no Wi-Fi at all, and no setup wizard", "on"},
    {"wifi_ssid", "net", "ssid", TEXT, nullptr, "Wi-Fi network name", ""},
    {"wifi_pass", "net", "pass", SECRET, nullptr, "Wi-Fi password (stored only, never shown or logged)", ""},
    {"wifi2_ssid", "net", "ssid1", TEXT, nullptr, "another Wi-Fi network (up to wifi5_ssid)", ""},
    {"wifi2_pass", "net", "pass1", SECRET, nullptr, "its password", ""},
    {"wifi3_ssid", "net", "ssid2", TEXT, nullptr, "another Wi-Fi network", ""},
    {"wifi3_pass", "net", "pass2", SECRET, nullptr, "its password", ""},
    {"wifi4_ssid", "net", "ssid3", TEXT, nullptr, "another Wi-Fi network", ""},
    {"wifi4_pass", "net", "pass3", SECRET, nullptr, "its password", ""},
    {"wifi5_ssid", "net", "ssid4", TEXT, nullptr, "another Wi-Fi network", ""},
    {"wifi5_pass", "net", "pass4", SECRET, nullptr, "its password", ""},
    {"place", "net", "place", TEXT, nullptr, "town name shown with the weather", ""},
    {"lat", "net", "lat", NUMBER, "-90|90", "latitude for the weather", ""},
    {"lon", "net", "lon", NUMBER, "-180|180", "longitude for the weather", ""},
    {"units", "net", "units", CHOICE, "f|c", "temperature units", "f"},
#ifdef TINYMAC_BT
    {"bluetooth", "tmclassic", "bluetooth", CHOICE, "on|off",
     "the Bluetooth keyboard and mouse. Off gives its RAM to the Mac; a change takes effect after a restart", "off"},
#endif
    {"ram", "tmclassic", "ram", CHOICE, "128K|256K|512K|1M|2M",
     "the Mac's memory; more than 128K lives on the card (scratch partition or /tinymac/scratch.bin). "
     "Unset: 2M with bluetooth=on (paged anyway), else 128K",
     ""},
    {"ram_cache", "tmclassic", "rcache", NUMBER, "0|1024",
     "KB of the Mac's RAM kept in SRAM, the rest paged to the card's scratch partition (0: all in SRAM; "
     "unset: 0, or 32 with bluetooth=on)", ""},
    {"disk", "tmclassic", "disk", CHOICE, "real|fast", "floppy timing: like a real 800K drive, or no waiting", "real"},
    {"brightness_mode", "disp", "bmode", CHOICE, "host|auto|fixed",
     "host: follow the host's display (default); auto: the light sensor; fixed: brightness", "host"},
    {"brightness", "disp", "blevel", NUMBER, "0|1", "the level in fixed mode, and the most host and auto modes go to (default 0.6)", "0.6"},
    {"brightness_offset", "disp", "boff", NUMBER, "-1|1", "added to the host's level (default 0)", "0"},
    {"brightness_min", "disp", "bmin", NUMBER, "0|1", "floor; 0 lets it turn the backlight off (default 0.05)", "0.05"},
    {"sound", "tmclassic", "sound", CHOICE, "on|off", "the Mac's sound on the speaker (takes effect at the next start)", "on"},
    {"volume", "tmclassic", "vol", NUMBER, "0|1", "the loudest the speaker goes, under volume_max, on a log curve (0.5 is 15 dB down); the Mac's own volume scales it, 0 is silent (default 1)", "1"},
    {"volume_max", "tmclassic", "volmax", NUMBER, VOLUME_MAX_RANGE, "the ceiling: the share of the DAC's range the loudest sound gets, peak to peak (default 0.01, at most 0.07)", "0.01"},
    {"night_dim", "disp", "night", CHOICE, "on|off", "halve the backlight 22:00-7:00 with no host (default on)", "on"},
};

static const Key *find(const char *key)
{
    for (const Key &k : KEYS)
        if (!strcmp(k.key, key)) return &k;
    return nullptr;
}

bool config_check(const char *key, const char *value)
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
    return true;
}

bool config_set(const char *key, const char *value)
{
    if (!config_check(key, value)) return false;
    const Key *k = find(key);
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
    String v = p.getString(k->nvs, k->def);
    p.end();
    return v;
}

void config_to_json(JsonObject out)
{
    for (const Key &k : KEYS) {
        if (k.kind == SECRET) {
            Preferences p;
            p.begin(k.ns, true);
            out[String(k.key) + "_set"] = p.getString(k.nvs, "").length() > 0;  // wifi_pass_set, wifi2_pass_set...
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
        if (v.isEmpty()) continue;           // an empty value means "not set here": NVS or the wizard decide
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
        static const char *types[] = {"none", "MMC", "SD", "SDHC", "unknown"};
        uint8_t t = SD.cardType();
        Serial.printf("[sd] card: %s, %llu MB\n", types[t < 4 ? t : 4], SD.cardSize() / (1024 * 1024));
        File f = SD.open("/tinymac.cfg");
        if (f) found = true, ok = apply(f, "microSD"), f.close();
        SD.end();
    } else {
        Serial.println("[sd] no card");
    }
    sd_spi.end();
    if (!found && LittleFS.begin(false, "/littlefs", 5, "config")) {
        File f = LittleFS.open("/tinymac.cfg");
        if (f) ok = apply(f, "flash"), f.close();
        LittleFS.end();
    }
    return ok;
}
