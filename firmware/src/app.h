// Tiny Mac app core. Everything in here is plain LVGL + C++ so the same code
// runs on the CYD (main.cpp) and in the host simulator (sim/sim_main.cpp).
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifndef TINYMAC_FW_VERSION  // release builds pass the tag in
#define TINYMAC_FW_VERSION "1.0.0"
#endif
#define SCREEN_W 320
#define SCREEN_H 240
#define ART_SIZE 120
#define ART_JPEG_MAX (12 * 1024)    // the Mac app keeps art JPEGs under this
#define LINE_MAX_BYTES (18 * 1024)  // one JSON line, base64 art included

struct Settings {
    uint8_t day_brightness = 80;    // percent
    uint8_t night_brightness = 8;   // percent
    uint8_t night_from = 22;        // hour, local time
    uint8_t night_to = 7;           // hour, local time
    bool color_art = false;         // false: Atkinson-dithered 1-bit art
};

// ---- implemented by the platform (main.cpp or sim_main.cpp) ----
uint32_t plat_millis();
void plat_send_line(const char *json);              // one JSON object, no newline
void plat_set_backlight(uint8_t percent);
void plat_save_settings(const Settings &s);
void plat_set_wifi(const char *ssid, const char *pass);
// Diagnostics for the "hello" reply and the About box.
uint32_t plat_free_heap();
uint32_t plat_min_free_heap();
const char *plat_link();                            // "USB", "Wi-Fi 192.168.1.20", ...

// ---- app ----
void app_start(const Settings &s);   // after lv_init + display/indev setup; shows the boot screen
void app_tick();                     // call often (every loop)
void app_handle_line(char *line, size_t len);  // one received JSON line, parsed in place

// Startup chime: an original strummed chord, synthesized (no recorded sound).
#define CHIME_RATE 16000
#define CHIME_SAMPLES (CHIME_RATE * 17 / 10)
int16_t chime_sample(uint32_t n);    // -32767..32767

// Free bytes in LVGL's pool (for the heap report).
uint32_t app_lv_free();
