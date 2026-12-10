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

The Classic firmware plays the Mac's own sound there since v0.1.20. How it works is in [`../firmware-classic/README.md`](../firmware-classic/README.md#sound). `sound=off` in `tinymac.cfg` turns it off, and `volume` (0-1) sets the loudest it goes, under a ceiling of 2% of the DAC's range (v0.1.25), so it's quiet and never clips. `sound=off` silences it completely, the startup beep included. The board can't switch the amp off, so when the Mac is quiet the firmware parks the DAC at 0 V and stops it instead, which leaves nothing for the amp to amplify. With `sound=off` it holds GPIO 26 at 0 V from the start: left floating (up to v0.1.24), the amp picked up a faint hum.

