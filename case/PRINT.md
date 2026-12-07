# Tiny Mac case: printing and assembly

Two parts, no supports, no glue. Outside size is 78 × 70 × 142 mm (W × D × H, feet included).

| File | Part |
|---|---|
| `front-shell.stl` / `.3mf` | Front face, sides, slanted top, bottom and feet in one piece |
| `back-cover.stl` / `.3mf` | Back panel with vents, speaker grille, cable notch and the reset/boot pin guide |
| `tiny-mac-cyd.sc` | SolidCraft design (parametric: `W`, `H`, `D`, `t`, `zc`, `fit`, window size) |
| `tiny-mac-cyd.step` | Both bodies, assembled, for other CAD tools |
| `render-front.png`, `render-back.png` | Renders |

The STL and 3MF files are in assembled orientation (Z up = top of the Mac), so rotate them in PrusaSlicer before slicing.

## Settings

Prusa CORE One, 0.4 nozzle, PETG, 0.20mm SPEED profile, default perimeters (2), default 15% infill, no brim, no supports. Light beige or platinum PETG.

## Orientation

- **Front shell:** front face down on the bed (rotate X +90°). The screen bezel is a 45° chamfer and every wall runs straight up from the front, so nothing overhangs. The badge and floppy slot are shallow pockets on the bed side and bridge cleanly.
- **Back cover:** outside face down (rotate X −90°). The speaker ring and the pin-guide block print straight up from it.

## Slicer check (PrusaSlicer 2.9.7 CLI, profiles above)

| Part | Time | Filament |
|---|---|---|
| Front shell | 2h 40m | 98.8 g |
| Back cover | 1h 19m | 25.0 g |

Both fit the CORE One bed together if you want one plate.

## Hardware

- 4 × M2.5 × 6 self-tapping screws (pan head): board to the front shell. They go through the PCB's 3.2 mm holes into 2.1 mm pilot holes in the bosses. M2.5 leaves slack in the PCB holes, which matters because the USB-C board revision has its holes 0.4 mm further apart than the original.
- 4 × M3 × 10 self-tapping screws (pan head): back cover to the corner columns (3.4 mm clearance holes, 2.5 mm pilots, 12 mm deep).
- Optional: a 28 mm round speaker. It press-fits into the ring behind the lower grille (bore 28.4 mm).

## Assembly

1. Lay the board face down into the shell so the screen sits behind the window and the USB port points down into the chin. Screw it in with the four M2.5 screws. Snug is enough; the LCD floats 0.1 mm behind the front panel so the glass isn't pressed.
2. Plug the USB cable in, run it down through the chin and out through the notch at the bottom of the back cover. A straight micro-USB plug has about 40 mm of room below the board; a USB-C board works too because the whole chin is open.
3. If you're using a speaker, push it into the ring on the back cover and plug it into the board's speaker connector.
4. Screw the back cover on with the four M3 screws.

## Badge

The apple under the screen, bottom left, is a 0.6 mm deep inset (a plain apple with a stem and a leaf, drawn for this case). Paint it in stripes with a fine brush or a paint pen.

## Reset and boot buttons

The two holes near the top corner of the back cover line up with the board's two buttons. A straightened paperclip slides down the guide block and presses the button about 55 mm in. Which hole is reset and which is boot isn't confirmed yet; label them once the board is in hand.

The microSD slot sits on the board's left edge inside the case, so take the back cover off to get at the card.

## Board numbers this case is built on

| What | Value | Source |
|---|---|---|
| PCB outline | 50 × 86 mm, R4 corners | Manufacturer drawing `OriginalDocumentation/3-Structure_Diagram/Dimensions.png` in [witnessmenow/ESP32-Cheap-Yellow-Display](https://github.com/witnessmenow/ESP32-Cheap-Yellow-Display) |
| Mounting holes | 3.2 mm, 4 mm in from each edge, 42 × 78 mm spacing | Same drawing; confirmed in Havenview's CYD STEP model in the same repo (`3dModels/Havenview_CYD_CAD`) |
| Hole spacing, USB-C revision | 42 × 78.4 mm | Michał's USB-C enclosure STEP, [Printables 744864](https://www.printables.com/model/744864) |
| LCD module | 50 × 69.2 mm, centred on the PCB, glass 3.6 mm above the PCB | JC2432A028N datasheet (`OriginalDocumentation/4-Driver_IC_Data_Sheet`), height from Havenview's model |
| Active area | 43.2 × 57.6 mm, offset 2.75 mm from the PCB centre away from the USB end | JC2432A028N datasheet (3.05 mm from the module edge); Havenview's model agrees within 0.25 mm |
| Screen window | Active area + 0.5 mm each side | Datasheet recommends at least +0.3 mm |
| Micro-USB | Short edge, centre 9.3 mm off the board centreline, 2.5 mm deep under the PCB | Havenview's model, matches the manufacturer drawing |
| Reset/boot buttons | Back side, 9.4 and 13.4 mm from the end opposite the USB, 20.2 mm (Havenview) or 21.7 mm (744864) off centre | Both models; the guide holes sit in between at 21 mm |
| microSD slot | Back side, on a long edge, centre 38 mm from the USB end | Havenview's model, matches the drawing and the slot in 744864 |
| Speaker connector | Back side, 2-pin, near a long edge, about 28 mm from the USB end | Havenview's model |
| Tallest back-side parts | 4.95 mm below the PCB | Floor clearance in the 744864 back cover |

## Check against the real board

- Screen window position: hold the board behind the shell before screwing it down. If the window cuts into the picture, change `aa_off` or `win_m` in the design.
- Reset/boot hole positions, and which is which.
- Boss height: the LCD should sit just behind the front panel, not pressed against it and not rattling.
- Which USB connector your board has, and that the plug clears the bottom wall.
- Speaker size, if you use one.
