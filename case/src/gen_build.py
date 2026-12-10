"""Emit the SolidCraft batch that builds the Tiny Mac case v2 (2USB board, landscape)."""
import json, math, sys
from pathlib import Path

a = math.tan(math.radians(2))
W, H, D, bez, step, t = 103.0, 142.1, 115.8, 22.0, 0.8, 1.8   # t: 4 lines of 0.45 and 9 layers of 0.2
aa_w, aa_h, margin, wd = 57.6, 43.2, 4.5, 8.0
FW, FH = aa_w + 2 * margin, aa_h + 2 * margin            # funnel's small end
zs = (H - 12) - (FH / 2 + wd)                               # screen centre height
pcb_y = wd + t + 0.8 + 3.6                                  # PCB front face
bc = 2.75                                                   # board centre X (puts the active area on X=0)
hx, hz = 39.2, 21.0                                         # USB-C revision hole half-spacing
rear_hw = lambda y: W / 2 - step - (y - bez) * a            # rear outer half-width
rear_top = lambda y: (H - step) - (y - bez) * a
panel_back = D - 2.7
panel_front = panel_back - 2.4
top_col_z = (rear_top(panel_front) - t) + 0.5 - 4.0
low_col_z = t + 4.0 - 0.5
# RESET and BOOT: top-pressed 3x6 mm tact switches on the PCB back (Anthony's photo). Tune these against the real board.
btn_z = zs + 19.0                          # switch actuator centre height
btn_x = {"Reset": -30.2, "Boot": -25.9}    # actuator centres
sw_h = 2.5                                 # switch height above the PCB back, actuator included
gap = 0.3                                  # plunger tip to actuator at rest, so the switch clicks after 0.55 mm
pocket_d = 0.8                             # straight gap behind each pad (4 layers); then a 45-degree funnel, so the pad stops at 1.4 mm
arm_len, arm_t, bore_d = 13.0, 1.0, 4.0     # hinge arm length and thickness (5 layers), stalk bore (0.5 mm round the 3 mm stalk). Sized for PETG too
# Stylus: the CYD comes with a New 3DS XL stylus (sizes off a reference model of it, not in the repo: a 5.2 mm shaft,
# 76 mm long, a curved 6.8 mm fin on top). It slides in through a hole in the back panel, tip first, until the fin stops
# on the panel; the fin and a little shaft stay outside. A sleeve off the panel's inner face keeps it straight, and its
# own split tine (a bump 0.8 mm proud, 6.5-8.5 mm under the top) grips the sleeve's bore.
stock_d = 5.2                              # shaft diameter
bore_cl = 0.3                              # bore over the shaft (diameter)
sty_x, sty_z = 34.1, 26.0                  # hole centre: moved up from 14 to clear the cable's plug hole below it
sleeve_len, sleeve_wall = 16.0, 1.35       # sleeve inward from the panel's inner face; wall 3 lines
# microSD extension (UCTRONICS-style), sizes read off a photo of the real board against a steel rule, scale checked
# on the card's 11.0 mm width (about +/-0.3). The listing says 28 x 28; the photo says it's a little smaller.
# Board frame: u runs along the socket edge from the board's -X side (left as you face the Mac), v back from the
# board's front corners. Both holes are on the socket edge, and the socket face stands well ahead of the corners.
sd_board_w, sd_board_d = 27.6, 27.2          # width along the socket edge, depth front to back
sd_hole = 2.9                                # hole diameter, for reference
sd_holes = ((2.8, 3.0), (24.8, 3.0))         # hole centres (u, v)
sd_card_u, sd_card_w = 12.8, 11.0            # card centre along u, card width
sd_sock_w, sd_sock_out = 14.8, 4.0           # socket body width, its face ahead of the board's front corners
sd_pcb_t, sd_card_h = 1.6, 1.0               # NOT measured: PCB thickness, card centre above the board top
sd_x, sd_card_z = 17.0, 39.0                 # floppy slot centre X, card plane height
# The floppy slot: one opening through the front plate, bevelled, with a thumb dip at the middle of its bottom edge.
# It's narrower than the socket (sd_sock_w), so the socket's face stops on the plate either side of it.
sd_slot_w, sd_slot_h = 13.2, 2.2             # through opening; the card is 11 x 0.7
sd_slot_bevel, sd_slot_dip = 0.8, 1.2        # 45-degree bevel round the front; thumb dip radius
# Rail fit. The very first mount, for a 28 mm board, was loose. Then sd-mount-test v1 (0.1 a side) jammed halfway on
# the side walls; v2 (0.25) went in but slid out; v3 (0.18, 0.5 mm domes on tongues) held, but pushing a card in
# shoved the board back along the rails. So v4 got a catch behind the board and wider lips; the friction was right,
# but the catch sat under the board (its face was only 0.2 behind a back edge guessed from a photo). v5 moved it back
# and worked; v6 widened it across most of the back edge; v7 made its tongue stiffer and its hook taller. v8 is
# Anthony's own redesign, printed and perfect: a taller wedge with a long ramp, a little further back, and no wide lips.
sd_side_cl = 0.15                            # rail wall to board edge, each side
sd_lip_cl = 0.3                              # board top to the underside of the lips
sd_lip_w = 1.2                               # lip over the board edge, the full length (clear of the front hole rings)
# Back catch: a hook on a spring tongue cut out of the shelf, just behind the seated board's back edge. The board
# rides over its ramp going in (the tongue springs down), the hook pops up behind it, and a card push can't shove it
# back. The tongue is rooted toward the front, so that push pulls it in tension. Press its tail down to take the board out.
sd_catch_w, sd_catch_t, sd_catch_gap = 24.0, 0.9, 0.6  # tongue width (leaves 1.2 of shelf inside each wall), thickness (2 lines), slot round it
sd_catch_root = 12.0                         # tongue root, ahead of the board's back edge: about 2.2x as stiff as v6's 16 (k ~ 1/L^3)
sd_catch_h, sd_catch_top = 2.2, 1.46         # wedge height above the shelf (0.6 over the PCB's top), and its flat top's depth
sd_catch_run = 4.14                          # the entry ramp's length, from the flat top down to the tongue
sd_catch_foot = 0.8                          # 45-degree fillet where the wedge's upright face meets the tongue
sd_catch_cl = 1.4                            # wedge face behind the board's back edge as modelled (27.2 deep; the listing says 28)
sd_catch_tail = 1.5                          # tongue past the foot of the ramp: the bit you press
sd_lead = 0.8                                # 45-degree lead-in on the rails' and shelf's back (entry) ends
bx, bz = -(W / 2) + 13.5, 13.5                              # badge centre
# Back panel size. The panel goes in through the back rim, which the 5 mm rear corner rounds and the 3 mm top round narrow
# to (hw_D - 5) x (rear_top(D) - 3). So the panel is sized to that lip with 0.3 mm a side, not to the wider seat behind it.
hw_D = W / 2 - step - (D - bez) * a
lip_hw, lip_top = hw_D - 5, rear_top(D) - 3
phw, ptop, pbot = round(lip_hw - 0.3, 2), round(lip_top - 0.3, 3), t + 0.3
# Panel locating (v2, after the first fit wobbled). Two pins near the top corners go into holes in the top stops: the
# +X hole is round, the -X one a slot along X, so the pair pins X and Z without fighting the spacing. 0.1 mm a side.
pin_d, pin_cl, pin_len = 3.0, 0.1, 2.6       # pin diameter, radial clearance, length off the panel's inner face
pin_x, pin_z = 37.75, round(ptop - 2.8, 3)   # pins at +/-pin_x
preload = 0.1                                # each catch face overlaps its housing edge by this much, so the hooks
                                             # always pull the panel onto the stops and nothing rattles
top_back = 0.84                              # top nub back face: 1.0 over 0.84, about 50 degrees (was 60), so it prises out easier
# USB-C cable: a plain cable with a right-angle plug at the CYD, run out through a hole in the panel's bottom corner.
# The hole passes the plug at the far end (Anthony threads it through), so it's sized to the plug's overmould, and a zip
# tie through the saddle behind it holds the cable and takes the pull, so a tug outside never reaches the CYD's plug.
PLUG_W, PLUG_H = 12.0, 7.5                   # plug hole: the overmould's width (11.3 measured) and thickness (7 assumed) plus clearance
cable_d = 4.0                                # cable diameter (the saddle's cheeks sit 0.5 mm off it)
cable_x = 35.0                               # hole centre: between the bottom stop and the side flange
sad_top = pbot + 3.2                         # saddle top (the cable sits on it): 0.9 floor, 1.4 tie tunnel, 0.9 roof
rib_t, rib_d = 1.35, 4.0                     # stiffening ribs on the panel's inner face: 3 lines wide, 20 layers deep

C = []
def c(cmd, **p): C.append({"command": cmd, "params": p})

for n, v in [("W", W), ("H", H), ("D", D), ("bez", bez), ("step", step), ("t", t), ("zs", round(zs, 3)),
             ("aa_w", aa_w), ("aa_h", aa_h), ("margin", margin), ("wd", wd)]:
    c("parameters.add", name=n, expression=f"{v} mm")
c("parameters.add", name="draft", expression="2 deg")
c("parameters.add", name="pcb_y", expression="wd + t + 0.8 mm + 3.6 mm")

# Body: bezel slab, drafted rear, flat bottom
c("sketch.create", plane="XZ", name="BezelSketch")
c("sketch.line", points=[["-W/2", 6], ["W/2", 6], ["W/2", "-H"], ["-W/2", "-H"]], closed=True)
c("sketch.finish")
c("solid.extrude", distance="bez", name="Bezel")
c("sketch.create", plane="XZ", offset="bez", name="RearSketch")
c("sketch.line", points=[["-(W/2 - step)", 6], ["W/2 - step", 6], ["W/2 - step", "-(H - step)"], ["-(W/2 - step)", "-(H - step)"]], closed=True)
c("sketch.finish")
c("solid.extrude", distance="D - bez", taper="-draft", operation="join", name="Rear")
c("solid.box", length=200, width=200, height=20, center=[0, D / 2, -10], operation="cut", name="FlatBottom")
c("body.rename", body="Body1", name="Housing")
c("solid.fillet", edges=[[rear_hw(D), D, 80], [-rear_hw(D), D, 80]], radius=5, name="RearCorners")
ym = (bez + D) / 2
c("solid.fillet", edges=[[rear_hw(ym), ym, rear_top(ym)], [-rear_hw(ym), ym, rear_top(ym)], [0, D, rear_top(D)]], radius=3, name="RearTopRound")
c("solid.fillet", edges=[[W / 2, bez / 2, H], [-W / 2, bez / 2, H]], radius=3, name="BezelTopRound")

# Carry-handle groove across the top at the back (45 degree walls, prints without support)
gb0, gb1, gdz = D - 17, D - 15, H - 9.5
c("sketch.create", plane="YZ", name="HandleSketch")
c("sketch.line", points=[[gb0 - (H + 2 - gdz), H + 2], [gb0, gdz], [gb1, gdz], [gb1 + (H + 2 - gdz), H + 2]], closed=True)
c("sketch.finish")
c("solid.extrude", distance=52, direction="symmetric", operation="cut", name="HandleGroove")

# CRT well: 45 degree bevel from the face down to the screen opening
c("sketch.create", plane="XZ", offset="wd", name="WellSketch")
c("sketch.line", points=[["-(aa_w/2 + margin)", "-(zs - aa_h/2 - margin)"], ["aa_w/2 + margin", "-(zs - aa_h/2 - margin)"],
                         ["aa_w/2 + margin", "-(zs + aa_h/2 + margin)"], ["-(aa_w/2 + margin)", "-(zs + aa_h/2 + margin)"]], closed=True)
c("sketch.finish")
c("solid.extrude", sketch="WellSketch", distance="wd + 1", direction="negative", taper="45 deg", operation="cut", name="CRTWell")
c("solid.shell", faces=[[0, D, 80]], thickness="t", name="Hollow")
# The shell leaves the back rim's inner lip on round fillets (r 3.2 at the sides, r 1.2 at the top) that end flat, a
# 90-degree overhang in the housing's print (back up). Fill each one to its 45-degree chord, so the lip prints without
# support. The chords stay outboard of the back panel (1.4 mm at the sides, 1.3 at the top), so the seat is unchanged.
lip_in_x, lip_in_z = hw_D - 5 + 5 * a, rear_top(D) - 3 + 3 * a   # the lip's inner edge (the draft moves it out a little)
for sx in (-1, 1):
    tri = [[lip_in_x, D - 1.8], [lip_in_x + 3.2, D - 5], [lip_in_x + 3.2, D - 1.8]]   # chord, then into the wall
    c("sketch.create", plane="XY", offset=0, name=f"LipChamferSketch{'LR'[sx > 0]}")
    c("sketch.line", points=[[round(sx * x, 3), round(y, 3)] for x, y in tri], closed=True)
    c("sketch.finish")
    c("solid.extrude", sketch=f"LipChamferSketch{'LR'[sx > 0]}", distance=round(lip_in_z, 3), operation="join", targets=["Housing"], name=f"LipChamfer{'LR'[sx > 0]}")
c("sketch.create", plane="YZ", offset=round(-lip_in_x, 3), name="LipChamferTopSketch")
c("sketch.line", points=[[round(y, 3), round(z, 3)] for y, z in [[D - 1.8, lip_in_z], [D - 3, lip_in_z + 1.2], [D - 1.8, lip_in_z + 1.2]]], closed=True)
c("sketch.finish")
c("solid.extrude", sketch="LipChamferTopSketch", distance=round(2 * lip_in_x, 3), operation="join", targets=["Housing"], name="LipChamferTop")
c("solid.box", length="aa_w + 2*margin", width=3, height="aa_h + 2*margin", center=[0, wd + t / 2, "zs"], operation="cut", name="ScreenOpening")

# Front details
# Badge: Anthony's own logo from case/badge/logo.svg (never committed), else a blank plate. 9 mm tall, 0.6 mm inset.
logo = Path(sys.argv[2]) if len(sys.argv) > 2 else Path(__file__).resolve().parent.parent / "badge" / "logo.svg"   # optional 2nd arg: logo path
c("sketch.create", plane={"origin": [0, 0.6, 0], "x_dir": [1, 0, 0], "y_dir": [0, 0, 1]}, name="BadgeSketch")   # normal -Y, out of the face
if logo.exists():
    c("sketch.insert_svg", text=logo.read_text(), at=[bx, bz], height=9, align="center")
else:
    c("sketch.line", points=[[bx - 3.75, bz - 4.5], [bx + 3.75, bz - 4.5], [bx + 3.75, bz + 4.5], [bx - 3.75, bz + 4.5]], closed=True)
c("sketch.finish")
c("solid.extrude", sketch="BadgeSketch", distance=1.1, operation="cut", targets=["Housing"], name="BadgePocket")

# Board bosses (USB-C revision spacing): M3 screws through the PCB's 3.2 mm corner holes thread into pilot holes.
# The pilot runs along Y, which is Z in the housing's print (front face down), so it's a plain round hole.
boss_d = 6.5                                 # boss OD: 2 mm wall round the pilot
cap_pilot = 2.5                              # pilot for M3 thread-forming screws in PLA; 2.6 for PETG
pilot_depth = 6.8                            # below the board's seat. M3x8 (the longest) goes 6.4 in past the 1.6 PCB; any deeper
                                             # and the left pair's holes reach the well's 45-degree bevel (0.9 mm wall left at 6.8)
def board_boss(prefix, body, x, z, y0="t"):
    c("solid.cylinder", diameter=boss_d, height=f"pcb_y - {y0}", base=[x, y0, z], axis="Y", operation="join", targets=[body], name=prefix + "Boss")
    c("solid.cylinder", diameter=cap_pilot, height=pilot_depth + 1, base=[x, f"pcb_y - {pilot_depth}", z], axis="Y", operation="cut", targets=[body], name=prefix + "Pilot")
    c("solid.chamfer", edges=[[x + cap_pilot / 2, round(pcb_y, 3), z]], distance=0.3, name=prefix + "Mouth")
for i, (sx, sz) in enumerate([(-1, -1), (1, -1), (-1, 1), (1, 1)]):
    board_boss(f"Board{i + 1}", "Housing", round(bc + sx * hx, 3), round(zs + sz * hz, 3))

c("solid.extrude", sketch="WellSketch", distance="wd + 1", direction="negative", taper="45 deg", operation="cut", targets=["Housing"], name="WellTrim")

# Flat USB-C ribbon (5.6 x 0.6 mm): a short lipped channel on the right wall, straight back from the plug
uz = zs - 1.8                                  # USB-C centre height (board y = -1.8 mm, from Anthony's photo)
x_in = lambda y: (W / 2 - t) if y < bez - t else (W / 2 - step - t - (y - bez) * a)
def rail(name, z0, h, inner, y0, y1):
    pts = [[round(x_in(y0) + 0.4, 3), y0], [round(x_in(y1) + 0.4, 3), y1], [round(x_in(y1) - inner, 3), y1], [round(x_in(y0 + inner) - inner, 3), y0 + inner]]
    c("sketch.create", plane="XY", offset=round(z0, 3), name=name + "Sketch")
    c("sketch.line", points=pts, closed=True)
    c("sketch.finish")
    c("solid.extrude", sketch=name + "Sketch", distance=h, operation="join", targets=["Housing"], name=name)
rail("RibbonRailUp", uz + 3.2, 1.35, 2.0, bez + 1, 56)
rail("RibbonRailDown", uz - 4.55, 1.35, 2.0, bez + 1, 56)
c("solid.box", length=0.9, width=29.0, height=0.9, center=[round(x_in(bez + 16) - 1.55, 3), bez + 16.5, round(uz + 3.05, 3)], operation="join", targets=["Housing"], name="RibbonLipUp")
c("solid.box", length=0.9, width=29.0, height=0.9, center=[round(x_in(bez + 16) - 1.55, 3), bez + 16.5, round(uz - 3.05, 3)], operation="join", targets=["Housing"], name="RibbonLipDown")

# Back-panel stops: 45-degree gussets on the floor and under the top wall
def gusset(name, pts, x0, w):
    c("sketch.create", plane="YZ", offset=x0, name=name + "Sketch")
    c("sketch.line", points=[[round(y, 3), round(z, 3)] for y, z in pts], closed=True)
    c("sketch.finish")
    c("solid.extrude", sketch=name + "Sketch", distance=w, operation="join", targets=["Housing"], name=name)
pf = panel_front
top_in = rear_top(pf) - t
for sx in (-1, 1):
    gusset(f"StopLow{'LR'[sx>0]}", [[pf - 6.5, 1.5], [pf, 1.5], [pf, 6.0], [pf - 2.0, 6.0]], sx * 26 - 3, 6)
    # top stops, taller than v1, each with a socket for the panel's locating pin (45-degree underside: no support)
    gusset(f"StopTop{'LR'[sx>0]}", [[pf - 11.0, top_in + 0.5], [pf, top_in + 0.5], [pf, top_in - 8.5], [pf - 2.0, top_in - 8.5]], sx * pin_x - 2.75, 5.5)
def socket(body, name, x, z, slot=False):
    """Hole for a locating pin, straight in along Y (straight up in the housing's print), pin_cl a side, 0.3 mm mouth chamfer."""
    hd, depth = pin_d + 2 * pin_cl, 3.2
    if slot:   # the -X one is long in X, so the two pins never fight over their spacing
        c("solid.box", length=hd + 1.2, width=depth + 1, height=hd, center=[x, round(pf - depth + (depth + 1) / 2, 3), z], operation="cut", targets=[body], name=name)
    else:
        c("solid.cylinder", diameter=hd, height=depth + 1, base=[x, round(pf - depth, 3), z], axis="Y", operation="cut", targets=[body], name=name)
        c("solid.chamfer", body=body, edges=[[round(x + hd / 2, 3), round(pf, 3), z]], distance=0.3, name=name + "Mouth")
socket("Housing", "PinSocketR", pin_x, pin_z)
socket("Housing", "PinSocketL", -pin_x, pin_z, slot=True)

# Catches for the panel hooks. Each one is set so the nub's back face overlaps its edge by `preload` with the panel on
# the stops: the arm stays sprung a little and holds the panel forward, so there's no play front to back (v1 had 0.6).
def nub_back_y(z_edge, down, h, back, z):
    """Y of a nub's back face at height z (the face runs from (panel_back, edge -/+ 0.1) to (panel_back - back, edge +/- h))."""
    d = -1 if down else 1
    z0, z1 = z_edge - d * 0.1, z_edge + d * h
    return panel_back - back * (z - z0) / (z1 - z0)
low_catch_y = nub_back_y(pbot, True, 0.8, 0.8, t) - preload               # groove's back wall
top_catch_y = nub_back_y(ptop, False, 1.0, top_back, lip_top) - preload    # ledge's front face
for sx in (-1, 1):
    # floor grooves: 0.15 a side round the 3 mm nub in X (v1 was 5 mm long, 1 mm of side play)
    c("solid.box", length=3.3, width=round(low_catch_y - (pf - 0.2), 3), height=0.9, center=[sx * 15.5, round((low_catch_y + pf - 0.2) / 2, 3), round(t - 0.45, 3)],
      operation="cut", targets=["Housing"], name=f"GrooveLow{'LR'[sx>0]}")
    # top ledges: fill the inside of the top round behind each top nub, down to the lip's height, so the nub bears on it
    # as soon as the panel is home (v1's nubs met the lip only after 0.65 mm). 1.4 mm overhang in print, no support.
    c("solid.box", length=5, width=round(114.6 - top_catch_y, 3), height=round(137.0 - lip_top, 3), center=[sx * 15.5, round((114.6 + top_catch_y) / 2, 3), round((137.0 + lip_top) / 2, 3)],
      operation="join", targets=["Housing"], name=f"CatchTop{'LR'[sx>0]}")
c("solid.box", length=10, width=3, height=5, center=[0, panel_back + 0.2 + 1.5, round(top_in + 1.5, 3)], operation="cut", targets=["Housing"], name="PryNotch")

# Low plinth: a 2 mm ring inset 3 mm, following the draft
def poly(inset, y0, y1):
    f = W / 2 - inset; r0 = W / 2 - step - inset; r1 = r0 - (y1 - bez) * a
    return [[-f, y0], [f, y0], [f, bez], [r0, bez], [round(r1, 3), y1], [round(-r1, 3), y1], [-r0, bez], [-f, bez]]
c("sketch.create", plane="XY", offset=-2.5, name="PlinthSketch")
c("sketch.line", points=poly(3, 0, D - 3), closed=True)
c("sketch.line", points=poly(4.8, 1.8, D - 4.8), closed=True)   # 1.8 ring
c("sketch.finish")
c("solid.extrude", sketch="PlinthSketch", distance=2.7, operation="join", targets=["Housing"], name="Plinth")



# microSD remote board behind the floppy slot: it slides in from behind along two C-rails that grow from the
# front plate until the socket's face stops on the inside of the plate, and two small domes on the shelf click into its holes.
sd_pcb_top = sd_card_z - sd_card_h
sd_pcb_bot = sd_pcb_top - sd_pcb_t
sd_x0 = sd_x - sd_card_u                     # board's -X edge: the card lines up with the slot
sd_y0 = t + sd_sock_out                      # board's front corners
def sd_mount(body, dx):
    x0, y1 = sd_x0 + dx, sd_y0 + sd_board_d + 2.2
    # floppy slot: straight through the plate, then the bevel; the sketch's v is -Z
    xs, zt, zb = sd_x + dx, sd_card_z + sd_slot_h / 2, sd_card_z - sd_slot_h / 2
    dip = [[xs + sd_slot_dip * math.cos(a), zb + sd_slot_dip * math.sin(a)] for a in (-math.pi * k / 8 for k in range(9))]
    slot = [[xs - sd_slot_w / 2, zt], [xs + sd_slot_w / 2, zt], [xs + sd_slot_w / 2, zb]] + dip + [[xs - sd_slot_w / 2, zb]]
    slot = [[round(x, 3), round(-z, 3)] for x, z in slot]
    for nm, off, dist, extra in (("Slot", -0.5, t + 1, {}), ("SlotBevel", sd_slot_bevel, sd_slot_bevel + 0.3, {"direction": "negative", "taper": "45 deg"})):
        c("sketch.create", plane="XZ", offset=off, name=f"Sd{nm}Sketch{dx}")
        c("sketch.line", points=slot, closed=True)
        c("sketch.finish")
        c("solid.extrude", sketch=f"Sd{nm}Sketch{dx}", distance=round(dist, 3), operation="cut", targets=[body], name=f"Sd{nm}{dx}", **extra)
    c("solid.box", length=sd_board_w + 1.6, width=round(y1 - t, 3), height=1.8, center=[round(x0 + sd_board_w / 2, 3), round((t + y1) / 2, 3), round(sd_pcb_bot - 0.9, 3)],
      operation="join", targets=[body], name=f"SdShelf{dx}")
    lip_z0, lip_z1 = sd_pcb_top + sd_lip_cl, sd_pcb_top + sd_lip_cl + 1.35   # lip 1.35 (3 lines)
    for sx, xe in ((-1, x0), (1, x0 + sd_board_w)):     # C-rails: 1.8 wall sd_side_cl off the board edge, lips over it
        c("solid.box", length=1.8, width=round(y1 - t, 3), height=round(lip_z1 - (sd_pcb_bot - 1.8), 3), center=[round(xe + sx * (sd_side_cl + 0.9), 3), round((t + y1) / 2, 3), round((lip_z1 + sd_pcb_bot - 1.8) / 2, 3)],
          operation="join", targets=[body], name=f"SdRailWall{dx}{sx:+d}")
        c("solid.box", length=round(sd_lip_w + sd_side_cl, 3), width=round(y1 - t, 3), height=round(lip_z1 - lip_z0, 3), center=[round(xe + sx * (sd_side_cl - sd_lip_w) / 2, 3), round((t + y1) / 2, 3), round((lip_z0 + lip_z1) / 2, 3)],
          operation="join", targets=[body], name=f"SdRailLip{dx}{sx:+d}")
    # back catch: cut a U through the shelf, put back a thin tongue, then the wedge on top (Anthony's v8)
    xc, yb = round(x0 + sd_board_w / 2, 3), sd_y0 + sd_board_d          # yb: the board's back edge
    yh, zb, h, f, k = yb + sd_catch_cl, sd_pcb_bot, sd_catch_h, sd_catch_top, sd_catch_foot   # wedge face, flat top, ramp
    yr, ye = yb - sd_catch_root, yh + f + sd_catch_run + sd_catch_tail
    c("solid.box", length=sd_catch_w + 2 * sd_catch_gap, width=round(ye + 1 - yr, 3), height=1.8, center=[xc, round((yr + ye + 1) / 2, 3), round(sd_pcb_bot - 0.9, 3)],
      operation="cut", targets=[body], name=f"SdCatchSlot{dx}")
    c("solid.box", length=sd_catch_w, width=round(ye - yr + 0.3, 3), height=sd_catch_t, center=[xc, round((yr - 0.3 + ye) / 2, 3), round(sd_pcb_bot - sd_catch_t / 2, 3)],
      operation="join", targets=[body], name=f"SdCatchTongue{dx}")
    c("sketch.create", plane="YZ", offset=round(xc - sd_catch_w / 2, 3), name=f"SdCatchHookSketch{dx}")
    # sunk 0.3 into the tongue so it joins; the foot fillet is drawn in as a 45-degree line
    wedge = [[yh - k - 0.3, zb - 0.3], [yh, zb + k], [yh, zb + h], [yh + f, zb + h], [yh + f + sd_catch_run, zb], [yh + f + sd_catch_run, zb - 0.3]]
    c("sketch.line", points=[[round(y, 3), round(z, 3)] for y, z in wedge], closed=True)
    c("sketch.finish")
    c("solid.extrude", sketch=f"SdCatchHookSketch{dx}", distance=sd_catch_w, operation="join", targets=[body], name=f"SdCatchHook{dx}")
    # lead-ins where the board goes in: the walls' inner faces, the lips' undersides and the shelf's top
    walls = [[round(xe + sx * sd_side_cl, 3), round(y1, 3), round(sd_pcb_bot + (sd_pcb_t + sd_lip_cl) / 2, 3)] for sx, xe in ((-1, x0), (1, x0 + sd_board_w))]
    c("solid.chamfer", body=body, edges=walls, distance=sd_lead, tangent_chain=False, name=f"SdWallLeadIn{dx}")
    lips = [[round(xe - sx * 0.5, 3), round(y1, 3), round(sd_pcb_top + sd_lip_cl, 3)] for sx, xe in ((-1, x0), (1, x0 + sd_board_w))]
    c("solid.chamfer", body=body, edges=lips, distance=round(sd_lead * 0.6, 3), tangent_chain=False, name=f"SdLipLeadIn{dx}")
    c("solid.chamfer", body=body, edges=[[round(x0 + 0.6, 3), round(y1, 3), round(sd_pcb_bot, 3)], [round(x0 + sd_board_w - 0.6, 3), round(y1, 3), round(sd_pcb_bot, 3)]], distance=round(sd_lead * 0.6, 3), tangent_chain=False, name=f"SdShelfLeadIn{dx}")
sd_mount("Housing", 0)
# FFC guide: a channel on the inside of the front plate below the TF-slot plug, so the ribbon hangs straight
tf_x = bc + 3.65                             # TF socket centre (board x about +3.6 mm, from the photo)
for sx in (-1, 1):
    c("solid.box", length=1.35, width=18, height=13, center=[round(tf_x + sx * 7.0, 3), t + 9, 48.5], operation="join", targets=["Housing"], name=f"SdFfcGuide{'LR'[sx > 0]}")

# Back panel (recessed 2.7 mm), sized to the rim lip (top of the file)
c("solid.box", length=2 * phw, width=2.4, height=round(ptop - pbot, 3), center=[0, round((panel_front + panel_back) / 2, 3), round((ptop + pbot) / 2, 3)],
  operation="new", body_name="BackPanel", name="PanelPlate")
pc = (panel_front + panel_back) / 2
c("solid.fillet", body="BackPanel", edges=[[phw, pc, ptop], [-phw, pc, ptop]], radius=4, name="PanelTopCorners")
c("solid.fillet", body="BackPanel", edges=[[phw, pc, pbot], [-phw, pc, pbot]], radius=1, name="PanelLowCorners")
def hook(prefix, body, xs, z_edge, down, y0, y1, h=0.8, back=0.8):
    """Cantilever hook cut into a panel edge: arm 1.8 thick (4 lines), 13.5 free, nub 0.8 with 45-degree faces."""
    for sx in xs:
        xr, xf = sx * 4.5 + xs_off(sx), sx * 18 + xs_off(sx)
        d = -1 if down else 1
        arm_in = z_edge - d * 1.8            # inner face of the arm
        slot_c = arm_in - d * 0.5
        c("solid.box", length=abs(xf - xr), width=y1 - y0 + 2, height=1.0, center=[round((xr + xf) / 2, 3), round((y0 + y1) / 2, 3), round(slot_c, 3)],
          operation="cut", targets=[body], name=f"{prefix}Slot{sx:+d}")
        c("solid.cylinder", radius=0.5, height=y1 - y0 + 2, base=[xr, y0 - 1, round(slot_c, 3)], axis="Y", operation="cut", targets=[body], name=f"{prefix}Root{sx:+d}")
        cut_lo, cut_hi = sorted([slot_c - d * 0.5, z_edge + d * 0.5])
        c("solid.box", length=1.0, width=y1 - y0 + 2, height=round(cut_hi - cut_lo, 3), center=[round(xf - sx * 0.5, 3), round((y0 + y1) / 2, 3), round((cut_lo + cut_hi) / 2, 3)],
          operation="cut", targets=[body], name=f"{prefix}Free{sx:+d}")
        n0 = xf - sx * 4.0                    # nub spans 3 mm, ending 1 mm before the free end
        c("sketch.create", plane="YZ", offset=round(min(n0, n0 + sx * 3), 3), name=f"{prefix}NubSketch{sx:+d}")
        c("sketch.line", points=[[y1, round(z_edge - d * 0.1, 3)], [round(y1 - back, 3), round(z_edge + d * h, 3)], [round(y0 + h, 3), round(z_edge + d * h, 3)], [y0, round(z_edge - d * 0.1, 3)]], closed=True)
        c("sketch.finish")
        c("solid.extrude", sketch=f"{prefix}NubSketch{sx:+d}", distance=3, operation="join", targets=[body], name=f"{prefix}Nub{sx:+d}")
xs_off = lambda sx: 0
hook("HookLow", "BackPanel", (-1, 1), pbot, True, panel_front, panel_back)
# top nubs: 1.0 tall, 45-degree lead-in, 50-degree back face that bears on the top ledge (CatchTop) with the preload
hook("HookTop", "BackPanel", (-1, 1), ptop, False, panel_front, panel_back, h=1.0, back=top_back)
c("solid.box", length=2, width=6, height=34, center=[-37.5, pc, 87], operation="cut", targets=["BackPanel"], name="VentSlit")
c("solid.pattern.rectangular", features=["VentSlit"], dir1=[1, 0, 0], count1=13, spacing1=5, name="Vents")
# Speaker cradle behind the grille, for either speaker, cone or outlet facing the grille: the 28 x 28 x 9.9 square one
# (holes on one diagonal, not used) or the Waveshare 2030 Type B (30 x 20 x 6.8, no holes). The pocket is both outlines
# at once, 0.2 mm a side: a 28.4 square, plus 30.4 x 20.4 across the middle. Crush ribs 0.25 mm proud grip whichever is in.
# Four 0.8 mm pads hold its face off the grille. Leads: the square one's leaves the bottom wall, the Waveshare's an end wall.
spk_x, spk_z, spk_cl = -20.0, 36.0, 0.2
sq, ws_l, ws_h, spk_wall, spk_dep = 28.0, 30.0, 20.0, 1.35, 6.0   # square size; Waveshare length, height; wall; wall depth
def spk_box(name, op, hx, hz, y0, y1, dx=0.0, dz=0.0):
    c("solid.box", length=round(2 * hx, 3), width=round(y1 - y0, 3), height=round(2 * hz, 3), center=[round(spk_x + dx, 3), round((y0 + y1) / 2, 3), round(spk_z + dz, 3)],
      operation=op, targets=["BackPanel"], name=name)
ax, az = sq / 2 + spk_cl, sq / 2 + spk_cl              # square pocket half-sizes
bx, bz = ws_l / 2 + spk_cl, ws_h / 2 + spk_cl          # Waveshare pocket half-sizes
spk_box("SpeakerWalls", "join", bx + spk_wall, az + spk_wall, panel_front - spk_dep, panel_front + 0.2)
spk_box("SpeakerPocketSq", "cut", ax, az, panel_front - spk_dep - 1, panel_front)
spk_box("SpeakerPocketWs", "cut", bx, bz, panel_front - spk_dep - 1, panel_front)
for nm, hx, hz, dx, dz in (("SpeakerLeadSq", 2.5, spk_wall, 0, -(az + spk_wall / 2)),          # square: lead out the bottom
                           ("SpeakerLeadWsR", spk_wall, 3.25, bx + spk_wall / 2, 5.25),          # Waveshare, lead end to +X
                           ("SpeakerLeadWsL", spk_wall, 3.25, -(bx + spk_wall / 2), -5.25)):     # or turned round, to -X
    spk_box(nm, "cut", hx + 0.1, hz + 0.1, panel_front - spk_dep - 1, panel_front, dx, dz)
for i, (sx, sz) in enumerate(((-1, -1), (1, -1), (-1, 1), (1, 1))):     # pads under both outlines, clear of the grille slots
    spk_box(f"SpeakerPad{i + 1}", "join", 1.0, 0.75, panel_front - 0.8, panel_front + 0.1, sx * 13.0, sz * 8.25)
ribs = [(sx * 7.0, sz * az, "Z") for sx in (-1, 1) for sz in (-1, 1)]      # square: top and bottom walls
ribs += [(sx * ax, sz * 12.2, "X") for sx in (-1, 1) for sz in (-1, 1)]    # square: the short wall steps above and below the middle
ribs += [(bx, -4.0, "X"), (-bx, 4.0, "X")]                                  # Waveshare: its end walls, clear of the lead notches
for i, (rx, rz, n) in enumerate(ribs):
    ox, oz = (0.0, (0.15 if rz > 0 else -0.15)) if n == "Z" else ((0.15 if rx > 0 else -0.15), 0.0)
    c("solid.cylinder", radius=0.6, height=round(spk_dep - 0.8, 3), base=[round(spk_x + rx + ox, 3), round(panel_front - spk_dep, 3), round(spk_z + rz + oz, 3)], axis="Y",
      operation="join", targets=["BackPanel"], name=f"SpeakerRib{i + 1}")
c("solid.box", length=20, width=6, height=1.8, center=[-20, pc, 28], operation="cut", targets=["BackPanel"], name="GrilleSlot")
c("solid.pattern.rectangular", features=["GrilleSlot"], dir1=[0, 0, 1], count1=5, spacing1=4, name="Grille")
def cable_exit(p, body, dx):
    """The plug hole in the bottom corner and the zip-tie saddle 4.5 mm in front of it. The plug passes over the saddle;
    then the cable lies on it, and a 2.5 mm zip tie through the saddle's tunnel holds it down. The saddle hangs between
    two cheeks off the panel's inner face."""
    x, r = cable_x + dx, cable_d / 2 + 0.2
    # an upright rounded slot, PLUG_H wide and PLUG_W tall: turn the plug on its side and it goes straight through.
    # Its bottom is level with the saddle's top, so the cable lies straight from the hole onto the saddle.
    z0, z1 = sad_top, sad_top + PLUG_W
    c("sketch.create", plane="XZ", offset=round(panel_front - 1, 3), name=f"{p}PlugHoleSketch")   # sketch v is -Z
    c("sketch.slot.overall", p0=[round(x, 3), round(-z0, 3)], p1=[round(x, 3), round(-z1, 3)], width=PLUG_H)
    c("sketch.finish")
    c("solid.extrude", sketch=f"{p}PlugHoleSketch", distance=4.4, operation="cut", targets=[body], name=f"{p}PlugHole")
    sad_x0, sad_x1 = x - r - 0.3 - rib_t, phw + dx       # -X cheek 0.3 off the notch; +X cheek out to the panel's edge
    for nm, x0, x1 in (("L", sad_x0, sad_x0 + rib_t), ("R", x + r + 0.3, sad_x1)):
        c("solid.box", length=round(x1 - x0, 3), width=4.8, height=round(sad_top - pbot, 3), center=[round((x0 + x1) / 2, 3), panel_front - 2.3, round((sad_top + pbot) / 2, 3)],
          operation="join", targets=[body], name=f"{p}SaddleCheek{nm}")
    c("solid.box", length=round(sad_x1 - sad_x0, 3), width=6.0, height=round(sad_top - pbot, 3), center=[round((sad_x0 + sad_x1) / 2, 3), panel_front - 7.5, round((sad_top + pbot) / 2, 3)],
      operation="join", targets=[body], name=f"{p}Saddle")
    c("solid.box", length=round(sad_x1 - sad_x0 + 2, 3), width=3.0, height=1.4, center=[round((sad_x0 + sad_x1) / 2, 3), panel_front - 7.5, round(pbot + 0.9 + 0.7, 3)],
      operation="cut", targets=[body], name=f"{p}TieTunnel")
cable_exit("", "BackPanel", 0)
def pin(body, name, x, z):
    """Locating pin off the panel's inner face, straight up in the panel's print, with a 0.4 mm chamfer on its tip."""
    c("solid.cylinder", diameter=pin_d, height=pin_len + 0.4, base=[x, round(panel_front - pin_len, 3), z], axis="Y", operation="join", targets=[body], name=name)
    c("solid.chamfer", body=body, edges=[[round(x + pin_d / 2, 3), round(panel_front - pin_len, 3), z]], distance=0.4, name=name + "Tip")
pin("BackPanel", "PinR", pin_x, pin_z)
pin("BackPanel", "PinL", -pin_x, pin_z)
# Stiffening: a flange down each side and two ribs across, all 1.35 x 4 mm on the inner face. They stop short of the hook
# arms, the cable saddle and the top stops; the ribs pass under the vents (z 62) and between the vents and the buttons (z 106).
for sx in (-1, 1):
    c("solid.box", length=rib_t, width=rib_d + 0.2, height=115.0, center=[round(sx * (phw - rib_t / 2), 3), round(panel_front - rib_d / 2 + 0.1, 3), 68.5],
      operation="join", targets=["BackPanel"], name=f"SideFlange{'LR'[sx > 0]}")
for i, rz in enumerate((62.0, 106.0)):
    c("solid.box", length=round(2 * phw - 2 * rib_t + 0.2, 3), width=rib_d + 0.2, height=rib_t, center=[0, round(panel_front - rib_d / 2 + 0.1, 3), rz],
      operation="join", targets=["BackPanel"], name=f"CrossRib{i + 1}")
# Pull slot at the top centre: push a small flat screwdriver straight in, turn it a quarter turn so it hooks behind the
# panel, and pull. Both top hooks let go together, then the panel tips out at the top and lifts off the bottom hooks.
c("solid.box", length=4.5, width=4.4, height=1.2, center=[0, pc, round(ptop - 3.6, 3)], operation="cut", targets=["BackPanel"], name="PullSlot")
def stylus_holder(p, body, x, z, y_back, y_front):
    """Hole through the panel for the stylus, a sleeve off the inner face, and a 0.4 mm lead-in at the outside mouth. It runs
    along Y, which is straight up in the panel's print (outside face down), so the bore is truly round: no teardrop."""
    r = (stock_d + bore_cl) / 2
    c("solid.cylinder", diameter=round(2 * (r + sleeve_wall), 3), height=round(sleeve_len + 0.4, 3), base=[x, round(y_front - sleeve_len, 3), z], axis="Y",
      operation="join", targets=[body], name=f"{p}StylusSleeve")
    c("solid.cylinder", diameter=round(2 * r, 3), height=round(y_back - y_front + sleeve_len + 2, 3), base=[x, round(y_front - sleeve_len - 1, 3), z], axis="Y",
      operation="cut", targets=[body], name=f"{p}StylusBore")
    c("sketch.create", plane="XZ", offset=round(y_back + 0.01, 3), name=f"{p}StylusLeadInSketch")      # sketch v is -Z
    c("sketch.circle.center", center=[x, round(-z, 3)], radius=round(r + 0.4, 3))
    c("sketch.finish")
    c("solid.extrude", sketch=f"{p}StylusLeadInSketch", distance=0.44, direction="negative", taper="-45 deg", operation="cut", targets=[body], name=f"{p}StylusLeadIn")
stylus_holder("", "BackPanel", sty_x, sty_z, panel_back, panel_front)
pillar_end = pcb_y + 1.5 + 4.95 + 3.0      # guide block stops clear of the board's back-side parts
c("solid.box", length=18, width=round(panel_front + 0.4 - pillar_end, 3), height=10, center=[-28.5, round((pillar_end + panel_front + 0.4) / 2, 3), round(btn_z, 3)],
  operation="join", targets=["BackPanel"], name="ButtonGuide")
def buttons(p, panel, dx, y_back, y_end, tip_y):
    """Print-in-place RESET/BOOT: a pad cut free in the panel on a 13 mm living-hinge arm, with a 3 mm stalk that
    runs up the guide block (0.5 mm radial clearance) to the switch. All one body with the panel, printed at rest.
    Behind each pad is a `pocket_d` gap, then a 45-degree funnel down to the bore, so nothing over a pad is a bridge
    (a flat ceiling 1 mm over the pads sagged onto them in PETG). The pad's rim stops on the funnel at pocket_d + 0.6."""
    y_front = y_back - 2.4
    y_p = round(y_front - pocket_d, 3)              # where the funnel starts
    pads = [(nm, rnd, btn_x[nm] + dx, btn_x[nm] + dx + off, 3.0 if rnd else 2.75) for nm, rnd, off in (("Reset", True, -1.2), ("Boot", False, 0.95))]
    # every cut first, so no cut can trim a stalk or pad
    for nm, rnd, xs, xp, half in pads:              # round = RESET, square = BOOT; pads offset so they fit side by side
        z_root = btn_z + half + arm_len
        sh = half + 0.6                             # slot half-size: 0.6 mm round the pad
        if rnd:
            c("solid.cylinder", diameter=2 * sh, height=round(y_back + 1 - y_p, 3), base=[xp, y_p, btn_z], axis="Y", operation="cut", targets=[panel], name=f"{p}{nm}Slot")
        else:
            c("solid.box", length=2 * sh, width=round(y_back + 1 - y_p, 3), height=2 * sh, center=[xp, round((y_back + 1 + y_p) / 2, 3), btn_z], operation="cut", targets=[panel], name=f"{p}{nm}Slot")
        c("sketch.create", plane="XZ", offset=y_p, name=f"{p}{nm}FunnelSketch")     # sketch v is -Z
        if rnd:
            c("sketch.circle.center", center=[xp, round(-btn_z, 3)], radius=sh)
        else:
            c("sketch.line", points=[[round(xp - sh, 3), round(-btn_z - sh, 3)], [round(xp + sh, 3), round(-btn_z - sh, 3)], [round(xp + sh, 3), round(-btn_z + sh, 3)], [round(xp - sh, 3), round(-btn_z + sh, 3)]], closed=True)
        c("sketch.finish")
        c("solid.extrude", sketch=f"{p}{nm}FunnelSketch", distance=1.6, direction="negative", taper="-45 deg", operation="cut", targets=[panel], name=f"{p}{nm}Funnel")
        c("solid.box", length=4.35, width=3.4, height=round(z_root - btn_z, 3), center=[xp, round(y_front + 1.7, 3), round((btn_z + z_root) / 2, 3)], operation="cut", targets=[panel], name=f"{p}{nm}ArmSlot")   # panel only: 1.4 mm over the arm
        c("solid.cylinder", diameter=bore_d, height=round(y_p - y_end + 1, 3), base=[xs, round(y_end - 1, 3), btn_z], axis="Y", operation="cut", targets=[panel], name=f"{p}{nm}Bore")
    # The stalks are 4.3 mm apart, so the wall between two bores would be thinner than two lines: one slot holds both.
    xa, xb = pads[0][2], pads[1][2]
    c("solid.box", length=round(xb - xa, 3), width=round(y_p - 0.2 - y_end + 2, 3), height=round(bore_d - 0.1, 3), center=[round((xa + xb) / 2, 3), round((y_p - 0.2 + y_end - 2) / 2, 3), btn_z],   # kept off the bores' faces and tangents (kernel)
      operation="cut", targets=[panel], name=f"{p}BoreWeb")
    for nm, rnd, xs, xp, half in pads:
        z_root = btn_z + half + arm_len
        # the pad (full panel thickness), the 1.0 mm (5-layer) x 3.15 mm (7-line) arm on the outside face, and the stalk
        if rnd:
            c("solid.cylinder", diameter=2 * half, height=2.4, base=[xp, round(y_front, 3), btn_z], axis="Y", operation="join", targets=[panel], name=f"{p}{nm}Pad")
        else:
            c("solid.box", length=2 * half, width=2.4, height=2 * half, center=[xp, round(y_front + 1.2, 3), btn_z], operation="join", targets=[panel], name=f"{p}{nm}Pad")
        c("solid.box", length=3.15, width=arm_t, height=round(z_root + 0.8 - btn_z, 3), center=[xp, round(y_back - arm_t / 2, 3), round((btn_z + z_root + 0.8) / 2, 3)], operation="join", targets=[panel], name=f"{p}{nm}Arm")
        c("solid.cylinder", diameter=3.0, height=round(y_front + 0.1 - tip_y, 3), base=[xs, round(tip_y, 3), btn_z], axis="Y", operation="join", targets=[panel], name=f"{p}{nm}Stalk")
        # label beside the pad, sunk 0.6 mm, reading right way round from the back
        c("sketch.create", plane={"origin": [0, y_back, 0], "x_dir": [-1, 0, 0], "y_dir": [0, 0, 1]}, name=f"{p}{nm}LabelSketch")
        c("sketch.text", text=nm[0], at=[round(-(xp + (-1 if rnd else 1) * (half + 2.6)), 3), round(btn_z - 1.4, 3)], height=2.8, font="Liberation Sans Bold", align="center")   # bold: 0.59 mm strokes
        c("sketch.finish")
        c("solid.extrude", sketch=f"{p}{nm}LabelSketch", distance=0.6, direction="negative", operation="cut", targets=[panel], name=f"{p}{nm}Label")
buttons("", "BackPanel", 0, panel_back, pillar_end, pcb_y + 1.5 + sw_h + gap)

# Dark screen mask between the well and the LCD, located on the bosses
mz0 = wd + t
c("solid.box", length=88.5, width=0.8, height=59, center=[2.75, mz0 + 0.4, "zs"], operation="new", body_name="ScreenMask", name="MaskPlate")
c("solid.box", length="aa_w + 2", width=2, height="aa_h + 2", center=[0, mz0 + 0.4, "zs"], operation="cut", targets=["ScreenMask"], name="MaskWindow")
c("solid.cylinder", radius=round(boss_d / 2 + 0.2, 3), height=2, base=[bc - hx, mz0 - 0.6, f"zs - {hz}"], axis="Y", operation="cut", targets=["ScreenMask"], name="MaskBossHole")
c("solid.pattern.rectangular", features=["MaskBossHole"], dir1=[1, 0, 0], count1=2, spacing1=2 * hx, dir2=[0, 0, 1], count2=2, spacing2=2 * hz, name="MaskBossHoles")

# Badge accent body: the same outline, filling the 0.6 mm pocket
c("solid.extrude", sketch="BadgeSketch", distance=0.6, operation="new", touching="one_body", body_name="BadgeAccent", name="BadgeAccentFill")

# Corner test: the panel's +X bottom corner (bottom left as you face the back) with the cable notch, the saddle and
# one bottom hook, plus a test locating pin; and its catch, a scrap of floor with the hook's groove, a bottom stop and a
# socket for the pin. Push the panel scrap onto the catch: it should click, sit with no play, and hold the cable.
KX = 700
c("solid.box", length=round(phw - 3, 3), width=2.4, height=20, center=[round(KX + (phw + 3) / 2, 3), pc, pbot + 10], operation="new", body_name="CornerTest", name="CornerTestPlate")
c("solid.fillet", body="CornerTest", edges=[[KX + phw, pc, pbot]], radius=1, name="CornerTestCorner")
xs_off = lambda sx: KX
hook("CtHook", "CornerTest", (1,), pbot, True, panel_front, panel_back)
cable_exit("Ct", "CornerTest", KX)
tp_x, tp_z = 26.0, 14.0                      # the test pin: same pin and socket as the top corners, put where the scrap has room
pin("CornerTest", "CtPin", KX + tp_x, tp_z)
c("solid.box", length=round(phw - 3, 3), width=round(D - (pf - 12.5), 3), height=t, center=[round(KX + (phw + 3) / 2, 3), round((D + pf - 12.5) / 2, 3), t / 2], operation="new", body_name="CornerTestCatch", name="CornerTestFloor")
c("solid.box", length=3.3, width=round(low_catch_y - (pf - 0.2), 3), height=0.9, center=[KX + 15.5, round((low_catch_y + pf - 0.2) / 2, 3), round(t - 0.45, 3)],
  operation="cut", targets=["CornerTestCatch"], name="CornerTestGroove")
for nm, pts, x0, w in (("Stop", [[pf - 6.5, 1.5], [pf, 1.5], [pf, 6.0], [pf - 2.0, 6.0]], KX + 23, 6),
                       ("SocketPost", [[pf - 12.0, 1.5], [pf, 1.5], [pf, tp_z + 2.6], [pf - 4.6, tp_z + 2.6]], KX + tp_x - 2.6, 5.2)):
    c("sketch.create", plane="YZ", offset=x0, name=f"CornerTest{nm}Sketch")
    c("sketch.line", points=[[round(y, 3), round(z, 3)] for y, z in pts], closed=True)
    c("sketch.finish")
    c("solid.extrude", sketch=f"CornerTest{nm}Sketch", distance=w, operation="join", targets=["CornerTestCatch"], name=f"CornerTest{nm}")
socket("CornerTestCatch", "CornerTestSocket", KX + tp_x, tp_z)

# Button test: a scrap of back panel with both hinge pads, short stalks and 15 mm of guide, printed in place
BX = 270
c("solid.box", length=24, width=2.4, height=round(arm_len + 14, 3), center=[BX - 28.5, pc, round(btn_z + (arm_len + 14) / 2 - 8, 3)], operation="new", body_name="CouponButtons", name="CouponButtonPlate")
c("solid.box", length=18, width=15.4, height=10, center=[BX - 28.5, panel_front + 0.4 - 7.7, btn_z], operation="join", targets=["CouponButtons"], name="CouponButtonGuide")
buttons("Cp", "CouponButtons", BX, panel_back, panel_front + 0.4 - 15.4, panel_front + 0.4 - 15.4 - 4)
# Button-only test: just the panel scrap, both pads and arms, and a 4 mm guide with the stop gap and stalk stubs.
# About ten minutes, for checking the slots print free and the feel, in PLA or PETG.
TX = 600
c("solid.box", length=24, width=2.4, height=round(arm_len + 14, 3), center=[TX - 28.5, pc, round(btn_z + (arm_len + 14) / 2 - 8, 3)], operation="new", body_name="ButtonTest", name="ButtonTestPlate")
c("solid.box", length=18, width=4.4, height=10, center=[TX - 28.5, panel_front + 0.4 - 2.2, btn_z], operation="join", targets=["ButtonTest"], name="ButtonTestGuide")
buttons("Bt", "ButtonTest", TX, panel_back, panel_front + 0.4 - 4.4, panel_front + 0.4 - 4.4 - 2)


# Stylus holder test: a 16 mm square of back panel with the hole, lead-in and sleeve, printed like the panel
SX = 330
c("solid.box", length=16, width=2.4, height=16, center=[SX + sty_x, pc, sty_z + 2], operation="new", body_name="HolderTest", name="HolderTestPlate")
stylus_holder("Ht", "HolderTest", SX + sty_x, sty_z, panel_back, panel_front)

# microSD test: a scrap of front plate with the floppy recess, card mouth, shelf, rails and domes, plus a dummy card
DX = 420
sd_cz0, sd_cz1 = sd_pcb_bot - 2.3, sd_card_z + 2.6   # plate scrap: just under the shelf to just over the slot's bevel
c("solid.box", length=sd_board_w + 6, width=t, height=round(sd_cz1 - sd_cz0, 3), center=[round(DX + sd_x0 + sd_board_w / 2, 3), t / 2, round((sd_cz0 + sd_cz1) / 2, 3)], operation="new", body_name="CouponSd", name="CouponSdPlate")
sd_mount("CouponSd", DX)
c("solid.box", length=11, width=15, height=0.8, center=[DX + sd_x, -25, sd_card_z], operation="new", body_name="CouponSdCard", name="CouponSdCard")

# Screw boss test, in the housing's print orientation (front face down): a 30 x 14 scrap of front plate with two bosses
RX = 520
c("solid.box", length=30, width="t", height=14, center=[RX, "t/2", "zs"], operation="new", body_name="ScrewBossTest", name="ScrewBossTestPlate")
for i in range(2):
    board_boss(f"Test{i + 1}", "ScrewBossTest", RX - 7.5 + 15 * i, round(zs, 3))

json.dump({"commands": C}, open(sys.argv[1], "w"), indent=1)
print(f"phw={phw} pin_z={pin_z} low_catch_y={low_catch_y:.3f} top_catch_y={top_catch_y:.3f} zs={zs:.3f} pcb_y={pcb_y} panel y {panel_front:.2f}..{panel_back:.2f} top {ptop:.3f} btn_z={btn_z:.3f} steps={len(C)}")
