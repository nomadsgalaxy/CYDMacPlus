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
// On the way, the player softens the Mac's square-wave beeps for this little
// speaker, which is loudest right where their harmonics are (1.25-2.5 kHz): a
// low-pass at 2.2 kHz takes the edges off, and each sound fades in and out
// over 8 ms. See Soften.
//
// Two of the ROM's square-wave beeps are replaced by original sounds made for
// this speaker (sounds/, with their generator): Lantern at power-on, and Nib
// for SysBeep, the alert. The beep's frames are dropped and the player plays
// the sound in their place.
//
// Sound sits on a low center (a few DAC steps, just above the loudest swing
// volume_max and the volume setting allow), not the middle of the range: the
// amp passes the DAC's DC level, and centering on 1.65 V thumped at every sound
// and, with a bigger speaker on a laptop's USB port, reset the board at power-on
// (v0.1.28 and older). The DAC ramps up to the center once and holds it between
// sounds. Levels become DAC steps through a noise shaper at 44.4 kHz,
// which keeps the rounding noise out of 1-2 kHz, the band this speaker plays.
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
static const int IDLE_FRAMES = 30;              // quiet this long, and the player goes idle
static const int RAMP_FRAMES = 18;  // 300 ms
// The most the speaker ever gets: 7% of the DAC's range, peak to peak. Anthony's loudest acceptable level
// (5-7%). Measured with the medium speaker, the amp starts to compress at about 15%, and at 100% on a
// laptop's USB port the board dropped off USB.
#ifdef TINYMAC_SOUND_TEST
static const float MAX_SHARE = 1.0f;  // stress-test builds only: volume_max goes to 1
#else
static const float MAX_SHARE = 0.07f;
#endif
static const float KNEE = 0.85f;  // the soft limiter starts this far towards the DAC's end
// The DAC level sound is centered on: just above the loudest swing volume_max allows, not the middle of
// the range. The amp passes the DAC's DC shift: going from 0 V to the middle (1.65 V) reset the board on
// a laptop's USB port even over 300 ms, and thumped at every sound before that. At 7% it's 11 steps
// (0.14 V). center_want follows volume_max; center is where the DAC is (the player moves it, slowly).
static volatile int center_want = 4;
static int center;
static volatile float swing = 2.56f;  // of 256: the most of the DAC's range the sound gets, peak to peak (volume_max, 1% by default)
static const int CHUNK = UMAC_SND_SAMPLES / 5;  // samples converted at a time, to keep the stack small

struct Frame {
    uint8_t vol;  // the Mac's 0-7
    uint8_t s[UMAC_SND_SAMPLES];
};
static Frame *shared;        // core 1 writes it, the player copies it out
static volatile bool fresh;  // shared holds a frame the player hasn't taken
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static volatile int master = 256;  // the volume setting, 0-256
static volatile uint32_t played, repeated, dropped, vsync_us, clips;
static volatile uint8_t span;
struct Clip {
    const uint8_t *start, *end;  // 22,254 Hz unsigned 8-bit, as sounds/generate_sounds.py makes them
};
extern const uint8_t lantern_start[] asm("_binary_sounds_lantern_raw_start");
extern const uint8_t lantern_end[] asm("_binary_sounds_lantern_raw_end");
extern const uint8_t nib_start[] asm("_binary_sounds_nib_raw_start");
extern const uint8_t nib_end[] asm("_binary_sounds_nib_raw_end");
static const Clip LANTERN = {lantern_start, lantern_end}, NIB = {nib_start, nib_end};

// Core 1 only: the clip that replaces the Mac's next sound, and how many guest frames it waits for it.
static const Clip *swap = &LANTERN;
static int swap_frames = 600;  // the ROM's boot beep comes in the Mac's first second; 10 s is plenty
static bool swapping;          // the Mac's sound being replaced is playing
static volatile const Clip *clip;  // for the player: play this
static volatile bool testing;  // sound_test() has the DAC  // the last loud frame's peak to peak, for the log

// A biquad, transposed direct form II, in float (the ESP32 has an FPU).
struct Biquad {
    float b0, b1, b2, a1, a2, z1, z2;
    float run(float x)
    {
        float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
};

// One Mac sample (0-255) to one DAC level, at gain g (0-256, under swing). The Mac's beeps are square
// waves around 600 Hz, and the speaker is loudest at 1.25-2.5 kHz, where their 3rd, 5th and 7th
// harmonics land: v0.1.25 sounded like nails on a chalkboard. A 4th-order Butterworth low-pass at
// 2.2 kHz (scipy's butter(4, 2200, fs=22200)) keeps the 3rd, which is most of what this speaker can
// play, and takes the 5th and up down 10-17 dB, so the beep comes out round at the same loudness.
// on: the frame has sound. The envelope follows it over 8 ms, so a sound starts and stops without
// a click. The result is rounded, not noise-shaped: at 1-2% of the DAC a beep is 1-3 steps either side, and
// shaped noise came out 10-17 dB under the beep, a hiss you'd hear (an inline resistor is the real
// fix for that: docs/hardware.md).
struct Soften {
    // 2nd-order Butterworth high-pass at 400 Hz (butter(2, 400, 'high', fs=22200)): the speaker plays
    // almost nothing under 500 Hz, and low content at a few DAC steps came out as ticking instead.
    Biquad hp = {0.923063942f, -1.84612788f, 0.923063942f, -1.84019994f, 0.852055827f, 0, 0};
    Biquad lp[2] = {{0.00467789958f, 0.00935579917f, 0.00467789958f, -1.05579607f, 0.299711348f, 0, 0},
                    {1, 2, 1, -1.32822881f, 0.635082862f, 0, 0}};
    float env = 0;
    float operator()(int g, uint8_t s, bool on)
    {
        const float step = 1.0f / (RATE * 8 / 1000);
        env = on ? std::min(env + step, 1.0f) : std::max(env - step, 0.0f);
        float y = lp[1].run(lp[0].run(hp.run(((int)s - 128) * g * (swing / 65536.0f)))) * env;
        // Only what goes past the ceiling (the low-pass overshoots a square wave) bends, smoothly, toward
        // the end of the DAC's room either side of center, so it never clips flat or wraps.
        float m = fabsf(y), room = std::min(center, 255 - center) - 0.5f, knee = std::min(swing * 0.5f, KNEE * room);
        if (m > knee) y = copysignf(knee + (room - knee) * tanhf((m - knee) / (room - knee)), y);
        return center + y;  // out() rounds it; center +- room stays inside 0-255
    }
};

static bool silent(const Frame &f)
{
    if (!f.vol) return true;
    for (int i = 1; i < UMAC_SND_SAMPLES; i++)
        if (f.s[i] != f.s[0]) return false;
    return true;
}

// How a level (a float, in DAC steps) becomes one of the DAC's 256 steps. At 7% a sound only spans
// about +-10 steps, so the rounding error is a big share of it. Plain rounding turns it into
// harmonics; TPDF dither turns it into steady hiss; noise shaping pushes that hiss out of 1-2 kHz,
// where this speaker plays, into the bands it can't (under 800 Hz, over 3 kHz). The shaper's noise
// transfer function is 1 - 2cos(w0) z^-1 + z^-2: a notch at 1.5 kHz, about -17 to -20 dB from 1 to
// 2 kHz, and +12 dB at the top, at most +-2 steps more swing.
enum { Q_ROUND, Q_TPDF, Q_SHAPE, Q_SHAPE_TPDF };
static int q_mode = Q_SHAPE, os = 1;  // os: DAC updates per sample (2: 44.4 kHz, linearly interpolated; set_output)
// Between sounds: 0 hold the center with I2S running, 1 ramp to 0 V and stop I2S, 2 stop I2S at the
// center, 3 (the default) hold, then park like 1 after PARK_AFTER_MS of quiet. Holding, the board's own
// noise leaks into the speaker as a few quiet clicks a second; parked at 0 V with I2S stopped there were
// almost none (0.3/s against 3.8/s inside the case at 1%, none at 1 m). But the ramp back up before a
// sound is a soft tick (about 25 dB under the sound), so it only parks after a long quiet, and the
// first sound after one pays for it. 2 clicked as I2S restarted. (Measured 2026-12-12, audio-bench.)
static int park_idle = 3;
struct Quant {
    float e1, e2, a, prev;
    uint32_t rng = 22222;
    float rnd() { rng = rng * 1664525u + 1013904223u; return (rng >> 8) * (1.0f / 16777216.0f); }
    int operator()(float x)
    {
        float u = x;
        if (q_mode >= Q_SHAPE) u += e2 - a * e1;  // y = x + e(n) - a e(n-1) + e(n-2)
        float d = (q_mode == Q_TPDF || q_mode == Q_SHAPE_TPDF) ? rnd() + rnd() - 1.0f : 0;
        int y = constrain((int)floorf(u + d + 0.5f), 0, 255);
        float e = constrain(y - u, -1.5f, 1.5f);  // the DAC's ends: don't let a clamped error ring
        e2 = e1, e1 = e;
        return y;
    }
};
static Quant quant;

// One frame to the DAC. sample(i) gives each level (DAC steps, 0-255, may be fractional). Blocks until
// the DMA takes it, which is what paces the player. Only one task writes at a time (the player, or a
// test with the player idle), so the buffer is static rather than on either stack.
// shaped: false for ramps and the idle level, which are whole steps already: run through the shaper, a
// slowly changing level came out as 300 ms of hiss before every sound.
template <typename F> static void out(F sample, bool shaped = true)
{
    static uint32_t buf[CHUNK * 2];
    for (int i = 0; i < UMAC_SND_SAMPLES; i += CHUNK) {
        int n = 0;
        for (int k = 0; k < CHUNK; k++) {
            float x = sample(i + k);
            if (!shaped) {
                // Quarter steps for ramps: a fixed 4-update pattern between two neighbouring steps (k of
                // them one higher) puts the in-between levels at 11.1 kHz and up at 44.4 kHz, where this
                // speaker barely plays, so each tick of a ramp is a quarter of a whole step's.
                static uint8_t phase;
                int lo = (int)floorf(x), k = (int)lroundf((x - lo) * 4);
                for (int r = 0; r < os; r++) {
                    int y = constrain(lo + (k > (phase++ & 3) ? 1 : 0), 0, 255);
                    buf[n++] = (uint32_t)y * 0x01000100u;
                }
                quant.e1 = quant.e2 = 0, quant.prev = x;  // the next sound's shaping starts clean
                continue;
            }
            // The same sample in both halves of the stereo frame: with a mono stream every other DAC update
            // held a stale value, which put a copy of the sound around 11 kHz (a whine as loud as the sound).
            // The DAC takes the high byte of each half; only DAC 2 is on.
            if (os == 2) buf[n++] = (uint32_t)quant(0.5f * (quant.prev + x)) * 0x01000100u;
            buf[n++] = (uint32_t)quant(x) * 0x01000100u;
            quant.prev = x;
        }
        size_t w;
        i2s_write(PORT, buf, n * sizeof buf[0], &w, portMAX_DELAY);
    }
}

// Applies q_mode and os: the shaper's notch frequency depends on the DAC's rate.
static void set_output(int mode, int factor)
{
    q_mode = constrain(mode, 0, 3);
    if (factor != os) {
        os = factor == 2 ? 2 : 1;
        i2s_set_sample_rates(PORT, RATE * os);
    }
    quant.a = 2 * cosf(2 * PI * 1500 / (RATE * os));
}

// From one DAC level to another over RAMP_FRAMES, along a raised cosine. Going to 0 it then plays
// two more frames of 0, so every DMA buffer holds 0 V before I2S stops.
static void ramp(int from, int to, int frames = RAMP_FRAMES)
{
    const int len = frames * UMAC_SND_SAMPLES;
    for (int k = 0; k < frames + (to ? 0 : 2); k++)
        out([&](int i) {
            int t = k * UMAC_SND_SAMPLES + i;
            return t < len ? from + (to - from) * 0.5f * (1 - cosf(PI * t / len)) : (float)to;
        }, false);
}

static void copy(Frame &f)
{
    portENTER_CRITICAL(&lock);
    f = *shared;
    fresh = false;
    portEXIT_CRITICAL(&lock);
}

static bool take(Frame &f) { return fresh && (copy(f), true); }

// The DAC rises from 0 V to its center slowly, before the Mac powers on and after a park, and holds it
// between sounds (park_idle). When volume_max or the volume changes, the next sound moves the center
// just as slowly first. Ramps go in quarter steps (out()). want: at least this.
static bool awake;
static void wake(int want = 0)
{
    if (!awake) i2s_start(PORT), awake = true;
    want = std::min(128, std::max(want, (int)center_want));
    if (center != want) ramp(center, want), center = want;
}

// Fills every DMA buffer with the center, so that's what I2S repeats once nothing is written. Two
// frames: one (370 samples) is less than the DMA ring (384), and the last 14 samples of whatever played
// before kept looping, a buzz after every test tone.
static void settle()
{
    for (int k = 0; k < 2; k++) out([](int) { return (float)center; }, false);  // also clears the shaper: no idle whine
}

// After a sound: hold the center (the default), or stop (park_idle).
static uint32_t last_sound_ms;
static const uint32_t PARK_AFTER_MS = 30000;  // park_idle 3: this long after the last sound

static void park()
{
    ramp(center, 0, 60), center = 0;  // 1 s: nobody's waiting on it
    i2s_stop(PORT);
    awake = false;
}

static void rest()
{
    settle();
    last_sound_ms = millis();
    if (!park_idle || park_idle == 3) return;
    if (park_idle == 1) park();
    else i2s_stop(PORT), awake = false;
}

// A clip, through the same softening as the Mac. The clips are drawn at 12-16% of full scale, so each
// is scaled up until its peak meets the ceiling, as the ROM beep's square wave did. Their rate is
// 22,254 Hz and the DAC's 22,200, so they play 0.2% flat, which nobody will hear. Only the `volume`
// setting scales them, not the Mac's volume (which isn't set yet at power-on): at 2% of the DAC, Nib
// at the Mac's volume 3 was one step on 4% of its samples, barely a sound. The Mac's volume 0 still
// silences the alert, since the ROM then makes no beep to replace.
static int play_lo, play_hi;  // the last clip's lowest and highest DAC level, for _tone's reply

// frame(k, buf) fills buf with the clip's samples from k on (n of them in all), at most one frame.
template <typename F> static void play_frames(int n, int peak, F frame)
{
    const int g = master;
    static uint8_t buf[UMAC_SND_SAMPLES];
    wake();
    Soften soften;
    play_lo = 255, play_hi = 0;
    for (int k = 0; k < n + UMAC_SND_SAMPLES; k += UMAC_SND_SAMPLES) {  // one frame of tail for the fade
        int m = k < n ? frame(k, buf) : 0;
        out([&](int i) {
            float v = soften(g, i < m ? 128 + (buf[i] - 128) * 127 / peak : 128, i < m);
            play_lo = std::min(play_lo, (int)lroundf(v)), play_hi = std::max(play_hi, (int)lroundf(v));
            return v;
        });
    }
    rest();
    clips++;
}

static void play(const Clip &c, bool normalize = true)
{
    const uint8_t *p = c.start;
    const int n = c.end - c.start;
    int peak = normalize ? 1 : 127;  // not normalized: the file's own level counts (a test)
    for (int i = 0; normalize && i < n; i++) peak = std::max(peak, abs(p[i] - 128));
    play_frames(n, peak, [&](int k, uint8_t *b) {
        int m = std::min(UMAC_SND_SAMPLES, n - k);
        memcpy(b, p + k, m);
        return m;
    });
}

// A .raw on the card, streamed a frame at a time (a whole file needs more heap than the Mac leaves):
// one pass for the peak, one to play. Tests only; the card is the Mac's disk, so it's suspended.
static int play_file(const char *path, bool normalize)
{
    card_disk_suspend();
    File f = card->open(path);
    int n = f ? f.size() : 0, peak = normalize ? 1 : 127;
    static uint8_t b[512];
    for (int r; normalize && f && (r = f.read(b, sizeof b)) > 0;)
        for (int i = 0; i < r; i++) peak = std::max(peak, abs(b[i] - 128));
    if (n) {
        f.seek(0);
        play_frames(n, peak, [&](int, uint8_t *buf) { return std::max(0, (int)f.read(buf, UMAC_SND_SAMPLES)); });
    }
    f.close();
    card_disk_resume();
    return n;
}

static void player(void *)
{
    Frame f;
    wake();  // now, before the Mac powers on and the boot sound starts
    for (;;) {
        if (const Clip *c = (const Clip *)clip) {
            clip = nullptr;
            if (!testing) play(*c);
            continue;
        }
        // Idle: the DAC holds its center until the Mac makes a sound.
        if (testing || !take(f) || silent(f)) {
            if (park_idle == 3 && awake && !testing && millis() - last_sound_ms > PARK_AFTER_MS) park();
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        wake();  // the center, if volume_max moved it
        // swing: the speaker amp clips from about a quarter of the DAC's range, and the Mac's beeps use
        // most of it, which came out as a square-wave buzz. Anthony wanted it far quieter: by default
        // the loudest is 1% of the range, about +-1.3 DAC steps.
        Soften soften;  // fresh each sound: it starts from silence
        int quiet = 0, missed = 0;
        for (;;) {
            int g = f.vol * master / 7;  // 0-256
            bool on = !silent(f);
            out([&](int i) { return soften(g, f.s[i], on); });
            played++;
            if (on) {
                uint8_t lo = 255, hi = 0;
                for (uint8_t v : f.s) lo = std::min(lo, v), hi = std::max(hi, v);
                span = (hi - lo) * g * swing / 65536;
                quiet = 0;
            } else quiet++;
            if (take(f)) missed = 0;
            else if (++missed <= 10) repeated++;     // a slow guest frame: hold the tone
            else if (f.vol = 0, missed > 60) break;  // then the middle; a second of nothing: stopped or paused
            if (quiet >= IDLE_FRAMES) break;
        }
        rest();  // the envelope is long since at 0
    }
}

// USB test hook (_tone): plays a test signal through the same I2S and DAC
// path as the Mac, with the Mac paused, to tell the board's speaker path from
// the Mac's own (simple, buzzy) beeps. "sine": hz (440 by default) for 2 s. "sweep": a
// sine from 300 Hz to 10.5 kHz over 12 s (under 300 Hz this speaker only ticks) (the DAC's 22,200 Hz can't go past 11.1 kHz). "clip": raw 8-bit unsigned samples at 22,200
// Hz from a file on the card. "sound": path is lantern, nib or a .raw on the card, played the way
// the board plays its own sounds (low-pass, fades, at volume_max), for tuning them. level (0-1) scales it, and so does the `volume` setting. Not under
// volume_max, but capped at 7% like everything else (0.07 is the most).
void sound_test(const char *what, const char *path, float level, float hz, int ms)
{
    if (!shared) return;
    if (!strcmp(what, "gpio4")) {  // test: is GPIO 4 the amp's enable on this board? path: high, low or input
        if (!strcmp(path, "input")) pinMode(4, INPUT);
        else pinMode(4, OUTPUT), digitalWrite(4, !strcmp(path, "high"));
        bridge_send_line("{\"type\":\"_tone\",\"gpio4\":\"set\"}");
        return;
    }
    if (!strcmp(what, "mode")) {  // test: how levels become DAC steps. path: round, tpdf, shape or shape+tpdf; level: 1 or 2 (x the rate); hz: idle mode 0-2 (park_idle)
        static const char *names[] = {"round", "tpdf", "shape", "shape+tpdf"};
        int m = q_mode;
        for (int i = 0; i < 4; i++)
            if (!strcmp(path, names[i])) m = i;
        testing = true;
        delay(100);
        set_output(m, (int)level);
        park_idle = constrain((int)hz, 0, 3);
        testing = false;
        char msg[96];
        snprintf(msg, sizeof msg, "{\"type\":\"_tone\",\"mode\":\"%s\",\"os\":%d,\"park\":%d}", names[q_mode], os, park_idle);
        bridge_send_line(msg);
        return;
    }
    classic_pause(true);
    testing = true;
    delay(1200);  // the player hears nothing for a second, ramps down and stops I2S
    float a = 128 * constrain(level, 0.0f, MAX_SHARE) * master / 256;  // capped like the sounds: 0.07 is 7% of the DAC
    auto lvl = [&](float x) { return constrain(center + (int)lroundf(x * a), 0, 255); };  // x in -1..1
    bool raw = !strcmp(what, "soundraw");  // as "sound", but at the file's own level, not normalized
    if (!strcmp(what, "sound") || raw) {  // the way the board plays its sounds, at volume_max: path is lantern, nib or a .raw on the card
        Clip c = {nullptr, nullptr};
        int n = 0;
        if (!strcmp(path, "lantern")) c = LANTERN;
        else if (!strcmp(path, "nib")) c = NIB;
        else if (card) n = play_file(path, !raw);
        if (c.start) play(c, !raw), n = c.end - c.start;
        char msg[128];
        snprintf(msg, sizeof msg, "{\"type\":\"_tone\",\"path\":\"%.40s\",\"samples\":%d,\"dac\":[%d,%d],\"swing\":%.2f}", path,
                 n, play_lo, play_hi, swing);
        bridge_send_line(msg);
        testing = false;
        classic_pause(false);
        return;
    }
    wake((int)ceilf(a) + 2);  // room for the tone either side of center
    float ph = 0;
    if (!strcmp(what, "sine") || !strcmp(what, "sweep")) {
        bool sweep = what[1] == 'w';
        int frames = sweep ? 12 * 60 : constrain(ms, 100, 30000) * 60 / 1000;
        for (int k = 0; k < frames; k++)
            out([&](int i) {
                float t = (k * UMAC_SND_SAMPLES + i) / (float)RATE;
                float f = sweep ? 300.0f * powf(35.0f, t / 12.0f) : hz;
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
    rest();
    Serial.printf("[sound] test %s done\n", what);
    char done[64];
    snprintf(done, sizeof done, "{\"type\":\"_tone\",\"done\":\"%.16s\"}", what);
    bridge_send_line(done);
    testing = false;
    classic_pause(false);
}

void sound_reload()
{
    String v = config_get("volume");
    float x = v.length() ? v.toFloat() : 1.0f;  // the ceiling is volume_max, so the default is all of it
    // A log curve: 1 is the ceiling, each step down the slider takes off the same number of dB, down to
    // -30 dB just above 0, and 0 is silent. Linear, the bottom half of the slider was nearly all of the
    // range you can hear.
    x = constrain(x, 0.0f, 1.0f);
    master = x <= 0 ? 0 : (int)(256 * powf(10, -30 * (1 - x) / 20) + 0.5f);
    v = config_get("volume_max");
    swing = constrain(v.length() ? v.toFloat() : 0.01f, 0.0f, MAX_SHARE) * 256;
    // The center follows the loudest the sound can actually swing (volume_max and the volume setting),
    // plus 4 steps for noise shaping: the lower the DC, the less of the board's noise the amp picks up.
    center_want = std::min(128, (int)ceilf(swing * master / 256 * 0.5f) + 4);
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
    c.dma_buf_count = 4;  // 23 ms at 22.2 kHz, 11.5 ms at 44.4 kHz
    c.dma_buf_len = 128;  // the player refills a buffer every 5.8 ms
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
    // Measured on the speaker (stand mic, 2026-12-12): shaping at 44.4 kHz left 4-8 dB less noise in 1-2 kHz
    // than rounding at 22.2 kHz, with no more above 3 kHz. Shaping at 22.2 kHz pushed 3-11 dB more hiss
    // into 3-9 kHz, and TPDF dither only added hiss, 17 dB of it even at idle.
    set_output(Q_SHAPE, 2);
    i2s_stop(PORT);
    sound_reload();
    xTaskCreatePinnedToCore(player, "sound", 3072, nullptr, 3, nullptr, 0);  // 2048 overflowed in i2s_write under play() (v0.1.28)
    shared = (Frame *)malloc(sizeof(Frame));
    Serial.printf("[sound] on, %d Hz to the DAC on GPIO 26, volume %d/256 of a %.1f%% ceiling; took %u bytes of heap\n", RATE, master, swing * 100 / 256,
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
    // The ROM's beep is dropped, and its first frame starts the clip instead.
    if (swap_frames) {
        if (!quiet && !swapping) {
            swapping = true;
            clip = swap;
        }
        if (quiet && swapping) swap_frames = 0;  // the beep is over
        send = false;
    }
    if (send) fresh = true;
    portEXIT_CRITICAL(&lock);
    if (send && was) dropped++;
}

void sound_vsync()
{
    if (!shared) return;
    uint32_t t0 = micros();
    static unsigned beeps;
    if (beeps != umac_sysbeeps) {  // the ROM's SysBeep: Nib in place of the beep it's about to make
        beeps = umac_sysbeeps;
        swap = &NIB, swap_frames = 120, swapping = false;
    } else if (swap_frames) swap_frames--;  // no beep came (the Mac's volume is 0), or it never ended
    give_frame();
    vsync_us += micros() - t0;
}

void sound_stats(uint32_t dt_ms)
{
    static uint32_t lp, lr, ld, lu;
    if (!shared) return;
    Serial.printf("[sound] per second: %u frames played (%u repeats), %u dropped, %u us of core 1; last peak to peak %u; Lantern/Nib %u; "
                  "volume %d, mac volume %d\n",
                  (unsigned)((played - lp) * 1000 / dt_ms), (unsigned)((repeated - lr) * 1000 / dt_ms),
                  (unsigned)((dropped - ld) * 1000 / dt_ms), (unsigned)((vsync_us - lu) * 1000 / dt_ms), span, (unsigned)clips, master,
                  umac_snd_volume());
    lp = played, lr = repeated, ld = dropped, lu = vsync_us;
}
