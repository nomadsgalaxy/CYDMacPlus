// Host bridge: the same JSON-lines protocol as the Tiny Mac app
// (docs/protocol.md), over USB serial, plus the guest mailbox at 0xF00000
// that 68k programs use to read it.
#include <ArduinoJson.h>
#include <esp32/rom/crc.h>
#include <mbedtls/base64.h>
#include "classic.h"
#include "net.h"
#include "tinymac_update.h"
#include "config.h"
#include "card.h"
#include "touch.h"
#include "umac_ipc.h"

NowPlaying g_now;
Weather g_weather;
portMUX_TYPE g_state_lock = portMUX_INITIALIZER_UNLOCKED;
volatile uint8_t g_host_cmd = 0;
volatile bool g_host_seen = false;

static const size_t LINE_BYTES = 2304 + 8;  // protocol v1: longer messages are dropped whole
static int64_t clock_epoch = 0;  // unix seconds + offset, as of clock_ms
static uint32_t clock_ms = 0;
static bool have_time = false;
static uint32_t host_time_ms = 0, host_weather_ms = 0;  // when the Mac app last sent them
static int reply_link = LINK_USB;  // answer on the link the last message came from

// ---------------------------------------------------------------- text

// Latin-1 0xA0..0xFF to MacRoman; '?' where MacRoman has no match.
static const uint8_t latin1_to_mac[96] = {
    0xCA, 0xC1, 0xA2, 0xA3, 0xDB, 0xB4, '|',  0xA4, 0xAC, 0xA9, 0xBB, 0xC7, 0xC2, '-',  0xA8, 0xF8,
    0xA1, 0xB1, '2',  '3',  0xAB, 0xB5, 0xA6, 0xE1, 0xFC, '1',  0xBC, 0xC8, '?',  '?',  '?',  0xC0,
    0xCB, 0xE7, 0xE5, 0xCC, 0x80, 0x81, 0xAE, 0x82, 0xE9, 0x83, 0xE6, 0xE8, 0xED, 0xEA, 0xEB, 0xEC,
    'D',  0x84, 0xF1, 0xEE, 0xEF, 0xCD, 0x85, 'x',  0xAF, 0xF4, 0xF2, 0xF3, 0x86, 'Y',  '?',  0xA7,
    0x88, 0x87, 0x89, 0x8B, 0x8A, 0x8C, 0xBE, 0x8D, 0x8F, 0x8E, 0x90, 0x91, 0x93, 0x92, 0x94, 0x95,
    'd',  0x96, 0x98, 0x97, 0x99, 0x9B, 0x9A, 0xD6, 0xBF, 0x9D, 0x9C, 0x9E, 0x9F, 'y',  '?',  0xD8,
};

static uint8_t to_mac(uint32_t cp)
{
    if (cp < 0x80) return cp;
    if (cp >= 0xA0 && cp <= 0xFF) return latin1_to_mac[cp - 0xA0];
    switch (cp) {
    case 0x2018: return 0xD4;
    case 0x2019: return 0xD5;
    case 0x201C: return 0xD2;
    case 0x201D: return 0xD3;
    case 0x2013: return 0xD0;
    case 0x2014: return 0xD1;
    case 0x2026: return 0xC9;
    case 0x2022: return 0xA5;
    case 0x2122: return 0xAA;
    }
    return '?';
}

// UTF-8 to a MacRoman Pascal string of at most n-1 characters.
static void utf8_to_pstr(uint8_t *dst, size_t n, const char *s)
{
    size_t len = 0;
    const uint8_t *p = (const uint8_t *)(s ? s : "");
    while (*p && len < n - 1) {
        uint32_t cp = *p++;
        int extra = cp >= 0xF0 ? 3 : cp >= 0xE0 ? 2 : cp >= 0xC0 ? 1 : 0;
        if (extra) cp &= 0x3F >> extra;
        while (extra-- && (*p & 0xC0) == 0x80) cp = (cp << 6) | (*p++ & 0x3F);
        dst[1 + len++] = to_mac(cp);
    }
    dst[0] = len;
}

// ---------------------------------------------------------------- serial

static void mailbox_debug(int cmd, int arg);

void bridge_send_line(const char *json)
{
    if (reply_link == LINK_TCP && net_client_connected()) return net_send_line(json);
    if (reply_link == LINK_WS && lan_ws_connected()) return lan_ws_send(json);
    Serial.print(json);
    Serial.print('\n');
}

// Time and weather from the network count only when the Mac app hasn't sent
// its own lately; it knows the Mac's settings best.
void bridge_set_net_time(int64_t local_epoch)
{
    if (host_time_ms && millis() - host_time_ms < 10 * 60000) return;
    portENTER_CRITICAL(&g_state_lock);
    clock_epoch = local_epoch;
    clock_ms = millis();
    have_time = true;
    portEXIT_CRITICAL(&g_state_lock);
}

void bridge_set_net_weather(Weather w, const char *place)
{
    portENTER_CRITICAL(&g_state_lock);
    if (host_weather_ms && millis() - host_weather_ms < 30 * 60000) {  // the computer's weather wins
        if (!g_weather.ndays && w.ndays) {  // but it may not send a forecast: lend it ours
            g_weather.ndays = w.ndays;
            memcpy(g_weather.days, w.days, sizeof(w.days));
            g_weather.seq++;
        }
        portEXIT_CRITICAL(&g_state_lock);
        return;
    }
    portEXIT_CRITICAL(&g_state_lock);
    utf8_to_pstr(w.place, sizeof(w.place), place);
    portENTER_CRITICAL(&g_state_lock);
    w.seq = g_weather.seq + 1;
    g_weather = w;
    portEXIT_CRITICAL(&g_state_lock);
}

// The last three bytes of the Wi-Fi MAC, hex: the device's stable id.
const char *bridge_device_id()
{
    static char id[8];
    if (!id[0]) {
        uint64_t mac = ESP.getEfuseMac();  // byte 0 is the lowest
        snprintf(id, sizeof(id), "%02x%02x%02x", (int)(mac >> 24) & 0xff, (int)(mac >> 32) & 0xff,
                 (int)(mac >> 40) & 0xff);
    }
    return id;
}

String bridge_device_name()
{
    String n = config_get("name");
    return n.length() ? n : String("Tiny Mac");
}

void bridge_send_hello(bool auth)
{
    JsonDocument d;
    d["type"] = "hello";
    d["proto"] = 1;
    d["name"] = bridge_device_name();
    d["fw"] = TINYMAC_FW_VERSION;
    d["id"] = bridge_device_id();
    JsonArray caps = d["caps"].to<JsonArray>();
    for (const char *c : {"now", "art", "cmd", "brightness", "config", "wifi", "ota"}) caps.add(c);
    d["auth"] = auth;
    d["heap"] = ESP.getFreeHeap();
    d["min_heap"] = ESP.getMinFreeHeap();
    d["art"] = g_art.id;
    char buf[320];
    serializeJson(d, buf, sizeof(buf));
    bridge_send_line(buf);
}

static void send_error(const char *about, const char *msg)
{
    JsonDocument d;
    d["type"] = "error";
    d["for"] = about;
    d["msg"] = msg;
    char buf[200];
    serializeJson(d, buf, sizeof(buf));
    bridge_send_line(buf);
}

void bridge_config_json(JsonObject out) { config_to_json(out); }

static void send_config()
{
    JsonDocument out;
    out["type"] = "config";
    config_to_json(out.as<JsonObject>());
    char buf[768];
    serializeJson(out, buf, sizeof(buf));
    bridge_send_line(buf);
}

// Art lines are big (base64 JPEG up to ~16 KB) and the Mac app's JSON keys
// come in any order, so every line also goes through this little scanner,
// which decodes the "jpeg" string's base64 straight into a JPEG buffer as the
// bytes arrive. Ordinary lines fit the 2 KB line buffer; an art line never
// needs to.
static struct {
    enum { OUT, KEY, COLON, VALUE, STR, ESC, OTHER } st;
    char key[8], type[8], id[40];
    int klen, vlen;
    uint8_t *jpg;
    size_t jlen, cap;
    uint32_t quad;
    int qn;
} sc;

static int b64(char c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    return c == '+' ? 62 : c == '/' ? 63 : -1;
}

static void scan_reset()
{
    free(sc.jpg);
    sc = {};
}

static void scan_value_char(char c)
{
    if (!strcmp(sc.key, "jpeg")) {
        int v = b64(c);
        if (v < 0 || sc.cap == SIZE_MAX) return;  // '=' padding, or a picture already dropped
        if (sc.jlen + 3 > sc.cap) {  // grow 4 KB, 8 KB, 16 KB: covers are 2-12 KB
            size_t cap = sc.cap ? sc.cap * 2 : 4096;
            uint8_t *p = cap <= 16 * 1024 ? (uint8_t *)realloc(sc.jpg, cap) : nullptr;
            if (!p) {  // no room: drop this picture
                free(sc.jpg);
                sc.jpg = nullptr;
                sc.cap = SIZE_MAX;
                return;
            }
            sc.jpg = p, sc.cap = cap;
        }
        sc.quad = sc.quad << 6 | v;
        if (++sc.qn == 4) {
            for (int k = 2; k >= 0; k--) sc.jpg[sc.jlen++] = sc.quad >> (8 * k);
            sc.qn = 0;
            sc.quad = 0;
        }
    } else if (!strcmp(sc.key, "id") && sc.vlen < 39) {
        sc.id[sc.vlen++] = c;
    } else if (!strcmp(sc.key, "type") && sc.vlen < 7) {
        sc.type[sc.vlen++] = c;
    }
}

static void scan_char(char c)
{
    switch (sc.st) {
    case sc.OUT:
        if (c == '"') sc.st = sc.KEY, sc.klen = 0, memset(sc.key, 0, sizeof(sc.key));
        break;
    case sc.KEY:
        if (c == '"') sc.st = sc.COLON;
        else if (sc.klen < 7) sc.key[sc.klen++] = c;
        break;
    case sc.COLON:
        if (c == ':') sc.st = sc.VALUE;
        break;
    case sc.VALUE:
        if (c == '"') sc.st = sc.STR, sc.vlen = 0;
        else if (c != ' ') sc.st = sc.OTHER;
        break;
    case sc.STR:
        if (c == '\\') sc.st = sc.ESC;
        else if (c == '"') sc.st = sc.OUT;
        else scan_value_char(c);
        break;
    case sc.ESC:
        scan_value_char(c);  // \/ and friends: the character itself
        sc.st = sc.STR;
        break;
    case sc.OTHER:
        if (c == ',' || c == '}') sc.st = sc.OUT;
        break;
    }
}

// End of a line: an art line hands its JPEG over.
static void scan_line_end()
{
    if (!strcmp(sc.type, "art") && sc.jpg && sc.jlen) {
        uint8_t *jpg = sc.jpg;
        sc.jpg = nullptr;
        art_load_jpeg(sc.id, jpg, sc.jlen);
    }
    scan_reset();
}

// Chunked album art (protocol v1): the device asks for each 1.5 KB chunk in
// turn with need_art {id, off}. The buffer exists only during a transfer.
// A v0 host ignores off and sends the whole picture in one line, which the
// scanner above takes instead.
static struct {
    char id[40];
    char failed[40];  // given up on (two bad CRCs)
    uint8_t *buf;
    size_t size, off;
    uint32_t crc, asked_ms;
    int retries;
    bool restarted;
} ax;

static void ask_art()
{
    char buf[96];
    snprintf(buf, sizeof(buf), "{\"type\":\"need_art\",\"id\":\"%s\",\"off\":%u}", ax.id, (unsigned)ax.off);
    bridge_send_line(buf);
    ax.asked_ms = millis();
}

static void art_abandon()
{
    free(ax.buf);
    ax.buf = nullptr;
    ax.id[0] = 0;
}

static void maybe_ask_for_art(const char *id)
{
    if (!*id || !strcmp(id, g_art.id) || !strcmp(id, ax.failed)) return;
    if (!strcmp(id, ax.id)) return;  // already on it
    art_abandon();                   // a new picture abandons the old transfer
    snprintf(ax.id, sizeof(ax.id), "%s", id);
    ax.off = ax.size = 0;
    ax.retries = 0;
    ax.restarted = false;
    ask_art();
}

static void art_chunk(JsonDocument &doc)
{
    const char *id = doc["id"] | "";
    if (!ax.id[0] || strcmp(id, ax.id) || !doc["data"].is<const char *>()) return;
    size_t off = doc["off"] | 0, size = doc["size"] | 0;
    if (off != ax.off) return;  // a late or repeated chunk
    if (!ax.buf) {
        if (!size || size > 12288) return send_error("art", "size must be 1-12288 bytes"), art_abandon();
        ax.size = size;
        ax.crc = strtoul(doc["crc"] | "0", nullptr, 16);
        ax.buf = (uint8_t *)malloc(size);
        if (!ax.buf) {
            Serial.printf("[art] no room for %u bytes (largest block %u)\n", (unsigned)size,
                          (unsigned)ESP.getMaxAllocHeap());
            return art_abandon();
        }
    }
    const char *data = doc["data"];
    size_t n = 0;
    if (mbedtls_base64_decode(ax.buf + off, ax.size - off, &n, (const unsigned char *)data, strlen(data)))
        return ask_art();  // didn't fit or wasn't base64: ask again
    ax.off += n;
    ax.retries = 0;
    if (ax.off < ax.size) return ask_art();
    uint32_t crc = crc32_le(0, ax.buf, ax.size);
    if (crc != ax.crc) {
        Serial.printf("[art] %s: CRC %08X, expected %08X%s\n", ax.id, (unsigned)crc, (unsigned)ax.crc,
                      ax.restarted ? ", giving up" : ", starting over");
        if (ax.restarted) {
            snprintf(ax.failed, sizeof(ax.failed), "%s", ax.id);
            return art_abandon();
        }
        ax.restarted = true;
        ax.off = 0;
        return ask_art();
    }
    uint8_t *jpg = ax.buf;
    ax.buf = nullptr;
    char done_id[40];
    snprintf(done_id, sizeof(done_id), "%s", ax.id);
    ax.id[0] = 0;
    art_load_jpeg(done_id, jpg, ax.size);  // frees the buffer
}

// A chunk that doesn't come within 3 s is asked for again, up to 3 times.
static void art_poll()
{
    if (!ax.id[0] || millis() - ax.asked_ms < 3000) return;
    if (++ax.retries > 3) {
        Serial.printf("[art] %s: no answer, giving up for now\n", ax.id);
        return art_abandon();
    }
    ask_art();
}

// A config message: every key is checked first and nothing is saved if one is
// bad (then err says which, and it returns false). *restart is set when a
// Wi-Fi key or bluetooth changed: the caller answers first, then restarts.
bool bridge_config_apply(JsonObject in, char *err, size_t n, bool *restart)
{
    bool wifi_changed = false, forget = false;
    for (JsonPair kv : in) {
        const char *k = kv.key().c_str();
        if (!strcmp(k, "type")) continue;
        if (!strcmp(k, "forget_tokens")) {
            forget = kv.value() | false;
            continue;
        }
        String v = kv.value().is<const char *>() ? String(kv.value().as<const char *>()) : kv.value().as<String>();
        if (kv.value().is<bool>()) v = kv.value().as<bool>() ? "on" : "off";
        if (!config_check(k, v.c_str())) {
            snprintf(err, n, "bad value for %s", k);
            return false;
        }
    }
    for (JsonPair kv : in) {
        const char *k = kv.key().c_str();
        if (!strcmp(k, "type") || !strcmp(k, "forget_tokens")) continue;
        String v = kv.value().is<const char *>() ? String(kv.value().as<const char *>()) : kv.value().as<String>();
        if (kv.value().is<bool>()) v = kv.value().as<bool>() ? "on" : "off";
        config_set(k, v.c_str());
        wifi_changed |= !strncmp(k, "wifi_", 5);
        wifi_changed |= !strcmp(k, "bluetooth") && (v == "on") != bt_on;  // its RAM is set aside (or not) at boot
    }
    if (forget) net_forget_tokens();
    classic_settings_changed();
    *restart = wifi_changed;
    return true;
}

static void apply_config_message(JsonObject in)
{
    char err[64];
    bool restart = false;
    if (!bridge_config_apply(in, err, sizeof(err), &restart)) return send_error("config", err);
    send_config();
    if (restart) {
        delay(300);  // the reply's on its way
        classic_restart();  // joins (or stays off) on the next boot, before the Mac starts
    }
}

// USB only (trusted, like the cable itself): write a file onto the card in
// acknowledged chunks, {"type":"_sdput","path":..,"off":..,"data":base64,"crc":"8 hex"}.
// off 0 starts the file over. crc (optional) is the chunk's CRC-32: a byte
// the serial line got wrong can still be valid base64, so a chunk that
// doesn't match isn't written. For loading updates and disks without moving
// the card.
static void sd_put(JsonDocument &doc)
{
    const char *path = doc["path"] | "";
    size_t off = doc["off"] | 0;
    const char *data = doc["data"] | "";
    uint8_t *buf = (uint8_t *)malloc(1600);  // only while a chunk is being written
    size_t n = 0;
    const char *why = !buf ? "no memory" : !card ? "no card" : (*path != '/' || strstr(path, "..")) ? "bad path"
                    : mbedtls_base64_decode(buf, 1600, &n, (const unsigned char *)data, strlen(data)) ? "bad data"
                    : (doc["crc"].is<const char *>() && strtoul(doc["crc"], nullptr, 16) != crc32_le(0, buf, n)) ? "bad crc"
                    : nullptr;
    bool ok = !why;
    if (!ok) n = 0;
    if (ok) {
        classic_pause(true);  // the card allows one open file: the disk steps aside
        card_disk_suspend();
        if (off == 0) {
            String dir = String(path).substring(0, String(path).lastIndexOf('/'));
            if (dir.length()) card->mkdir(dir);
        }
        File f = card->open(path, off == 0 ? FILE_WRITE : FILE_APPEND);
        // off 0 skips the size check: a file just truncated by "w" can still report its old size.
        why = !f ? "can't open" : (off && f.size() != off) ? "wrong offset" : f.write(buf, n) != n ? "write failed" : nullptr;
        ok = !why;
        if (f && off && !ok) off = f.size(), n = 0;  // tell the sender where the file really ends
        f.close();
        card_disk_resume();
        classic_pause(false);
    }
    free(buf);
    char reply[128];
    snprintf(reply, sizeof(reply), "{\"type\":\"_sdput\",\"ok\":%s,\"next\":%u,\"why\":\"%s\"}", ok ? "true" : "false",
             (unsigned)(off + n), why ? why : "");
    bridge_send_line(reply);
}

// USB only: the size of a file on the card and the CRC-32 of each 32 KB of
// it, {"type":"_sdsum","path":..}, to check a file sent with _sdput.
static void sd_sum(const char *path)
{
    JsonDocument out;
    out["type"] = "_sdsum";
    uint8_t *buf = (uint8_t *)malloc(512);
    if (buf && card && *path == '/' && !strstr(path, "..")) {
        classic_pause(true);
        card_disk_suspend();
        File f = card->open(path);
        if (f) {
            out["size"] = f.size();
            JsonArray crcs = out["crc"].to<JsonArray>();
            uint32_t crc = 0, in_block = 0;
            char hex[9];
            for (int n; (n = f.read(buf, 512)) > 0;) {
                crc = crc32_le(crc, buf, n);
                if ((in_block += n) == 32768 || f.available() == 0) {
                    snprintf(hex, sizeof(hex), "%08x", (unsigned)crc);
                    crcs.add(hex);
                    crc = in_block = 0;
                }
            }
        }
        f.close();
        card_disk_resume();
        classic_pause(false);
    }
    free(buf);
    String line;
    serializeJson(out, line);
    bridge_send_line(line.c_str());
}

// USB only: up to 1 KB of a file on the card, {"type":"_sdread","path":..,"off":..,"len":..}, as base64.
static void sd_read(const char *path, size_t off, size_t len)
{
    JsonDocument out;
    out["type"] = "_sdread";
    out["off"] = off;
    if (len > 1024) len = 1024;
    uint8_t *buf = (uint8_t *)malloc(len);
    unsigned char *b64 = (unsigned char *)malloc(len * 4 / 3 + 8);
    if (buf && b64 && card && *path == '/' && !strstr(path, "..")) {
        classic_pause(true);
        card_disk_suspend();
        File f = card->open(path);
        size_t n = f && f.seek(off) ? f.read(buf, len) : 0;
        f.close();
        card_disk_resume();
        classic_pause(false);
        size_t olen = 0;
        mbedtls_base64_encode(b64, len * 4 / 3 + 8, &olen, buf, n);
        b64[olen] = 0;
        out["data"] = (const char *)b64;
    }
    free(buf);
    free(b64);
    String line;
    serializeJson(out, line);
    bridge_send_line(line.c_str());
}

static void handle_line(char *line, size_t len)
{
    JsonDocument doc;
    if (deserializeJson(doc, line, len)) return;
    const char *type = doc["type"] | "";
    // The LAN WebSocket needs a token in its hello before anything else counts.
    if (reply_link == LINK_WS && !lan_ws_authed()) {
        if (strcmp(type, "hello")) return;
        bool ok = lan_ws_auth(doc["token"] | "");
        bridge_send_hello(ok);
        if (ok) g_host_seen = true;
        return;
    }
    if (!strcmp(type, "hello")) {
        g_host_seen = true;
        bridge_send_hello(true);  // USB and the v0 socket are trusted
    } else if (!strcmp(type, "art")) {
        art_chunk(doc);
    } else if (!strcmp(type, "time")) {
        portENTER_CRITICAL(&g_state_lock);
        clock_epoch = doc["epoch"].as<int64_t>() + (int32_t)(doc["offset"] | 0);
        clock_ms = millis();
        have_time = true;
        portEXIT_CRITICAL(&g_state_lock);
        host_time_ms = millis();
    } else if (!strcmp(type, "now")) {
        static NowPlaying n;  // parse outside the lock, then swap in
        utf8_to_pstr(n.title, sizeof(n.title), doc["title"]);
        utf8_to_pstr(n.artist, sizeof(n.artist), doc["artist"]);
        utf8_to_pstr(n.album, sizeof(n.album), doc["album"]);
        n.playing = doc["playing"] | false;
        n.pos = doc["pos"] | 0.0f;  // a float default: the Linux companion sends 910.0, which `| 0` reads as 0
        n.dur = doc["dur"] | 0.0f;
        n.pos_ms = millis();
        snprintf(n.art_id, sizeof(n.art_id), "%s", (const char *)(doc["art"] | ""));
        maybe_ask_for_art(n.art_id);
        g_host_seen = true;
        portENTER_CRITICAL(&g_state_lock);
        bool changed = n.playing != g_now.playing || memcmp(n.title, g_now.title, sizeof(n.title)) ||
                       memcmp(n.artist, g_now.artist, sizeof(n.artist)) || n.dur != g_now.dur;
        n.seq = g_now.seq + (changed ? 1 : 0);
        g_now = n;
        portEXIT_CRITICAL(&g_state_lock);
    } else if (!strcmp(type, "weather")) {
        Weather w = {};
        w.valid = true;
        w.day = doc["day"] | true;
        w.temp = doc["temp"] | 0;
        w.hi = doc["hi"] | 0;
        w.lo = doc["lo"] | 0;
        w.code = doc["code"] | 0;
        utf8_to_pstr(w.place, sizeof(w.place), doc["place"]);
        for (JsonObject d : doc["days"].as<JsonArray>()) {
            if (w.ndays == 3) break;
            w.days[w.ndays].code = d["code"] | 0;
            w.days[w.ndays].hi = d["hi"] | 0;
            w.days[w.ndays++].lo = d["lo"] | 0;
        }
        portENTER_CRITICAL(&g_state_lock);
        if (!doc["days"].is<JsonArray>()) {  // no forecast from the computer: keep the one from Open-Meteo
            w.ndays = g_weather.ndays;
            memcpy(w.days, g_weather.days, sizeof(w.days));
        }
        w.seq = g_weather.seq + 1;
        g_weather = w;
        portEXIT_CRITICAL(&g_state_lock);
        host_weather_ms = millis();
    } else if (!strcmp(type, "brightness")) {
        backlight_host(doc["level"] | 1.0f, doc["screen"] | "on");
    } else if (!strcmp(type, "config_get")) {
        send_config();
    } else if (!strcmp(type, "config")) {
        apply_config_message(doc.as<JsonObject>());
    } else if (!strcmp(type, "wifi")) {  // the Tiny Mac app's "Use Wi-Fi instead of the cable"
        const char *ssid = doc["ssid"] | "";
        if (*ssid) net_save_wifi(ssid, doc["pass"] | "");
        else net_forget();
        bridge_send_line("{\"type\":\"wifi\",\"ok\":true}");
        Serial.flush();
        delay(300);
        ESP.restart();  // joins on the next boot, before the Mac starts
    }
    // Debug/test hooks; the Mac app never sends these.
    else if (!strcmp(type, "_fbdump")) classic_fbdump();
    else if (!strcmp(type, "_paneldump")) classic_paneldump();
    else if (!strcmp(type, "_view")) classic_set_view(doc["mode"] | "", doc["gamma"] | 0.0f, doc["contrast"] | 0.0f);
    else if (!strcmp(type, "_touch")) classic_inject_touch(doc["x"] | 0, doc["y"] | 0, doc["down"] | false);
    else if (!strcmp(type, "_stats")) classic_print_stats();
    else if (!strcmp(type, "_blsweep")) backlight_sweep();
    else if (!strcmp(type, "_bltrace")) backlight_trace(doc["ms"] | 5000);
    else if (!strcmp(type, "_touchdiag")) touch_diag();
    else if (!strcmp(type, "_keys") && reply_link == LINK_USB) {  // type Plus keyboard bytes, as a keyboard would
        void classic_type_keys(const uint8_t *, int);
        JsonArray a = doc["b"];
        uint8_t b[32];
        int n = 0;
        for (JsonVariant v : a) if (n < 32) b[n++] = v.as<uint8_t>();
        classic_type_keys(b, n);
    }
    else if (!strcmp(type, "_tone") && (reply_link == LINK_USB || reply_link == LINK_WS)) sound_test(doc["what"] | "sine", doc["path"] | "", doc["level"] | 0.5f, doc["hz"] | 440.0f, doc["ms"] | 2000);  // WS is paired
    else if (!strcmp(type, "_card") && reply_link == LINK_USB) card_test_set_out(doc["out"] | false);
    else if (!strcmp(type, "_ota") && reply_link == LINK_USB) tmu_request_update();  // check GitHub at the next boot
    else if (!strcmp(type, "_sdput") && (reply_link == LINK_USB || reply_link == LINK_WS)) sd_put(doc);  // WS is paired
    else if (!strcmp(type, "_sdsum") && reply_link == LINK_USB) sd_sum(doc["path"] | "");
    else if (!strcmp(type, "_sdread") && reply_link == LINK_USB) sd_read(doc["path"] | "", doc["off"] | 0, doc["len"] | 512);
    else if (!strcmp(type, "_sdrm") && reply_link == LINK_USB) {  // USB only: delete a file on the card
        const char *path = doc["path"] | "";
        bool ok = card && *path == '/' && !strstr(path, "..");
        if (ok) {
            classic_pause(true);
            card_disk_suspend();
            ok = card->remove(path);
            card_disk_resume();
            classic_pause(false);
        }
        bridge_send_line(ok ? "{\"type\":\"_sdrm\",\"ok\":true}" : "{\"type\":\"_sdrm\",\"ok\":false}");
    }
    else if (!strcmp(type, "_sdcat") && reply_link == LINK_USB) {  // USB only: a small file on the card, as text
        const char *path = doc["path"] | "";
        JsonDocument out;
        out["type"] = "_sdcat";
        if (card && *path == '/' && !strstr(path, "..")) {
            classic_pause(true);
            card_disk_suspend();
            File f = card->open(path);
            if (f && f.size() <= 2048) out["data"] = f.readString();
            f.close();
            card_disk_resume();
            classic_pause(false);
        }
        String line;
        serializeJson(out, line);
        bridge_send_line(line.c_str());
    }
    else if (!strcmp(type, "_keys") && reply_link == LINK_USB) {  // test hook: raw keyboard bytes
        uint8_t k[8];
        int n = 0;
        for (JsonVariant v : doc["k"].as<JsonArray>())
            if (n < 8) k[n++] = v.as<int>();
        classic_type_keys(k, n);
    }
    else if (!strcmp(type, "_token") && reply_link == LINK_USB) {  // USB is trusted: a LAN token without the on-screen code
        String t = lan_new_token();
        char buf[96];
        snprintf(buf, sizeof(buf), "{\"type\":\"_token\",\"token\":\"%s\"}", t.c_str());
        bridge_send_line(buf);
    }
    else if (!strcmp(type, "_dither")) art_set_dither(!strcmp(doc["mode"] | "", "floyd"));
    else if (!strcmp(type, "_mb")) mailbox_debug(doc["cmd"] | 0, doc["arg"] | -1);
    else if (!strcmp(type, "_touchraw")) classic_touch_raw(doc["on"] | false);
    else if (!strcmp(type, "_calibrate")) classic_request_calibration();
    else if (!strcmp(type, "_picker")) classic_open_picker();
#ifdef TINYMAC_PROFILE_OPS
    else if (!strcmp(type, "_ops")) {  // profile build: how often each opcode handler ran
        extern uint32_t m68k_op_count[];
        for (int i = 0; i < 2000; i++)
            if (m68k_op_count[i]) Serial.printf("OP %d %u\n", i, (unsigned)m68k_op_count[i]);
        Serial.println("OPEND");
    }
#endif  // test hook: the B button's disk picker
    else if (!strcmp(type, "_touchmode")) {
        classic_set_touch_mode(doc["mode"] | classic_touch_mode(), doc["offset"] | classic_touch_offset());
        if (doc["edge"].is<int>()) touch_set_edge(doc["edge"]);
    }
    // "config" is for the LVGL app. "art" is handled by the scanner above.
}

static char *line;  // one protocol message (art goes through the scanner)
static size_t len = 0;
static bool overflow = false;
static int line_link = LINK_USB;

void bridge_begin() { line = (char *)malloc(LINE_BYTES); }

void bridge_feed(char c, int link)
{
    if (link != line_link) {  // a line never mixes links
        len = 0;
        overflow = false;
        line_link = link;
        scan_reset();
    }
    if (c == '\r') return;
    if (c != '\n') scan_char(c);
    if (c == '\n') {
        reply_link = link;
        scan_line_end();
        if (!overflow && len && line[0] == '{') {
            line[len] = 0;
            handle_line(line, len);
        }
        len = 0;
        overflow = false;
    } else if (line && len < LINE_BYTES - 1) {
        line[len++] = c;
    } else {
        overflow = true;  // too long for JSON parsing (art is handled by the scanner)
    }
}

void bridge_poll()
{
    if (!line) bridge_begin();
    while (Serial.available()) bridge_feed(Serial.read(), LINK_USB);
    art_poll();
    static const char *names[] = {"", "playpause", "next", "prev"};
    uint8_t cmd = g_host_cmd;
    if (cmd) {
        g_host_cmd = 0;
        char buf[64];
        snprintf(buf, sizeof(buf), "{\"type\":\"cmd\",\"cmd\":\"%s\"}", names[cmd <= 3 ? cmd : 0]);
        if (cmd <= 3) bridge_send_line(buf);
    }
}

// ---------------------------------------------------------------- mailbox
//
// Guest writes cmd to +0, request bytes to +2.., then the length to +1,
// which runs the command. Status is read back at +0, length at +1, data at +2.

enum {
    MB_PING = 0x00,
    MB_INFO = 0x01,
    MB_GET_NOW = 0x50,
    MB_GET_WEATHER = 0x51,
    MB_GET_TIME = 0x52,
    MB_GET_ART = 0x53,
    MB_HOST_CMD = 0x58,
    MB_TOUCH_CALIBRATE = 0x60,
    MB_TOUCH_SET = 0x61,
    MB_TOUCH_GET = 0x62,
    MB_BRIGHT_GET = 0x63,
    MB_BRIGHT_SET = 0x64,
    MB_NET_STATUS = 0x70,
    MB_NET_SETUP = 0x71,
    MB_NET_FORGET = 0x72,
};

static uint8_t req_cmd, req_len, req_data[254];
static uint8_t resp_status, resp_len, resp_data[254];

static void put16(uint8_t *&p, int v)
{
    *p++ = v >> 8;
    *p++ = v;
}

static void put_pstr(uint8_t *&p, const uint8_t *s)
{
    memcpy(p, s, s[0] + 1);
    p += s[0] + 1;
}

static void mailbox_run()
{
    uint8_t *p = resp_data;
    resp_status = 0;
    switch (req_cmd) {
    case MB_PING:
        *p++ = req_len ? req_data[0] : 0;
        break;
    case MB_INFO:
        *p++ = 'T';
        *p++ = 'M';
        *p++ = 1;  // mailbox version
        *p++ = g_host_seen;
        break;
    case MB_GET_NOW: {
        portENTER_CRITICAL(&g_state_lock);
        NowPlaying n = g_now;
        portEXIT_CRITICAL(&g_state_lock);
        uint32_t pos = n.pos + (n.playing ? (millis() - n.pos_ms) / 1000 : 0);
        if (n.dur && pos > n.dur) pos = n.dur;
        *p++ = n.seq;
        *p++ = n.playing;
        put16(p, pos);
        put16(p, n.dur);
        put_pstr(p, n.title);
        put_pstr(p, n.artist);
        put_pstr(p, n.album);
        *p++ = g_art.valid && !strcmp(g_art.id, n.art_id) ? g_art.seq : 0;  // art seq, 0 = none for this track
        break;
    }
    case MB_GET_WEATHER: {
        portENTER_CRITICAL(&g_state_lock);
        Weather w = g_weather;
        portEXIT_CRITICAL(&g_state_lock);
        *p++ = w.seq;
        *p++ = w.valid;
        *p++ = w.day;
        *p++ = w.code;
        put16(p, w.temp);
        put16(p, w.hi);
        put16(p, w.lo);
        put_pstr(p, w.place);
        *p++ = w.ndays;  // then code hi.w lo.w for each day
        for (int i = 0; i < w.ndays; i++) {
            *p++ = w.days[i].code;
            put16(p, w.days[i].hi);
            put16(p, w.days[i].lo);
        }
        break;
    }
    case MB_GET_TIME: {
        portENTER_CRITICAL(&g_state_lock);
        bool ok = have_time;
        int64_t now = clock_epoch + (millis() - clock_ms) / 1000;
        portEXIT_CRITICAL(&g_state_lock);
        uint32_t mac = ok ? (uint32_t)(now + 2082844800LL) : 0;  // seconds since 1904, local time
        *p++ = ok;
        put16(p, mac >> 16);
        put16(p, mac & 0xffff);
        break;
    }
    case MB_GET_ART: {  // request: chunk number. reply: seq size rowbytes chunks, then up to 240 bytes
        const int chunk = 240, total = ART_ROWBYTES * ART_SIZE, n = (total + chunk - 1) / chunk;
        int i = req_len ? req_data[0] : 0;
        if (i >= n) {
            resp_status = 0xFF;
            break;
        }
        int len = total - i * chunk < chunk ? total - i * chunk : chunk;
        *p++ = g_art.seq;
        *p++ = ART_SIZE;
        *p++ = ART_ROWBYTES;
        *p++ = n;
        portENTER_CRITICAL(&g_state_lock);
        memcpy(p, g_art.bits + i * chunk, len);
        portEXIT_CRITICAL(&g_state_lock);
        p += len;
        break;
    }
    case MB_HOST_CMD:
        if (req_len >= 1 && req_data[0] >= 1 && req_data[0] <= 3) g_host_cmd = req_data[0];
        else resp_status = 0xFF;
        break;
    case MB_TOUCH_CALIBRATE:
        classic_request_calibration();
        break;
    case MB_TOUCH_SET:
        if (req_len >= 2) classic_set_touch_mode(req_data[0], req_data[1]);
        else resp_status = 0xFF;
        break;
    case MB_NET_STATUS: {  // state (0 off, 1 joining, 2 online), signal dBm, IP, network name
        char ssid[33];
        uint32_t ip;
        int rssi;
        net_status(ssid, sizeof(ssid), &ip, &rssi);
        *p++ = net_state();
        *p++ = (int8_t)rssi;
        memcpy(p, &ip, 4);  // already in network order
        p += 4;
        size_t n = strlen(ssid);
        *p++ = n;
        memcpy(p, ssid, n);
        p += n;
        break;
    }
    case MB_BRIGHT_GET: {  // mode (0 host, 1 auto, 2 fixed), fixed level %, current level %
        String m = config_get("brightness_mode"), l = config_get("brightness");
        *p++ = m == "auto" ? 1 : m == "fixed" ? 2 : 0;
        *p++ = (uint8_t)lroundf((l.length() ? l.toFloat() : 0.6f) * 100);
        *p++ = (uint8_t)lroundf(backlight_level() * 100);
        break;
    }
    case MB_BRIGHT_SET:  // mode, fixed level % (the guest's Brightness window)
        if (req_len >= 2 && req_data[0] <= 2 && req_data[1] <= 100) {
            static const char *modes[] = {"host", "auto", "fixed"};
            char lv[8];
            snprintf(lv, sizeof(lv), "%.2f", req_data[1] / 100.0f);
            config_set("brightness_mode", modes[req_data[0]]);
            config_set("brightness", lv);
            backlight_reload();
        } else {
            resp_status = 0xFF;
        }
        break;
    case MB_NET_SETUP: net_request_setup(); break;
    case MB_NET_FORGET: net_forget(); break;
    case MB_TOUCH_GET:
        *p++ = classic_touch_mode();
        *p++ = classic_touch_offset();
        break;
    default:
        resp_status = 0xFF;
    }
    resp_len = p - resp_data;
}

uint8_t umac_ipc_read(uint8_t offset)
{
    if (offset == 0) return resp_status;
    if (offset == 1) return resp_len;
    return resp_data[offset - 2];
}

void umac_ipc_write(uint8_t offset, uint8_t value)
{
    if (offset == 0) req_cmd = value;
    else if (offset == 1) {
        req_len = value;
        mailbox_run();
    } else req_data[offset - 2] = value;
}

// Runs a mailbox command from the serial side and prints the reply, so the
// mailbox can be checked without a guest app. Not thread-safe against a
// guest call in the same instant; it's a test hook.
static void mailbox_debug(int cmd, int arg)
{
    umac_ipc_write(0, cmd);
    if (arg >= 0) umac_ipc_write(2, arg);
    umac_ipc_write(1, arg >= 0 ? 1 : 0);
    Serial.printf("[mailbox] cmd %02x status %02x len %u:", cmd, umac_ipc_read(0), umac_ipc_read(1));
    for (int i = 0; i < umac_ipc_read(1); i++) Serial.printf(" %02x", umac_ipc_read(2 + i));
    Serial.println();
}

int bridge_local_hour()
{
    portENTER_CRITICAL(&g_state_lock);
    bool ok = have_time;
    int64_t t = clock_epoch + (millis() - clock_ms) / 1000;
    portEXIT_CRITICAL(&g_state_lock);
    return ok ? (int)((t % 86400 + 86400) % 86400 / 3600) : -1;
}

// One WebSocket frame is one message.
void bridge_ws_message(char *msg, size_t n)
{
    reply_link = LINK_WS;
    if (n && msg[0] == '{') handle_line(msg, n);
}
