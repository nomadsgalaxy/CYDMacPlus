// Shared bits between the emulator side (main.cpp) and the host bridge
// (bridge.cpp). Core 1 runs the 68000; core 0 runs display, touch and serial.
#pragma once
#include <Arduino.h>

#define CLASSIC_FW_VERSION "classic-0.1.0"

// What the guest can see through the mailbox. Strings are MacRoman Pascal
// strings, converted from the UTF-8 the Mac helper sends.
struct NowPlaying {
    uint8_t seq;  // bumps on every change the guest should redraw for
    bool playing;
    uint16_t pos, dur;   // seconds; pos as of pos_ms
    uint32_t pos_ms;     // millis() when pos was received
    uint8_t title[64], artist[64], album[64];
};

struct Weather {
    uint8_t seq;
    bool valid, day;
    int16_t temp, hi, lo;
    uint8_t code;  // WMO weather code
    uint8_t place[48];
};

extern NowPlaying g_now;
extern Weather g_weather;
extern portMUX_TYPE g_state_lock;
extern volatile uint8_t g_host_cmd;  // 1 playpause, 2 next, 3 prev; 0 = none (set by guest, sent by core 0)
extern volatile bool g_host_seen;    // a hello/now frame has arrived since boot

void bridge_poll();  // core 0: read serial lines, send queued commands
void bridge_send_line(const char *json);

// Debug hooks the bridge calls (implemented in main.cpp).
void classic_fbdump();
void classic_set_view(const char *mode);
void classic_inject_touch(int x, int y, bool down);
void classic_print_stats();
void classic_touch_raw(bool on);
void classic_request_calibration();
void classic_set_touch_mode(int mode, int offset);  // 0 direct, 1 trackpad; offset: px above the finger
int classic_touch_mode();
int classic_touch_offset();
