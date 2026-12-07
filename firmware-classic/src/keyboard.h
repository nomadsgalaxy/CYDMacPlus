// The full-screen QWERTY keyboard for the Wi-Fi wizard: layout, touch
// handling and editing. No Arduino or display code in here, so
// tools/touchsim/ runs exactly this logic on a PC against simulated touches.
#pragma once
#include <stdint.h>

enum KbKind : uint8_t { KB_CHAR, KB_SHIFT, KB_PAGE, KB_DEL, KB_SPACE, KB_OK, KB_CANCEL, KB_SHOW };

struct KbKey {
    int16_t x, y, w, h;
    KbKind kind;
    char ch;            // KB_CHAR: the character (lower case on the letters page); KB_PAGE: the page it opens
    const char *label;  // nullptr: draw `ch`
};

// The top bar (Cancel, the title over the text field, Show/Hide), then four
// rows of keys to the bottom of the screen.
static const int KB_BAR_Y = 0, KB_BAR_H = 36, KB_KEYS_Y = 40, KB_ROW_H = 50;

enum KbEvent : uint8_t {
    KB_NONE,
    KB_PREVIEW,  // the key under the finger changed (Keyboard::preview, -1 for none)
    KB_TYPED,    // the text, shift state or page changed: redraw
    KB_DONE,     // OK (Join, Search...)
    KB_CANCELLED,
};

// One finger on the panel: pressure hysteresis to start and end it, and
// where it is, from readings with the landing and the lift trimmed off.
struct TouchTrack {
    bool contact;
    int below, n;
    int16_t xs[16], ys[16], zs[16];  // the last 16 readings (a ring)
};
enum TtEvent : uint8_t { TT_NONE, TT_DOWN, TT_UP };
// One reading every 10 ms or so: z is the pressure (0 for no touch), sx/sy
// the screen point, ok false for readings off the panel (ignored). TT_DOWN:
// touching, *x/*y the current estimate (-1 while it's still landing).
// TT_UP: lifted, *x/*y where it settled (-1 if it never did).
TtEvent tt_feed(TouchTrack &t, int z, int sx, int sy, bool ok, int *x, int *y);

struct Keyboard {
    char text[64];
    int len;
    uint8_t page;  // 0 letters, 1 digits and punctuation, 2 more symbols
    bool shift, caps, secret, show;
    int preview;   // the key under the finger, -1 for none
    int last_key;  // the key the last touch typed, for logging
    TouchTrack touch;
    uint32_t shift_ms;
};

// Tunables, kept here so the simulator and the board use the same numbers.
struct KbTuning {
    int settle;     // readings dropped at the start of a touch (the finger is still landing)
    int lift;       // readings dropped at the end (the finger is coming off)
    int z_keep;     // keep readings with at least this % of the touch's strongest pressure
    int release;    // readings below Z_UP that end a touch
    int bias_y;     // px subtracted from y before choosing a key (finger lands low)
    int z_down;     // pressure that starts a touch (it lasts while over TOUCH_Z_UP)
};
extern KbTuning kb_tuning;

void kb_begin(Keyboard &k, const char *text, bool secret);
int kb_keys(const Keyboard &k, const KbKey **keys);  // the current page's keys, top bar included
void kb_free();  // drops the layout (1.9 KB) when the keyboard closes; kb_begin builds it again
// One touch reading, every 10 ms or so: z is the pressure (0 for no touch),
// sx/sy the screen point; ok is false for readings off the panel (ignored).
KbEvent kb_feed(Keyboard &k, int z, int sx, int sy, bool ok, uint32_t now_ms);
// The key a screen point picks (nearest centre below the top bar, the top-bar
// buttons by their boxes), or -1.
int kb_hit(const Keyboard &k, int x, int y);
