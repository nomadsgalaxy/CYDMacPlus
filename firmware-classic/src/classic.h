// Shared bits between the emulator side (main.cpp) and the host bridge
// (bridge.cpp). Core 1 runs the 68000; core 0 runs display, touch and serial.
#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>

// The release build sets TINYMAC_FW_VERSION and TINYMAC_FW_TARGET; see lib/tinymac_update.
#ifndef TINYMAC_FW_VERSION
#define TINYMAC_FW_VERSION "0.1.0-dev"
#endif
#define CLASSIC_FW_VERSION TINYMAC_FW_VERSION

// What the guest can see through the mailbox. Strings are MacRoman Pascal
// strings, converted from the UTF-8 the Mac helper sends.
struct NowPlaying {
    uint8_t seq;  // bumps on every change the guest should redraw for
    bool playing;
    uint16_t pos, dur;   // seconds; pos as of pos_ms
    uint32_t pos_ms;     // millis() when pos was received
    uint8_t title[64], artist[64], album[64];
    char art_id[40];  // the host's id for this track's art
};

struct Weather {
    uint8_t seq;
    bool valid, day;
    int16_t temp, hi, lo;
    uint8_t code;  // WMO weather code
    uint8_t place[48];
    uint8_t ndays;  // the next days' forecast, tomorrow first
    struct { uint8_t code; int16_t hi, lo; } days[3];
};

// Album art as a 1-bit Mac BitMap (set bit = black), sized for the screen.
#define ART_SIZE (DISP_WIDTH >= 512 ? 128 : 80)
#define ART_ROWBYTES (ART_SIZE / 8)
struct ArtBits {
    uint8_t seq;  // bumps when the picture changes
    bool valid;
    char id[40];
    uint8_t bits[ART_ROWBYTES * ART_SIZE];
};
extern ArtBits g_art;
bool art_load_jpeg(const char *id, uint8_t *jpg, size_t len);  // takes the buffer and frees it
void art_set_dither(bool floyd);

extern NowPlaying g_now;
extern Weather g_weather;
extern portMUX_TYPE g_state_lock;
extern volatile uint8_t g_host_cmd;  // 1 playpause, 2 next, 3 prev; 0 = none (set by guest, sent by core 0)
extern volatile bool g_host_seen;    // a hello/now frame has arrived since boot

void bridge_begin();  // allocates the line buffer; call early, it's 18 KB
void bridge_poll();   // core 0: read serial lines, send queued commands
enum { LINK_USB, LINK_TCP, LINK_WS };
void bridge_feed(char c, int link);
void bridge_ws_message(char *msg, size_t n);
void bridge_set_net_time(int64_t local_epoch);
void bridge_set_net_weather(Weather w, const char *place);
bool classic_touch_sample(int *sx, int *sy);  // one filtered reading (or an injected touch)
// One reading for the native screens: the pressure (0: no touch; an injected
// touch reads 2000), the screen point, and ok false for readings off the panel.
int classic_touch_z(int *sx, int *sy, bool *ok);
void classic_paneldump();
void classic_settings_changed();
void classic_pause(bool p);  // holds core 1 (the 68000) at the top of its loop
void classic_stop_mac_for_update();  // frees the Mac's RAM; restart afterwards       // re-read brightness etc. after a config change
const char *bridge_device_id();
String bridge_device_name();
void bridge_send_hello(bool auth);
bool bridge_config_apply(ArduinoJson::JsonObject in, char *err, size_t n, bool *restart);
void bridge_config_json(ArduinoJson::JsonObject out);  // the config message body

// lan.cpp: the port-80 HTTP + WebSocket server
void lan_begin();
void lan_poll();
bool lan_ws_connected();
bool lan_ws_authed();
bool lan_ws_auth(const char *token);
void lan_ws_send(const char *json);
const char *lan_pairing_banner();
String lan_new_token();  // mints and stores a pairing token  // the code to draw over the Mac, or nullptr
void bridge_send_line(const char *json);

// Debug hooks the bridge calls (implemented in main.cpp).
void classic_fbdump();
void classic_set_view(const char *mode, float gamma, float contrast);  // <= 0: keep
void classic_inject_touch(int x, int y, bool down);
void classic_print_stats();
void classic_touch_raw(bool on);
void classic_request_calibration();
void classic_set_touch_mode(int mode, int offset);  // 0 direct, 1 trackpad; offset: px above the finger
int classic_touch_mode();
int classic_touch_offset();

// backlight.cpp
void backlight_begin();
void backlight_reload();
void backlight_trace(uint32_t ms);
void backlight_host(float level, const char *screen);
void backlight_poll(int local_hour);
void backlight_sweep();
float backlight_level();

// sound.cpp: the Mac's sound buffer through the DAC to the speaker (GPIO 26)
void sound_begin(size_t keep_free);  // the DMA buffers and the player task, if that leaves keep_free
void sound_reload();  // the volume setting changed
void sound_vsync();   // core 1, once a guest frame: hand the frame's 370 samples over
void sound_stats(uint32_t dt_ms);
void sound_test(const char *what, const char *path, float level, float hz, int ms);  // USB test hook: sine, sweep or an 8-bit clip on the card
int bridge_local_hour();  // -1 until the time is known
// Keys for the Mac: the keyboard's own bytes, (key << 1) | 1, plus 0x80 to release.
void classic_type_keys(const uint8_t *k, int n);
void classic_open_picker();  // the second drive's disk picker (the B button)
void bt_begin();  // bt.cpp: the Bluetooth keyboard and mouse (bluetooth=on)
extern bool bt_on;  // bluetooth=on at this boot: a change takes effect after a restart
void classic_restart();  // the Mac stopped between slices and Wi-Fi off, then a restart
void classic_mouse_rel(int dx, int dy, int btn);  // a relative move (Bluetooth mouse); btn -1: no change
