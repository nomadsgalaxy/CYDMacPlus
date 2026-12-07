# Tiny Mac case: printing and assembly

A compact-Mac-shaped case for the ESP32-2432S028R "2USB" board (USB-C plus micro-USB), screen in landscape. It clips together: no screws, no glue. Print it in PLA.

Outside size: 103 W × 145 H × 116 D mm, plinth included. That's the original compact Mac's 1 : 1.40 : 1.12, scaled just big enough for the board and its cable.

![front](renders/render-front.png) ![three-quarter](renders/render-three-quarter.png)
![side](renders/render-side.png) ![back](renders/render-back.png)

## Files

| File | What it is |
|---|---|
| `3mf/housing.3mf` | Body: bezel, CRT well, chin, drafted sides, handle groove, plinth. Single colour |
| `3mf/back-panel.3mf` | Recessed back panel with vents, speaker grille, USB-C jack mount and the RESET/BOOT button guide |
| `3mf/buttons.3mf` | RESET and BOOT plungers (standing, head down) and their snap clips, plus the two microSD board clips and the four board caps |
| `3mf/board-retention-test.3mf` | Five-minute test: one ledge with its pin standing up as in the housing, and one board cap |
| `3mf/stylus.3mf` | Printable stylus that lives in the silo (standing, cap down) |
| `3mf/accents-dark.3mf` | Screen mask and badge, for a dark accent colour |
| `3mf/housing-2color.3mf` | Two-colour version: body on tool 1, badge and screen mask on tool 2 |
| `3mf/coupon.3mf` | Test-fit coupon: one panel hook and its catch, the USB-C jack mount, a scrap of panel with both buttons, short plungers and clips, 25 mm of the stylus silo with a short stylus, the microSD mount (front-plate scrap, shelf, pins, both clips, a dummy card), and one board ledge with its cap |
| `stl/*.stl` | The same parts in assembled orientation (Z up = top of the Mac) |
| `tiny-mac-cyd.sc`, `tiny-mac-cyd.step` | SolidCraft design, and STEP for other CAD tools |
| `src/gen_build.py` | Writes the SolidCraft build script. Every dimension lives at the top of this file |
| `src/make3mf.py` | Turns the STLs into print-oriented 3MF plates with tool assignments |

The 3MF plates are already rotated for printing. The STLs aren't.

## Print settings

Prusa CORE One, 0.4 nozzle, Prusament PLA, 0.20mm SPEED profile, default perimeters (2), no brim, no supports.

| Plate | Orientation | Time | Filament |
|---|---|---|---|
| Housing | Front face down | 3h 40m | 168.6 g |
| Back panel | Outside face down | 1h 50m | 37.0 g |
| Buttons, SD clips, board caps | Plungers standing head down, clips and caps flat | 20m | 2.3 g |
| Board-retention test | Pin standing up, cap flat | 5m | 0.8 g |
| Accents (mask + badge) | Flat | 7m | 2.5 g |
| Stylus | Standing, cap down | 11m | 1.5 g |
| Test coupon | Hook, jack and button plates flat, catch, silo, SD mount, ledge and plungers upright | 46m | 16.3 g |

Numbers are from the PrusaSlicer 2.9.7 command line.

- **Bridging warning:** the slicer flags "long bridging" on the housing. That's the side and top of the badge pocket, the floppy slot and the panel grooves, all under 15 mm, and PLA handles them fine.
- **Coupon catch:** the slicer suggests a brim on the coupon's catch, because it stands upright and is small. Add one to that part only if your plate's adhesion is marginal. Do add a brim to the two 94 mm plungers on the buttons plate: they're 3 mm rods standing on a 6 mm head. The same goes for the 86 mm stylus.

### Accent colour, single extruder

The mask and the badge are separate small parts. Print `accents-dark.3mf` in black or dark grey: that's the only colour change, and it happens between plates, so there's no M600.

The badge is the exact shape of its pocket, so in PrusaSlicer set XY size compensation to -0.1 mm on that object to get a press fit, then press it in from the front. The mask drops into the well from the inside before the board goes in.

### Accent colour, multi-material

`housing-2color.3mf` puts the body on tool 1 and the badge and mask on tool 2. The badge is the housing's first three layers (0.6 mm). The mask is a separate 0.8 mm object on the same plate. So the second colour only shows up in the first five layers, and purge stays small.

- **CORE One INDX:** set up for the INDX 4T. The housing is 115.8 mm tall as printed, which is under the INDX profile's height limit. I measured that limit at about 123.6 mm in PrusaSlicer 2.9.7. An earlier, bigger version of this case didn't fit.
- **Original Prusa XL:** the 2T or 5T works too. Open the 3MF and switch the printer.
- **Not measured:** time and purge for the two-colour job. The PrusaSlicer 2.9.7 command line ignored the per-part tool assignments in every test, even on a two-cube test file, so it printed everything with tool 1. The assignments are saved in the 3MF, and PrusaSlicer reads them back. Slice it in the GUI and check the preview shows the badge and mask in tool 2 before printing.

## How it goes together

### Board

- **Ledges and pins:** the board sits face-down on four ledges behind the screen. Ø2.8 mm pins go through its 3.2 mm corner holes, so it can't slide.
- **Caps:** the four corner pins stand 2 mm proud of the PCB's back. A small printed cap (6.5 mm across, 2 mm thick) pushes onto each one. Its hole is 3.0 mm with three 0.15 mm crush ribs, so it grips the 2.8 mm pin by about 0.1 mm. Pressing on the screen pushes the board into the ledges, so the caps only have to stop it lifting. They print flat, so the only thing that flexes is the crush ribs, in the layer plane.
- **Screen fit:** the LCD presses the 0.8 mm screen mask against the back of the well, so the glass sits tight behind the window.
- **Removing it:** pry the four caps off with a fingernail or a small flat screwdriver and lift the board off its pins. The caps are reusable.

This replaces the three flex clips from the first test print. They broke: they were thin cantilevers along the board edge, and the housing prints front face down, so their arms were built across layer lines and snapped there. The pins now stand upright in print, short and thick, and nothing in the housing has to bend.

**Testing it:** print `3mf/board-retention-test.3mf` (5 minutes). It has one ledge with its pin standing up exactly as it prints in the housing, plus one cap printed flat. Push the cap on and check it grips and pries off. If it's too tight, open the cap hole in `board_cap()` in `src/gen_build.py`. If it's too loose, make the ribs bigger.

### USB-C cable

This is set up for the 100 mm flat cable: a 90° USB-C male plug on one end and a USB-C female socket on the other.

1. **Plug in the 90° end.** Plug the right-angle end into the board's USB-C port with the metal flange flat against the board edge. The ribbon has to leave the flange heading toward the back of the case, away from the screen. If it points toward the screen, unplug it, turn the plug over (USB-C is reversible) and plug it back in.
2. **Run the ribbon.** It runs straight back, lying flat against the inside of the right wall (right as you face the screen). Tuck it under the two small lips just behind the bezel. From there it angles in toward the jack and twists a quarter turn so the socket sits horizontal.
3. **Fit the socket.** Push the female end into the jack pocket on the back panel from the inside until both latches click behind it. The metal shell pokes through to sit flush with the outside, and the black overmould's shoulder bears on the wall. That wall takes the pull when a cable comes out. The two latches take the push when a cable goes in, and they bear on the overmould, not the ribbon.
4. **Taking it out.** Lift both latch tongues with a small flat screwdriver through their slits and slide the socket back out.

**Socket position:** the jack is on the back, right of centre at the port's height, not centred down low like the original's ports. With 100 mm of cable the ribbon only reaches about 12 mm off the straight line from the port to the back panel. A 150-200 mm version of the same cable would let the jack move to the bottom centre, and that's a two-number change in `src/gen_build.py` (`JX`, `JZ`).

**Overmould size:** my numbers come from the listing photo: 12.0 W × 4.6 T × 20.0 L, with 1.5 mm of metal shell in front of the overmould. Measure the real one and change `jack_w`, `jack_t`, `jack_l` and `shoulder` at the top of `src/gen_build.py`. Then reprint the coupon (20 minutes) before the back panel. The pocket has 0.15 mm clearance and six 0.2 mm crush ribs.

### Back panel

- **Putting it on:** the panel snaps in with four cantilever hooks, two on the top edge and two on the bottom. Hook the bottom edge in first, then press the top until it clicks.
- **Hook design for PLA:**
  - Each arm is 13.5 mm long and 1.6 mm thick, with a 0.8 mm catch.
  - The arms lie flat in the print layers, so bending runs along the extrusions, not across them.
  - Snapping in strains the plastic about 0.6–1%, well under PLA's 2–3%.
- **Opening it:** for reflashing or service, put a flat screwdriver in the notch at the top centre of the back rim and lever the panel's top edge out. The catches have 45° faces on both sides, so it releases without breaking anything.

### Reset and boot

The board's RESET and BOOT switches are ordinary top-pressed 3 x 6 mm tact switches on the back of the PCB. They sit near the top-left corner as you face the screen and press toward the back panel. Two printed plungers bring them out to the back panel's upper corner (upper right as you face the back): round = RESET (R), square = BOOT (B), with the letters sunk 0.6 mm above each one.

- **Recessed:** the heads sit 0.5 mm below the panel surface in their own round and square pockets, so a hand or the desk can't bump them.
- **Guided:** each plunger runs about 94 mm in a bore with 0.2 mm clearance per side through a guide block on the panel. The heads are a little off-centre on their shafts so the two pockets keep a wall between them, even though the switches are only 4.3 mm apart.
- **Hard stop:** pressing moves the plunger 0.4 mm to touch the switch, 0.25 mm to click it, then 0.2 mm more before the head bottoms out in its pocket. A hard push lands on the panel, not the switch.
- **Captive:** a snap clip slides sideways onto a 2 mm neck just inside the guide block's inner end. The head stops it falling inward and the clip stops it falling out.
- **Return:** the switch's own spring pushes the plunger back. At rest the clip sits against the guide block with the tip 0.4 mm off the switch.

Fitting them: with the back panel off, push each plunger in from the outside, round into the round pocket and square into the square one. Then slide its clip onto the neck from the outer edge until it snaps.

**Tuning:** the gap depends on the real switch height. At the top of `src/gen_build.py`:
- `sw_h` is the switch's height above the PCB back, actuator included. It's 2.5 mm from the photo; measure it.
- `gap` is the rest gap, 0.4 mm.
- `btn_x` and `btn_z` are the actuator centres.

Print the coupon first. It has a scrap of panel with both pockets, 15 mm of guide, short plungers and clips, so you can check the click, the fit and the head depth in under half an hour. If a button won't reach the switch, lower `gap` or raise `sw_h`. If it's held pressed at rest, do the opposite.

### microSD card in the floppy slot

A UCTRONICS-style microSD extension puts the card where the floppy went. The config file (`tinymac.cfg`) and the disk images live on that card.

- **Where it sits:** the 28 x 28 mm remote board lies flat behind the floppy slot, socket facing forward. The socket mouth sits in a pocket in the front plate, so a latched card ends about 1 mm behind the front face, inside the slot. Push it with a fingernail to latch or release it, then pull it out by its end. The slot keeps the floppy-slot look: a 26 mm recess with the card opening in its middle.
- **Mount:** the board sits on a shelf that grows from the inside of the front plate. Two pins go through its corner holes, and two snap-on U-clips pinch board and shelf together, one at the back edge and one at the right edge. The pins have flattened teardrop tops so they print without supports, and the clips print flat. No glue, no screws.
- **Cable:**
  - The plug end goes into the CYD's TF slot, which is on the board's bottom long edge in landscape and opens downward, a little right of centre. The plug hangs straight down below the board.
  - From the plug, the ribbon drops through a guide channel on the inside of the front plate, folds gently over toward the back of the remote board, and plugs into its connector from behind.
  - There's about 50 mm of spare ribbon. Let it form a loose loop behind the remote board, and don't crease it.
  - It stays well clear of the USB-C ribbon, the button plungers, the stylus silo and the snap hooks.
- **Measure these when it arrives:** the board's hole diameter (`sd_hole`, 2.7 mm estimated) and hole positions (`sd_holes`, estimated at two opposite corners 3.5 mm in), plus the socket position along the edge (`sd_sock_u`). They're all at the top of `src/gen_build.py`. Print the coupon's SD section with the real board and a card to check the latch travel before printing the housing.

**Assembly order**
1. Seat the remote board on the shelf, socket first, with its pins through the holes, and push on the two SD clips.
2. Plug the ribbon into the remote board, then the plug into the CYD's TF slot.
3. Lay the CYD on its ledges with the pins through its corner holes, and push on the four board caps.
4. Route the ribbon down the guide channel, then fit the USB-C cable and the back panel.

### Stylus

A silo for the stylus is built into the housing at the back-left corner (as you face the screen), entered from the top just in front of the handle groove's end. You can't see it from the front, and it stays clear of the board, the ribbon, the button plungers and the snap hooks.

- **Bore:** 4.8 mm across and 85 mm deep below a 6.6 mm seat for the cap. In the housing's print orientation (front face down) the bore lies horizontal, so it has a teardrop top that points up in print. The tube has a 45-degree keel down to the side wall, so it prints without supports.
- **Retention:** three friction ribs stand 0.25 mm into the top 12 mm of the bore and grip a 4.5 mm stylus, so it stays put when the Mac is tipped.
- **Getting it out:** a small finger notch beside the seat lets you catch the cap and pull.

**Printed stylus:** `3mf/stylus.3mf` is an original design that fits the silo: a 6 mm cap that sits flush in the top, a 4.5 mm body, and a short cone down to a 1.5 mm-radius rounded tip. Print it standing, cap down, with a brim. Before using it on the screen, smooth the tip with fine sandpaper (or a quick pass of a heat gun) so it can't scratch the resistive panel. For a softer touch, print the tip in PETG or TPU.

**The CYD's own stylus:** the defaults assume a DS-style stylus about 4.5 mm across and 75–90 mm long. Measure the real one when the board's accessories arrive and change `stylus_bore` (bore before the ribs; aim for the stylus diameter plus 0.3) and `stylus_depth` at the top of `src/gen_build.py`. Then print the coupon's 25 mm silo test before the housing.

### Speaker (optional)

A 28 mm round speaker press-fits into the ring behind the lower-left grille, as seen from the back. Its lead has to reach the board's SPEAK connector, which is near the board's top edge, about 18 mm right of the screen centre.

## What to buy

- ESP32-2432S028R, 2USB revision (USB-C plus micro-USB)
- Flat USB-C extension, 100 mm: 90° male to female, 5.6 × 0.6 mm ribbon
- Optional: a 28 mm round speaker with a 1.25 mm JST plug
- microSD extension, UCTRONICS-style: microSD plug, about 100 mm FFC, 28 x 28 mm push-push socket board

## Badge

The badge comes from a logo file you supply. It isn't in the repo, and `case/badge/` is in `.gitignore` so it never gets committed. Without a file you get a plain 7.5 x 9 mm plate.

1. Put your SVG at `case/badge/logo.svg`, or pass its path as the second argument in the next step. It should be a filled outline. Holes are fine.
2. Run `python3 src/gen_build.py <build.json> [path/to/logo.svg]`. It scales the logo to 9 mm tall, keeps the aspect ratio, centres it bottom-left on the chin, sinks a 0.6 mm pocket into the housing and makes the `BadgeAccent` body that fills it.
3. In SolidCraft, start a new design and run `<build.json>` with the batch tool. Export `Housing` and `BadgeAccent` as STL into `stl/`.
4. Run `python3 src/make3mf.py stl 3mf`, then slice.

The committed STLs and 3MFs have the blank plate.

## Board numbers this case is built on

| What | Value | Source |
|---|---|---|
| PCB | 50 × 86 mm, R4 corners | Manufacturer drawing, `OriginalDocumentation/3-Structure_Diagram/Dimensions.png` in [witnessmenow/ESP32-Cheap-Yellow-Display](https://github.com/witnessmenow/ESP32-Cheap-Yellow-Display) |
| Mounting holes | Ø3.2 mm, 42 × 78.4 mm on the 2USB board (42 × 78 on the original) | Drawing gives Ø3.2 and the original spacing; 78.4 is from Michał's USB-C enclosure STEP, [Printables 744864](https://www.printables.com/model/744864) |
| Active area | 43.2 × 57.6 mm, 2.75 mm off the PCB centre away from the ports | JC2432A028N datasheet in the same repo, confirmed by Havenview's CYD STEP model (`3dModels/Havenview_CYD_CAD`) |
| LCD stack | 3.6 mm from PCB face to glass | Havenview's model |
| USB-C and micro-USB | Short edge; USB-C about 1.8 mm off the board centreline, micro-USB about 12.5 mm, P5 header about 8.5 mm the other way | Measured off Anthony's photo (`board-photo-2usb.png`), about ±0.7 mm |
| RESET and BOOT | Top-pressed 3 x 6 mm tact switches; actuators at about 32.9 and 28.7 mm from the board centre toward the antenna end, about 17.7 mm off the centreline (19.0 used, inside the 3.5 mm-long actuator) | Anthony's photo, cross-checked against Havenview's model |
| Light sensor (front) | Antenna end, beside the LCD | Havenview's model; the ledges stay clear of it |
| Back-side parts | Up to 4.95 mm tall | Floor clearance in the 744864 back cover |

## Fit and tolerances

Designed for a 0.4 nozzle at 0.2 mm:

| Joint | Clearance |
|---|---|
| Panel to opening | At least 0.4 mm per side |
| Board pins in holes | 0.2 mm per side |
| Mask holes over the ledges | 0.2 mm per side |
| Board caps on pins | 0.1 mm grip (3.0 mm hole, three 0.15 mm ribs on a 2.8 mm pin) |
| Jack pocket | 0.15 mm, plus 0.2 mm crush ribs |
| Badge (single colour) | 0.1 mm per side via XY size compensation (press fit) |

## Changed in this revision

- **Bigger case:** the case grew from 78 × 142 × 70 to 103 × 145 × 116 to match the compact Mac's proportions. The screen is now landscape.
- **USB-C mounting holes:** the board ledges now use the 78.4 mm hole spacing of the USB-C board.
- **No screws:** four snap hooks hold the back panel, and the board sits on four pins with push-on caps. The flex clips broke in the first test print, so they're gone.
- **Screen mask:** it's a new separate part. It gives the screen its dark border and presses the glass tight.
- **USB:** USB now leaves through a panel jack on the back, fed by the flat cable, instead of a cable straight out of the board.

## Check against the real board and cable

- USB-C port position along the short edge, and whether the receptacle sticks out past the PCB edge. The flange has about 1.2 mm to spare before the wall.
- That the board caps grip and come off cleanly. Print the board-retention test first.
- That the plungers land on the RESET and BOOT actuators, and the switch height (`sw_h`). Print the coupon first.
- The female overmould's real width, thickness, length and shoulder. Print the coupon first.
- The included stylus's diameter and length, against `stylus_bore` and `stylus_depth`.
- The microSD remote board's hole size and positions and socket position (`sd_hole`, `sd_holes`, `sd_sock_u`), and that a card latches and ejects through the slot.
- That the 100 mm ribbon reaches the jack with a little slack.
- That the screen window frames the picture with an even dark border. If it's off, change `margin` in `src/gen_build.py`.
