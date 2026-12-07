// Backlight: LEDC PWM on GPIO 21 at 10 kHz (no visible flicker), 12-bit so
// the dim end has steps, through a 2.2 gamma so equal steps look equal.
// Changes fade over 300 ms. Modes and maths are docs/protocol.md, Brightness:
//   host:  the host's level + offset, clamped to [min, 1]; half for "dim";
//          min for "off"/"locked"; back to the device's own setting 60 s
//          after the host goes quiet
//   auto:  the light sensor (the LDR on GPIO 34), still following off/locked
//   fixed: the brightness key
// With no host (and night_dim on), it's halved from 22:00 to 7:00.
#include <Arduino.h>
#include "classic.h"
#include "config.h"

static const int PIN_BL = 21, PIN_LDR = 34, CH = 7, BITS = 12;
static const int MAX_DUTY = (1 << BITS) - 1;

static float cur = 0, target = 0.6f;  // perceptual 0..1
static float host_level = -1;         // -1: no host has said anything
static char host_screen[8] = "on";
static uint32_t host_ms = 0;
static String mode = "host";
static float fixed_level = 0.6f, offset = 0, floor_level = 0.05f;
static bool night_dim = true;
static float ldr_avg = -1;

static float key(const char *k, float def)
{
    String v = config_get(k);
    return v.length() ? v.toFloat() : def;
}

void backlight_reload()
{
    mode = config_get("brightness_mode");
    if (mode != "auto" && mode != "fixed") mode = "host";
    fixed_level = key("brightness", 0.6f);
    offset = key("brightness_offset", 0);
    floor_level = key("brightness_min", 0.05f);
    night_dim = config_get("night_dim") != "off";
}

static void write_duty(float level)
{
    int duty = level <= 0 ? 0 : (int)lroundf(powf(level, 2.2f) * MAX_DUTY);
    ledcWrite(CH, duty < 1 && level > 0 ? 1 : duty);
}

void backlight_begin()
{
    ledcSetup(CH, 10000, BITS);
    ledcAttachPin(PIN_BL, CH);
    analogSetPinAttenuation(PIN_LDR, ADC_11db);
    backlight_reload();
    cur = target = mode == "fixed" ? fixed_level : fminf(fixed_level, 0.6f);  // no fade-in from black at boot
    write_duty(cur);
}

// Called with every host brightness message.
void backlight_host(float level, const char *screen)
{
    if (fabsf(level - host_level) > 0.01f || strcmp(screen ? screen : "on", host_screen))
        Serial.printf("[backlight] host level %.2f, screen %s\n", level, screen ? screen : "on");
    host_level = constrain(level, 0.0f, 1.0f);
    snprintf(host_screen, sizeof(host_screen), "%s", screen && *screen ? screen : "on");
    host_ms = millis();
}

// The LDR's reading falls as light gets brighter, and on this board it sees
// the backlight too: a sweep in a dark room (Dec 7) read 1596 at 0% duty,
// 1429 at 20%, 1203 at 40%, 969 at 60%, 791 at 80% and 651 at 100%, about
// 9.5 counts per percent. Without a correction, auto mode would chase its
// own light, so that share is added back before mapping 1600 (dark room) ..
// 300 (bright room) to 0..1. The bright end still needs checking in daylight.
static float ambient()
{
    int raw = analogRead(PIN_LDR);
    float duty_pct = powf(cur, 2.2f) * 100;
    float room = raw + 9.5f * duty_pct;
    ldr_avg = ldr_avg < 0 ? room : ldr_avg * 0.95f + room * 0.05f;
    const float dark = 1600, bright = 300;
    return constrain((dark - ldr_avg) / (dark - bright), 0.0f, 1.0f);
}

static bool host_active() { return host_level >= 0 && millis() - host_ms < 60000; }

// Core 0, every loop: work out the target, then step toward it.
void backlight_poll(int local_hour)
{
    static uint32_t last = 0;
    uint32_t now = millis();
    if (now - last < 15) return;
    float dt = (now - last) / 300.0f;  // full range in 300 ms
    last = now;

    bool asleep = host_active() && (!strcmp(host_screen, "off") || !strcmp(host_screen, "locked"));
    float t;
    if (mode == "fixed") {
        t = fixed_level;
    } else if (asleep) {
        t = floor_level;
    } else if (mode == "host" && host_active()) {
        t = constrain(host_level + offset, floor_level, 1.0f);
        if (!strcmp(host_screen, "dim")) t /= 2;
    } else if (mode == "auto") {
        t = constrain(0.15f + 0.85f * ambient() + offset, floor_level, 1.0f);
    } else {
        t = fixed_level;  // host mode with no host: the device's own setting
    }
    if (night_dim && !host_active() && mode != "fixed" && local_hour >= 0 && (local_hour >= 22 || local_hour < 7))
        t = fmaxf(t / 2, floor_level);
    target = t;
    if (fabsf(target - cur) <= dt) cur = target;
    else cur += target > cur ? dt : -dt;
    write_duty(cur);
}

// Measures the LDR at a few duty cycles (the backlight's light reaches the
// sensor through the bezel); serial {"type":"_blsweep"}. Blocks ~4 s.
void backlight_sweep()
{
    const int pct[] = {0, 5, 10, 20, 40, 60, 80, 100};
    Serial.println("[backlight] sweep: duty % -> LDR ADC (avg of 32)");
    for (int p : pct) {
        ledcWrite(CH, p * MAX_DUTY / 100);
        delay(400);
        long sum = 0;
        for (int i = 0; i < 32; i++) sum += analogRead(PIN_LDR), delay(2);
        Serial.printf("[backlight] duty %3d%% -> LDR %ld\n", p, sum / 32);
    }
    write_duty(cur);
}

float backlight_level() { return cur; }
