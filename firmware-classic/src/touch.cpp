#include "touch.h"
#include <Preferences.h>
#include <SPI.h>
#include <algorithm>

#ifndef TINYMAC_ROTATION
#define TINYMAC_ROTATION 1
#endif

static const int PIN_TOUCH_CLK = 25, PIN_TOUCH_MISO = 39, PIN_TOUCH_MOSI = 32, PIN_TOUCH_CS = 33;
static const int W = 320, H = 240;

// Default: Anthony's 5-point calibration of his 2USB board (2026-12-06, mean
// error 3.7 px, worst 4.7 px), for rotation 1. Rotation 3 flips both axes.
static TouchCal default_cal()
{
    TouchCal c = {-0.001441f, 0.099983f, -30.223f, 0.078753f, 0.000022f, -36.941f};
    if (TINYMAC_ROTATION == 3) c = {-c.a, -c.b, (W - 1) - c.c, -c.d, -c.e, (H - 1) - c.f};
    return c;
}
TouchCal touch_cal = default_cal();
int touch_edge = 10;

// The touch controller is bit-banged, which leaves the ESP32's second SPI
// host free for the microSD card (the System disk lives there, read by core 1
// while core 0 reads touch). At these pin speeds a full filtered reading
// takes about 1 ms.
void touch_begin()
{
    pinMode(PIN_TOUCH_CS, OUTPUT);
    digitalWrite(PIN_TOUCH_CS, HIGH);
    pinMode(PIN_TOUCH_CLK, OUTPUT);
    digitalWrite(PIN_TOUCH_CLK, LOW);
    pinMode(PIN_TOUCH_MOSI, OUTPUT);
    pinMode(PIN_TOUCH_MISO, INPUT);
}

// SPI mode 0, MSB first: data out on the falling edge, sampled on the rising.
static uint32_t xfer(uint32_t out, int bits)
{
    uint32_t in = 0;
    for (int i = bits - 1; i >= 0; i--) {
        digitalWrite(PIN_TOUCH_MOSI, (out >> i) & 1);
        delayMicroseconds(1);
        digitalWrite(PIN_TOUCH_CLK, HIGH);
        in = (in << 1) | digitalRead(PIN_TOUCH_MISO);
        delayMicroseconds(1);
        digitalWrite(PIN_TOUCH_CLK, LOW);
    }
    return in;
}

// Same command sequence as ../firmware/src/main.cpp.
static uint16_t channel(uint8_t command)
{
    xfer(command, 8);
    xfer(0, 16);  // discard the first conversion after a channel change
    xfer(command, 8);
    return xfer(0, 16) >> 3;
}

int touch_read(int *rx, int *ry)
{
    digitalWrite(PIN_TOUCH_CS, LOW);
    xfer(0xB0, 8);
    int32_t z1 = xfer(0xC0, 16) >> 3;
    int32_t z2 = xfer(0, 16) >> 3;
    int z = 4095 + z1 - z2;
    if (z > TOUCH_Z_UP) {
        int xs[8], ys[8];
        for (int i = 0; i < 8; i++) {
            xs[i] = channel(0xD0);
            ys[i] = channel(0x90);
        }
        std::sort(xs, xs + 8);
        std::sort(ys, ys + 8);
        *rx = (xs[2] + xs[3] + xs[4] + xs[5]) / 4;
        *ry = (ys[2] + ys[3] + ys[4] + ys[5]) / 4;
        if (*rx < 100 || *rx > 4000 || *ry < 100 || *ry > 4000) z = 0;  // floating reads
    } else {
        z = 0;
    }
    digitalWrite(PIN_TOUCH_CS, HIGH);
    return z;
}

bool touch_map(int rx, int ry, int *sx, int *sy)
{
    const TouchCal &c = touch_cal;
    float fx = c.a * rx + c.b * ry + c.c, fy = c.d * rx + c.e * ry + c.f;
    if (fx < -8 || fx > W - 1 + 8 || fy < -8 || fy > H - 1 + 8) return false;
    const int e = touch_edge;
    *sx = constrain(lroundf((fx - e) * (W - 1) / (W - 1 - 2 * e)), 0, W - 1);
    *sy = constrain(lroundf((fy - e) * (H - 1) / (H - 1 - 2 * e)), 0, H - 1);
    return true;
}

void touch_set_edge(int px)
{
    touch_edge = constrain(px, 0, 30);
    Preferences p;
    p.begin("touch", false);
    p.putInt("edge", touch_edge);
    p.end();
}

bool touch_load_cal()
{
    Preferences p;
    p.begin("touch", true);
    bool ok = p.getBytesLength("aff") == sizeof(TouchCal);
    if (ok) p.getBytes("aff", &touch_cal, sizeof(TouchCal));
    touch_edge = p.getInt("edge", touch_edge);
    p.end();
    return ok;
}

void touch_save_cal()
{
    Preferences p;
    p.begin("touch", false);
    p.putBytes("aff", &touch_cal, sizeof(TouchCal));
    p.end();
}

// Least squares for v = k0*x + k1*y + k2 over n points (3x3 normal equations).
static bool fit3(const float *x, const float *y, const float *v, int n, float *k)
{
    double sxx = 0, sxy = 0, sx = 0, syy = 0, sy = 0, svx = 0, svy = 0, sv = 0;
    for (int i = 0; i < n; i++) {
        sxx += x[i] * x[i], sxy += x[i] * y[i], sx += x[i], syy += y[i] * y[i], sy += y[i];
        svx += v[i] * x[i], svy += v[i] * y[i], sv += v[i];
    }
    double m[3][3] = {{sxx, sxy, sx}, {sxy, syy, sy}, {sx, sy, (double)n}}, r[3] = {svx, svy, sv};
    auto det = [](double a[3][3]) {
        return a[0][0] * (a[1][1] * a[2][2] - a[1][2] * a[2][1]) - a[0][1] * (a[1][0] * a[2][2] - a[1][2] * a[2][0]) +
               a[0][2] * (a[1][0] * a[2][1] - a[1][1] * a[2][0]);
    };
    double d = det(m);
    if (fabs(d) < 1e-6) return false;
    for (int c = 0; c < 3; c++) {  // Cramer's rule
        double t[3][3];
        memcpy(t, m, sizeof(t));
        for (int row = 0; row < 3; row++) t[row][c] = r[row];
        k[c] = det(t) / d;
    }
    return true;
}

static void cross(TFT_eSPI &tft, int x, int y, uint16_t col)
{
    tft.drawFastHLine(x - 12, y, 25, col);
    tft.drawFastVLine(x, y - 12, 25, col);
    tft.drawCircle(x, y, 5, col);
}

static bool wait_release(uint32_t deadline)
{
    int rx, ry, quiet = 0;
    while (quiet < 10) {
        quiet = touch_read(&rx, &ry) > TOUCH_Z_UP ? 0 : quiet + 1;
        if (deadline && millis() > deadline) return false;
        delay(10);
    }
    return true;
}

// One target: wait for a press, drop the first 5 and last 3 readings of it,
// and return the median of the rest. Needs at least 8 good readings.
static bool collect(int *mrx, int *mry, uint32_t deadline)
{
    int xs[200], ys[200], n = 0, rx, ry;
    for (;;) {
        if (!wait_release(deadline)) return false;
        while (touch_read(&rx, &ry) < TOUCH_Z_DOWN) {
            if (deadline && millis() > deadline) return false;
            delay(10);
        }
        n = 0;
        int skipped = 0;
        while (touch_read(&rx, &ry) > TOUCH_Z_UP) {
            if (skipped < 5) skipped++;
            else if (n < 200) xs[n] = rx, ys[n] = ry, n++;
            delay(10);
        }
        n -= 3;
        if (n >= 8) break;  // too short a press: try again
    }
    std::sort(xs, xs + n);
    std::sort(ys, ys + n);
    *mrx = xs[n / 2];
    *mry = ys[n / 2];
    return true;
}

float touch_calibrate(TFT_eSPI &tft, uint32_t timeout_ms)
{
    const int I = 20;
    const float tx[5] = {I, W - 1 - I, W - 1 - I, I, W / 2}, ty[5] = {I, I, H - 1 - I, H - 1 - I, H / 2};
    float rxs[5], rys[5];
    uint32_t deadline = timeout_ms ? millis() + timeout_ms : 0;
    Serial.println("[cal] start: 5 targets");
    for (int i = 0; i < 5; i++) {
        tft.fillScreen(TFT_WHITE);
        tft.setTextColor(TFT_BLACK, TFT_WHITE);
        tft.drawCentreString("Touch calibration", W / 2, 70, 4);
        char buf[48];
        snprintf(buf, sizeof(buf), "Press and hold the cross (%d of 5)", i + 1);
        tft.drawCentreString(buf, W / 2, 104, 2);
        tft.drawCentreString("Lift when it turns black", W / 2, 124, 2);
        if (i == 4) tft.fillRect(W / 2 - 110, 100, 220, 44, TFT_WHITE);  // keep the centre target clear
        if (i == 4) tft.drawCentreString("Last one: the centre", W / 2, 150, 2);
        cross(tft, tx[i], ty[i], TFT_BLACK);
        int rx, ry;
        if (!collect(&rx, &ry, deadline)) {
            Serial.println("[cal] timed out, keeping the old calibration");
            return -1;
        }
        tft.fillCircle(tx[i], ty[i], 7, TFT_BLACK);
        rxs[i] = rx, rys[i] = ry;
        Serial.printf("[cal] target %d at %d,%d: raw %d,%d\n", i + 1, (int)tx[i], (int)ty[i], rx, ry);
        delay(250);
    }
    float kx[3], ky[3];
    if (!fit3(rxs, rys, tx, 5, kx) || !fit3(rxs, rys, ty, 5, ky)) {
        Serial.println("[cal] the points don't fit (all in a line?), keeping the old calibration");
        return -1;
    }
    TouchCal old = touch_cal;
    touch_cal = {kx[0], kx[1], kx[2], ky[0], ky[1], ky[2]};
    float sum = 0, worst = 0;
    for (int i = 0; i < 5; i++) {
        float fx = kx[0] * rxs[i] + kx[1] * rys[i] + kx[2], fy = ky[0] * rxs[i] + ky[1] * rys[i] + ky[2];
        float e = hypotf(fx - tx[i], fy - ty[i]);
        sum += e;
        worst = std::max(worst, e);
        float ox = old.a * rxs[i] + old.b * rys[i] + old.c, oy = old.d * rxs[i] + old.e * rys[i] + old.f;
        Serial.printf("[cal] point %d target %d,%d fitted %.1f,%.1f error %.1f px (old calibration gave %.0f,%.0f)\n",
                      i + 1, (int)tx[i], (int)ty[i], fx, fy, e, ox, oy);
    }
    Serial.printf("[cal] fit: x = %.6f*rx + %.6f*ry + %.3f, y = %.6f*rx + %.6f*ry + %.3f\n", kx[0], kx[1], kx[2], ky[0],
                  ky[1], ky[2]);
    Serial.printf("[cal] mean error %.1f px, worst %.1f px\n", sum / 5, worst);
    Serial.printf("[cal] defaults: TouchCal{%.6ff, %.6ff, %.3ff, %.6ff, %.6ff, %.3ff}\n", kx[0], kx[1], kx[2], ky[0],
                  ky[1], ky[2]);
    touch_save_cal();
    Serial.println("[cal] saved to NVS (namespace touch, key aff)");
    return sum / 5;
}

// Proof that the bit-banged link works without a finger on the panel: the
// controller's own temperature diode (TEMP0) and its VBAT input answer with
// steady mid-range numbers only if every clock and bit is right.
void touch_diag()
{
    for (int i = 0; i < 3; i++) {
        digitalWrite(PIN_TOUCH_CS, LOW);
        int t0 = channel(0x84), vbat = channel(0xA4), x = channel(0xD0);
        digitalWrite(PIN_TOUCH_CS, HIGH);
        Serial.printf("[touch] diag: TEMP0 %d, VBAT %d, X (no touch) %d\n", t0, vbat, x);
        delay(50);
    }
}
