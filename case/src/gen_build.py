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
# Stylus silo, entered from the top at the back-left corner. Defaults fit a DS-style stylus; measure the real one.
stylus_bore, stylus_depth = 5.0, 85.0     # bore diameter (0.5 mm over a 4.5 mm stylus: slides in PLA and PETG), depth below the cap seat
stylus_d = 4.5                             # printed stylus diameter
bump = 0.35                                # two short detent bumps under the seat stand this far in: 0.1 mm grip each side, no friction below them
stylus_flat = 0.95                         # printed stylus: flat 0.95 below its axis, so it prints lying down (3.2 mm tall)
knob_len = 5.0                             # the stylus's 6 mm knob sits flush in a 5 mm seat, with a deep finger scoop beside it
silo_x, silo_y = -43.5, 80.0
# microSD extension (UCTRONICS-style): 28 x 28 mm remote board behind the floppy slot. Hole size and
# positions are estimates from the listing photo: measure the real board. u runs along the socket edge, v toward the FFC edge.
sd_board, sd_hole = 28.0, 2.7
sd_holes = ((24.5, 3.5), (3.5, 24.5))        # hole centres (u, v) from the socket-side corner
sd_sock_u, sd_sock_w = 10.0, 14.0            # socket centre along u, socket width
sd_x, sd_card_z, sd_inset = 17.0, 39.0, 1.0  # slot centre X, card plane height, socket mouth behind the front face
bx, bz = -(W / 2) + 13.5, 13.5                              # badge centre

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
c("solid.box", length="aa_w + 2*margin", width=3, height="aa_h + 2*margin", center=[0, wd + t / 2, "zs"], operation="cut", name="ScreenOpening")

# Front details
c("solid.box", length=26, width=2.4, height=2.4, center=[17, round(t - 1.8, 3), 39], operation="cut", name="FloppySlot")   # leaves 0.6 (3 layers) of plate
# Badge: Anthony's own logo from case/badge/logo.svg (never committed), else a blank plate. 9 mm tall, 0.6 mm inset.
logo = Path(sys.argv[2]) if len(sys.argv) > 2 else Path(__file__).resolve().parent.parent / "badge" / "logo.svg"   # optional 2nd arg: logo path
c("sketch.create", plane={"origin": [0, 0.6, 0], "x_dir": [1, 0, 0], "y_dir": [0, 0, 1]}, name="BadgeSketch")   # normal -Y, out of the face
if logo.exists():
    c("sketch.insert_svg", text=logo.read_text(), at=[bx, bz], height=9, align="center")
else:
    c("sketch.line", points=[[bx - 3.75, bz - 4.5], [bx + 3.75, bz - 4.5], [bx + 3.75, bz + 4.5], [bx - 3.75, bz + 4.5]], closed=True)
c("sketch.finish")
c("solid.extrude", sketch="BadgeSketch", distance=1.1, operation="cut", targets=["Housing"], name="BadgePocket")

# Board ledges (USB-C revision spacing) with locating pins into the PCB's 3.2 mm corner holes
c("solid.cylinder", radius=3.0, height="pcb_y - t", base=[bc - hx, "t", f"zs - {hz}"], axis="Y", operation="join", name="BoardBoss")
cap_t = 2.0                                  # board caps: push-on disks over the pins, behind the PCB
c("solid.cylinder", diameter=2.8, height=round(1.6 + cap_t, 3), base=[bc - hx, "pcb_y - 0.1", f"zs - {hz}"], axis="Y", operation="join", name="BoardPin")
c("solid.pattern.rectangular", features=["BoardBoss", "BoardPin"], dir1=[1, 0, 0], count1=2, spacing1=2 * hx, dir2=[0, 0, 1], count2=2, spacing2=2 * hz, name="BoardBosses")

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
    gusset(f"StopTop{'LR'[sx>0]}", [[pf - 6.5, top_in + 0.5], [pf, top_in + 0.5], [pf, top_in - 4.0], [pf - 2.0, top_in - 4.0]], sx * 34 - 3, 6)

# Catch grooves for the panel hooks, and a pry notch at the top of the back rim
for sx in (-1, 1):
    c("solid.box", length=5, width=2.8, height=0.9, center=[sx * 15.5, pf - 0.2 + 1.4, round(t - 0.45, 3)], operation="cut", targets=["Housing"], name=f"GrooveLow{'LR'[sx>0]}")
    c("solid.box", length=5, width=2.8, height=1.1, center=[sx * 15.5, pf - 0.2 + 1.4, round(top_in + 0.35, 3)], operation="cut", targets=["Housing"], name=f"GrooveTop{'LR'[sx>0]}")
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


# Stylus silo: a horizontal tube in print (front face down), so its outside has a 45-degree keel down to the side wall
# and the bore has a teardrop top pointing at the back, which is up in print.
def tear(name, body, cx, cy, r, z0, h, cap=None):
    """Cut a vertical hole that is horizontal in print: a circle with a 45-degree top pointing +Y (up in print),
    flattened at `cap` above the centre when the point would come too close to the outside."""
    k = r * math.sqrt(0.5)
    top = [[cx, round(cy + r * math.sqrt(2), 3)]] if cap is None else [[round(cx + 2 * k - cap, 3), round(cy + cap, 3)], [round(cx - 2 * k + cap, 3), round(cy + cap, 3)]]
    c("sketch.create", plane="XY", offset=round(z0, 3), name=f"{name}Sketch")
    c("sketch.circle.center", center=[cx, cy], radius=round(r, 3))
    c("sketch.line", points=[[round(cx - k, 3), round(cy + k, 3)], [round(cx + k, 3), round(cy + k, 3)]] + top, closed=True)
    c("sketch.finish")
    c("solid.extrude", sketch=f"{name}Sketch", distance=round(h, 3), operation="cut", targets=[body], name=name)
def silo_cut(p, body, cx, cy, z0, z1, zb):
    r = stylus_bore / 2
    tear(f"{p}Bore", body, cx, cy, r, z0, z1 - z0)
    for sx, nm in ((-1, "L"), (1, "R")):          # detent bumps 2 mm long, 1.0 wide (5 layers in print), centred at zb
        c("solid.box", length=0.6, width=1.0, height=2.0, center=[round(cx + sx * (r - bump + 0.3), 3), cy, round(zb, 3)],
          operation="join", targets=[body], name=f"{p}Bump{nm}")
def silo_top(p, body, cx, cy, ztop):
    """Seat for the knob, and a 6 mm-deep finger scoop on the +X side with 45-degree roofs (it's a tunnel in print)."""
    tear(f"{p}Seat", body, cx, cy, 3.3, ztop - knob_len, knob_len + 1, cap=4.0)
    c("sketch.create", plane="XY", offset=round(ztop - 6, 3), name=f"{p}ScoopSketch")
    c("sketch.line", points=[[cx, round(cy - 3.5, 3)], [cx + 9, round(cy - 3.5, 3)], [cx + 9, round(cy + 0.5, 3)], [round(cx + 5.5, 3), cy + 4.0], [cx, cy + 4.0]], closed=True)
    c("sketch.finish")
    c("solid.extrude", sketch=f"{p}ScoopSketch", distance=7, operation="cut", targets=[body], name=f"{p}Scoop")
def stylus(p, cx, cy, z_seat, length):
    """Original stylus, printed lying on its flat: a 6 mm knob seated flush in the counterbore, 4.5 mm body, cone,
    1.5 mm round tip. Everything is cut flat `stylus_flat` below the axis on the front (-Y) side. That flat is the bed,
    and it's shallow enough (under 0.7 x the tip radius) that nothing left below the axis overhangs past 45 degrees.
    A 1.4 mm key tab on the knob drops into the silo's finger scoop, so the flat always faces the front and the two
    detent bumps catch the round sides. A 0.8 mm groove round the knob, 2 mm down, takes a fingernail."""
    d = stylus_d
    z_tip = z_seat - length
    zt = z_seat + knob_len                          # knob: 6 mm, with a 0.6 mm-deep, 0.8 mm groove 2 mm under the top
    c("solid.cylinder", diameter=6.0, height=round(knob_len - 2.8, 3), base=[cx, cy, round(z_seat, 3)], axis="Z", operation="new", body_name=f"{p}Stylus", name=f"{p}StylusCap")
    c("solid.cylinder", diameter=4.8, height=0.8, base=[cx, cy, round(zt - 2.8, 3)], axis="Z", operation="join", targets=[f"{p}Stylus"], name=f"{p}StylusGroove")
    c("solid.cylinder", diameter=6.0, height=2.0, base=[cx, cy, round(zt - 2.0, 3)], axis="Z", operation="join", targets=[f"{p}Stylus"], name=f"{p}StylusKnobTop")
    c("solid.cylinder", diameter=round(d, 3), height=round(length - 6, 3), base=[cx, cy, round(z_tip + 6, 3)], axis="Z", operation="join", targets=[f"{p}Stylus"], name=f"{p}StylusBody")
    c("sketch.create", plane="XY", offset=round(z_tip + 6, 3), name=f"{p}StylusConeSketch")
    c("sketch.circle.center", center=[cx, cy], radius=round(d / 2, 3))
    c("sketch.finish")
    c("solid.extrude", sketch=f"{p}StylusConeSketch", distance=4.6, direction="negative", taper=f"-{round(math.degrees(math.atan((d / 2 - 1.5) / 4.6)), 3)} deg",
      operation="join", targets=[f"{p}Stylus"], name=f"{p}StylusCone")
    c("solid.sphere", radius=1.5, center=[cx, cy, round(z_tip + 1.4, 3)], operation="join", targets=[f"{p}Stylus"], name=f"{p}StylusTip")
    c("solid.box", length=1.8, width=1.6, height=1.4, center=[cx + 3.5, round(cy - stylus_flat + 0.8, 3), round(zt - 0.7, 3)],
      operation="join", targets=[f"{p}Stylus"], name=f"{p}StylusTab")                 # r 2.6..4.4, 8 layers thick in print
    c("solid.box", length=20, width=10, height=round(length + knob_len + 6, 3), center=[cx, round(cy - stylus_flat - 5, 3), round(z_tip - 3 + (length + knob_len + 6) / 2, 3)],
      operation="cut", targets=[f"{p}Stylus"], name=f"{p}StylusFlat")
z_top = rear_top(silo_y)                          # top surface above the silo
z_seat = z_top - knob_len                         # knob seat (counterbore floor)
z_bot = z_top - 2.0 - stylus_depth
c("sketch.create", plane="XY", offset=round(z_bot - 1.2, 3), name="SiloSketch")
c("sketch.line", points=[[-47.6, silo_y - 10], [round(silo_x + 3.85, 3), round(silo_y - 10 + (silo_x + 3.85 + 47.6), 3)], [round(silo_x + 3.85, 3), silo_y + 5], [-47.6, silo_y + 5]], closed=True)   # 1.35 wall
c("sketch.finish")
c("solid.extrude", sketch="SiloSketch", distance=round(z_top - 1 - (z_bot - 1.2), 3), operation="join", targets=["Housing"], name="Silo")
# The finger scoop runs past the tube, so the tube's top 7 mm is widened (same 45-degree keel, started lower) to
# keep at least 1 mm of wall round the scoop. It sits well above the button guide block.
c("sketch.create", plane="XY", offset=round(z_top - 8, 3), name="SiloHeadSketch")
c("sketch.line", points=[[-47.6, silo_y - 18], [round(silo_x + 10, 3), round(silo_y - 18 + (silo_x + 10 + 47.6), 3)], [round(silo_x + 10, 3), silo_y + 5], [-47.6, silo_y + 5]], closed=True)
c("sketch.finish")
c("solid.extrude", sketch="SiloHeadSketch", distance=7, operation="join", targets=["Housing"], name="SiloHead")
silo_cut("Silo", "Housing", silo_x, silo_y, z_bot, z_top + 1, z_seat - 2.5)
silo_top("Silo", "Housing", silo_x, silo_y, z_top)

# microSD remote board behind the floppy slot: it slides in from behind along two C-rails that grow from the
# front plate, socket mouth into a pocket in the plate, and two small domes on the shelf click into its holes.
sd_pcb_top = sd_card_z - 1.0
sd_pcb_bot = sd_pcb_top - 1.6
sd_x0 = sd_x - sd_sock_u                     # board's socket-side corner
sd_y0 = sd_inset + 0.3                       # board front edge (socket overhangs it by about 0.3)
def sd_mount(body, dx):
    x0, y1 = sd_x0 + dx, sd_y0 + sd_board + 2.2
    c("solid.box", length=round(sd_sock_w + 0.4, 3), width=t + 2, height=2.2, center=[sd_x + dx, t / 2, sd_card_z - 0.05], operation="cut", targets=[body], name=f"SdMouth{dx}")
    c("solid.box", length=sd_board + 2, width=round(t + 0.1 - sd_y0 + 0.1, 3), height=2.0, center=[round(x0 + sd_board / 2, 3), round((sd_y0 - 0.1 + t + 0.1) / 2, 3), round(sd_pcb_bot + 0.8, 3)],
      operation="cut", targets=[body], name=f"SdBoardPocket{dx}")
    c("solid.box", length=sd_board + 1.6, width=round(y1 - t, 3), height=1.8, center=[round(x0 + sd_board / 2, 3), round((t + y1) / 2, 3), round(sd_pcb_bot - 0.9, 3)],
      operation="join", targets=[body], name=f"SdShelf{dx}")
    lip_z0, lip_z1 = sd_pcb_top + 0.35, sd_pcb_top + 1.7   # lip 1.35 (3 lines)
    for sx, xe in ((-1, x0), (1, x0 + sd_board)):       # C-rails: wall 0.2 off the board edge, lip 1.2 over it
        c("solid.box", length=1.8, width=round(y1 - t, 3), height=round(lip_z1 - (sd_pcb_bot - 1.8), 3), center=[round(xe + sx * 1.1, 3), round((t + y1) / 2, 3), round((lip_z1 + sd_pcb_bot - 1.8) / 2, 3)],
          operation="join", targets=[body], name=f"SdRailWall{dx}{sx:+d}")
        c("solid.box", length=1.4, width=round(y1 - t, 3), height=round(lip_z1 - lip_z0, 3), center=[round(xe - sx * 0.5, 3), round((t + y1) / 2, 3), round((lip_z0 + lip_z1) / 2, 3)],
          operation="join", targets=[body], name=f"SdRailLip{dx}{sx:+d}")
    for i, (u, v) in enumerate(sd_holes):                # detents: 0.45 mm domes that click into the board's holes
        c("solid.sphere", radius=1.0, center=[round(x0 + u, 3), round(sd_y0 + v, 3), round(sd_pcb_bot - 0.55, 3)], operation="join", targets=[body], name=f"SdDetent{dx}_{i}")
sd_mount("Housing", 0)
# FFC guide: a channel on the inside of the front plate below the TF-slot plug, so the ribbon hangs straight
tf_x = bc + 3.65                             # TF socket centre (board x about +3.6 mm, from the photo)
for sx in (-1, 1):
    c("solid.box", length=1.35, width=18, height=13, center=[round(tf_x + sx * 7.0, 3), t + 9, 48.5], operation="join", targets=["Housing"], name=f"SdFfcGuide{'LR'[sx > 0]}")

# Back panel (recessed 2.7 mm)
hw_D = W / 2 - step - (D - bez) * a
# The panel goes in through the back rim, which the 5 mm rear corner rounds and the 3 mm top round narrow to
# (hw_D - 5) x (rear_top(D) - 3). So the panel is sized to that lip with 0.3 mm a side, not to the wider seat behind it.
lip_hw, lip_top = hw_D - 5, rear_top(D) - 3
phw, ptop, pbot = round(lip_hw - 0.3, 2), round(lip_top - 0.3, 3), t + 0.3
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
# top nubs: 1.0 tall, 45-degree lead-in, 60-degree back face that catches behind the top lip (still pries out)
hook("HookTop", "BackPanel", (-1, 1), ptop, False, panel_front, panel_back, h=1.0, back=0.58)
c("solid.box", length=2, width=6, height=34, center=[-37.5, pc, 87], operation="cut", targets=["BackPanel"], name="VentSlit")
c("solid.pattern.rectangular", features=["VentSlit"], dir1=[1, 0, 0], count1=13, spacing1=5, name="Vents")
c("solid.cylinder", radius=16.0, height=4.4, base=[-20, panel_front - 4, 36], axis="Y", operation="join", targets=["BackPanel"], name="SpeakerRing")
c("solid.cylinder", diameter=28.4, height=4.4, base=[-20, panel_front - 4.4, 36], axis="Y", operation="cut", targets=["BackPanel"], name="SpeakerBore")
c("solid.box", length=20, width=6, height=1.8, center=[-20, pc, 28], operation="cut", targets=["BackPanel"], name="GrilleSlot")
c("solid.pattern.rectangular", features=["GrilleSlot"], dir1=[0, 0, 1], count1=5, spacing1=4, name="Grille")
# USB-C panel jack for the flat cable's female end.
# Overmould size is estimated from the listing photo: measure the real cable and change these four, then reprint the panel.
jack_w, jack_t, jack_l, shoulder = 12.0, 4.6, 20.0, 1.5   # overmould width, thickness, length; metal shell sticking out in front of it
shell_w, shell_t = 8.94, 3.26                            # USB-C receptacle shell (standard size)
cl = 0.15
def slot_cut(body, name, xc, zc, length, width, y0, depth):
    c("sketch.create", plane="XZ", offset=round(y0, 3), name=name + "Sketch")
    c("sketch.slot.overall", p0=[round(xc - length / 2, 3), round(-zc, 3)], p1=[round(xc + length / 2, 3), round(-zc, 3)], width=round(width, 3))
    c("sketch.finish")
    c("solid.extrude", sketch=name + "Sketch", distance=round(depth, 3), operation="cut", targets=[body], name=name)
def jack(p, body, JX, JZ, y_back, y_front):
    iw, it = jack_w + 2 * cl, jack_t + 2 * cl
    face_y = y_back - shoulder                 # overmould's front shoulder bears on this wall
    rear_y = face_y - jack_l
    tube_end = rear_y - 1.25
    c("solid.box", length=iw + 3.6, width=round(y_front + 0.4 - tube_end, 3), height=it + 3.6, center=[JX, round((y_front + 0.4 + tube_end) / 2, 3), JZ],
      operation="join", targets=[body], name=p + "Tube")
    slot_cut(body, p + "Pocket", JX, JZ, iw, it, tube_end - 1, face_y - tube_end + 1)
    slot_cut(body, p + "ShellHole", JX, JZ, shell_w + 2 * cl, shell_t + 2 * cl, face_y - 0.5, shoulder + 1.5)
    for sx in (-1, 1):                         # crush ribs: r 0.5, 0.2 mm into the pocket, 0.8 wide where they meet it
        for sz in (-1, 1):
            c("solid.cylinder", radius=0.5, height=round(jack_l - 3, 3), base=[JX + sx * 4.6, round(rear_y + 1.5, 3), round(JZ + sz * (it / 2 + 0.3), 3)], axis="Y",
              operation="join", targets=[body], name=f"{p}Rib{sx:+d}{sz:+d}")
        c("solid.cylinder", radius=0.5, height=round(jack_l - 3, 3), base=[round(JX + sx * (iw / 2 + 0.3), 3), round(rear_y + 1.5, 3), JZ], axis="Y",
          operation="join", targets=[body], name=f"{p}EndRib{sx:+d}")
    for sz in (-1, 1):                         # two latch tongues that click over the overmould's back
        wall_c = JZ + sz * (it / 2 + 0.9)
        for sx in (-1, 1):
            c("solid.box", length=0.8, width=round(y_front - 3 - tube_end + 1, 3), height=2.0, center=[JX + sx * 3.4, round((y_front - 3 + tube_end - 1) / 2, 3), round(wall_c, 3)],
              operation="cut", targets=[body], name=f"{p}Slit{sx:+d}{sz:+d}")
        zw = JZ + sz * it / 2
        c("sketch.create", plane="YZ", offset=JX - 3.0, name=f"{p}LatchSketch{sz:+d}")
        c("sketch.line", points=[[round(rear_y - 0.15, 3), round(zw + sz * 0.1, 3)], [round(rear_y - 0.15, 3), round(zw - sz * 1.0, 3)],
                                 [round(tube_end, 3), round(zw, 3)], [round(tube_end, 3), round(zw + sz * 0.1, 3)]], closed=True)
        c("sketch.finish")
        c("solid.extrude", sketch=f"{p}LatchSketch{sz:+d}", distance=6.0, operation="join", targets=[body], name=f"{p}Latch{sz:+d}")
    return rear_y
JX, JZ = 34.1, round(zs - 1.8, 3)   # tube's outer edge 0.37 inside the rim lip, so it passes when the panel goes in
rear_y = jack("Jack", "BackPanel", JX, JZ, panel_back, panel_front)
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
c("solid.cylinder", radius=3.2, height=2, base=[bc - hx, mz0 - 0.6, f"zs - {hz}"], axis="Y", operation="cut", targets=["ScreenMask"], name="MaskBossHole")
c("solid.pattern.rectangular", features=["MaskBossHole"], dir1=[1, 0, 0], count1=2, spacing1=2 * hx, dir2=[0, 0, 1], count2=2, spacing2=2 * hz, name="MaskBossHoles")

# Badge accent body: the same outline, filling the 0.6 mm pocket
c("solid.extrude", sketch="BadgeSketch", distance=0.6, operation="new", touching="one_body", body_name="BadgeAccent", name="BadgeAccentFill")

# Test-fit coupon: one hook on a strip of panel, and its catch (a piece of floor with the groove and a stop)
CX = 150
c("solid.box", length=26, width=2.4, height=12, center=[CX + 13, pc, pbot + 6], operation="new", body_name="CouponHook", name="CouponStrip")
xs_off = lambda sx: CX + 1
hook("CpHook", "CouponHook", (1,), pbot, True, panel_front, panel_back)
c("solid.box", length=30, width=14.6, height=t, center=[CX + 13, D - 7.3, t / 2], operation="new", body_name="CouponCatch", name="CouponFloor")
c("solid.box", length=5, width=2.8, height=0.9, center=[CX + 1 + 15.5, pf - 0.2 + 1.4, round(t - 0.45, 3)], operation="cut", targets=["CouponCatch"], name="CouponGroove")
c("sketch.create", plane="YZ", offset=CX + 1, name="CouponStopSketch")
c("sketch.line", points=[[pf - 6.5, 1.5], [pf, 1.5], [pf, 6.0], [pf - 2.0, 6.0]], closed=True)
c("sketch.finish")
c("solid.extrude", sketch="CouponStopSketch", distance=6, operation="join", targets=["CouponCatch"], name="CouponStop")

c("solid.box", length=30, width=2.4, height=22, center=[200, pc, JZ], operation="new", body_name="CouponJack", name="CouponJackPlate")
jack("CpJack", "CouponJack", 200.0, JZ, panel_back, panel_front)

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

stylus("", silo_x, silo_y, z_seat, round(z_seat - z_bot - 1, 3))

# Silo test: 15 mm of the same bore (seat, scoop, detent bumps) in a block printed the same way as the housing, and a short stylus
SX = 330
c("solid.box", length=16, width=16, height=15, center=[SX + silo_x + 2, silo_y, 105], operation="new", body_name="CouponSilo", name="CouponSiloBlock")
silo_cut("CpSilo", "CouponSilo", SX + silo_x, silo_y, 95, 115, 112.5 - knob_len - 2.5)
silo_top("CpSilo", "CouponSilo", SX + silo_x, silo_y, 112.5)
stylus("Cp", SX + silo_x, silo_y + 30, 112.5 - knob_len, 22)

# microSD test: a scrap of front plate with the slot, mouth, board pocket, shelf and pins, two clips and a dummy card
DX = 420
c("solid.box", length=sd_board + 6, width=t, height=10, center=[round(DX + sd_x0 + sd_board / 2, 3), t / 2, sd_card_z], operation="new", body_name="CouponSd", name="CouponSdPlate")
c("solid.box", length=26, width=2.4, height=2.4, center=[DX + sd_x, round(t - 1.8, 3), sd_card_z], operation="cut", targets=["CouponSd"], name="CpSdFloppy")
sd_mount("CouponSd", DX)
c("solid.box", length=11, width=15, height=0.8, center=[DX + sd_x, -25, sd_card_z], operation="new", body_name="CouponSdCard", name="CouponSdCard")

# Board caps: the board is held by its four corner pins, which stand 2 mm proud of the PCB back. Each cap is a
# 6.6 mm disk (1.8 wall) with a 3.0 mm hole and three 0.15 mm crush ribs, 0.8 wide (0.1 mm grip on the 2.8 mm pin). Printed flat.
def board_cap(name, x, y0, z):
    c("solid.cylinder", diameter=6.6, height=cap_t, base=[x, round(y0, 3), z], axis="Y", operation="new", body_name=name, name=name + "Disk")
    c("solid.cylinder", diameter=3.0, height=cap_t + 1, base=[x, round(y0 - 0.5, 3), z], axis="Y", operation="cut", targets=[name], name=name + "Hole")
    for i in range(3):
        a_ = math.radians(90 + 120 * i)
        c("solid.cylinder", diameter=1.2, height=cap_t, base=[round(x + 1.95 * math.cos(a_), 3), round(y0, 3), round(z + 1.95 * math.sin(a_), 3)], axis="Y",
          operation="join", targets=[name], name=f"{name}Rib{i}")
for i, (sx, sz) in enumerate([(-1, -1), (1, -1), (-1, 1), (1, 1)]):
    board_cap(f"BoardCap{i + 1}", round(bc + sx * hx, 3), pcb_y + 1.5, round(zs + sz * hz, 3))
# Board-retention test, in the housing's print orientation (front face down, so the pin stands upright like in the housing)
RX = 520
c("solid.box", length=12, width=2.0, height=12, center=[RX, 1.0, zs], operation="new", body_name="CouponBoss", name="CouponBossBase")
c("solid.cylinder", radius=3.0, height="pcb_y - t", base=[RX, "t", "zs"], axis="Y", operation="join", targets=["CouponBoss"], name="CouponBossColumn")
c("solid.cylinder", diameter=2.8, height=round(1.6 + cap_t, 3), base=[RX, "pcb_y - 0.1", "zs"], axis="Y", operation="join", targets=["CouponBoss"], name="CouponBossPin")
board_cap("CouponCap", RX + 10, pcb_y + 1.5, zs)

json.dump({"commands": C}, open(sys.argv[1], "w"), indent=1)
print(f"phw={phw} JX={JX} JZ={JZ} rear_y={rear_y:.2f} zs={zs:.3f} pcb_y={pcb_y} panel y {panel_front:.2f}..{panel_back:.2f} top {ptop:.3f} btn_z={btn_z:.3f} steps={len(C)}")
