# Tiny Mac case: printing and assembly

A compact-Mac-shaped case for the ESP32-2432S028R "2USB" board (USB-C plus micro-USB), screen in landscape. It clips together, apart from four M3 screws that hold the board. No glue. Print it in PLA.

Outside size: 103 W × 145 H × 116 D mm, plinth included. That's the original compact Mac's 1 : 1.40 : 1.12, scaled just big enough for the board and its cable.

![front](renders/render-front.png) ![three-quarter](renders/render-three-quarter.png)
![side](renders/render-side.png) ![back](renders/render-back.png)

## Files

| File | What it is |
|---|---|
| `3mf/housing.3mf` | Body: bezel, CRT well, chin, drafted sides, handle groove, plinth. Single colour |
| `3mf/back-panel.3mf` | Recessed back panel with vents, speaker grille and cradle, plug hole and zip-tie saddle for the USB-C cable, two locating pins, stiffening ribs, the RESET/BOOT buttons printed in place, and the hole and sleeve the stylus rests in |
| `3mf/screw-boss-test.3mf` | Quick test, about 9 minutes: a scrap of front plate with two board bosses, printed front face down like the housing. Drive an M3 screw into one before you print the whole housing |
| `3mf/sd-mount-test.3mf` | Quick test, about 25 minutes: a scrap of front plate with the floppy slot, plus the whole microSD rail mount, printed front face down like the housing. Slide the real board in with a card before you print the whole housing |
| `3mf/button-holder-test.3mf` | Quick test, about 13 minutes: the button frame on its own (both pads, hinge arms, the funnel behind them and stalk stubs), and the stylus holder scrap |
| `3mf/holder-test.3mf` | Quick test, about 7 minutes: a 16 mm square of back panel with the stylus hole, lead-in and sleeve, printed like the panel. Push the CYD's stylus in and check it stops on its fin, holds, and pulls out easily |
| `3mf/accents-dark.3mf` | Screen mask and badge, for a dark accent colour |
| `3mf/housing-2color.3mf` | Two-colour version: body on tool 1, badge and screen mask on tool 2 |
| `3mf/corner-test.3mf` | Quick test, about 15 minutes: the panel's cable corner (plug hole, zip-tie saddle, one bottom hook and a locating pin) and its catch (a scrap of floor with the hook's groove, a stop and the pin's socket). Push them together before you print the whole panel |
| `3mf/coupon.3mf` | Test-fit coupon: the corner test, a scrap of panel with both buttons printed in place on short stalks, the stylus holder scrap, the microSD mount (the same scrap as `sd-mount-test.3mf`, plus a dummy card), and the two screw bosses |
| `stl/*.stl` | The same parts in assembled orientation (Z up = top of the Mac) |
| `tiny-mac-cyd.sc`, `tiny-mac-cyd.step` | SolidCraft design, and STEP for other CAD tools |
| `src/gen_build.py` | Writes the SolidCraft build script. Every dimension lives at the top of this file |
| `src/make3mf.py` | Turns the STLs into print-oriented 3MF plates with tool assignments |

The 3MF plates are already rotated for printing. The STLs aren't.

## Print settings

Prusa CORE One, 0.4 nozzle, Prusament PLA, 0.20mm SPEED profile, default perimeters (2), no brim, no supports.

| Plate | Orientation | Time | Filament |
|---|---|---|---|
| Housing | Front face down | 3h 28m | 153.5 g |
| Back panel | Outside face down, buttons, stalks, stylus sleeve, ribs, cable saddle and speaker cradle included | 1h 56m | 38.5 g |
| Corner test | Panel scrap outside face down; catch front face down, like the housing | 15m | 4.0 g |
| Screw boss test | Front face down, like the housing | 9m | 1.7 g |
| microSD mount test | Front face down, like the housing | 25m | 3.3 g |
| Accents (mask + badge) | Flat | 6m | 2.5 g |
| Test coupon | Corner panel scrap, button and holder plates flat; corner catch, SD mount and screw bosses upright | 45m | 13.7 g |
| Button and holder quick test | Both outside face down | 13m | 3.3 g |
| Stylus holder test | Outside face down, like the panel | 7m | 1.2 g |

Numbers are from the PrusaSlicer 2.9.7 command line. The screw boss test is from the CORE One HF0.4 profile, the rest from the plain 0.4 one.

The slicer gives three warnings, and all three were there before this revision:

- **Bridging (housing):** the slicer flags "long bridging" on the housing. That's the side and top of the badge pocket and the panel grooves, all under 15 mm, and PLA handles them fine.
- **Low bed adhesion (back panel):** this is the panel's own thin rim. It has always printed fine without a brim.
- **Low bed adhesion (coupon and quick test):** the small parts on the coupon and the corner test (the corner catch and the button scrap) and the button test. Add a brim to those if your plate's adhesion is marginal, but not round the button pads (below).
- **No brim round the button pads.** Each pad is an island inside the panel, held by its hinge arm, and a brim there would weld it to the panel. PrusaSlicer's default outer-only brim leaves the pads alone.

### Designed for a 0.4 mm nozzle

Every part is sized for a 0.4 mm nozzle at 0.2 mm layers, which is what the profile above prints (0.45 mm lines):

- **Walls** are whole lines: the housing shell is 1.8 mm (4 lines, and 9 layers where it's the front plate), and nothing load-bearing is under 0.9 mm (2 lines).
- **Thin features** (ribs, pins, hooks, lips, the button hinges) are at least 0.8 mm wide, so the slicer never drops them or prints them as a single wobbly line.
- **Print-in-place gaps** are at least 0.3 mm sideways and one layer (0.2 mm) vertically. The button slots are 0.6 mm, the stalks have 0.5 mm all round, and behind each pad is a 0.8 mm gap (4 layers) and then a 45-degree funnel, so nothing over a pad is a bridge. Those are sized for PETG, which fuses and sags more than PLA.
- **Sunk text and vents** are at least 0.4 mm wide. The R and B are bold, so their strokes are about 0.6 mm.
- **Heights** that matter land on 0.2 mm layers: the panel (2.4), the hinge arms (1.0), the gap behind the pads (0.8), the mask (0.8) and the badge (0.6).

**Orientation:** the 3MF plates already have these. I checked each STL with a script that tries the six flat orientations and scores overhang and bed contact.

| Part | Print it | Why |
|---|---|---|
| Housing | Front face down | Least overhang. The board bosses, their pilot holes and the SD rails stand up or lie flat in this pose |
| Back panel | Outside face down | Flat on the bed; the hooks and hinge arms lie in the layers, so they bend along the lines |
| Screen mask, badge | Flat | 0.8 mm and 0.6 mm plates |
| Button test | Outside face down | Same as the back panel |
| Corner test catch, screw boss test | Front face down, like the housing | They test the housing's real layer direction, so they print the way the housing does, not the way the script would pick |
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

- **Bosses:** the board sits face-down on four round bosses behind the screen, 6.5 mm across. An M3 screw goes through each of its 3.2 mm corner holes into a 2.5 mm pilot hole in the boss.
- **Screws:** four M3x6 thread-forming screws for plastic, pan or button head. Plain M3 machine screws work too; they cut their own thread in the pilot. M3x8 is the longest that fits: it goes 6.4 mm into the boss and the pilot is 6.8 mm deep. Snug them up and stop. PLA strips if you keep going.
- **Pilot size:** `cap_pilot` at the top of the board bosses in `src/gen_build.py`. It's 2.5 mm for PLA. For PETG, which is softer and closes up holes a little more, use 2.6.
- **Why 6.8 mm deep and not more:** the board sits 2.75 mm off centre, so the two left-hand holes (as you face the screen) are close to the 45-degree bevel of the screen well. At 6.8 mm there's 0.9 mm of plastic left between the bottom of the hole and the bevel, two lines. Deeper and it starts to show through.
- **Printing them:** the housing prints front face down, so the bosses stand straight up and the pilots are plain vertical holes with a small chamfer at the mouth. No supports.
- **Screen fit:** the LCD presses the 0.8 mm screen mask against the back of the well, so the glass sits tight behind the window.
- **Clearance:** the screw heads sit on the back of the PCB, well clear of the back panel, the button stalks (about 1.7 mm from the nearest one) and the microSD mount. They take less room than the old push-on caps did.
- **Removing it:** take out the four screws and lift the board off.

**Why screws now:** the first push-on caps fell off, and getting their grip right meant a fit test in every material. A screw into a printed boss doesn't need that, and it comes out for service as often as you like.

**Testing it:** print `3mf/screw-boss-test.3mf` (about 9 minutes). It's a scrap of front plate with two bosses, printed front face down exactly like the housing. Drive a screw into one through a scrap of PCB or anything 1.6 mm thick. It should bite and pull down snug without splitting the boss. If it's too tight, raise `cap_pilot` by 0.1. If it strips easily, lower it.

### USB-C cable

There's no panel jack any more. The first fit showed the flat extension's socket slid in and out of its pocket, so now an ordinary USB-C cable runs straight out through the back panel. It needs a right-angle USB-C plug at the CYD end, a round cable about 4 mm thick, and enough length to reach your computer.

1. **Plug in the right-angle end.** Plug it into the board's USB-C port with the cable heading toward the back of the case, away from the screen. If it points toward the screen, unplug it, turn the plug over (USB-C is reversible) and plug it back in.
2. **Run it back.** It runs back along the inside of the right wall (right as you face the screen), then down to the floor at the back corner. Leave a little slack between the plug and the panel.
3. **Thread it through the plug hole.** With the panel off, feed the far end's plug through the hole in the panel's bottom corner (bottom left as you face the back). The hole is an upright rounded slot, so turn the plug on its side, with the wide face of the overmould vertical. Inside the panel the cable lies across the saddle just in front of the hole.
4. **Tie it down.** Put a 2.5 mm zip tie through the tunnel in the saddle, round the cable and pull it tight, then trim the tail. Now a tug outside pulls on the panel, not on the plug in the CYD.
5. **Fit the panel.** The cable comes out low in the back corner, over the floor. When you take the panel off, it stays tied to the cable and hangs on that slack. Cut the tie if you need them apart.

**Sizes:** the plug hole is `PLUG_H` (7.5) wide and `PLUG_W` (12.0) tall with round ends, at the top of `src/gen_build.py`. That's the overmould on my cable (11.3 mm wide measured, about 7 mm thick, not measured) plus clearance. If yours is bigger, raise those two and reprint the corner test. The hole is big and the cable is loose in it, so the zip tie is what holds the cable and takes the pull. The hole's bottom is level with the saddle's top, so the cable runs straight from one to the other.

**The flat-cable rails** on the right wall are still there from the old jack. They don't get in the way, and a round cable can lie beside them or tuck between them.

### Back panel

- **Putting it on:** hook the bottom edge in first, then push the top in until both top hooks click. The two bottom hooks catch grooves in the floor. The top ones catch ledges inside the top round of the back rim. Two pins near the top corners go into holes in the top stops.
- **Why it's sized to the rim:** the housing's rounded back corners (5 mm at the sides, 3 mm along the top) make the back rim narrower than the seat behind it. The panel has to pass through that rim, so it's sized to the rim with 0.3 mm a side.
- **Why the first one wobbled, and what changed:**
  - Front to back, the hooks never touched anything with the panel home. The top nubs had about 0.65 mm to travel before they met the rim's lip, and the bottom ones about 0.55 mm before they met the back of their grooves.
  - Side to side, nothing located it. The panel's edges have 2.5 mm of air to the walls, and the bottom nubs sat in 5 mm grooves with 1 mm of play either way.
  - Now each catch face is placed so it already overlaps its housing edge by 0.1 mm when the panel sits on its stops. The arm stays sprung a little and keeps pulling the panel forward onto the stops, so there's no play front to back. The bottom grooves are now 3.3 mm long round a 3 mm nub (0.15 mm a side), and the top ledges fill the inside of the top round just behind the top nubs.
  - Two 3 mm pins on the panel's inner face, near the top corners, go 2.6 mm into holes in the top stops with 0.1 mm a side. The right-hand hole (as you face the screen) is round. The left one is a slot along X, so the two pins locate up-down and side to side without fighting over their spacing. They're at the top because the panel tips out from the top. Pins at the bottom would bind as it tips.
  - The pins print straight up on the panel and the holes print straight up in the housing, so both are truly round.
- **Stiffer:** a flange down each side and two ribs across (one under the vents, one between the vents and the buttons), all 1.35 mm wide (3 lines) and 4 mm deep. They stop short of the hook arms, the cable saddle, the stops and the speaker cradle, and the inside of the housing is clear of them.
- **Hook design for PLA:**
  - Each arm is 13.5 mm long and 1.8 mm thick (4 lines). The bottom nubs are 0.8 mm. The top ones are 1.0 mm, with a 50° back face (it was 60°), so they hold firmly but don't fight you coming out.
  - The arms lie flat in the print layers, so bending runs along the extrusions, not across them.
  - Snapping in strains the plastic about 0.7–1.1%, well under PLA's 2–3%. The 0.1 mm preload adds almost nothing.
- **Opening it:** there's a pull slot at the top centre, just under the edge. Push a small flat screwdriver straight in, turn it a quarter turn so the blade hooks behind the panel, and pull. Both top hooks let go together and the top tips out. Then lift the panel up off the bottom hooks. The old notch at the top centre of the rim is still there if you'd rather lever the edge.
- **Testing it:** print `3mf/corner-test.3mf` (14 minutes). Push the panel scrap onto the catch: it should click, sit with no play at all, and come off with a firm pull. The test pin should go into its hole without forcing. Then tie a cable to the saddle and tug it. If the fit's off, everything is at the top of `src/gen_build.py`: `preload` (how hard the hooks pull the panel onto the stops), `pin_cl` (pin clearance), `top_back` (how easily the top hooks let go), `cable_d` and `cable_cl`.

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

Print `3mf/button-holder-test.3mf` first (13 minutes). It's the button frame on its own, with both buttons printed in place on stalk stubs, so you can check that they print free and how the hinges feel. The full coupon adds a longer guide so you can check the click on the real switch.

If a button won't reach the switch, lower `gap` or raise `sw_h`. If it's held pressed at rest, do the opposite.

**What the PETG tests taught us** (both on the HT90):
- **First print:** too stiff and too tight. The hinge arm went from 10 x 1.2 mm to 13 x 1.0 mm (about four times softer) and the stalks got 0.5 mm of clearance.
- **Second print:** the pads printed clean but wouldn't move at all. The gap behind them had a flat ceiling only 1 mm above the pads, and it was one 16 mm bridge across both pockets, so in PETG it sagged onto the pads and welded them. That ceiling is now the 45-degree funnel. The same print also had a modelling bug: the cut that joins the two stalk bores ran after the stalks were added, and trimmed each stalk to half its width. All the cuts now run before the stalks go in.

### microSD card in the floppy slot

A UCTRONICS-style microSD extension puts the card where the floppy went. The config file (`tinymac.cfg`) and the disk images live on that card.

- **Where it sits:** the remote board lies flat behind the floppy slot, components up, socket facing forward. The socket's face rests on the inside of the front plate, and the card lines up with the middle of the slot. A latched card ends about 0.3 mm behind the front face. Push it with a fingernail to latch or release it, then pull it out by its end.
- **The slot:** it's made to look like the Mac's floppy slot: one 13.2 x 2.2 mm opening straight through the front plate, with a 45-degree bevel round the front (about 14.8 x 3.8 mm at the face) and a small round thumb dip in the middle of its bottom edge. It can't get any wider without losing the socket stop: the socket is 14.8 mm wide, and its face has to bear on the plate either side of the opening. It's all straight through, with no blind recess, so nothing over it prints as a bridge.

![Floppy slot](renders/render-floppy-slot.png)

- **The board:** it's about 27.6 x 27.2 mm, a little under the listing's 28 x 28. Both holes are on the socket edge, one in each front corner, and the socket's face stands about 4 mm ahead of those corners. These numbers come off a photo against a steel rule, checked on the card's 11 mm width, so they're good to about 0.3 mm.
- **Mount:** the board slides in from behind. A shelf grows from the inside of the front plate, with a C-shaped rail down each side. The board's edges run under 1.35 mm-thick lips with 0.15 mm side play and 0.3 mm of headroom. The lips reach 1.2 mm over the board edge the whole way, which keeps them off the hole rings and well clear of the socket and the ribbon connector. The back (entry) ends of the walls, lips and shelf have a 45-degree lead-in. The board goes in until the socket's face stops on the plate either side of the slot, and that stop takes the forward push. A catch behind the board takes the backward push: a wedge across 24 mm of the back edge, on a 24 mm-wide, 0.9 mm-thick spring tongue cut out of the shelf. That leaves 1.2 mm of shelf inside each wall. The tongue is 12 mm long from its root, which makes it about 6 N/mm. The wedge's upright face stands 1.4 mm behind the board's back edge as modelled, with a 0.8 mm 45-degree fillet at its foot. It's 2.2 mm tall, so it comes up 0.6 mm past the board's top face and catches the whole PCB edge. It has a 1.46 mm flat top, then a long 4.14 mm ramp back down to the tongue. Going in, the board rides up that ramp and presses the tongue down. When it's fully home, the wedge pops up behind its back edge, so pushing a card in can't shove the board back. The tongue is rooted toward the front, so that push pulls it straight, not bends it. To take the board out, press down the 1.5 mm tail behind the ramp with a fingernail (it sticks out past the rails), and slide the board back. No clips, no glue, no screws.
- **Printing it:** the housing prints front face down, so the rails stand upright in print and need no supports. The catch tongue stands upright too, with its slot round it. The wedge's upright face is the only overhang: 1.4 mm straight out from the tongue above its 45-degree foot, across 24 mm, which the slicer calls "long bridging". My test print came out clean in PLA without support.

![SD rails](renders/render-floppy-sd.png)
- **Cable:**
  - The plug end goes into the CYD's TF slot, which is on the board's bottom long edge in landscape and opens downward, a little right of centre. The plug hangs straight down below the board.
  - From the plug, the ribbon drops through a guide channel on the inside of the front plate, folds gently over toward the back of the remote board, and plugs into its connector from behind.
  - There's about 50 mm of spare ribbon. Let it form a loose loop behind the remote board, and don't crease it.
  - It stays well clear of the USB-C ribbon, the button stalks, the stylus and the snap hooks.
- **First fit, and what changed:** the first mount was built for a 28 mm board with the socket nearly flush with its front edge and the holes in opposite corners. On the real board that left it loose and put the card off the slot. The mount now follows the real board.
- **Second fit:** the card lined up and sat right at the front, and that's kept as it was. But the rails were too tight: at 0.1 mm a side the side walls alone stopped the board about halfway in. (The domes weren't it: they sit near the front, so the board only reaches them in the last few millimetres.) The rails went to 0.25 mm a side and 0.3 mm under the lips, with lead-ins on the entry ends, and the domes dropped to 0.3 mm.
- **Third fit:** that went all the way in, but slid back out too easily. Now the walls are in between at 0.18 mm a side, and the holding is the detents' job: 0.5 mm domes on spring tongues, which click only when the board is fully home. The lip headroom, the lead-ins, the front and the alignment are unchanged.
- **Fourth fit:** v3 held better, but pushing a card into the push-push socket still shoved the board back along the rails. So v4 swaps the domes for the back catch, widens the lips from 1.2 to 2.2 mm so the board slots in and can't lift, and tightens the walls to 0.15 mm a side.
- **Fifth fit:** the friction was right, so the walls and lips stay. But the catch never came up: its face was only 0.2 mm behind the photo-estimated back edge, so the real board still covered it when seated. v5 moves the face back to 1.0 mm behind that edge and raises the hook from 0.8 to 1.1 mm. If the seated board can rock back a little before it meets the hook, lower `sd_catch_cl`.
- **Sixth fit:** the v5 catch worked perfectly. v6 widens it from 6 to 24 mm for more grip, at the same position, height, ramp and tail. The tongue is longer (16 mm from its root, not 10) so the press stays about as light: four times the width at 1.6 times the length comes out about as stiff. The front is now a floppy-style slot (above) instead of the 26 mm recess with its bridged side pockets. The walls, lips, card position and socket stop are unchanged.
- **Seventh fit:** the wide catch was too soft. v7 shortens the tongue from 16 to 12 mm, which is about 2.2 times stiffer (roughly 6 N/mm, from 2.9). It also makes the hook bigger: 1.5 mm tall instead of 1.1, with a 1.5 mm-deep top instead of 1. The 1:2 entry ramp grows to match (3 mm long), and the press tail grows to 3 mm. If the press is too stiff now, lengthen `sd_catch_root` a little.
- **Eighth fit:** this one's my own redesign, done straight in SolidCraft on the v7 test piece, and it fits perfectly. I swapped the v7 hook for a taller wedge: 2.2 mm instead of 1.5, so it comes up past the board's top, with a 0.8 mm fillet at its foot and a much longer, gentler ramp (4.14 mm instead of 3). The face moved from 1.0 to 1.4 mm behind the board. I also cut off the wide part of the lips, so they're 1.2 mm the whole way like the front. The taller wedge needs that room, and the tongue still springs freely. The tongue, its slot, the walls and the floppy slot are as v7 had them.
- **Testing it:** print `3mf/sd-mount-test.3mf` (about 25 minutes) and slide the real board in with a card. It should go in with light pressure and click once at the end, when the wedge pops up behind it. It shouldn't rattle, and pushing a card in shouldn't move it. The card should come out the middle of the slot and latch and release with a fingernail. Everything is at the top of `src/gen_build.py`:
  - Too tight or too loose side to side: `sd_side_cl` (each side). Up and down: `sd_lip_cl`. The catch: `sd_catch_h` (wedge height), `sd_catch_run` (ramp length), `sd_catch_t` (tongue stiffness) and `sd_catch_cl` (gap behind the board). How far the lips reach over the board: `sd_lip_w`.
  - Card off the middle of the slot left or right: `sd_card_u` (raise it to move the card left as you face the Mac).
  - Card too high or low in the slot: `sd_card_h` (card centre above the board top) and `sd_pcb_t`. Neither was measured: they're 1.0 and 1.6.
  - Board sitting too far back or forward: `sd_sock_out`, the socket's face ahead of the board's front corners.

**Assembly order**
1. Slide the remote board into its rails from behind, socket first and components up, until the socket stops on the front plate and the catch clicks up behind it.
2. Plug the ribbon into the remote board, then the plug into the CYD's TF slot.
3. Lay the CYD face-down on its four bosses and screw it down with the four M3 screws.
4. Route the ribbon down the guide channel, then run the USB-C cable, tie it to the panel and fit the panel.

### Stylus

There's no printed stylus: the case holds the one that comes with the CYD, a New 3DS XL stylus. It goes in through a hole in the back panel, in the lower corner, above the plug hole, and rests there with its fin and a little of the shaft sticking out the back. The top of the case stays closed.

The sizes come from a reference model of that stylus (not in the repo): a 5.2 mm shaft, 76 mm long, and a curved fin on top, 6.8 mm wide, that sweeps over the end and about 6 mm down one side. It holds itself in, like it does in a 3DS: a thin split tine just under the fin has a bump that stands 0.8 mm proud and presses on the bore.

- **Hole and sleeve:** a 5.5 mm bore (0.3 over the shaft) through the panel and on through a 16 mm sleeve off the panel's inside face, with a 0.4 mm lead-in at the outside mouth. It runs straight up in the panel's print (outside face down), so it's a truly round hole and needs no support. The sleeve keeps the stylus straight; past it, the rest of the stylus reaches about 70 mm into the case, low down along the floor.
- **Where it stops:** push it in tip first until the fin meets the panel. The top then stands about 6 mm proud of the back face, and the tine's bump sits in the bore just inside the panel and grips it. Pull it out by the fin.
- **Clear of everything:** it sits 26 mm above the floor, 34 mm off centre (it moved up from 14 mm to make room for the plug hole): above the plug hole, outside the panel stops and the snap hooks, and well under the board, the microSD mount and the ribbon. With the reference stylus pushed in, the only overlap with the panel is the tine's bump (0.7 mm, which the tine flexes into its slot), and there's no overlap with the housing.

**Testing it:** print `3mf/holder-test.3mf` (7 minutes). Push the stylus in, check that it stops on its fin, stays put when you turn the test upside down, and pulls out without a fight. If it's loose, lower `bore_cl` at the top of `src/gen_build.py`; if it's tight, raise it.

### Speaker (optional)

A cradle on the inside of the back panel, behind the grille, takes either of two speakers. Push it in face first, cone or sound outlet toward the grille, until it sits on the four little pads.

- **28 x 28 mm square speaker** (9.9 mm deep, 8 Ω 2 W, with a cone and rubber surround): it fits the square part of the cradle, with its lead out through the gap in the bottom wall. Its two corner holes aren't used. Its lead is 165 mm, and you splice the board's 1.25 mm plug onto it.
- **Waveshare 2030 Cavity Speaker Type B** (30 x 20 x 6.8 mm, 8 Ω 2 W, PH1.25 plug): it fits the wider band across the middle, with its lead end through the gap in either end wall (the right-hand one for its lead toward the panel's centre, or turned round, the left).
- **How it holds:** the pocket is both outlines at once with 0.2 mm a side, and crush ribs stand 0.25 mm proud on the walls that touch each speaker, so it's a press fit. Four 0.8 mm pads keep its face off the grille. If one rattles, add a dot of hot glue at a corner.
- **The lead:** it has to reach the board's SPEAK connector, which is near the board's top edge, about 18 mm right of the screen centre. That's about 120-125 mm from the cradle in a straight line, and the panel needs some slack to come off. The square speaker's 165 mm lead is fine. The Waveshare's 120 mm lead is too short as it comes: add a short PH1.25 extension (about 100 mm).
- **Sizes** are at the speaker cradle in `src/gen_build.py`: `sq` (28), `ws_l` and `ws_h` (30 and 20), `spk_cl` (0.2 a side).

## What to buy

- ESP32-2432S028R, 2USB revision (USB-C plus micro-USB)
- USB-C cable with a right-angle (90°) plug at one end, about 4 mm thick, long enough to reach your computer. It runs straight out through the back panel
- One 2.5 mm zip tie (100 mm is plenty) to hold the cable to the panel
- Optional: a speaker, either a 28 x 28 x 9.9 mm square 8 Ω 2 W one (splice a 1.25 mm 2-pin plug onto its lead) or a Waveshare 2030 Cavity Speaker Type B (PH1.25 plug, plus an extension lead about 100 mm long)
- microSD extension, UCTRONICS-style: microSD plug, about 100 mm FFC, push-push socket board (listed as 28 x 28 mm; the real one is about 27.6 x 27.2)
- 4 x M3x6 thread-forming screws for plastic, pan or button head (plain M3 machine screws work too; M3x8 is the longest that fits)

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
| Light sensor (front) | Antenna end, beside the LCD | Havenview's model; the bosses stay clear of it |
| Back-side parts | Up to 4.95 mm tall | Floor clearance in the 744864 back cover |

## Fit and tolerances

Designed for a 0.4 nozzle at 0.2 mm:

| Joint | Clearance |
|---|---|
| Panel through the back rim | 0.3 mm at the bottom, about 0.4 at the top and 0.45 at the sides |
| M3 screws in the PCB holes | 0.1 mm per side |
| Mask holes over the bosses | 0.2 mm per side |
| M3 screws in the bosses | 2.5 mm pilot (2.6 for PETG), 6.8 mm deep |
| Button pads in their slots | 0.6 mm per side |
| Button stalks in the guide bore | 0.5 mm per side |
| CYD stylus in the back panel | 0.3 mm on the shaft's diameter; the stylus's own spring bump grips |
| microSD board in its rails | 0.2 mm per side, 0.35 mm under the lips, 0.45 mm detents |
| Panel locating pins | 0.1 mm per side (the left one in a slot along X) |
| Panel hooks on their catches | 0.1 mm preload, so no play |
| Bottom hook nubs in their grooves | 0.15 mm per side along X |
| USB-C plug through the panel | 7.5 x 12 mm hole for an 11.3 x 7 mm overmould |
| Badge (single colour) | 0.1 mm per side via XY size compensation (press fit) |

## Changed in this revision

- **Bigger case:** the case grew from 78 × 142 × 70 to 103 × 145 × 116 to match the compact Mac's proportions. The screen is now landscape.
- **USB-C mounting holes:** the board ledges now use the 78.4 mm hole spacing of the USB-C board.
- **Four screws, no more:** four snap hooks hold the back panel. The board is screwed to four bosses with M3 screws. The flex clips broke in the first test print, and the first push-on caps fell off, so both are gone.
- **Screen mask:** it's a new separate part. It gives the screen its dark border and presses the glass tight.
- **USB:** the panel jack and the flat extension are gone. An ordinary USB-C cable with a right-angle plug runs out through a plug-sized hole in the back panel's bottom corner, held by a zip tie. The stylus hole moved up 12 mm to make room.
- **Back rim lip:** the inside of the rim's rounded corners is filled to a 45-degree chamfer (3.2 mm at the sides, 1.2 mm along the top). The round inner fillets ended flat, so the lip printed as an overhang on the HT90. The panel's seat, catches and pin holes didn't move.
- **Back panel fit:** it shouldn't wobble now. The hooks are preloaded against their catches, two pins at the top locate it, the bottom grooves fit the nubs, and ribs stiffen it. A pull slot at the top centre makes it easier to get off. See "Back panel" above.
- **Print in place:** the RESET/BOOT buttons print as part of the back panel on living hinges, and the microSD board slides into rails with detents. The plungers, their clips and the two SD U-clips are gone.
- **0.4 mm nozzle pass:** every wall, rib, gap and label is now sized to whole 0.45 mm lines and 0.2 mm layers (see "Designed for a 0.4 mm nozzle"). The housing shell went from 2.0 to 1.8 mm. The outside size didn't change.
- **Looser for PETG:** after the HT90 PETG test the buttons got softer hinges, more stalk clearance and more travel, and the stylus silo lost its friction ribs for 0.5 mm clearance, a light detent and a finger scoop. After the second PETG test, the gap behind the pads became a 45-degree funnel (no bridge to sag onto them), the stalks are whole again, the rest gap is 0.3 mm, and there's a 16-minute quick test.
- **Stylus in the back panel:** the printed stylus and the silo in the top of the case are gone. The CYD's own New 3DS XL stylus slides in through a hole in the back panel, with a sleeve inside to keep it straight, and its fin rests on the outside. The top of the case is closed.

## Check against the real board and cable

- USB-C port position along the short edge, and whether the receptacle sticks out past the PCB edge. The flange has about 1.2 mm to spare before the wall.
- That an M3 screw bites and holds in the bosses. Print the screw boss test (`screw-boss-test.3mf`) and try one.
- That the button stalks land on the RESET and BOOT actuators, and the switch height (`sw_h`). Print the quick test first, and check both pads print free.
- That the panel clicks on with no play and comes off with the pull slot. Print the corner test (`corner-test.3mf`) first.
- That your USB-C cable's plug goes through the hole (`PLUG_W`, `PLUG_H`).
- That the CYD's stylus stops on its fin and holds in the holder test (`bore_cl` at the top of `src/gen_build.py`).
- The microSD mount's fit and alignment, which come from a photo: print `sd-mount-test.3mf` with the real board and a card. The PCB thickness and the card's height above the board (`sd_pcb_t`, `sd_card_h`) weren't measured at all.
- That the screen window frames the picture with an even dark border. If it's off, change `margin` in `src/gen_build.py`.
