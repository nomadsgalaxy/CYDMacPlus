"""Build print-oriented PrusaSlicer 3MF plates from the case STLs (assembled Mac coordinates).

usage: python3 -I make3mf.py <stl_dir> <out_dir>
"""
import sys, zipfile, numpy as np
from pathlib import Path

src, out = Path(sys.argv[1]), Path(sys.argv[2])
out.mkdir(parents=True, exist_ok=True)

FRONT_DOWN = np.array([[1, 0, 0], [0, 0, -1], [0, 1, 0]], float)  # Mac front (y=0) onto the bed
X_UP = np.array([[0, 1, 0], [0, 0, 1], [1, 0, 0]], float)          # a U-clip extruded along X stands on its U
FLAT = np.eye(3)
CAP_DOWN = np.diag([1.0, -1.0, -1.0])                              # stylus: cap on the bed, tip up
BACK_DOWN = np.array([[1, 0, 0], [0, 0, 1], [0, -1, 0]], float)   # Mac back onto the bed


def read_stl(path):
    data = path.read_bytes()
    n = int.from_bytes(data[80:84], "little")
    rec = np.frombuffer(data, dtype=np.dtype([("n", "<f4", 3), ("v", "<f4", (3, 3)), ("a", "<u2")]), count=n, offset=84)
    return rec["v"].astype(float)  # (n, 3, 3)


def mesh(tris):
    pts = tris.reshape(-1, 3)
    verts, idx = np.unique(np.round(pts, 5), axis=0, return_inverse=True)
    faces = idx.reshape(-1, 3)
    faces = faces[(faces[:, 0] != faces[:, 1]) & (faces[:, 1] != faces[:, 2]) & (faces[:, 0] != faces[:, 2])]
    return verts, faces


def plate(name, objects):
    """objects: [(object_name, [(volume_name, stl, extruder)], rotation, (bed_x, bed_y))]"""
    model, config = [], []
    for oid, (oname, vols, rot, (bx, by)) in enumerate(objects, start=1):
        tris = [read_stl(src / stl) @ rot.T for _, stl, _ in vols]
        allpts = np.concatenate([t.reshape(-1, 3) for t in tris])
        lo, hi = allpts.min(0), allpts.max(0)
        shift = np.array([-(lo[0] + hi[0]) / 2, -(lo[1] + hi[1]) / 2, -lo[2]])
        vparts, tparts, cfg, vbase, tbase = [], [], [], 0, 0
        for (vname, _, ext), t in zip(vols, tris):
            v, f = mesh(t + shift)
            vparts.append("".join(f'<vertex x="{x:.5f}" y="{y:.5f}" z="{z:.5f}"/>' for x, y, z in v))
            tparts.append("".join(f'<triangle v1="{a + vbase}" v2="{b + vbase}" v3="{c + vbase}"/>' for a, b, c in f))
            cfg.append(f'<volume firstid="{tbase}" lastid="{tbase + len(f) - 1}">'
                       f'<metadata type="volume" key="name" value="{vname}"/>'
                       f'<metadata type="volume" key="volume_type" value="ModelPart"/>'
                       f'<metadata type="volume" key="extruder" value="{ext}"/></volume>')
            vbase += len(v); tbase += len(f)
        model.append((oid, f'<object id="{oid}" name="{oname}" type="model"><mesh><vertices>{"".join(vparts)}</vertices>'
                           f'<triangles>{"".join(tparts)}</triangles></mesh></object>', bx, by))
        config.append(f'<object id="{oid}" instances_count="1"><metadata type="object" key="name" value="{oname}"/>'
                      f'<metadata type="object" key="extruder" value="{vols[0][2]}"/>{"".join(cfg)}</object>')
    xml = ('<?xml version="1.0" encoding="UTF-8"?><model unit="millimeter" xml:lang="en-US" '
           'xmlns="http://schemas.microsoft.com/3dmanufacturing/core/2015/02" '
           'xmlns:slic3rpe="http://schemas.slic3r.org/3mf/2017/06"><metadata name="slic3rpe:Version3mf">1</metadata><resources>'
           + "".join(o for _, o, _, _ in model) + "</resources><build>"
           + "".join(f'<item objectid="{oid}" transform="1 0 0 0 1 0 0 0 1 {bx} {by} 0" printable="1"/>' for oid, _, bx, by in model)
           + "</build></model>")
    with zipfile.ZipFile(out / name, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("[Content_Types].xml", '<?xml version="1.0" encoding="UTF-8"?><Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">'
                   '<Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/>'
                   '<Default Extension="model" ContentType="application/vnd.ms-package.3dmanufacturing-3dmodel+xml"/></Types>')
        z.writestr("_rels/.rels", '<?xml version="1.0" encoding="UTF-8"?><Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">'
                   '<Relationship Target="/3D/3dmodel.model" Id="rel0" Type="http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel"/></Relationships>')
        z.writestr("3D/3dmodel.model", xml)
        z.writestr("Metadata/Slic3r_PE_model.config", '<?xml version="1.0" encoding="UTF-8"?><config>' + "".join(config) + "</config>")
    print("wrote", out / name, [(o[0]) for o in objects])


# Single colour, any printer
plate("housing.3mf", [("Housing", [("Housing", "housing.stl", 1)], FRONT_DOWN, (125, 102))])
plate("back-panel.3mf", [("Back panel", [("Back panel", "back-panel.stl", 1)], BACK_DOWN, (125, 102))])
plate("accents-dark.3mf", [("Screen mask", [("Screen mask", "screen-mask.stl", 1)], FRONT_DOWN, (110, 102)),
                           ("Badge", [("Badge", "badge-accent.stl", 1)], FRONT_DOWN, (180, 102))])
# Two colours, toolchanger: T1 beige, T2 dark accent. Badge sits in the housing's first five layers.
plate("housing-2color.3mf", [("Housing", [("Housing", "housing.stl", 1), ("Badge", "badge-accent.stl", 2)], FRONT_DOWN, (62, 102)),
                             ("Screen mask", [("Screen mask", "screen-mask.stl", 2)], FRONT_DOWN, (170, 102))])
# Test-fit coupon: one hook (printed flat, like the panel) and its catch (printed upright, like the housing)
plate("coupon.3mf", [("Coupon hook", [("Coupon hook", "coupon-hook.stl", 1)], BACK_DOWN, (60, 70)),
                     ("Coupon catch", [("Coupon catch", "coupon-catch.stl", 1)], FRONT_DOWN, (95, 70)),
                     ("Coupon jack", [("Coupon jack", "coupon-jack.stl", 1)], BACK_DOWN, (135, 70)),
                     ("Coupon buttons", [("Coupon buttons", "coupon-buttons.stl", 1)], BACK_DOWN, (180, 70)),
                     ("Coupon plunger R", [("Coupon plunger R", "coupon-plunger-reset.stl", 1)], BACK_DOWN, (80, 130)),
                     ("Coupon plunger B", [("Coupon plunger B", "coupon-plunger-boot.stl", 1)], BACK_DOWN, (95, 130)),
                     ("Coupon clip R", [("Coupon clip R", "coupon-clip-reset.stl", 1)], FRONT_DOWN, (115, 130)),
                     ("Coupon clip B", [("Coupon clip B", "coupon-clip-boot.stl", 1)], FRONT_DOWN, (130, 130)),
                     ("Coupon silo", [("Coupon silo", "coupon-silo.stl", 1)], FRONT_DOWN, (155, 130)),
                     ("Coupon stylus", [("Coupon stylus", "coupon-stylus.stl", 1)], CAP_DOWN, (175, 130)),
                     ("Coupon SD mount", [("Coupon SD mount", "coupon-sd.stl", 1)], FRONT_DOWN, (60, 170)),
                     ("Coupon SD clip back", [("Coupon SD clip back", "coupon-sd-clip-back.stl", 1)], X_UP, (100, 170)),
                     ("Coupon SD clip side", [("Coupon SD clip side", "coupon-sd-clip-side.stl", 1)], FRONT_DOWN, (115, 170)),
                     ("Coupon SD dummy card", [("Coupon SD dummy card", "coupon-sd-card.stl", 1)], FLAT, (135, 170)),
                     ("Coupon boss", [("Coupon boss", "coupon-boss.stl", 1)], FRONT_DOWN, (160, 170)),
                     ("Coupon board cap", [("Coupon board cap", "coupon-cap.stl", 1)], FRONT_DOWN, (180, 170))])
# Board-retention test on its own: one boss + pin standing up exactly as in the housing, and one cap printed flat
plate("board-retention-test.3mf", [("Boss and pin", [("Boss and pin", "coupon-boss.stl", 1)], FRONT_DOWN, (115, 100)),
                                   ("Board cap", [("Board cap", "coupon-cap.stl", 1)], FRONT_DOWN, (135, 100))])
# RESET/BOOT plungers stand head-down so they print along their axis; clips print flat
plate("buttons.3mf", [("Plunger RESET", [("Plunger RESET", "plunger-reset.stl", 1)], BACK_DOWN, (110, 100)),
                      ("Plunger BOOT", [("Plunger BOOT", "plunger-boot.stl", 1)], BACK_DOWN, (125, 100)),
                      ("Clip RESET", [("Clip RESET", "clip-reset.stl", 1)], FRONT_DOWN, (145, 100)),
                      ("Clip BOOT", [("Clip BOOT", "clip-boot.stl", 1)], FRONT_DOWN, (160, 100)),
                      ("SD clip back", [("SD clip back", "sd-clip-back.stl", 1)], X_UP, (110, 130)),
                      ("SD clip side", [("SD clip side", "sd-clip-side.stl", 1)], FRONT_DOWN, (130, 130)),
                      ("Board caps", [("Board caps", "board-caps.stl", 1)], FRONT_DOWN, (125, 160))])
# Stylus, standing cap-down so it prints along its length
plate("stylus.3mf", [("Stylus", [("Stylus", "stylus.stl", 1)], CAP_DOWN, (125, 100))])
