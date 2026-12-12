# Tiny Mac sound candidates

These are original synthesized sounds for the Tiny Mac's small cavity speaker. No outside audio, samples, Apple melodies or startup-chime transcription were used. The alerts borrow the era's simple, rounded palette. The power-on candidates use their own contours and timing.

There are eight alerts and three power-on tones. Start with **Bobbin** for a simple alert, **Nib** for a short notification, and **Lantern** or **Daybreak** for power-on. Those are design suggestions pending listening on the actual device.

| Name | Use | Description | Length | Peak | Spectral centroid | Energy at 2-4 kHz |
| --- | --- | --- | ---: | ---: | ---: | ---: |
| Pebble | Alert | A small rounded droplet with a falling pitch. | 240.0 ms | -16.57 dBFS | 1434 Hz | 0.072% |
| Dewlet | Alert | A soft FM bell with a faint, close halo. | 390.0 ms | -17.04 dBFS | 1241 Hz | 0.057% |
| NibOriginal | Alert | A woody, muted tock made from three rounded resonances. | 180.0 ms | -16.12 dBFS | 1096 Hz | 0.088% |
| Wisp | Alert | One airy sine note, bending gently upward. | 450.0 ms | -17.04 dBFS | 1085 Hz | 0.051% |
| Bobbin | Alert | A friendly boop with a little pitch settling. | 340.0 ms | -16.57 dBFS | 1116 Hz | 0.045% |
| Sprig | Alert | Two light, rising notes with a little space between them. | 490.0 ms | -17.04 dBFS | 1291 Hz | 0.050% |
| Thimble | Alert | A soft descending pair of bell-like notes. | 570.0 ms | -17.04 dBFS | 1354 Hz | 0.050% |
| Velvet | Alert | A slow, warm pulse with a quiet upper companion. | 530.0 ms | -17.54 dBFS | 1036 Hz | 0.060% |
| LanternOriginal | Startup | Three unhurried single-note lights: up, then gently home. | 1050.0 ms | -18.62 dBFS | 1102 Hz | 0.067% |
| Daybreak | Startup | One bowed sine swell that slowly opens in pitch. | 1140.0 ms | -18.62 dBFS | 1006 Hz | 0.072% |
| Unfurl | Startup | Two soft descending notes, with a small halo on the first. | 940.0 ms | -18.06 dBFS | 1283 Hz | 0.056% |
| Lantern | Startup | Three warm bell notes, up and gently home, heard an octave below where they sound. | 1190.0 ms | -1.01 dBFS | 1326 Hz | 0.012% |
| Nib | Alert | A short woody tock around F4, made of its 3rd to 5th harmonics (1.05, 1.4, 1.75 kHz), slightly out of tune with each other. | 200.0 ms | -1.01 dBFS | 1215 Hz | 0.009% |

## Files and playback

Each lowercase name has three files: `name.raw` is headerless 22254 Hz unsigned 8-bit mono PCM, `name.wav` is a 44100 Hz signed 16-bit mono preview of that exact quantized PCM, and `name-speaker-sim.wav` is the same playback through the approximate speaker response. Silence is byte 128. Raw length in bytes equals sample count. Play raw data at exactly 22254 samples per second. The previews are deliberately quiet: start playback at a comfortable volume and compare them at the same player setting.

Peaks have roughly 16-19 dB of digital headroom, below the project's reported 25% DAC-swing clipping region. This does not establish an acoustic SPL or guarantee comfort on hardware. No compressor, limiter, or per-file normalization is applied to the speaker previews. The firmware's 2.2 kHz low-pass and 8 ms fades (`src/sound.cpp`) are not modeled here.

The table measures the decoded raw bytes, including quantization noise. Centroid means the power-weighted mean frequency across the whole file, including its decay, with no analysis window. The 2-4 kHz column uses the same FFT power. `metrics.json` also includes RMS, speaker-filtered metrics, and pre-quantization metrics. All voices use smooth attacks and releases; the first and last raw samples are exactly 128. Peaks are normalized before 8-bit quantization, so the table reflects the final quantized level.

## Speaker approximation

The speaker model uses the supplied observations: almost no output below 800 Hz, -12 dB at 1 kHz, and a broad 0 dB reference plateau from 1.25 to 2.5 kHz. It interpolates a steep low-frequency knee and assumes a falling response above 2.5 kHz. Those unmeasured regions are estimates. The exact control points are in `SPEAKER_HZ` and `SPEAKER_DB` in the generator. A Hann-windowed, zero-phase FIR applies that magnitude curve, followed by a 6 ms endpoint fade. This is a tonal approximation, not calibrated loudness, a room simulation, or a model of amplifier distortion and enclosure resonances.

## Rebuild and tweak

Run `python generate_sounds.py` with Python 3, NumPy and FFmpeg available. Use `--out /path/to/folder` for another destination. All pitches, envelopes, gains, durations and voice start times live together in `SOUNDS`. The generator uses four-times oversampling and a smooth 1.85-2.15 kHz roll-off before decimation, then quantizes with no dither to keep the 8-bit noise floor down. WAV previews are resampled from the actual raw playback, not a higher-resolution substitute.

The generator checks formats, duration bounds, centered endpoints, peaks (below 16% full scale unless a sound is mastered hot), and less than 0.5% of playback energy in 2-4 kHz. `SHA256SUMS` records the audio outputs. The firmware embeds `lantern.raw` and `nib.raw` from this folder and plays them in place of the ROM's boot beep and SysBeep. Since 2026-12-12 they're rebuilt for the speaker as measured (it only plays 1-2 kHz): every note is two or three harmonics of a lower fundamental, mastered hot with a look-ahead compressor and limiter to peak at -1 dBFS. On the board, through the same path at the same peak, the new Lantern came out 5-10 dB louder than the original and the new Nib 0-3.5 dB. LanternOriginal and NibOriginal are the ones Anthony first picked; this script rebuilds them and the other candidates, which aren't in the repo.
