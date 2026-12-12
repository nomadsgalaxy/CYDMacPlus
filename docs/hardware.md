# Hardware notes

Things about the ESP32-2432S028R "2USB" board that firmware can't fix, and what to do about them.

## Power it from a USB-A brick

A plain 5 V/1 A USB-A power supply with a USB-A to USB-C cable (or a micro-USB cable) is the safe choice. The board draws a few hundred mA, with short spikes when Wi-Fi transmits. Its 3.3 V regulator is an LDO behind a diode, so it needs about 4.5 V at the board to stay in regulation. A long, thin cable or a busy hub port can sag below that.

## USB-C chargers (PD bricks) may not turn on

A USB-C charger keeps its 5 V off until the device pulls both CC pins (CC1 and CC2) down to ground through 5.1 kΩ resistors. That's how it knows something is plugged in. A USB-A port has no CC pins and always puts out 5 V, which is why the same board runs fine from an A-to-C cable and stays dark on a C-to-C one.

On the 2USB board, the two small resistors next to the USB-C port (R5 and R6) are where those pull-downs would be. I can't read their value from the photos, and cheap USB-C boards sometimes ship with the wrong value, or with one resistor shared by both pins, which C chargers don't accept either. If yours won't start from a USB-C charger but does from a USB-A one, this is almost certainly why. Firmware never gets to run, so no update can change it.

To check, unplug the board and measure with a multimeter from each CC pin (A5 and B5 on the connector, or the outer end of R5 and R6) to GND. Each should read about 5.1 kΩ on its own.

Your options, easiest first:

- **Use a USB-A brick and an A-to-C cable.** Works today, nothing to modify.
- **Use a small inline adapter** that has the pull-downs built in, for example a USB-C (female) to USB-A (male) adapter on the charger, then an A-to-C cable to the board.
- **Fit the resistors yourself.** Two 5.1 kΩ resistors (0402 or 0603), one from CC1 to GND and one from CC2 to GND. If R5 and R6 are the wrong value, replace them with 5.1 kΩ.

A "C-to-C cable with an e-marker" won't help. The e-marker chip tells the charger about the cable, not about the device, and the charger still waits for the 5.1 kΩ pull-downs.

## Resets: what the boot log tells you

The boot log starts with the reason for the last reset and a short history, newest first:

```
[classic] reset reason 1, power-on or EN (the USB adapter pulses EN when a host opens the port)
[classic] reset reasons, newest first: 1 1 9 1
```

- **1** is a real power-on, or the EN pin. The board's USB serial chip pulls EN every time a computer opens the port, so the Linux and Mac apps reconnecting (after a restart, or after the laptop wakes) restart the Tiny Mac. The ESP32 can't tell that apart from a power cut.
- **9** is a brownout: the supply sagged below about 2.4 V and the chip reset itself. If you see these, the supply or cable is too weak (see above). The brownout detector stays on, because turning it off just trades a clean reset for random crashes and corrupted writes to the card.
- **4**, **5** and **6** are a crash or a watchdog. That's a firmware bug, so please send the log.

Since v0.1.18 the firmware also keeps the supply's spikes down: Wi-Fi transmits at 15 dBm instead of 19.5 (about 4.5 dB less range) and sleeps between beacons, and Bluetooth stays at its default power.

## Backlight and the light sensor

The backlight is PWM on GPIO 21 at 20 kHz, 11-bit. That's well above what the eye sees or the ear hears.

In auto mode the brightness follows the light sensor (the LDR on GPIO 34). It moves slowly and only for a real change in the room, so noise on the sensor never shows as shimmer. In an ordinary lit room this sensor already reads 0, its floor, so auto mode can only tell "bright" from shades of dim. Before v0.1.18 that floor confused it: it worked out the room's light from its own backlight and settled at a level that had nothing to do with the room.

Since v0.1.19, `brightness` (0.6 unless you change it) is the most the backlight goes to. Auto mode gives a bright room exactly that and scales down from there in a dimmer one, host mode does the same with your computer's screen, and night dimming halves whatever that comes to. Set `brightness=1` in `tinymac.cfg`, or "Brightest" on the settings page, to go to full.

It saves more than the number suggests. The levels go through a 2.2 gamma so steps look even, so 60% is a PWM duty of about 33%, and the LEDs draw about a third of what they draw at full. I haven't put a meter on the backlight alone yet, so take this as a worked example rather than a measurement: if it draws 60 mA at full, 60% saves about 40 mA.

## Speaker

The two-pin speaker header is fed by a small amp on the board, and the amp's input is the ESP32's DAC 2 on GPIO 26. (DAC 1, GPIO 25, is the touch controller's clock, so it stays off.) Mine just hangs loose inside the case.

The Classic firmware plays the Mac's own sound there since v0.1.20. How it works is in [`../firmware-classic/README.md`](../firmware-classic/README.md#sound). `sound=off` in `tinymac.cfg` turns it off, and `volume` (0-1) sets the loudest it goes, under a ceiling set by `volume_max`: 1% of the DAC's range by default (v0.1.27), so it's very quiet and never clips. `sound=off` silences it completely, the startup beep included. The board can't switch the amp off. The amp passes the DAC's DC level, so the firmware centers sound just above 0 V (0.14 V) and keeps the DAC there between sounds; centering on the middle (1.65 V) thumped, and with a bigger speaker it reset the board on a laptop's USB port (v0.1.28 and older). With `sound=off` it holds GPIO 26 at 0 V from the start: left floating (up to v0.1.24), the amp picked up a faint hum.

Since v0.1.26 the firmware also softens the Mac's sound with a low-pass at 2.2 kHz and an 8 ms fade in and out. It also plays two original sounds in place of the ROM's square-wave beeps: Lantern at power-on and Nib for alerts (details in the firmware README). The speaker I use is a 1 W, 8 ohm oval cavity speaker (DWEII, about 95 dB). It's loudest at 1.25-2.5 kHz, 12 dB down at 1 kHz, and plays almost nothing under 800 Hz.

### Optional: a resistor in the speaker lead, for smoother sound

Mine doesn't have one, and the default settings assume it's not there. It's for anyone who wants smoother sound at the same quiet level.

The firmware can only do so much at 1% of an 8-bit DAC. A beep at the Mac's volume 7 is one or two DAC steps either side of the middle, and Lantern and Nib are one step. A waveform drawn with 3 to 5 levels is a staircase, whatever filter came before it. Noise shaping doesn't rescue it either: in simulation, the shaped noise came out 10-17 dB under the beep, which is a hiss you'd hear.

The fix is to throw away loudness after the amp, not before it. Put a resistor in series with the speaker, and the firmware can drive the DAC about 8 times harder for the same loudness: 10 steps either side instead of 1.3. The amp's own hiss and any DAC noise drop by the same 18 dB.

What to buy: **one 56 ohm, 1/2 W resistor** (metal film or carbon, any tolerance), plus a bit of heat-shrink.

Where it goes: inline in either speaker wire, between the board's speaker plug and the speaker. Cut one wire, solder the resistor in, heat-shrink it. Nothing on the board changes, and it comes back out by cutting it out. Don't tie either speaker wire to ground: the SC8002B drives both ends (it's a bridged amp), and that's also why either wire works.

The numbers, treating the speaker as 8 ohms:

| Resistor | Loudness at the speaker | `volume_max` to sound like the 1% default | Steps either side |
|---|---|---|---|
| 22 ohm | -11.5 dB | 0.0375 | 5 |
| 47 ohm | -16.7 dB | 0.069 | 9 |
| **56 ohm** | **-18.1 dB** | **0.08** | **10** |
| 68 ohm | -19.6 dB | 0.095 | 12 |

The amp starts to clip at about a quarter of the DAC's range, so there's lots of headroom at these levels. 68 ohm works too with less headroom. 1/2 W is for the worst case: a full-scale `_tone` test into a clipping amp puts about 0.3 W into it, and normal use is microwatts. The speaker's impedance rises at its resonance and a little with frequency, so the real attenuation is a dB or two less than the table; I'd measure and set the ceiling from that.

`volume_max` stops at 0.07 (v0.1.28), so with the cap in place 47 ohm is the size to buy: set `volume_max=0.07` in `tinymac.cfg` and it's about as loud as the default. 56 ohm at 0.07 comes out about 1 dB quieter. Without raising `volume_max`, the speaker is 17-18 dB quieter than the default.

Why not a faster bitstream instead: the ESP32 can send 1-bit PDM out of GPIO 26 at a few MHz. With a full 3.3 V swing and only the amp's input coupling capacitor in the way (no RC low-pass on this board's amp input that I know of), the carrier would hit the amp at many times the level where it clips, and it would turn some of that into hiss. Oversampling the 8-bit DAC 4 times with noise shaping still left noise only about 30 dB under a beep in simulation, and it needs 4 times the DMA memory, which comes out of the Mac's page cache. The resistor is cheaper and better.

