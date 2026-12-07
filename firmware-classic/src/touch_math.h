// The touch maths with no Arduino in it, so tools/touchsim/ maps simulated
// readings exactly the way the board does.
#pragma once
#include <math.h>

// screen x = a*rx + b*ry + c, screen y = d*rx + e*ry + f (rx, ry: raw 12-bit)
struct TouchCal {
    float a, b, c, d, e, f;
};

// Pressure hysteresis: a touch starts above Z_DOWN and lasts until Z_UP.
static const int TOUCH_Z_DOWN = 400, TOUCH_Z_UP = 250;
static const int TOUCH_W = 320, TOUCH_H = 240;

// Anthony's 5-point calibration of his 2USB board (2026-12-06, mean error
// 3.7 px, worst 4.7 px), for rotation 1. Rotation 3 flips both axes.
inline TouchCal touch_default_cal(int rotation)
{
    TouchCal c = {-0.001441f, 0.099983f, -30.223f, 0.078753f, 0.000022f, -36.941f};
    if (rotation == 3) c = {-c.a, -c.b, (TOUCH_W - 1) - c.c, -c.d, -c.e, (TOUCH_H - 1) - c.f};
    return c;
}

// Raw reading to screen pixels through the fit and the edge buffer (the touch
// area inset by `edge` px is stretched to the whole screen). False for
// readings well off the panel (noise).
inline bool touch_apply(const TouchCal &c, int edge, int rx, int ry, int *sx, int *sy)
{
    float fx = c.a * rx + c.b * ry + c.c, fy = c.d * rx + c.e * ry + c.f;
    if (fx < -8 || fx > TOUCH_W - 1 + 8 || fy < -8 || fy > TOUCH_H - 1 + 8) return false;
    long x = lroundf((fx - edge) * (TOUCH_W - 1) / (TOUCH_W - 1 - 2 * edge));
    long y = lroundf((fy - edge) * (TOUCH_H - 1) / (TOUCH_H - 1 - 2 * edge));
    *sx = x < 0 ? 0 : x > TOUCH_W - 1 ? TOUCH_W - 1 : (int)x;
    *sy = y < 0 ? 0 : y > TOUCH_H - 1 ? TOUCH_H - 1 : (int)y;
    return true;
}
