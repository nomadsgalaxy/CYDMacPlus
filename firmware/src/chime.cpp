// Startup chime: a soft strummed C major chord with a little shimmer, made
// from sine partials with an exponential fade. Written for this project; no
// recorded or sampled sound is used.
#include "app.h"
#include <math.h>

static const float NOTES[] = {130.81f, 196.00f, 261.63f, 329.63f, 392.00f, 523.25f};
static const int N_NOTES = sizeof(NOTES) / sizeof(NOTES[0]);

int16_t chime_sample(uint32_t n)
{
    const float t = (float)n / CHIME_RATE;
    float v = 0;
    for (int i = 0; i < N_NOTES; i++) {
        float ti = t - i * 0.035f;  // strum: each string 35 ms after the last
        if (ti < 0) continue;
        float env = (ti < 0.006f ? ti / 0.006f : 1.0f) * expf(-ti * 2.6f);
        float w = 2.0f * (float)M_PI * NOTES[i] * ti;
        v += env * (sinf(w) + 0.35f * sinf(2 * w) + 0.12f * sinf(3 * w));
    }
    // Fade the tail so it ends at silence.
    const float total = (float)CHIME_SAMPLES / CHIME_RATE;
    if (t > total - 0.3f) v *= (total - t) / 0.3f;
    v *= 0.17f;
    if (v > 1) v = 1;
    if (v < -1) v = -1;
    return (int16_t)(v * 32767);
}
