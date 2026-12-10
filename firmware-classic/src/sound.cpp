// Sound: the Mac Plus plays one byte of its sound buffer per scanline, 370 a
// frame at 60 frames a second (umac.h). Once a guest frame, core 1 copies that
// frame's 370 samples into a shared frame for a small task on core 0,
// which scales them by the Mac's volume (VIA PA[2:0]) and the `volume` setting
// and writes them to the ESP32's built-in DAC through I2S DMA, on GPIO 26,
// which drives the board's speaker amp.
//
// The guest runs at about 90% of a real Mac Plus in Now Playing (much less
// while it pages), so frames come slower than the DAC plays them: with no new
// frame the task plays the last one again, for up to 10 frames, then the
// middle level. A Mac beep refills the buffer every frame with the same tone,
// so a repeat sounds like the tone held a little longer.
//
// When the Mac is quiet (sound off, volume 0, or a flat buffer) for half a
// second, the task ramps the DAC down to 0 V and stops I2S, so an idle Tiny Mac
// sends nothing to the amp at all. It ramps back up over 50 ms before the next
// sound, which keeps the clicks out.
//
// RAM: about 3.5 KB with the I2S driver's own (measured at boot, in the log).
// On the Bluetooth build that comes out of the Mac's page cache.
#include <Arduino.h>
#include <driver/i2s.h>
#include "classic.h"
#include "config.h"
#include "card.h"
extern "C" {
#include "umac.h"
}

static const i2s_port_t PORT = I2S_NUM_0;  // only I2S0 drives the built-in DAC
static const int RATE = UMAC_SND_SAMPLES * 60;  // the guest's vsync is exactly 60 Hz (main.cpp)
static const int IDLE_FRAMES = 30;              // quiet this long, and the DAC is switched off
static const int RAMP_FRAMES = 3;
static const int SWING = 5;  // of 256: the most of the DAC's range the Mac's sound gets (2%), at volume 1 (see player())
static const int CHUNK = UMAC_SND_SAMPLES / 5;  // samples converted at a time, to keep the stack small

struct Frame {
    uint8_t vol;  // the Mac's 0-7
    uint8_t s[UMAC_SND_SAMPLES];
};
static Frame *shared;        // core 1 writes it, the player copies it out
static volatile bool fresh;  // shared holds a frame the player hasn't taken
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static volatile int master = 256;  // the volume setting, 0-256
static volatile uint32_t played, repeated, dropped, vsync_us;
static volatile uint8_t span;
static volatile bool testing;  // sound_test() has the DAC  // the last loud frame's peak to peak, for the log

static bool silent(const Frame &f)
{
    if (!f.vol) return true;
    for (int i = 1; i < UMAC_SND_SAMPLES; i++)
        if (f.s[i] != f.s[0]) return false;
    return true;
}

// One frame to the DAC. sample(i) gives each DAC level (0-255). Blocks until
// the DMA takes it, which is what paces the player.
template <typename F> static void out(F sample)
{
    uint32_t buf[CHUNK];
    for (int i = 0; i < UMAC_SND_SAMPLES; i += CHUNK) {
        // The same sample in both halves of the stereo frame: with a mono stream every other DAC update
        // held a stale value, which put a copy of the sound around 11 kHz (a whine as loud as the sound).
        // The DAC takes the high byte of each half; only DAC 2 is on.
        for (int k = 0; k < CHUNK; k++) buf[k] = (uint32_t)sample(i + k) * 0x01000100u;
        size_t w;
        i2s_write(PORT, buf, sizeof buf, &w, portMAX_DELAY);
    }
}

// From one DAC level to another over RAMP_FRAMES. Going to 0 it then plays
// two more frames of 0, so every DMA buffer holds 0 V before I2S stops.
static void ramp(int from, int to)
{
    const int len = RAMP_FRAMES * UMAC_SND_SAMPLES;
    for (int k = 0; k < RAMP_FRAMES + (to ? 0 : 2); k++)
        out([&](int i) {
            int t = k * UMAC_SND_SAMPLES + i;
            return t < len ? from + (to - from) * t / len : to;
        });
}

static void copy(Frame &f)
{
    portENTER_CRITICAL(&lock);
    f = *shared;
    fresh = false;
    portEXIT_CRITICAL(&lock);
}

static bool take(Frame &f) { return fresh && (copy(f), true); }

static void player(void *)
{
    Frame f;
    for (;;) {
        // Idle: I2S is stopped and the DAC sits at 0 V until the Mac makes a sound.
        if (testing || !take(f) || silent(f)) {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        i2s_start(PORT);
        // SWING: the speaker amp clips from about a third of the DAC's range, and the Mac's beeps use
        // most of it, which came out as a square-wave buzz. Anthony wanted it far quieter: volume 1
        // (the default) is 2% of the range, about +-2.5 DAC steps, rounded. The DAC has no finer step to
        // dither into, and the Mac's beeps are square waves, which a few steps carry fine.
        auto level = [&](int g, uint8_t s) { return 128 + ((((int)s - 128) * g * SWING + 32768) >> 16); };
        int g = f.vol * master / 7;  // 0-256
        ramp(0, level(g, f.s[0]));
        int quiet = 0, missed = 0, last = 128;
        for (;;) {
            g = f.vol * master / 7;
            out([&](int i) { return level(g, f.s[i]); });
            last = level(g, f.s[UMAC_SND_SAMPLES - 1]);
            played++;
            if (!silent(f)) {
                uint8_t lo = 255, hi = 0;
                for (uint8_t v : f.s) lo = std::min(lo, v), hi = std::max(hi, v);
                span = (hi - lo) * g * SWING >> 16;
                quiet = 0;
            } else quiet++;
            if (take(f)) missed = 0;
            else if (++missed <= 10) repeated++;     // a slow guest frame: hold the tone
            else if (f.vol = 0, missed > 60) break;  // then the middle; a second of nothing: stopped or paused
            if (quiet >= IDLE_FRAMES) break;
        }
        ramp(last, 0);
        i2s_stop(PORT);
    }
}

// USB test hook (_tone): plays a test signal through the same I2S and DAC
// path as the Mac, with the Mac paused, to tell the board's speaker path from
// the Mac's own (simple, buzzy) beeps. "sine": 440 Hz for 2 s. "sweep": a sine
// from 200 Hz to 4 kHz over 6 s. "clip": raw 8-bit unsigned samples at 22,200
// Hz from a file on the card. level (0-1) scales it, and so does the `volume` setting. Not under
// SWING: level 1 is the DAC's whole range, for testing the speaker itself.
void sound_test(const char *what, const char *path, float level)
{
    if (!shared) return;
    classic_pause(true);
    testing = true;
    delay(1200);  // the player hears nothing for a second, ramps down and stops I2S
    float a = 127 * constrain(level, 0.0f, 1.0f) * master / 256;  // level 1: the DAC's whole range
    auto lvl = [&](float x) { return 128 + (int)lroundf(x * a); };  // x in -1..1
    i2s_start(PORT);
    ramp(0, 128);
    float ph = 0;
    if (!strcmp(what, "sine") || !strcmp(what, "sweep")) {
        bool sweep = what[1] == 'w';
        int frames = sweep ? 6 * 60 : 2 * 60;
        for (int k = 0; k < frames; k++)
            out([&](int i) {
                float t = (k * UMAC_SND_SAMPLES + i) / (float)RATE;
                float f = sweep ? 200.0f * powf(20.0f, t / 6.0f) : 440.0f;
                ph += 2 * PI * f / RATE;
                if (ph > 2 * PI) ph -= 2 * PI;
                return lvl(sinf(ph));
            });
    } else if (!strcmp(what, "clip") && card) {
        card_disk_suspend();
        File f = card->open(path);
        uint8_t *b = (uint8_t *)malloc(UMAC_SND_SAMPLES);
        int n;
        while (b && f && (n = f.read(b, UMAC_SND_SAMPLES)) > 0) {
            if (n < UMAC_SND_SAMPLES) memset(b + n, 128, UMAC_SND_SAMPLES - n);
            out([&](int i) { return lvl((b[i] - 128) / 128.0f); });
        }
        free(b);
        f.close();
        card_disk_resume();
    }
    ramp(128, 0);
    i2s_stop(PORT);
    Serial.printf("[sound] test %s done\n", what);
    testing = false;
    classic_pause(false);
}

void sound_reload()
{
    String v = config_get("volume");
    float x = v.length() ? v.toFloat() : 1.0f;  // SWING is the ceiling, so the default is all of it
    master = (int)(constrain(x, 0.0f, 1.0f) * 256 + 0.5f);
}

// Sound off: GPIO 26 held at 0 V. Left floating, the amp picked up a hum (about 600 Hz on a mic)
// from the moment the Mac started.
static void speaker_quiet()
{
    pinMode(26, OUTPUT);
    digitalWrite(26, LOW);
}

void sound_begin(size_t keep_free)
{
    if (config_get("sound") == "off") {
        Serial.println("[sound] off (sound=off)");
        return speaker_quiet();
    }
    size_t heap0 = heap_caps_get_free_size(MALLOC_CAP_8BIT);
    if (heap0 < keep_free + 4096) {
        Serial.printf("[sound] off: only %u bytes of heap free, and the board needs %u\n", (unsigned)heap0, (unsigned)keep_free);
        return speaker_quiet();
    }
    i2s_config_t c = {};
    c.mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_TX | I2S_MODE_DAC_BUILT_IN);
    c.sample_rate = RATE;
    c.bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT;
    c.channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT;
    c.communication_format = I2S_COMM_FORMAT_STAND_MSB;
    c.dma_buf_count = 3;
    c.dma_buf_len = 128;           // 17 ms in all: the player refills a buffer every 5.8 ms
    c.tx_desc_auto_clear = false;  // an underrun repeats old samples rather than dropping to 0 V
    esp_err_t e = i2s_driver_install(PORT, &c, 0, nullptr);
    // DAC 2 only, GPIO 26. Not i2s_set_pin(nullptr): that turns on DAC 1 too,
    // and GPIO 25 is the touch controller's clock.
    if (e == ESP_OK) e = i2s_set_dac_mode(I2S_DAC_CHANNEL_LEFT_EN);
    if (e != ESP_OK) {
        Serial.printf("[sound] I2S DAC didn't start: %s\n", esp_err_to_name(e));
        return;
    }
    i2s_zero_dma_buffer(PORT);
    i2s_stop(PORT);
    sound_reload();
    xTaskCreatePinnedToCore(player, "sound", 1920, nullptr, 3, nullptr, 0);  // measured: 1370 used with a 148-byte chunk, now 296
    shared = (Frame *)malloc(sizeof(Frame));
    Serial.printf("[sound] on, %d Hz to the DAC on GPIO 26, volume %d/256; took %u bytes of heap\n", RATE, master,
                  (unsigned)(heap0 - heap_caps_get_free_size(MALLOC_CAP_8BIT)));
}

// Core 1, at each guest vsync. A quiet Mac sends nothing, after a short tail
// so the player can tell it went quiet.
static void give_frame()
{
    static int quiet = IDLE_FRAMES;
    int v = master ? umac_snd_volume() : 0;
    if (v <= 0 && quiet >= IDLE_FRAMES) return;  // quiet, and the player already knows
    const uint8_t *p = v > 0 ? RAM_PTR(umac_get_snd_offset()) : nullptr;  // 740 bytes, inside one 1 KB page
    portENTER_CRITICAL(&lock);
    bool was = fresh;
    shared->vol = p ? v : 0;
    if (p)
        for (int i = 0; i < UMAC_SND_SAMPLES; i++) shared->s[i] = p[i * 2];
    quiet = silent(*shared) ? quiet + 1 : 0;
    bool send = quiet <= IDLE_FRAMES;
    if (send) fresh = true;
    portEXIT_CRITICAL(&lock);
    if (send && was) dropped++;
}

void sound_vsync()
{
    if (!shared) return;
    uint32_t t0 = micros();
    give_frame();
    vsync_us += micros() - t0;
}

void sound_stats(uint32_t dt_ms)
{
    static uint32_t lp, lr, ld, lu;
    if (!shared) return;
    Serial.printf("[sound] per second: %u frames played (%u repeats), %u dropped, %u us of core 1; last peak to peak %u; "
                  "volume %d, mac volume %d\n",
                  (unsigned)((played - lp) * 1000 / dt_ms), (unsigned)((repeated - lr) * 1000 / dt_ms),
                  (unsigned)((dropped - ld) * 1000 / dt_ms), (unsigned)((vsync_us - lu) * 1000 / dt_ms), span, master,
                  umac_snd_volume());
    lp = played, lr = repeated, ld = dropped, lu = vsync_us;
}
