// Tiny Mac firmware for the ESP32-2432S028R ("Cheap Yellow Display").
//
// This file is the hardware side only: panel, touch, backlight, speaker,
// serial/Wi-Fi transport and settings storage. The screens and protocol live
// in app.cpp so they also run in the host simulator.
//
// Panel/touch setup is adapted from tobymarks/esp32-ai-monitor (MIT), see NOTICE.
#include <Arduino.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <SPI.h>
#include <TFT_eSPI.h>
#include <WiFi.h>
#include <lvgl.h>
#include "app.h"

// One setting for how the board sits in the case: 1 or 3 (both landscape,
// 180 degrees apart). Touch follows automatically.
#ifndef TINYMAC_ROTATION
#define TINYMAC_ROTATION 1
#endif
#ifndef TINYMAC_INVERT
#define TINYMAC_INVERT 0
#endif
#ifndef CHIME_VOLUME
#define CHIME_VOLUME 45  // percent of the DAC range; the onboard amp is loud
#endif

static const int PIN_BL = 21;
static const int PIN_SPEAKER = 26;  // DAC2 -> onboard amp
static const int PIN_LED_R = 4, PIN_LED_G = 16, PIN_LED_B = 17;  // active low
static const int PIN_TOUCH_CLK = 25, PIN_TOUCH_MISO = 39, PIN_TOUCH_MOSI = 32, PIN_TOUCH_CS = 33;
static const int BL_CHANNEL = 7;  // away from TFT_eSPI's channels

// Touch calibration: screen x = a*rx + b*ry + c, y = d*rx + e*ry + f. The
// default is a 5-point calibration of Anthony's 2USB board (mean error 3.7 px);
// a calibration saved by firmware-classic's touchcal tool (NVS namespace
// "touch") replaces it. A TOUCH_EDGE px border on each side is stretched to
// reach the screen edge, since the panel's edges are hard to press.
struct TouchCal {
    float a, b, c, d, e, f;
};
static TouchCal touch_cal = {-0.001441f, 0.099983f, -30.223f, 0.078753f, 0.000022f, -36.941f};
static int touch_edge = 10;

static TFT_eSPI tft;
static SPIClass touch_spi(HSPI);
static Preferences prefs;
static WiFiServer server(4242);
static WiFiClient client;
static bool wifi_wanted = false, mdns_up = false;

static uint16_t lv_buf1[SCREEN_W * 10], lv_buf2[SCREEN_W * 10];
static char *line_buf;  // LINE_MAX_BYTES, from the heap at boot
static size_t line_len = 0;
static bool line_overflow = false;
enum Source { SRC_USB, SRC_WIFI };
static Source line_src = SRC_USB, reply_src = SRC_USB;

// ---------------------------------------------------------------- platform

uint32_t plat_millis() { return millis(); }

void plat_send_line(const char *json)
{
    if (reply_src == SRC_WIFI && client.connected()) {
        client.print(json);
        client.print('\n');
    } else {
        Serial.print(json);
        Serial.print('\n');
    }
}

void plat_set_backlight(uint8_t pct) { ledcWrite(BL_CHANNEL, (uint32_t)pct * 255u / 100u); }

void plat_save_settings(const Settings &s)
{
    prefs.putBytes("settings", &s, sizeof(s));
}

static void wifi_start()
{
    String ssid = prefs.getString("ssid", "");
    wifi_wanted = ssid.length() > 0;
    if (!wifi_wanted) {
        WiFi.mode(WIFI_OFF);
        return;
    }
    WiFi.mode(WIFI_STA);
    WiFi.setHostname("tinymac");
    WiFi.begin(ssid.c_str(), prefs.getString("pass", "").c_str());
}

void plat_set_wifi(const char *ssid, const char *pass)
{
    prefs.putString("ssid", ssid);
    prefs.putString("pass", pass);
    if (mdns_up) {
        MDNS.end();
        mdns_up = false;
    }
    WiFi.disconnect(true);
    wifi_start();
}

uint32_t plat_free_heap() { return ESP.getFreeHeap(); }
uint32_t plat_min_free_heap() { return ESP.getMinFreeHeap(); }

const char *plat_link()
{
    static char buf[40];
    if (reply_src == SRC_WIFI) snprintf(buf, sizeof(buf), "Wi-Fi %s", WiFi.localIP().toString().c_str());
    else snprintf(buf, sizeof(buf), "USB");
    return buf;
}

// ---------------------------------------------------------------- display + touch

static void flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
    uint32_t w = area->x2 - area->x1 + 1, h = area->y2 - area->y1 + 1;
    tft.startWrite();
    tft.setAddrWindow(area->x1, area->y1, w, h);
    tft.pushColors((uint16_t *)px_map, w * h, true);
    tft.endWrite();
    lv_display_flush_ready(disp);
}

static uint16_t touch_channel(uint8_t command)
{
    touch_spi.transfer(command);
    touch_spi.transfer16(0);  // discard the first conversion after a channel change
    touch_spi.transfer(command);
    return touch_spi.transfer16(0) >> 3;
}

static int32_t edge_scale(float v, int32_t size)
{
    int32_t s = lroundf((v - touch_edge) * (size - 1) / (size - 1 - 2 * touch_edge));
    return s < 0 ? 0 : s >= size ? size - 1 : s;
}

// The XPT2046 sits on its own HSPI bus on this board, so TFT_eSPI's touch
// code can't read it.
static void touch_cb(lv_indev_t *, lv_indev_data_t *data)
{
    touch_spi.beginTransaction(SPISettings(2000000, MSBFIRST, SPI_MODE0));
    digitalWrite(PIN_TOUCH_CS, LOW);
    touch_spi.transfer(0xB0);
    int32_t z1 = touch_spi.transfer16(0xC0) >> 3;
    int32_t z2 = touch_spi.transfer16(0) >> 3;
    int32_t pressure = 4095 + z1 - z2;
    uint16_t rx = 0, ry = 0;
    if (pressure > 250) {
        rx = touch_channel(0xD0);
        ry = touch_channel(0x90);
    }
    digitalWrite(PIN_TOUCH_CS, HIGH);
    touch_spi.endTransaction();

    if (pressure <= 250 || rx < 100 || rx > 4000 || ry < 100 || ry > 4000) {
        data->state = LV_INDEV_STATE_RELEASED;
        return;
    }
    const TouchCal &c = touch_cal;
    int32_t x = edge_scale(c.a * rx + c.b * ry + c.c, SCREEN_W), y = edge_scale(c.d * rx + c.e * ry + c.f, SCREEN_H);
    if (TINYMAC_ROTATION == 3) x = SCREEN_W - 1 - x, y = SCREEN_H - 1 - y;  // calibrated in rotation 1
    data->point.x = x;
    data->point.y = y;
    data->state = LV_INDEV_STATE_PRESSED;
}

// ---------------------------------------------------------------- chime

static void play_chime()
{
    const uint32_t period_us = 1000000 / CHIME_RATE;
    // Ease the DAC up to mid-scale first so the amp doesn't pop.
    for (int v = 0; v <= 128; v += 2) {
        dacWrite(PIN_SPEAKER, v);
        delayMicroseconds(300);
    }
    uint32_t t0 = micros();
    for (uint32_t n = 0; n < CHIME_SAMPLES; n++) {
        int32_t s = (int32_t)chime_sample(n) * CHIME_VOLUME / 100;
        dacWrite(PIN_SPEAKER, (uint8_t)(128 + s / 256));
        while (micros() - t0 < (n + 1) * period_us) {
        }
    }
    for (int v = 128; v >= 0; v -= 2) {
        dacWrite(PIN_SPEAKER, v);
        delayMicroseconds(300);
    }
    dacDisable(PIN_SPEAKER);
}

// ---------------------------------------------------------------- transport

static void feed(char c, Source src)
{
    if (!line_buf) return;
    if (src != line_src) {  // a line never mixes sources
        line_len = 0;
        line_overflow = false;
        line_src = src;
    }
    if (c == '\r') return;
    if (c == '\n') {
        if (!line_overflow && line_len > 0) {
            line_buf[line_len] = 0;
            reply_src = src;
            if (line_buf[0] == '{') app_handle_line(line_buf, line_len);
        }
        line_len = 0;
        line_overflow = false;
        return;
    }
    if (line_len < LINE_MAX_BYTES - 1) line_buf[line_len++] = c;
    else line_overflow = true;  // drop the whole line rather than parse half of it
}

static void poll_wifi()
{
    if (!wifi_wanted || WiFi.status() != WL_CONNECTED) return;
    if (!mdns_up) {
        mdns_up = MDNS.begin("tinymac");
        if (mdns_up) {
            MDNS.addService("tinymac", "tcp", 4242);
            server.begin();
            Serial.printf("[wifi] %s, advertising _tinymac._tcp on 4242\n", WiFi.localIP().toString().c_str());
        }
    }
    if (server.hasClient()) {
        if (client) client.stop();
        client = server.available();
        client.setNoDelay(true);
    }
    while (client && client.available()) feed((char)client.read(), SRC_WIFI);
}

// ---------------------------------------------------------------- setup / loop

void setup()
{
    line_buf = (char *)malloc(LINE_MAX_BYTES);
    Serial.setRxBufferSize(4096);
    Serial.begin(115200);

    for (int p : {PIN_LED_R, PIN_LED_G, PIN_LED_B}) {  // the RGB LED stays off
        pinMode(p, OUTPUT);
        digitalWrite(p, HIGH);
    }

    tft.init();
    tft.invertDisplay(TINYMAC_INVERT);
    tft.setRotation(TINYMAC_ROTATION);
    tft.fillScreen(TFT_BLACK);
    ledcSetup(BL_CHANNEL, 5000, 8);
    ledcAttachPin(PIN_BL, BL_CHANNEL);

    pinMode(PIN_TOUCH_CS, OUTPUT);
    digitalWrite(PIN_TOUCH_CS, HIGH);
    touch_spi.begin(PIN_TOUCH_CLK, PIN_TOUCH_MISO, PIN_TOUCH_MOSI, PIN_TOUCH_CS);

    {
        Preferences t;
        t.begin("touch", true);
        if (t.getBytesLength("aff") == sizeof(TouchCal)) t.getBytes("aff", &touch_cal, sizeof(TouchCal));
        touch_edge = t.getInt("edge", touch_edge);
        t.end();
    }
    prefs.begin("tinymac", false);
    Settings s;
    if (prefs.getBytesLength("settings") == sizeof(Settings)) prefs.getBytes("settings", &s, sizeof(s));

    lv_init();
    lv_tick_set_cb([]() -> uint32_t { return millis(); });
    lv_display_t *disp = lv_display_create(SCREEN_W, SCREEN_H);
    lv_display_set_buffers(disp, lv_buf1, lv_buf2, sizeof(lv_buf1), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, flush_cb);
    lv_indev_t *touch = lv_indev_create();
    lv_indev_set_type(touch, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(touch, touch_cb);

    app_start(s);
    lv_timer_handler();  // draw the boot screen before the chime blocks for 1.7 s
    play_chime();
    wifi_start();
    Serial.printf("[tinymac] fw %s, free heap %u, min %u, lvgl free %u\n", TINYMAC_FW_VERSION,
                  (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMinFreeHeap(), (unsigned)app_lv_free());
}

void loop()
{
    while (Serial.available()) feed((char)Serial.read(), SRC_USB);
    poll_wifi();
    app_tick();
    lv_timer_handler();
    static uint32_t last_heap = 0;
    if (millis() - last_heap > 60000) {
        last_heap = millis();
        Serial.printf("[heap] free %u, min %u, largest %u, lvgl free %u\n", (unsigned)ESP.getFreeHeap(),
                      (unsigned)ESP.getMinFreeHeap(), (unsigned)ESP.getMaxAllocHeap(), (unsigned)app_lv_free());
    }
    delay(2);
}
