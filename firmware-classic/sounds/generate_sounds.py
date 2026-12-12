#!/usr/bin/env python3
"""Build original Tiny Mac sounds. Requires Python, numpy, and ffmpeg on PATH."""

import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import wave

import numpy as np

RATE = 22254
PREVIEW_RATE = 44100
OVERSAMPLE = 4
MASTER_RATE = RATE * OVERSAMPLE

# These are design parameters, not a transcription of any existing sound.
# Frequency is Hz, time is seconds, level is linear full-scale amplitude.
SOUNDS = [
    dict(name="Pebble", kind="Alert", length=.240, peak=.145,
         description="A small rounded droplet with a falling pitch.",
         voices=[dict(start=0, duration=.235, hz=1450, end_hz=1080, attack=.012, decay=.055)]),
    dict(name="Dewlet", kind="Alert", length=.390, peak=.140,
         description="A soft FM bell with a faint, close halo.",
         voices=[dict(start=0, duration=.380, hz=1220, attack=.018, decay=.105, fm=115, index=.48),
                 dict(start=.012, duration=.330, hz=1690, attack=.025, decay=.080, gain=.16)]),
    dict(name="Nib", kind="Alert", length=.180, peak=.155,
         description="A woody, muted tock made from three rounded resonances.",
         voices=[dict(start=0, duration=.175, hz=1040, attack=.008, decay=.030),
                 dict(start=0, duration=.150, hz=1465, attack=.009, decay=.023, gain=.36),
                 dict(start=0, duration=.130, hz=1810, attack=.011, decay=.018, gain=.12)]),
    dict(name="Wisp", kind="Alert", length=.450, peak=.140,
         description="One airy sine note, bending gently upward.",
         voices=[dict(start=0, duration=.445, hz=1040, end_hz=1290, attack=.040, decay=.135, fm=70, index=.17)]),
    dict(name="Bobbin", kind="Alert", length=.340, peak=.150,
         description="A friendly boop with a little pitch settling.",
         voices=[dict(start=0, duration=.330, hz=1120, end_hz=970, attack=.018, decay=.100),
                 dict(start=.010, duration=.265, hz=1530, attack=.030, decay=.065, gain=.10)]),
    dict(name="Sprig", kind="Alert", length=.490, peak=.140,
         description="Two light, rising notes with a little space between them.",
         voices=[dict(start=0, duration=.200, hz=1130, attack=.018, decay=.060),
                 dict(start=.220, duration=.260, hz=1420, attack=.021, decay=.085, gain=.83)]),
    dict(name="Thimble", kind="Alert", length=.570, peak=.140,
         description="A soft descending pair of bell-like notes.",
         voices=[dict(start=0, duration=.280, hz=1490, attack=.020, decay=.080, fm=105, index=.22),
                 dict(start=.255, duration=.305, hz=1190, attack=.022, decay=.095, gain=.90, fm=90, index=.20)]),
    dict(name="Velvet", kind="Alert", length=.530, peak=.130,
         description="A slow, warm pulse with a quiet upper companion.",
         voices=[dict(start=0, duration=.520, hz=1010, attack=.055, decay=.155),
                 dict(start=.025, duration=.460, hz=1355, attack=.065, decay=.125, gain=.22)]),
    dict(name="Lantern", kind="Startup", length=1.050, peak=.120,
         description="Three unhurried single-note lights: up, then gently home.",
         voices=[dict(start=0, duration=.410, hz=960, attack=.045, decay=.135),
                 dict(start=.300, duration=.430, hz=1225, attack=.045, decay=.145, gain=.90),
                 dict(start=.630, duration=.410, hz=1085, attack=.050, decay=.135, gain=.74)]),
    dict(name="Daybreak", kind="Startup", length=1.140, peak=.115,
         description="One bowed sine swell that slowly opens in pitch.",
         voices=[dict(start=0, duration=1.125, hz=940, end_hz=1250, attack=.170, decay=.300, fm=65, index=.12),
                 dict(start=.220, duration=.800, hz=1580, end_hz=1660, attack=.160, decay=.230, gain=.11)]),
    dict(name="Unfurl", kind="Startup", length=.940, peak=.125,
         description="Two soft descending notes, with a small halo on the first.",
         voices=[dict(start=0, duration=.480, hz=1405, attack=.070, decay=.155, fm=85, index=.17),
                 dict(start=.370, duration=.560, hz=1115, attack=.080, decay=.185, gain=.86),
                 dict(start=.015, duration=.350, hz=1690, attack=.075, decay=.100, gain=.10)]),
    # Retuned for the speaker as measured (sweeps at 5% and 7% of the DAC, laptop mic): it plays
    # 1.3-1.9 kHz best, has a sharp resonance at 1.44 kHz, and little under 800 Hz. Same shapes as
    # Lantern and Nib, with the notes moved up into that band and off 1.44 kHz, a little longer
    # so they ring instead of click, and a faint detuned twin on Lantern's notes for warmth. Its last
    # note is 1.7 kHz, off a notch at 1.55 kHz that a later full sweep found.
    dict(name="LanternTuned", kind="Startup", length=1.150, peak=.120,
         description="Lantern moved up into the speaker's best band: up a fourth, then back down a little.",
         voices=[dict(start=0, duration=.430, hz=1319, attack=.030, decay=.160),
                 dict(start=0, duration=.430, hz=1322, attack=.030, decay=.160, gain=.30),
                 dict(start=.320, duration=.450, hz=1760, attack=.030, decay=.170, gain=.85),
                 dict(start=.660, duration=.480, hz=1700, attack=.035, decay=.180, gain=.80),
                 dict(start=.660, duration=.480, hz=1703, attack=.035, decay=.180, gain=.25)]),
    dict(name="NibTuned", kind="Alert", length=.200, peak=.155,
         description="Nib's woody tock, its three resonances moved up to 1.3-2 kHz.",
         voices=[dict(start=0, duration=.195, hz=1320, attack=.006, decay=.040),
                 dict(start=0, duration=.165, hz=1720, attack=.007, decay=.028, gain=.36),
                 dict(start=0, duration=.140, hz=1950, attack=.009, decay=.020, gain=.12)]),
]

# Approximation from sparse close-mic observations, not a measured impulse response.
# 1 kHz is -12 dB; the broad 1.25-2.5 kHz maximum is the 0 dB reference.
# The interpolation, low-frequency knee and response above 2.5 kHz are assumptions.
SPEAKER_HZ = [0, 200, 400, 600, 800, 1000, 1250, 1600, 2000, 2500, 3200, 4000, 6000, 11127]
SPEAKER_DB = [-100, -90, -65, -40, -20, -12, 0, 0, 0, 0, -5, -12, -22, -36]


def taper(t, duration, attack, decay):
    """Raised-cosine attack, exponential body, raised-cosine final release."""
    rise = np.sin(.5 * np.pi * np.clip(t / attack, 0, 1)) ** 2
    fall = np.exp(-t / decay)
    release = np.sin(.5 * np.pi * np.clip((duration - t) / .035, 0, 1)) ** 2
    return rise * fall * release


def render(spec):
    n = round(spec["length"] * RATE) * OVERSAMPLE
    t = np.arange(n) / MASTER_RATE
    x = np.zeros(n)
    for v in spec["voices"]:
        local = t - v["start"]
        active = (local >= 0) & (local < v["duration"])
        u = local[active]
        # Smooth pitch motion with zero slope at both ends.
        d = v["duration"]
        delta = v.get("end_hz", v["hz"]) - v["hz"]
        phase = 2 * np.pi * (v["hz"] * u + delta * (u / 2 - d * np.sin(np.pi * u / d) / (2 * np.pi)))
        modulation = v.get("index", 0) * np.exp(-u / .090) * np.sin(2 * np.pi * v.get("fm", 0) * u)
        x[active] += v.get("gain", 1) * np.sin(phase + modulation) * taper(u, d, v["attack"], v["decay"])
    # Remove upper sidebands before downsampling. The smooth transition avoids a
    # hard spectral edge; there is no musical content above 2.15 kHz.
    pad = MASTER_RATE // 2
    padded = np.pad(x, (pad, pad))
    f = np.fft.rfftfreq(len(padded), 1 / MASTER_RATE)
    cutoff = .5 + .5 * np.cos(np.pi * np.clip((f - 1850) / 300, 0, 1))
    x = np.fft.irfft(np.fft.rfft(padded) * cutoff, n=len(padded))[pad:pad+n:OVERSAMPLE]
    # Final 6 ms guard fade ensures the raw stream begins and ends at DAC center.
    edge = round(.006 * RATE)
    fade = np.sin(np.linspace(0, np.pi / 2, edge)) ** 2
    x[:edge] *= fade
    x[-edge:] *= fade[::-1]
    return x * spec["peak"] / np.max(np.abs(x))


def speaker_filter(x):
    size = 4096
    f = np.fft.rfftfreq(size, 1 / RATE)
    db = np.interp(f, SPEAKER_HZ, SPEAKER_DB)
    impulse = np.fft.fftshift(np.fft.irfft(10 ** (db / 20), n=size))
    impulse *= np.hanning(size)
    # Fixed gain for every candidate. Do not normalize speaker previews.
    x = np.convolve(x, impulse, mode="full")[size//2:size//2+len(x)]
    edge = round(.006 * RATE)
    fade = np.sin(np.linspace(0, np.pi / 2, edge)) ** 2
    x[:edge] *= fade
    x[-edge:] *= fade[::-1]
    return x


def write_preview(path, x):
    subprocess.run([
        "ffmpeg", "-hide_banner", "-loglevel", "error", "-y", "-f", "f64le",
        "-ar", str(RATE), "-ac", "1", "-i", "pipe:0", "-ar", str(PREVIEW_RATE),
        "-ac", "1", "-c:a", "pcm_s16le", str(path),
    ], input=np.asarray(x, dtype="<f8").tobytes(), check=True)


def metrics(x):
    power = np.abs(np.fft.rfft(x)) ** 2
    f = np.fft.rfftfreq(len(x), 1 / RATE)
    return dict(centroid_hz=float(np.sum(f * power) / np.sum(power)),
                presence_percent=float(100 * np.sum(power[(f >= 2000) & (f <= 4000)]) / np.sum(power)),
                peak_dbfs=float(20 * np.log10(np.max(np.abs(x)))),
                rms_dbfs=float(20 * np.log10(np.sqrt(np.mean(x*x)))))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, default=Path(__file__).resolve().parent)
    out = parser.parse_args().out
    out.mkdir(parents=True, exist_ok=True)
    rows = []
    checksums = []
    details = []
    for spec in SOUNDS:
        clean = render(spec)
        raw = np.clip(np.rint(128 + clean * 128), 0, 255).astype(np.uint8)
        decoded = (raw.astype(float) - 128) / 128
        stem = spec["name"].lower()
        raw_path = out / f"{stem}.raw"
        raw_path.write_bytes(raw.tobytes())
        write_preview(out / f"{stem}.wav", decoded)
        sim = speaker_filter(decoded)
        write_preview(out / f"{stem}-speaker-sim.wav", sim)
        m = metrics(decoded)
        ms = 1000 * len(raw) / RATE
        details.append(dict(**spec, samples=len(raw), actual_length_ms=ms,
                            raw_metrics=m, pre_quantization_metrics=metrics(clean),
                            speaker_metrics=metrics(sim)))
        rows.append(f"| {spec['name']} | {spec['kind']} | {spec['description']} | {ms:.1f} ms | {m['peak_dbfs']:.2f} dBFS | {m['centroid_hz']:.0f} Hz | {m['presence_percent']:.3f}% |")
        assert raw[0] == raw[-1] == 128
        assert np.max(np.abs(decoded)) <= .160
        assert m["presence_percent"] < .5
        assert .150 <= len(raw) / RATE <= 1.200
        for suffix in (".wav", "-speaker-sim.wav"):
            with wave.open(str(out / (stem + suffix)), "rb") as w:
                assert (w.getframerate(), w.getsampwidth(), w.getnchannels()) == (44100, 2, 1)
        for suffix in (".raw", ".wav", "-speaker-sim.wav"):
            p = out / (stem + suffix)
            checksums.append(f"{hashlib.sha256(p.read_bytes()).hexdigest()}  {p.name}")
    (out / "metrics.json").write_text(json.dumps(details, indent=2) + "\n")
    (out / "SHA256SUMS").write_text("\n".join(checksums) + "\n")
    intro = """# Tiny Mac sound candidates

These are original synthesized sounds for the Tiny Mac's small cavity speaker. No outside audio, samples, Apple melodies or startup-chime transcription were used. The alerts borrow the era's simple, rounded palette. The power-on candidates use their own contours and timing.

There are eight alerts and three power-on tones. Start with **Bobbin** for a simple alert, **Nib** for a short notification, and **Lantern** or **Daybreak** for power-on. Those are design suggestions pending listening on the actual device.

| Name | Use | Description | Length | Peak | Spectral centroid | Energy at 2-4 kHz |
| --- | --- | --- | ---: | ---: | ---: | ---: |
"""
    notes = """

## Files and playback

Each lowercase name has three files: `name.raw` is headerless 22254 Hz unsigned 8-bit mono PCM, `name.wav` is a 44100 Hz signed 16-bit mono preview of that exact quantized PCM, and `name-speaker-sim.wav` is the same playback through the approximate speaker response. Silence is byte 128. Raw length in bytes equals sample count. Play raw data at exactly 22254 samples per second. The previews are deliberately quiet: start playback at a comfortable volume and compare them at the same player setting.

Peaks have roughly 16-19 dB of digital headroom, below the project's reported 25% DAC-swing clipping region. This does not establish an acoustic SPL or guarantee comfort on hardware. No compressor, limiter, or per-file normalization is applied to the speaker previews. The firmware's 2.2 kHz low-pass and 8 ms fades (`src/sound.cpp`) are not modeled here.

The table measures the decoded raw bytes, including quantization noise. Centroid means the power-weighted mean frequency across the whole file, including its decay, with no analysis window. The 2-4 kHz column uses the same FFT power. `metrics.json` also includes RMS, speaker-filtered metrics, and pre-quantization metrics. All voices use smooth attacks and releases; the first and last raw samples are exactly 128. Peaks are normalized before 8-bit quantization, so the table reflects the final quantized level.

## Speaker approximation

The speaker model uses the supplied observations: almost no output below 800 Hz, -12 dB at 1 kHz, and a broad 0 dB reference plateau from 1.25 to 2.5 kHz. It interpolates a steep low-frequency knee and assumes a falling response above 2.5 kHz. Those unmeasured regions are estimates. The exact control points are in `SPEAKER_HZ` and `SPEAKER_DB` in the generator. A Hann-windowed, zero-phase FIR applies that magnitude curve, followed by a 6 ms endpoint fade. This is a tonal approximation, not calibrated loudness, a room simulation, or a model of amplifier distortion and enclosure resonances.

## Rebuild and tweak

Run `python generate_sounds.py` with Python 3, NumPy and FFmpeg available. Use `--out /path/to/folder` for another destination. All pitches, envelopes, gains, durations and voice start times live together in `SOUNDS`. The generator uses four-times oversampling and a smooth 1.85-2.15 kHz roll-off before decimation, then quantizes with no dither to keep the 8-bit noise floor down. WAV previews are resampled from the actual raw playback, not a higher-resolution substitute.

The generator checks formats, duration bounds, centered endpoints, peaks below 16% full scale, and less than 0.5% of playback energy in 2-4 kHz. `SHA256SUMS` records the audio outputs. Anthony picked **Lantern** for power-on and **Nib** for the alert. The firmware embeds `lantern.raw` and `nib.raw` from this folder and plays them in place of the ROM's boot beep and SysBeep; `lanterntuned.raw` and `nibtuned.raw` are retuned versions for the measured speaker, waiting for a listen on the board before they replace them. The other candidates aren't in the repo, but this script rebuilds them.
"""
    (out / "sounds.md").write_text(intro + "\n".join(rows) + notes)
    print(f"Built {len(SOUNDS)} candidates, {len(checksums)} audio files in {out}")
    print("\n".join(rows))


if __name__ == "__main__":
    main()
