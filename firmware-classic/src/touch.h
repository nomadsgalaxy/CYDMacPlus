// XPT2046 touch for the CYD: filtered reads, a 5-point affine calibration
// and its NVS storage. Shared by the emulator firmware and the touchcal tool.
#pragma once
#include <Arduino.h>
#include <TFT_eSPI.h>

// screen x = a*rx + b*ry + c, screen y = d*rx + e*ry + f (rx, ry: raw 12-bit)
struct TouchCal {
    float a, b, c, d, e, f;
};

// Pressure hysteresis: a touch starts above Z_DOWN and lasts until Z_UP.
static const int TOUCH_Z_DOWN = 400, TOUCH_Z_UP = 250;

extern TouchCal touch_cal;
// Edge buffer: the touch area inset by this many px on each side is stretched
// to the whole screen, so a finger a little in from the bezel reaches the
// menu bar and the edges. Points in the border clamp to the edge.
extern int touch_edge;

void touch_begin();
// One filtered reading: 8 conversions per axis, mean of the middle 4.
// Returns the pressure (0 when there's clearly no touch).
int touch_read(int *rx, int *ry);
// Raw reading to screen pixels through the fit and the edge buffer. False for
// readings that land well outside the panel (noise), which callers ignore.
bool touch_map(int rx, int ry, int *sx, int *sy);
void touch_set_edge(int px);
bool touch_load_cal();  // false: no saved fit, defaults in use
void touch_save_cal();
// Full-screen 5-point calibration on `tft`. Returns the mean error in px,
// or a negative value if it timed out (timeout_ms = 0: wait forever).
float touch_calibrate(TFT_eSPI &tft, uint32_t timeout_ms);
void touch_diag();  // prints the controller's temperature and VBAT readings
