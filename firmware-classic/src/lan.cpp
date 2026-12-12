// The LAN side of protocol v1 (docs/protocol.md, Transports > LAN): one small
// HTTP/1.1 server on port 80 with a WebSocket at /ws, pairing by a 6-digit
// code shown over the Mac's screen, bearer tokens in NVS, and the firmware
// push at /update. One connection at a time, never blocking core 0 for long;
// its buffer exists only while a request is being read. No TLS (see the
// spec's threat model).
#include <Preferences.h>
#include <WiFi.h>
#include <esp_ota_ops.h>
#include <esp_random.h>
#include <mbedtls/base64.h>
#include <mbedtls/sha1.h>
#include "classic.h"
#include "config.h"
#include "net.h"
#include "tinymac_update.h"
#include "index_html_gz.h"  // build/web, made by tools/embed_web.py

static WiFiServer http(80);
static bool started = false;
// One buffer for a WebSocket frame, a request body, or the signature plus an
// upload chunk: lan_poll() only ever does one of those at a time.
static char scratch[2304 + 1];

// ---------------------------------------------------------------- tokens

static const int MAX_TOKENS = 4;

static bool token_valid(const char *t)
{
    if (!t || strlen(t) != 32) return false;
    Preferences p;
    p.begin("pair", true);
    bool ok = false;
    for (int i = 0; i < MAX_TOKENS && !ok; i++) ok = p.getString((String("t") + i).c_str(), "") == t;
    p.end();
    return ok;
}

String lan_new_token()
{
    char hex[33];
    for (int i = 0; i < 16; i++) snprintf(hex + 2 * i, 3, "%02x", (unsigned)(esp_random() & 0xff));
    Preferences p;
    p.begin("pair", false);
    int next = p.getInt("next", 0);  // oldest dropped first
    p.putString((String("t") + next).c_str(), hex);
    p.putInt("next", (next + 1) % MAX_TOKENS);
    p.end();
    return hex;
}

static void drop_token(const char *t)
{
    Preferences p;
    p.begin("pair", false);
    for (int i = 0; i < MAX_TOKENS; i++)
        if (p.getString((String("t") + i).c_str(), "") == t) p.remove((String("t") + i).c_str());
    p.end();
}

// ---------------------------------------------------------------- pairing

static struct {
    char code[7], host[33];
    uint32_t until_ms;
    int wrong;
} pairing;

const char *lan_pairing_banner()
{
    static char buf[80];
    if (!pairing.code[0]) return nullptr;
    if ((int32_t)(millis() - pairing.until_ms) > 0) {
        pairing.code[0] = 0;
        return nullptr;
    }
    snprintf(buf, sizeof(buf), "Pair with %s?  Code: %.3s %.3s", pairing.host, pairing.code, pairing.code + 3);
    return buf;
}

// ---------------------------------------------------------------- WebSocket
//
// Two slots: the active socket, which the bridge talks to, and a newcomer
// that arrived while an authenticated socket was active. The newcomer only
// takes over once its hello carries a valid token (the old one gets close
// code 4000, "replaced"), so an unpaired client can't knock a paired host off.

struct Ws {
    WiFiClient c;
    bool open, ok;
    uint32_t heard_ms;
};
static Ws active, cand;

bool lan_ws_connected() { return active.open && active.c.connected(); }
bool lan_ws_authed() { return active.ok; }

bool lan_ws_auth(const char *token)
{
    active.ok = token_valid(token);
    if (!active.ok) Serial.println("[lan] WebSocket hello without a valid token");
    return active.ok;
}

static void ws_frame(WiFiClient &c, uint8_t opcode, const uint8_t *data, size_t n)
{
    uint8_t hdr[4] = {(uint8_t)(0x80 | opcode)};
    size_t h = 2;
    if (n < 126) hdr[1] = n;
    else hdr[1] = 126, hdr[2] = n >> 8, hdr[3] = n, h = 4;
    c.write(hdr, h);
    if (n) c.write(data, n);
}

void lan_ws_send(const char *json) { ws_frame(active.c, 1, (const uint8_t *)json, strlen(json)); }

static void ws_close(Ws &w, uint16_t code)
{
    if (!w.open) return;
    uint8_t c[2] = {(uint8_t)(code >> 8), (uint8_t)code};
    ws_frame(w.c, 8, c, 2);
    w.c.stop();
    w.open = w.ok = false;
}

// Reads one waiting frame into buf; returns its length, -1 for nothing or a
// frame to skip, -2 if the socket closed. Frames over 2,304 bytes, binary
// frames and fragments are dropped, as the spec says.
static int ws_read(Ws &w, char *buf)
{
    if (!w.c.connected() || millis() - w.heard_ms > 90000) return ws_close(w, 1000), -2;
    if (w.c.available() < 2) return -1;
    uint8_t b0 = w.c.read(), b1 = w.c.read();
    size_t n = b1 & 0x7f;
    if (n == 126) {
        uint8_t e[2];
        if (w.c.readBytes(e, 2) != 2) return ws_close(w, 1002), -2;
        n = e[0] << 8 | e[1];
    } else if (n == 127) {
        return ws_close(w, 1009), -2;
    }
    uint8_t mask[4] = {};
    if ((b1 & 0x80) && w.c.readBytes(mask, 4) != 4) return ws_close(w, 1002), -2;
    uint8_t op = b0 & 0x0f;
    bool keep = n <= 2304 && (b0 & 0x80) && (op == 1 || op == 8 || op == 9);
    size_t got = 0;
    uint32_t t0 = millis();
    while (got < n && millis() - t0 < 2000) {
        int ch = w.c.read();
        if (ch < 0) continue;
        if (keep) buf[got] = ch ^ mask[got & 3];
        got++;
    }
    if (got < n) return ws_close(w, 1002), -2;
    w.heard_ms = millis();
    if (!keep) return -1;
    if (op == 8) return ws_close(w, 1000), -2;
    if (op == 9) {  // ping: pong with the same data
        ws_frame(w.c, 10, (const uint8_t *)buf, n);
        return -1;
    }
    buf[n] = 0;
    while (n && (buf[n - 1] == '\n' || buf[n - 1] == '\r')) buf[--n] = 0;
    return n;
}

static void ws_poll()
{
    char *buf = scratch;
    int n;
    while (active.open && (n = ws_read(active, buf)) >= 0) bridge_ws_message(buf, n);
    if (cand.open && (n = ws_read(cand, buf)) >= 0) {
        JsonDocument d;
        bool ok = !deserializeJson(d, buf, n) && !strcmp(d["type"] | "", "hello") && token_valid(d["token"] | "");
        if (!ok) {
            ws_frame(cand.c, 1, (const uint8_t *)"{\"type\":\"hello\",\"proto\":1,\"auth\":false}", 39);
            return;
        }
        ws_close(active, 4000);  // "replaced"
        active = cand;
        cand = Ws{};
        bridge_ws_message(buf, n);  // its hello goes through the bridge, which now trusts it
        Serial.println("[lan] a paired host replaced the WebSocket");
    }
}

// ---------------------------------------------------------------- HTTP

static void reply(WiFiClient &c, int code, const char *status, const char *type, const String &body)
{
    c.printf("HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %u\r\n"
             "Access-Control-Allow-Origin: *\r\nConnection: close\r\n\r\n",
             code, status, type, (unsigned)body.length());
    c.print(body);
}

static void reply_json(WiFiClient &c, int code, const char *status, JsonDocument &d)
{
    String s;
    serializeJson(d, s);
    reply(c, code, status, "application/json", s);
}

static String status_json()
{
    JsonDocument d;
    d["name"] = bridge_device_name();
    d["fw"] = TINYMAC_FW_VERSION;
    char elf[17];  // tells two builds of the same version apart, e.g. after a test push
    esp_ota_get_app_elf_sha256(elf, sizeof elf);
    d["build"] = elf;
#ifdef TINYMAC_GIT
    d["commit"] = TINYMAC_GIT;  // set by the build: -DTINYMAC_GIT=\"<short hash>\"
#endif
    d["proto"] = 1;
    d["id"] = bridge_device_id();
    d["uptime"] = millis() / 1000;
    d["heap"] = ESP.getFreeHeap();
    d["min_heap"] = ESP.getMinFreeHeap();
    char ssid[33];
    uint32_t ip;
    int rssi;
    net_status(ssid, sizeof(ssid), &ip, &rssi);
    d["wifi"]["ssid"] = ssid;
    d["wifi"]["rssi"] = rssi;
    d["wifi"]["ip"] = WiFi.localIP().toString();
    d["host"]["connected"] = g_host_seen;
    d["host"]["via"] = lan_ws_authed() ? "lan" : "usb";
    d["ota"] = "idle";
    String s;
    serializeJson(d, s);
    return s;
}

struct Request {
    char method[8], path[48], auth[48], key[32], sig[1024];
    size_t length;
    bool upgrade;
};

static bool read_line(WiFiClient &c, char *buf, size_t n, uint32_t deadline)
{
    size_t i = 0;
    while (millis() < deadline) {
        int ch = c.read();
        if (ch < 0) {
            if (!c.connected()) return false;
            delay(1);
            continue;
        }
        if (ch == '\n') {
            if (i && buf[i - 1] == '\r') i--;
            buf[i] = 0;
            return true;
        }
        if (i < n - 1) buf[i++] = ch;
    }
    return false;
}

static void header_value(const char *line, const char *name, char *out, size_t n)
{
    size_t l = strlen(name);
    if (strncasecmp(line, name, l) || line[l] != ':') return;
    const char *v = line + l + 1;
    while (*v == ' ') v++;
    snprintf(out, n, "%s", v);
}

static bool authorized(const Request &r)
{
    return !strncmp(r.auth, "Bearer ", 7) && token_valid(r.auth + 7);
}

// POST /update: the body is the raw .bin, the .sig goes in X-Tinymac-Sig
// (base64), as tools/release documents. The Mac is paused while flash is
// written.
static void handle_update(WiFiClient &c, Request &r)
{
    if (!authorized(r)) return reply(c, 401, "Unauthorized", "text/plain", "token needed");
    uint8_t *sig = (uint8_t *)scratch, *chunk = (uint8_t *)scratch + 768;  // 768 + 1,024 bytes
    const size_t CHUNK = 1024;
    size_t sig_len = 0;
    if (mbedtls_base64_decode(sig, 768, &sig_len, (const unsigned char *)r.sig, strlen(r.sig)) || !r.length)
        return reply(c, 400, "Bad Request", "text/plain", "X-Tinymac-Sig and a body are needed");
    Serial.printf("[update] LAN push: %u bytes, heap free %u, largest %u\n", (unsigned)r.length,
                  (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMaxAllocHeap());
    classic_stop_mac_for_update();  // from here on, any failure restarts the board
    tmu_err e = tmu_push_begin((const char *)sig, sig_len);
    if (e != TMU_OK) {
        Serial.printf("[update] refused: %s\n", tmu_err_str(e));
        reply(c, 403, "Forbidden", "text/plain", tmu_err_str(e));
        c.flush();
        delay(300);
        ESP.restart();
    }
    size_t left = r.length;
    uint32_t last = millis();
    size_t next_log = 256 * 1024;
    while (left && millis() - last < 10000) {
        int n = c.read(chunk, left < CHUNK ? left : CHUNK);
        if (n <= 0) {
            if (!c.connected()) break;
            delay(1);
            continue;
        }
        last = millis();
        if ((e = tmu_push_write(chunk, n)) != TMU_OK) break;
        left -= n;
        if (r.length - left >= next_log) {
            Serial.printf("[update] %u KB in, heap free %u\n", (unsigned)((r.length - left) / 1024), (unsigned)ESP.getFreeHeap());
            next_log += 256 * 1024;
        }
    }
    if (e == TMU_OK && left) {  // the upload stopped short
        Serial.printf("[update] stopped at %u of %u bytes (%s)\n", (unsigned)(r.length - left), (unsigned)r.length,
                      c.connected() ? "nothing for 10 s" : "connection closed");
        e = TMU_ERR_NET;
    }
    if (e != TMU_OK && left) Serial.printf("[update] write failed at %u bytes\n", (unsigned)(r.length - left));
    if (e == TMU_OK) e = tmu_push_end();
    else tmu_push_abort();
    Serial.printf("[update] LAN push %s\n", e == TMU_OK ? "installed, restarting" : tmu_err_str(e));
    if (e != TMU_OK) reply(c, 422, "Unprocessable", "text/plain", tmu_err_str(e));
    else reply(c, 200, "OK", "application/json", "{\"ok\":true,\"restart\":true}");
    c.flush();
    delay(500);
    ESP.restart();
}

static void handle(WiFiClient &c)
{
    // Heap only while a request is handled (core 0's task stack is small).
    struct Work {
        Request r;
        char line[1100];
    };
    Work *w = (Work *)calloc(1, sizeof(Work));
    if (!w) return;
    Request &r = w->r;
    char *line = w->line;
    const size_t LINE = sizeof(w->line);
    struct Free {
        Work *w;
        ~Free() { free(w); }
    } guard{w};
    uint32_t deadline = millis() + 3000;
    if (!read_line(c, line, LINE, deadline)) return;
    sscanf(line, "%7s %47s", r.method, r.path);
    while (read_line(c, line, LINE, deadline) && line[0]) {
        char v[16] = "";
        header_value(line, "Authorization", r.auth, sizeof(r.auth));
        header_value(line, "Sec-WebSocket-Key", r.key, sizeof(r.key));
        header_value(line, "X-Tinymac-Sig", r.sig, sizeof(r.sig));
        header_value(line, "Content-Length", v, sizeof(v));
        if (v[0]) r.length = strtoul(v, nullptr, 10);
        header_value(line, "Upgrade", v, sizeof(v));
        if (!strcasecmp(v, "websocket")) r.upgrade = true;
    }
    if (!strcmp(r.method, "OPTIONS")) {
        c.print("HTTP/1.1 204 No Content\r\nAccess-Control-Allow-Origin: *\r\n"
                "Access-Control-Allow-Methods: GET, POST, DELETE, OPTIONS\r\n"
                "Access-Control-Allow-Headers: Authorization, Content-Type, X-Tinymac-Sig\r\n"
                "Access-Control-Allow-Private-Network: true\r\nConnection: close\r\n\r\n");
        return;
    }
    if (!strcmp(r.path, "/update") && !strcmp(r.method, "POST")) return handle_update(c, r);
    // Every other body is small.
    char *body = scratch;
    size_t n = 0;
    if (r.length > 2048) return reply(c, 413, "Payload Too Large", "text/plain", "2 KB at most");
    while (n < r.length && millis() < deadline) {
        int ch = c.read();
        if (ch >= 0) body[n++] = ch;
        else delay(1);
    }
    body[n] = 0;

    if (!strcmp(r.path, "/ws") && r.upgrade) {
        // Handshake: base64(SHA-1(key + the RFC 6455 GUID)).
        char k[96];
        snprintf(k, sizeof(k), "%s258EAFA5-E914-47DA-95CA-C5AB0DC85B11", r.key);
        uint8_t sha[20];
        mbedtls_sha1_ret((const uint8_t *)k, strlen(k), sha);
        unsigned char acc[32];
        size_t al = 0;
        mbedtls_base64_encode(acc, sizeof(acc), &al, sha, 20);
        acc[al] = 0;
        c.printf("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                 "Sec-WebSocket-Accept: %s\r\n\r\n",
                 acc);
        Ws &w = active.open && active.ok && active.c.connected() ? cand : active;
        if (w.open) ws_close(w, 4000);
        w.c = c;
        w.c.setNoDelay(true);
        w.open = true;
        w.ok = false;
        w.heard_ms = millis();
        Serial.printf("[lan] WebSocket from %s\n", c.remoteIP().toString().c_str());
        return;
    }
    if (!strcmp(r.path, "/") || !strcmp(r.path, "/index.html")) {  // the settings page, ../web/index.html
        c.printf("HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Encoding: gzip\r\n"
                 "Content-Length: %u\r\nConnection: close\r\n\r\n", (unsigned)sizeof(index_html_gz));
        // One TCP segment at a time, each acknowledged before the next. Written
        // all at once, the page sat in about 6 KB of lwIP buffers next to the
        // companion's WebSocket; the heap ran out, Wi-Fi had no buffers left for
        // the ACKs, and the stuck connection kept its data through minutes of
        // retransmits, so the server stayed wedged. lwIP frees a segment when
        // it's acknowledged, which shows as the heap coming back.
        uint32_t t0 = millis();  // a stuck client gets 8 s, not the board
        for (size_t o = 0; o < sizeof(index_html_gz) && c.connected() && millis() - t0 < 8000;) {
            size_t before = heap_caps_get_free_size(MALLOC_CAP_8BIT);
            size_t n = c.write(index_html_gz + o, std::min<size_t>(1400, sizeof(index_html_gz) - o));
            if (!n) {
                delay(5);
                continue;
            }
            o += n;
            for (uint32_t t1 = millis(); heap_caps_get_free_size(MALLOC_CAP_8BIT) + 256 < before && millis() - t1 < 1000;)
                delay(2);
        }
        return;
    }
    if (!strcmp(r.path, "/api/status")) return reply(c, 200, "OK", "application/json", status_json());
    if (!strcmp(r.path, "/api/pair") && !strcmp(r.method, "POST")) {
        JsonDocument in, out;
        deserializeJson(in, body, n);
        const char *host = in["host"] | "a host", *code = in["code"] | "";
        if (!*code) {
            snprintf(pairing.code, sizeof(pairing.code), "%06u", (unsigned)(esp_random() % 1000000));
            snprintf(pairing.host, sizeof(pairing.host), "%s", host);
            pairing.until_ms = millis() + 120000;
            pairing.wrong = 0;
            Serial.printf("[lan] pairing requested by %s (code on screen)\n", pairing.host);  // never the code
            out["pending"] = true;
            out["ttl"] = 120;
            return reply_json(c, 202, "Accepted", out);
        }
        if (!lan_pairing_banner() || strcmp(code, pairing.code)) {
            if (lan_pairing_banner() && ++pairing.wrong >= 5) pairing.code[0] = 0;  // five wrong codes end it
            return reply(c, 403, "Forbidden", "text/plain", "wrong or expired code");
        }
        pairing.code[0] = 0;
        out["token"] = lan_new_token();
        out["id"] = bridge_device_id();
        Serial.printf("[lan] paired with %s\n", host);
        return reply_json(c, 200, "OK", out);
    }
    if (!authorized(r)) return reply(c, 401, "Unauthorized", "text/plain", "token needed");
    if (!strcmp(r.path, "/api/pair") && !strcmp(r.method, "DELETE")) {
        drop_token(r.auth + 7);
        return reply(c, 200, "OK", "application/json", "{\"ok\":true}");
    }
    if (!strcmp(r.path, "/api/config")) {
        JsonDocument out;
        bool restart = false;
        if (!strcmp(r.method, "POST")) {
            JsonDocument in;
            char err[64];
            if (deserializeJson(in, body, n) || !bridge_config_apply(in.as<JsonObject>(), err, sizeof(err), &restart)) {
                out["type"] = "error";
                out["for"] = "config";
                out["msg"] = err;
                return reply_json(c, 400, "Bad Request", out);
            }
        }
        out["type"] = "config";
        bridge_config_json(out.as<JsonObject>());
        reply_json(c, 200, "OK", out);
        if (restart) {
            c.flush();
            delay(300);
            classic_restart();
        }
        return;
    }
    reply(c, 404, "Not Found", "text/plain", "not here");
}

void lan_begin()
{
    if (started) return;
    http.begin();
    started = true;
}

void lan_poll()
{
    if (!started) return;
    ws_poll();
    WiFiClient c = http.available();
    if (!c) return;
    c.setTimeout(2);
    handle(c);
    if (!((active.open && active.c == c) || (cand.open && cand.c == c))) c.stop();
}
