#include "tinymac_update.h"
#include "tmu_pubkey.h"
#include "tmu_roots.h"
#include <HTTPClient.h>
#include <Preferences.h>
#include <SD.h>
#include <SPI.h>
#include <WebServer.h>
#include <WiFiClientSecure.h>
#include <esp_heap_caps.h>
#include <esp_ota_ops.h>
#include <esp_timer.h>
#include <mbedtls/base64.h>

static tmu_config cfg;
static tmu_status st = {TMU_IDLE, TMU_OK, 0, 0, "", "", ""};
static tmu_image found;  // what the last check() offered
static bool have_found;
static esp_timer_handle_t health_timer;

// The Arduino core marks a new image valid as soon as it boots unless this
// says the app will do it. We do it in tmu_mark_healthy().
extern "C" bool verifyRollbackLater() { return true; }

static void report(tmu_state s, tmu_err e = TMU_OK)
{
    st.state = s;
    st.err = e;
    if (e) log_e("update: %s", tmu_err_str(e));
    if (cfg.progress) cfg.progress(st);
}

static tmu_err fail(tmu_err e)
{
    report(TMU_FAILED, e);
    return e;
}

// ---- the spare OTA slot as a tmu_sink

struct OtaSink {
    const esp_partition_t *part;
    esp_ota_handle_t h;
    bool paused;
};
static OtaSink ota;

static void pause_emulator(bool p)
{
    if (cfg.pause && ota.paused != p) cfg.pause(p);
    ota.paused = p;
}

static tmu_sink ota_sink()
{
    return {&ota,
            [](void *c, uint32_t size) {
                auto o = (OtaSink *)c;
                pause_emulator(true);
                // Erase a sector at a time as the image arrives: erasing 1.8 MB up front holds
                // core 0 long enough (with Wi-Fi up) to trip the task watchdog.
                if (size <= o->part->size && esp_ota_begin(o->part, OTA_WITH_SEQUENTIAL_WRITES, &o->h) == ESP_OK)
                    return true;
                pause_emulator(false);
                return false;
            },
            [](void *c, const uint8_t *d, size_t n) {
                auto o = (OtaSink *)c;
                if (esp_ota_write(o->h, d, n) != ESP_OK) return false;
                st.done += n;
                if (cfg.progress) cfg.progress(st);
                return true;
            },
            [](void *c) {
                // esp_ota_end checks the app image's own checksums as well.
                auto o = (OtaSink *)c;
                return esp_ota_end(o->h) == ESP_OK && esp_ota_set_boot_partition(o->part) == ESP_OK;
            },
            [](void *c) {
                esp_ota_abort(((OtaSink *)c)->h);
                pause_emulator(false);
            }};
}

static tmu_session session;

static tmu_err open_session(const tmu_image &img, bool allow_older, const char *source)
{
    ota.part = esp_ota_get_next_update_partition(nullptr);
    if (!ota.part) return fail(TMU_ERR_SIZE);  // a partition table without a second slot
    tmu_policy p = {TINYMAC_FW_TARGET, TINYMAC_FW_VERSION, TMU_BOOTLOADER_REV,
                    (uint32_t)ota.part->size, allow_older, TMU_PUBKEY_PEM};
    st.source = source;
    st.done = 0;
    st.total = img.size;
    report(TMU_WRITING);
    tmu_sink sink = ota_sink();
    tmu_err e = tmu_session_begin(&session, &img, &p, &sink);
    return e ? fail(e) : TMU_OK;
}

static tmu_err write_session(const uint8_t *d, size_t n)
{
    tmu_err e = tmu_session_write(&session, d, n);
    return e ? fail(e) : TMU_OK;
}

static tmu_err close_session()
{
    tmu_err e = tmu_session_end(&session);
    if (e) {
        pause_emulator(false);
        return fail(e);
    }
    report(TMU_INSTALLED);
    return TMU_OK;
}

// ---- rollback

void tmu_mark_healthy()
{
    if (health_timer) {
        esp_timer_stop(health_timer);
        esp_timer_delete(health_timer);
        health_timer = nullptr;
    }
    esp_ota_img_states_t s;
    if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &s) == ESP_OK &&
        s == ESP_OTA_IMG_PENDING_VERIFY) {
        esp_ota_mark_app_valid_cancel_rollback();
        log_i("update: %s marked healthy", TINYMAC_FW_VERSION);
    }
}

static void start_probation()
{
    esp_ota_img_states_t s;
    if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &s) != ESP_OK ||
        s != ESP_OTA_IMG_PENDING_VERIFY)
        return;
    // A crash or watchdog reset before tmu_mark_healthy() also rolls back:
    // the bootloader won't start a PENDING_VERIFY image twice.
    esp_timer_create_args_t a = {};
    a.callback = [](void *) {
        log_e("update: new image never reported healthy, rolling back");
        esp_ota_mark_app_invalid_rollback_and_reboot();
    };
    a.name = "tmu_health";
    if (esp_timer_create(&a, &health_timer) == ESP_OK)
        esp_timer_start_once(health_timer, (uint64_t)cfg.health_timeout_s * 1000000ULL);
    log_i("update: %s on probation for %lu s", TINYMAC_FW_VERSION, (unsigned long)cfg.health_timeout_s);
}

// ---- microSD: /update/tinymac.bin and /update/tinymac.sig

static void sd_update()
{
    if (!SD.exists("/update/tinymac.bin") || !SD.exists("/update/tinymac.sig")) return;
    File sigf = SD.open("/update/tinymac.sig");
    String sig = sigf.readString();  // a few hundred bytes
    sigf.close();
    tmu_image img;
    tmu_err e = tmu_parse(sig.c_str(), sig.length(), TINYMAC_FW_TARGET, &img, st.notes, sizeof st.notes);
    if (e) fail(e);
    File bin = SD.open("/update/tinymac.bin");
    if (!e && bin.size() != img.size) e = fail(TMU_ERR_SIZE);
    if (!e) e = open_session(img, true, "sd");
    uint8_t *buf = e ? nullptr : (uint8_t *)malloc(4096);
    if (!e && !buf) e = fail(TMU_ERR_NOMEM), tmu_session_abort(&session);
    while (!e && bin.available()) {
        int n = bin.read(buf, 4096);
        if (n <= 0) e = fail(TMU_ERR_SIZE), tmu_session_abort(&session);
        else e = write_session(buf, n);
    }
    free(buf);
    bin.close();
    if (!e) e = close_session();
    // Rename either way, so a bad file doesn't retry on every boot.
    SD.remove("/update/tinymac.done");
    SD.remove("/update/tinymac.bad");
    SD.rename("/update/tinymac.bin", e ? "/update/tinymac.bad" : "/update/tinymac.done");
    File r = SD.open("/update/result.txt", FILE_WRITE);
    if (r) r.printf("%s %s\n", img.version, e ? tmu_err_str(e) : "installed"), r.close();
    if (!e) {
        SD.end();
        delay(300);
        ESP.restart();
    }
}

void tmu_begin(const tmu_config &c)
{
    cfg = c;
    start_probation();
    SPIClass spi(HSPI);  // the touch controller's host, free until touch starts
    spi.begin(cfg.sd_sck, cfg.sd_miso, cfg.sd_mosi, cfg.sd_cs);
    if (SD.begin(cfg.sd_cs, spi, 4000000)) {
        sd_update();
        SD.end();
    }
    spi.end();
}

// ---- GitHub

static bool tls_fits()
{
    // shortcut: measured on nothing yet, mbedTLS's usual peak with 16 KB
    // records. Tune after the first on-board run.
    return heap_caps_get_free_size(MALLOC_CAP_8BIT) > 50000 &&
           heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) > 24000;
}

static int https_get(HTTPClient &http, WiFiClientSecure &tls, const char *url)
{
    tls.setCACert(TMU_GITHUB_ROOTS);
    tls.setTimeout(15);
    http.setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS);  // GitHub sends release assets elsewhere
    http.setUserAgent("TinyMac/" TINYMAC_FW_VERSION);
    http.setTimeout(15000);
    if (!http.begin(tls, url)) return -1;
    return http.GET();
}

tmu_err tmu_check()
{
    if (!tls_fits()) return fail(TMU_ERR_NOMEM);
    report(TMU_CHECKING);
    WiFiClientSecure tls;
    HTTPClient http;
    int code = https_get(http, tls, cfg.manifest_url);
    if (code != 200 || http.getSize() > 16384) {
        http.end();
        return fail(TMU_ERR_NET);
    }
    String body = http.getString();
    http.end();
    have_found = false;
    tmu_err e = tmu_parse(body.c_str(), body.length(), TINYMAC_FW_TARGET, &found, st.notes, sizeof st.notes);
    if (e) return fail(e);
    // Check the signature now, so we never offer an update we'd refuse.
    if ((e = tmu_verify_sig(&found, TMU_PUBKEY_PEM))) return fail(e);
    snprintf(st.latest, sizeof st.latest, "%s", found.version);
    if (tmu_version_cmp(found.version, TINYMAC_FW_VERSION) <= 0) {
        report(TMU_UP_TO_DATE);
        return TMU_ERR_OLDER;
    }
    if (found.min_bootloader > TMU_BOOTLOADER_REV) return fail(TMU_ERR_BOOTLOADER);
    have_found = true;
    report(TMU_AVAILABLE);
    return TMU_OK;
}

tmu_err tmu_install()
{
    if (!have_found) {
        tmu_err e = tmu_check();
        if (e) return e;
    }
    if (!found.url[0] || strncmp(found.url, "https://", 8)) return fail(TMU_ERR_PARSE);
    if (!tls_fits()) return fail(TMU_ERR_NOMEM);
    WiFiClientSecure tls;
    HTTPClient http;
    if (https_get(http, tls, found.url) != 200 || http.getSize() != (int)found.size) {
        http.end();
        return fail(TMU_ERR_NET);
    }
    tmu_err e = open_session(found, false, "github");
    uint8_t *buf = e ? nullptr : (uint8_t *)malloc(2048);
    if (!e && !buf) e = fail(TMU_ERR_NOMEM), tmu_session_abort(&session);
    WiFiClient *s = http.getStreamPtr();
    uint32_t got = 0, last = millis();
    while (!e && got < found.size) {
        size_t n = s->available();
        if (!n) {
            if (!http.connected() || millis() - last > 20000) e = fail(TMU_ERR_NET), tmu_session_abort(&session);
            delay(2);
            continue;
        }
        n = s->readBytes(buf, n < 2048 ? n : 2048);
        last = millis();
        got += n;
        e = write_session(buf, n);
    }
    free(buf);
    http.end();
    if (!e) e = close_session();
    if (!e) {
        delay(300);
        ESP.restart();
    }
    return e;
}

void tmu_request_update()
{
    Preferences p;
    p.begin("tmu", false);
    p.putBool("pending", true);
    p.end();
    delay(100);
    ESP.restart();
}

bool tmu_take_request()
{
    Preferences p;
    if (!p.begin("tmu", false)) return false;
    bool r = p.getBool("pending", false);
    if (r) p.remove("pending");  // one try, so a failing update can't loop
    p.end();
    return r;
}

const tmu_status &tmu_get_status() { return st; }

// ---- LAN push

tmu_err tmu_push_begin(const char *sig_json, size_t len)
{
    tmu_session_abort(&session);  // a previous push that never finished
    tmu_image img;
    tmu_err e = tmu_parse(sig_json, len, TINYMAC_FW_TARGET, &img, st.notes, sizeof st.notes);
    return e ? fail(e) : open_session(img, true, "lan");
}

tmu_err tmu_push_write(const uint8_t *d, size_t n) { return session.open ? write_session(d, n) : st.err; }
tmu_err tmu_push_end() { return session.open ? close_session() : st.err; }
void tmu_push_abort()
{
    if (!session.open) return;
    tmu_session_abort(&session);
    fail(TMU_ERR_NET);
}

static bool token_ok(const String &auth, const char *token)
{
    // Constant time over the token, so its length is all a timing probe learns.
    if (!token || !*token || !auth.startsWith("Bearer ")) return false;
    const char *given = auth.c_str() + 7;
    size_t n = strlen(token);
    if (strlen(given) != n) return false;
    uint8_t diff = 0;
    for (size_t i = 0; i < n; i++) diff |= given[i] ^ token[i];
    return diff == 0;
}

void tmu_serve(WebServer &srv, const char *token)
{
    static const char *headers[] = {"Authorization", "X-Tinymac-Sig"};
    srv.collectHeaders(headers, 2);
    static tmu_err push_err = TMU_ERR_PARSE;  // a POST with no file in it
    srv.on(
        "/update", HTTP_POST,
        [&srv]() {
            if (push_err == TMU_OK && st.state == TMU_INSTALLED) {
                srv.send(200, "text/plain", "installed, restarting\n");
                delay(500);
                ESP.restart();
            }
            srv.send(push_err == TMU_ERR_AUTH ? 401 : 400, "text/plain",
                     String(tmu_err_str(push_err ? push_err : TMU_ERR_SIZE)) + "\n");
            push_err = TMU_ERR_PARSE;  // so the next request starts clean
        },
        [&srv, token]() {
            HTTPUpload &u = srv.upload();
            if (u.status == UPLOAD_FILE_START) {
                push_err = TMU_OK;
                if (!token_ok(srv.header("Authorization"), token)) {
                    push_err = TMU_ERR_AUTH;
                    return;
                }
                String b64 = srv.header("X-Tinymac-Sig");
                char sig[2048];
                size_t n = 0;
                if (mbedtls_base64_decode((uint8_t *)sig, sizeof sig - 1, &n,
                                          (const uint8_t *)b64.c_str(), b64.length()))
                    push_err = TMU_ERR_PARSE;
                else
                    push_err = tmu_push_begin(sig, n);
            } else if (push_err) {
                return;  // keep reading the body, but ignore it
            } else if (u.status == UPLOAD_FILE_WRITE) {
                push_err = tmu_push_write(u.buf, u.currentSize);
            } else if (u.status == UPLOAD_FILE_END) {
                push_err = tmu_push_end();
            } else if (u.status == UPLOAD_FILE_ABORTED) {
                tmu_push_abort();
                push_err = TMU_ERR_NET;
            }
        });
}
