# Tiny Mac case: printing and assembly

A compact-Mac-shaped case for the ESP32-2432S028R "2USB" board (USB-C plus micro-USB), screen in landscape. It clips together: no screws, no glue. Print it in PLA.

Outside size: 103 W × 145 H × 116 D mm, plinth included. That's the original compact Mac's 1 : 1.40 : 1.12, scaled just big enough for the board and its cable.

![front](renders/render-front.png) ![three-quarter](renders/render-three-quarter.png)
![side](renders/render-side.png) ![back](renders/render-back.png)

## Files

| File | What it is |
|---|---|
| `3mf/housing.3mf` | Body: bezel, CRT well, chin, drafted sides, handle groove, plinth. Single colour |
| `3mf/back-panel.3mf` | Recessed back panel with vents, speaker grille, USB-C jack mount, and the RESET/BOOT buttons printed in place |
| `3mf/board-caps.3mf` | The four board caps, printed flat |
| `3mf/board-retention-test.3mf` | Five-minute test: one ledge with its pin standing up as in the housing, and one board cap |
| `3mf/stylus.3mf` | Printable stylus that lives in the silo (lying on its flat) |
| `3mf/button-silo-test.3mf` | Quick test, about 17 minutes: the button frame on its own (both pads, hinge arms, the funnel behind them and stalk stubs), 15 mm of the stylus silo, and a short stylus |
| `3mf/accents-dark.3mf` | Screen mask and badge, for a dark accent colour |
| `3mf/housing-2color.3mf` | Two-colour version: body on tool 1, badge and screen mask on tool 2 |
| `3mf/coupon.3mf` | Test-fit coupon: one panel hook and its catch, the USB-C jack mount, a scrap of panel with both buttons printed in place on short stalks, 15 mm of the stylus silo with a short stylus, the microSD mount (front-plate scrap with the slide-in rails and detents, plus a dummy card), and one board ledge with its cap |
| `stl/*.stl` | The same parts in assembled orientation (Z up = top of the Mac) |
| `tiny-mac-cyd.sc`, `tiny-mac-cyd.step` | SolidCraft design, and STEP for other CAD tools |
| `src/gen_build.py` | Writes the SolidCraft build script. Every dimension lives at the top of this file |
| `src/make3mf.py` | Turns the STLs into print-oriented 3MF plates with tool assignments |

The 3MF plates are already rotated for printing. The STLs aren't.

## Print settings

Prusa CORE One, 0.4 nozzle, Prusament PLA, 0.20mm SPEED profile, default perimeters (2), no brim, no supports.

| Plate | Orientation | Time | Filament |
|---|---|---|---|
| Housing | Front face down | 3h 32m | 156.0 g |
| Back panel | Outside face down, buttons and stalks included | 1h 53m | 38.2 g |
| Board caps | Flat | 2m | 0.3 g |
| Board-retention test | Pin standing up, cap flat | 5m | 0.8 g |
| Accents (mask + badge) | Flat | 6m | 2.5 g |
| Stylus | Lying on its flat side | 3m | 1.1 g |
| Test coupon | Hook, jack and button plates flat; catch, silo, SD mount and ledge upright; stylus lying on its flat | 45m | 14.9 g |
| Button and silo quick test | Button frame outside face down, silo upright, stylus on its flat | 17m | 4.6 g |

Numbers are from the PrusaSlicer 2.9.7 command line.

The slicer gives three warnings, and all three were there before this revision:

- **Bridging (housing):** the slicer flags "long bridging" on the housing. That's the side and top of the badge pocket, the floppy slot and the panel grooves, all under 15 mm, and PLA handles them fine.
- **Low bed adhesion (back panel):** this is the panel's own thin rim. It has always printed fine without a brim.
- **Low bed adhesion (coupon and stylus):** the small upright parts on the coupon (the catch, the silo and the button scrap), and the stylus, which is 86 mm long and only about 4 mm wide on the bed. Add a brim to the catch, the silo and both styluses if your plate's adhesion is marginal.
- **No brim round the button pads.** Each pad is an island inside the panel, held by its hinge arm, and a brim there would weld it to the panel. PrusaSlicer's default outer-only brim leaves the pads alone.

### Designed for a 0.4 mm nozzle

Every part is sized for a 0.4 mm nozzle at 0.2 mm layers, which is what the profile above prints (0.45 mm lines):

- **Walls** are whole lines: the housing shell is 1.8 mm (4 lines, and 9 layers where it's the front plate), and nothing load-bearing is under 0.9 mm (2 lines).
- **Thin features** (ribs, pins, hooks, lips, the button hinges) are at least 0.8 mm wide, so the slicer never drops them or prints them as a single wobbly line.
- **Print-in-place gaps** are at least 0.3 mm sideways and one layer (0.2 mm) vertically. The button slots are 0.6 mm, the stalks have 0.5 mm all round, and behind each pad is a 0.8 mm gap (4 layers) and then a 45-degree funnel, so nothing over a pad is a bridge. Those are sized for PETG, which fuses and sags more than PLA.
- **Sunk text and vents** are at least 0.4 mm wide. The R and B are bold, so their strokes are about 0.6 mm.
- **Heights** that matter land on 0.2 mm layers: the panel (2.4), the hinge arms (1.0), the gap behind the pads (0.8), the caps (2.0), the mask (0.8), the badge (0.6) and the stylus (3.2).

**Orientation:** the 3MF plates already have these. I checked each STL with a script that tries the six flat orientations and scores overhang and bed contact.

| Part | Print it | Why |
|---|---|---|
| Housing | Front face down | Least overhang. The board pins, SD rails and silo all stand up or lie flat in this pose |
| Back panel | Outside face down | Flat on the bed; the hooks and hinge arms lie in the layers, so they bend along the lines |
| Board caps | Flat | The crush ribs flex in the layer plane |
| Screen mask, badge | Flat | 0.8 mm and 0.6 mm plates |
| Stylus | Lying on its flat side, tab down | Layers run the length of it. A standing stylus snaps between layers |
| Button test | Outside face down | Same as the back panel |
| Coupon catch and silo | Front face down, like the housing | They test the housing's real layer direction, so they print the way the housing does, not the way the script would pick |
| Other coupon parts | As their full-size parts | |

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
- **Caps:** the four corner pins stand 2 mm proud of the PCB's back. A small printed cap (6.6 mm across, 2 mm thick) pushes onto each one. Its hole is 3.0 mm with three crush ribs that stand 0.15 mm into it and are 0.8 mm wide, so it grips the 2.8 mm pin by about 0.1 mm. Pressing on the screen pushes the board into the ledges, so the caps only have to stop it lifting. They print flat, so the only thing that flexes is the crush ribs, in the layer plane.
- **Screen fit:** the LCD presses the 0.8 mm screen mask against the back of the well, so the glass sits tight behind the window.
- **Removing it:** pry the four caps off with a fingernail or a small flat screwdriver and lift the board off its pins. The caps are reusable.

**Why caps and not something printed in place:** the pins grow out of the housing, which prints front face down. A latch or twist-lock there would need a part that bends across layer lines, and that's what broke the first time. The caps are separate, but they're four identical 2-minute discs, they come off for service, and nothing in the housing flexes.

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

- **Putting it on:** the panel snaps in with four cantilever hooks, two on the top edge and two on the bottom. Push it straight in through the back rim until all four click. The bottom hooks catch a groove in the floor. The top hooks catch behind the lip that the rounded top edge makes.
- **Why it's sized to the rim:** the housing's rounded back corners (5 mm at the sides, 3 mm along the top) make the back rim narrower than the seat behind it. The panel has to pass through that rim, so it's sized to the rim with 0.3 mm a side. Earlier panels were sized to the seat, so they were about 2 mm too wide a side to get in.
- **Hook design for PLA:**
  - Each arm is 13.5 mm long and 1.8 mm thick (4 lines). The bottom catches are 0.8 mm. The top ones are 1.0 mm, with a 60° back face so they hold behind the lip.
  - The arms lie flat in the print layers, so bending runs along the extrusions, not across them.
  - Snapping in strains the plastic about 0.7–1.1%, well under PLA's 2–3%.
- **Opening it:** for reflashing or service, put a flat screwdriver in the notch at the top centre of the back rim and lever the panel's top edge out. The catches have 45° lead-ins and 45° or 60° back faces, so it releases without breaking anything.

### Reset and boot

The board's RESET and BOOT switches are ordinary top-pressed 3 x 6 mm tact switches on the back of the PCB. They sit near the top-left corner as you face the screen and press toward the back panel. Two buttons bring them out to the back panel's upper corner (upper right as you face the back): round = RESET (R), square = BOOT (B), with a sunk bold letter beside each one.

![buttons](renders/render-buttons.png)

They print in place, as part of the back panel. Nothing to fit, nothing to lose:

- **Pad and hinge:** each button is a pad cut free of the panel by a 0.6 mm slot, hanging from a 13 mm arm that's 1.0 mm thick (5 layers) and 3.15 mm wide (7 lines). The arm is the living hinge. It lies in the panel's first five layers, so it bends along the extrusions, not across them. At full stroke it bends about 0.8%, well under PLA's 2%. It's soft: in PETG it adds only about 0.2 N to the switch's own click.
- **Stalk:** a 3 mm stalk runs from the back of each pad through the guide block on the panel to the switch, about 92 mm. The guide block's bore is 4.0 mm, so there's 0.5 mm of clearance all round. The two stalks share one slot-shaped bore, because a wall between two separate bores would be thinner than two lines. Each stalk is printed inside the bore, standing up from its pad, and the bore keeps it straight while it prints.
- **Travel:** the stalk rests 0.3 mm off the switch, so it clicks after about 0.55 mm. The pad has 1.4 mm of free travel in all.
- **What's behind the pad:** a 0.8 mm gap, then a 45-degree funnel that narrows to the stalk bore. The funnel prints as an ordinary 45-degree overhang, so nothing over the pad is a bridge. The pad's rim stops on the funnel at 1.4 mm, so a hard push lands on the panel. In practice the switch bottoms out first.
- **Return:** the hinge arm springs the pad back flush, and the switch's own spring helps.

The two pads share one cut-out with 0.7 mm between them, because the switches are only 4.3 mm apart.

After printing, press each button a few times to break any stray strands in the slots. If one sticks, run a craft knife round its slot.

**Tuning:** the gap depends on the real switch height. At the top of `src/gen_build.py`:
- `sw_h` is the switch's height above the PCB back, actuator included. It's 2.5 mm from the photo; measure it.
- `gap` is the rest gap, 0.3 mm.
- `btn_x` and `btn_z` are the actuator centres.

Print `3mf/button-silo-test.3mf` first (16 minutes). It's the button frame on its own, with both buttons printed in place on stalk stubs, so you can check that they print free and how the hinges feel. The full coupon adds a longer guide so you can check the click on the real switch.

If a button won't reach the switch, lower `gap` or raise `sw_h`. If it's held pressed at rest, do the opposite.

**What the PETG tests taught us** (both on the HT90):
- **First print:** too stiff and too tight. The hinge arm went from 10 x 1.2 mm to 13 x 1.0 mm (about four times softer) and the stalks got 0.5 mm of clearance.
- **Second print:** the pads printed clean but wouldn't move at all. The gap behind them had a flat ceiling only 1 mm above the pads, and it was one 16 mm bridge across both pockets, so in PETG it sagged onto the pads and welded them. That ceiling is now the 45-degree funnel. The same print also had a modelling bug: the cut that joins the two stalk bores ran after the stalks were added, and trimmed each stalk to half its width. All the cuts now run before the stalks go in.

### microSD card in the floppy slot

A UCTRONICS-style microSD extension puts the card where the floppy went. The config file (`tinymac.cfg`) and the disk images live on that card.

- **Where it sits:** the 28 x 28 mm remote board lies flat behind the floppy slot, socket facing forward. The socket mouth sits in a pocket in the front plate, so a latched card ends about 1 mm behind the front face, inside the slot. Push it with a fingernail to latch or release it, then pull it out by its end. The slot keeps the floppy-slot look: a 26 mm recess with the card opening in its middle.
- **Mount:** the board slides into a pocket from behind. A shelf grows from the inside of the front plate, with a C-shaped rail down each side: the board's edges run under 1.2 mm-deep, 1.35 mm-thick lips with 0.2 mm side play and 0.35 mm of headroom. It goes in until its front edge stops in the front plate's pocket. Two 0.45 mm domes on the shelf then click into the board's two corner holes and hold it there. No clips, no glue, no screws.
- **Printing it:** the housing prints front face down, so the rails stand upright in print and need no supports.

![SD rails](renders/render-floppy-sd.png)
- **Cable:**
  - The plug end goes into the CYD's TF slot, which is on the board's bottom long edge in landscape and opens downward, a little right of centre. The plug hangs straight down below the board.
  - From the plug, the ribbon drops through a guide channel on the inside of the front plate, folds gently over toward the back of the remote board, and plugs into its connector from behind.
  - There's about 50 mm of spare ribbon. Let it form a loose loop behind the remote board, and don't crease it.
  - It stays well clear of the USB-C ribbon, the button stalks, the stylus silo and the snap hooks.
- **Measure these when it arrives:** the board's hole diameter (`sd_hole`, 2.7 mm estimated) and hole positions (`sd_holes`, estimated at two opposite corners 3.5 mm in), plus the socket position along the edge (`sd_sock_u`). They're all at the top of `src/gen_build.py`. Print the coupon's SD section with the real board and a card to check the slide-in fit, the detent click and the latch travel before printing the housing.

**Assembly order**
1. Slide the remote board into its rails from behind, socket first and components up, until both detents click into its holes.
2. Plug the ribbon into the remote board, then the plug into the CYD's TF slot.
3. Lay the CYD on its ledges with the pins through its corner holes, and push on the four board caps.
4. Route the ribbon down the guide channel, then fit the USB-C cable and the back panel.

### Stylus

A silo for the stylus is built into the housing at the back-left corner (as you face the screen), entered from the top just in front of the handle groove's end. You can't see it from the front, and it stays clear of the board, the ribbon, the button stalks and the snap hooks.

- **Bore:** 5.0 mm across and 85 mm deep below a 6.6 mm, 5 mm-deep seat for the knob. That's 0.5 mm more than the 4.5 mm stylus, so it slides in and out in PLA or PETG. In the housing's print orientation (front face down) the bore lies horizontal, so it has a teardrop top that points up in print. The tube has a 45-degree keel down to the side wall, so it prints without supports.
- **Retention:** no friction along the bore. Two short bumps, one each side just under the seat, stand 0.35 mm in and catch a 4.5 mm stylus by 0.1 mm a side over 2 mm. That's a light click, enough that it doesn't fall out when the Mac is tipped.
- **Getting it out:** the knob sits flush, with a 6 mm-deep, 9 mm-wide finger scoop on one side of it. A fingertip goes in beside the knob, and a fingernail catches the groove round the knob or the tab, and lifts it out. The scoop has 45-degree roofs, so it prints without supports in the housing's orientation. The top of the tube is widened there so the scoop keeps at least 1 mm of wall round it. (The other side of the knob is the case wall, so there's no room for a pinch.)

**Printed stylus:** `3mf/stylus.3mf` is an original design that fits the silo: a 6 mm knob, 5 mm long, that sits flush in the top, a 4.5 mm body, and a short cone down to a 1.5 mm-radius rounded tip.

- **It prints lying down.** A stylus printed standing up has its layer lines across it, and it snaps between them. Lying flat, every line runs the length of it.
- **The flat:** the whole stylus is cut flat 0.95 mm below its axis, so it's a D in section, 3.2 mm tall. The flat sits on the bed, so it doesn't roll and needs no supports. The flat is shallow enough that nothing under the round part overhangs more than 45 degrees, tip included.
- **The knob:** a 0.8 mm groove, 0.6 mm deep, runs round it 2 mm below the top for a fingernail. A 1.4 mm tab at the top sits over the finger scoop, which keeps the flat facing the front, so the two detent bumps always meet the round sides.
- **Printing:** lay it on its flat (the 3MF already does), and add a brim, since it's long and narrow on the bed. Before using it on the screen, smooth the tip with fine sandpaper (or a quick pass of a heat gun) so it can't scratch the resistive panel. For a softer touch, print the tip in PETG or TPU.

**The CYD's own stylus:** the bore is still round, so a round stylus fits as before. The defaults assume a DS-style stylus about 4.5 mm across and 75–90 mm long. Measure the real one when the board's accessories arrive and change `stylus_bore` (aim for the stylus diameter plus 0.5) and `stylus_depth` at the top of `src/gen_build.py`. Then print the quick test's silo before the housing.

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
| Panel through the back rim | 0.3 mm at the bottom, about 0.4 at the top and 0.45 at the sides |
| Board pins in holes | 0.2 mm per side |
| Mask holes over the ledges | 0.2 mm per side |
| Board caps on pins | 0.1 mm grip (3.0 mm hole, three 0.15 mm ribs on a 2.8 mm pin) |
| Button pads in their slots | 0.6 mm per side |
| Button stalks in the guide bore | 0.5 mm per side |
| Stylus in the silo | 0.5 mm on the diameter, plus two 0.1 mm detent bumps |
| microSD board in its rails | 0.2 mm per side, 0.35 mm under the lips, 0.45 mm detents |
| Jack pocket | 0.15 mm, plus 0.2 mm crush ribs |
| Badge (single colour) | 0.1 mm per side via XY size compensation (press fit) |

## Changed in this revision

- **Bigger case:** the case grew from 78 × 142 × 70 to 103 × 145 × 116 to match the compact Mac's proportions. The screen is now landscape.
- **USB-C mounting holes:** the board ledges now use the 78.4 mm hole spacing of the USB-C board.
- **No screws:** four snap hooks hold the back panel, and the board sits on four pins with push-on caps. The flex clips broke in the first test print, so they're gone.
- **Screen mask:** it's a new separate part. It gives the screen its dark border and presses the glass tight.
- **USB:** USB now leaves through a panel jack on the back, fed by the flat cable, instead of a cable straight out of the board.
- **Print in place:** the RESET/BOOT buttons print as part of the back panel on living hinges, and the microSD board slides into rails with detents. The plungers, their clips and the two SD U-clips are gone.
- **0.4 mm nozzle pass:** every wall, rib, gap and label is now sized to whole 0.45 mm lines and 0.2 mm layers (see "Designed for a 0.4 mm nozzle"). The housing shell went from 2.0 to 1.8 mm. The outside size didn't change.
- **Stylus prints flat:** it's now D-shaped with a key tab and prints lying down, so the layers run along it.
- **Looser for PETG:** after the HT90 PETG test the buttons got softer hinges, more stalk clearance and more travel, and the stylus silo lost its friction ribs for 0.5 mm clearance, a light detent and a finger scoop. After the second PETG test, the gap behind the pads became a 45-degree funnel (no bridge to sag onto them), the stalks are whole again, the rest gap is 0.3 mm, and the stylus got a grooved knob in a deeper scoop. There's a 17-minute quick test for both.

## Check against the real board and cable

- USB-C port position along the short edge, and whether the receptacle sticks out past the PCB edge. The flange has about 1.2 mm to spare before the wall.
- That the board caps grip and come off cleanly. Print the board-retention test first.
- That the button stalks land on the RESET and BOOT actuators, and the switch height (`sw_h`). Print the quick test first, and check both pads print free.
- The female overmould's real width, thickness, length and shoulder. Print the coupon first.
- The included stylus's diameter and length, against `stylus_bore` and `stylus_depth`.
- The microSD remote board's hole size and positions and socket position (`sd_hole`, `sd_holes`, `sd_sock_u`), and that a card latches and ejects through the slot.
- That the 100 mm ribbon reaches the jack with a little slack.
- That the screen window frames the picture with an even dark border. If it's off, change `margin` in `src/gen_build.py`.
