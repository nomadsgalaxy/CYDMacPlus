# touchsim

A touch simulator for the Tiny Mac's own screens (the Wi-Fi wizard, its keyboard, the touch check). Change a screen, run this before anyone has to try it on the board.

It takes real taps recorded on a CYD's resistive panel, replays them at new targets with a realistic aim error, and pushes the raw readings through the firmware's own code: `touch_math.h` (calibration and edge mapping) and `keyboard.cpp` (touch tracking, the layout, editing), built for the PC from `firmware-classic/src`. Nothing in the path is a simplified copy, except the old T9 keypad, which is ported to Python here as the "before" number.

```sh
python3 tools/touchsim/touchsim.py report     # typing and button numbers, new keyboard vs the old T9
python3 tools/touchsim/touchsim.py tune       # sweep the touch tunables (about a minute)
python3 tools/touchsim/touchsim.py model      # what the recordings say about a tap
```

It needs a C++ compiler; the host program builds itself into `build/touchsim/`.

## The recordings

`recordings/` is raw touch data only, pulled out of serial logs with `extract.py`:

- `taps.csv`: 600 readings (x, y and pressure, 10 ms apart) from Anthony tapping around the Mac desktop on his 2USB board, grouped into 47 touches. The 36 short ones are the taps the model replays; the long ones were drags and holds.
- `calibration.csv`: his 5-point calibration, each target's median raw reading. That's the same fit the firmware ships as its default.

What a real tap looks like on this panel (`touchsim.py model`): 1 to 16 readings, median 5 (50 ms). The first reading or two land a median of about 10 px from where the finger settles, sometimes 40 to 50, usually at low pressure. The last reading wanders again as the finger lifts. Light taps sit near the old 400 pressure threshold, and one of them never crossed it.

## The model

For every simulated tap, the typist aims at the middle of the key, misses by a Gaussian aim error, and one of the 36 recorded taps is replayed there: its readings, its drift, its pressure, its lift. On top of that, each reading has a 2% chance of reading as "lifted" (`--dropout`), which is how the 1- and 2-reading taps sometimes vanish.

The aim error comes from the calibration: the fit's leftover error is 3.6 px across and 5.1 px down, once you allow for the 3 parameters fitted per axis. That was a careful press-and-hold on a crosshair, so the default `--pace 1.25` makes the aim 25% sloppier for typing. The calibration was done with the same finger, so it already takes out any steady offset of where the finger lands. `--bias` adds one back to test the correction.

The typist looks at the keyboard (which page it's on, whether shift or caps is lit) but never at the text, and doesn't fix typos: a password counts only if it's exactly right when Join is tapped, first try. Taps are 150 to 400 ms apart.

## Results (December 2026)

70 passwords (human-style like `Cedar.Lemon1042`, router stickers like `8Q4KXJ2M`, hex, word-word-number, and random printable ASCII with spaces and symbols), 8 to 24 characters, 10 tries each:

| Aim error | QWERTY, typed exactly | Characters right | Old T9, typed exactly |
|---|---|---|---|
| 1.0 x calibration | 99.1% | 99.9% | 0.4% |
| 1.25 x (default) | 98.1% | 99.9% | 0.4% |
| 1.5 x | 92.1% | 99.5% | |
| 2.0 x | 56.6% | 95.5% | |

The new keyboard takes about 0.6 s per character, the T9 about 1.1 s.

The T9 wasn't only slow. Its tap code dropped the first 2 readings of every touch and threw away touches with no readings left, and 7 of Anthony's 36 recorded taps are that short. A lost tap in the middle of a multi-tap letter scrambles everything after it. With clean 100 ms presses the same T9 code types every password right, so the port is faithful. It's the real taps that break it.

Buttons and list rows (one tap, hit exactly once), at 1.25x: 92 to 100% with the new touch tracking against 62 to 92% with the old.

## What the tuning found

The tunables live in `kb_tuning` (`keyboard.cpp`), and `tune` sweeps them:

- **settle 2**: skip the first 2 readings of a touch (the landing), unless the touch is too short to spare them.
- **lift 0**: dropping the last reading didn't help once low-pressure readings are dropped anyway.
- **z_keep 50**: keep readings with at least half the touch's peak pressure.
- **release 3**: a touch ends after 3 readings (30 ms) under the release pressure. This was the big one. With 2, a flicker of pressure split one tap into two and success fell from 88% to 40%.
- **z_down 280**: start a touch at pressure 280 instead of 400, so light taps count.
- **bias_y 0**: no correction, since the calibration already absorbs the offset. With a finger landing 6 px low, a 6 px correction takes 96.4% back to 98.1%.

With an even number of readings, the estimate averages the middle two. Picking either one put 2-reading taps 11 px off.

## Changing a screen

`host.cpp` speaks a small line protocol (`L`, `R`, `N`, `P`, `S`, `Q`, `E`; see the top of the file). The wizard's other screens are rectangles in `NAV_TARGETS` in `touchsim.py`; keep them in step with `wizard.cpp`.
