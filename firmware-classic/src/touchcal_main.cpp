// Touch calibration tool (env touchcal): boots straight into the 5-point
// calibration, then a test screen where a dot follows the finger. The fit is
// saved to NVS, where the classic firmware picks it up.
// Press BOOT on the test screen to calibrate again.
#include <Arduino.h>
#include <TFT_eSPI.h>
#include "touch.h"

static TFT_eSPI tft;
static const int W = 320, H = 240;
// Reference crosses on the test screen, to judge the error by eye.
static const int REF[][2] = {{40, 40}, {160, 40}, {280, 40}, {40, 120}, {160, 120}, {280, 120}, {40, 200}, {160, 200}, {280, 200}};

static void test_screen(float err)
{
    tft.fillScreen(TFT_WHITE);
    tft.setTextColor(TFT_BLACK, TFT_WHITE);
    char buf[64];
    snprintf(buf, sizeof(buf), "Calibrated: average error %.1f px", err);
    tft.drawCentreString(buf, W / 2, 4, 2);
    tft.drawCentreString("Touch the crosses. BOOT button = redo", W / 2, 222, 2);
    // The edge buffer: touches on this line already reach the screen edge.
    tft.drawRect(touch_edge, touch_edge, W - 2 * touch_edge, H - 2 * touch_edge, TFT_BLACK);
    for (auto &r : REF) {
        tft.drawFastHLine(r[0] - 6, r[1], 13, TFT_BLACK);
        tft.drawFastVLine(r[0], r[1] - 6, 13, TFT_BLACK);
    }
}

static float run_cal()
{
    float e;
    while ((e = touch_calibrate(tft, 0)) < 0) {
    }
    test_screen(e);
    return e;
}

void setup()
{
    Serial.begin(115200);
    pinMode(0, INPUT_PULLUP);
    for (int p : {4, 16, 17}) pinMode(p, OUTPUT), digitalWrite(p, HIGH);
    tft.init();
    tft.invertDisplay(TINYMAC_INVERT);
    tft.setRotation(TINYMAC_ROTATION);
    pinMode(21, OUTPUT);
    digitalWrite(21, HIGH);
    touch_begin();
    Serial.printf("\n[touchcal] saved calibration: %s\n", touch_load_cal() ? "yes" : "no (defaults)");
    run_cal();
}

void loop()
{
    static int dot_x = -1, dot_y = -1;
    static uint32_t last_log = 0;
    if (digitalRead(0) == LOW) {
        run_cal();
        dot_x = -1;
    }
    int rx, ry, sx, sy;
    int z = touch_read(&rx, &ry);
    if (z > TOUCH_Z_DOWN) {
        if (!touch_map(rx, ry, &sx, &sy)) return;
        if (dot_x >= 0) tft.fillCircle(dot_x, dot_y, 4, TFT_WHITE);
        tft.fillCircle(sx, sy, 4, TFT_BLACK);
        tft.drawRect(touch_edge, touch_edge, W - 2 * touch_edge, H - 2 * touch_edge, TFT_BLACK);
        for (auto &r : REF) {  // redraw crosses the dot may have wiped
            tft.drawFastHLine(r[0] - 6, r[1], 13, TFT_BLACK);
            tft.drawFastVLine(r[0], r[1] - 6, 13, TFT_BLACK);
        }
        dot_x = sx, dot_y = sy;
        char buf[48];
        snprintf(buf, sizeof(buf), "  x %3d  y %3d   raw %4d,%4d  z %4d  ", sx, sy, rx, ry, z);
        tft.drawCentreString(buf, W / 2, 24, 2);
        if (millis() - last_log > 100) {
            last_log = millis();
            Serial.printf("[test] raw %d,%d z %d -> %d,%d\n", rx, ry, z, sx, sy);
        }
    }
    delay(15);
}
