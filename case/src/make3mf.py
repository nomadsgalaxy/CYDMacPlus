"""Build print-oriented PrusaSlicer 3MF plates from the case STLs (assembled Mac coordinates).

usage: python3 -I make3mf.py <stl_dir> <out_dir>
"""
import sys, zipfile, numpy as np
from pathlib import Path

src, out = Path(sys.argv[1]), Path(sys.argv[2])
out.mkdir(parents=True, exist_ok=True)

FRONT_DOWN = np.array([[1, 0, 0], [0, 0, -1], [0, 1, 0]], float)  # Mac front (y=0) onto the bed
FLAT = np.eye(3)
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
# Test-fit coupon: the corner test (panel scrap printed flat like the panel, its catch upright like the housing) and the rest
plate("coupon.3mf", [("Corner test", [("Corner test", "corner-test.stl", 1)], BACK_DOWN, (75, 70)),
                     ("Corner test catch", [("Corner test catch", "corner-test-catch.stl", 1)], FRONT_DOWN, (125, 70)),
                     ("Coupon buttons", [("Coupon buttons", "coupon-buttons.stl", 1)], BACK_DOWN, (180, 70)),
                     ("Stylus holder test", [("Stylus holder test", "holder-test.stl", 1)], BACK_DOWN, (155, 130)),
                     ("Coupon SD mount", [("Coupon SD mount", "coupon-sd.stl", 1)], FRONT_DOWN, (60, 170)),
                     ("Coupon SD dummy card", [("Coupon SD dummy card", "coupon-sd-card.stl", 1)], FLAT, (135, 170)),
                     ("Coupon screw bosses", [("Coupon screw bosses", "screw-boss-test.stl", 1)], FRONT_DOWN, (165, 170))])
# Screw boss test: a scrap of front plate with two board bosses, printed front face down like the housing. Try an M3 screw in it
plate("screw-boss-test.3mf", [("Screw boss test", [("Screw boss test", "screw-boss-test.stl", 1)], FRONT_DOWN, (125, 100))])
# Quick test: the button frame on its own (pads, hinge arms, the funnel behind them, stalk stubs) plus the stylus holder scrap.
plate("button-holder-test.3mf", [("Button test", [("Button test", "button-test.stl", 1)], BACK_DOWN, (95, 100)),
                                 ("Stylus holder test", [("Stylus holder test", "holder-test.stl", 1)], BACK_DOWN, (135, 100))])
# Holder test: a scrap of back panel with the stylus hole and sleeve, printed like the panel, for the stock New 3DS XL stylus
plate("holder-test.3mf", [("Stylus holder test", [("Stylus holder test", "holder-test.stl", 1)], BACK_DOWN, (125, 100))])
# microSD mount test: the front-plate scrap with the floppy recess, card mouth and the full rail mount, front face down like the housing
plate("sd-mount-test.3mf", [("SD mount test", [("SD mount test", "coupon-sd.stl", 1)], FRONT_DOWN, (125, 100))])
# Corner test: the panel's cable corner (notch, zip-tie saddle, one bottom hook, a locating pin) and its catch (floor
# scrap with the hook's groove, a stop and the pin's socket), each printed the way its full-size part prints
plate("corner-test.3mf", [("Corner test", [("Corner test", "corner-test.stl", 1)], BACK_DOWN, (125, 85)),
                          ("Corner test catch", [("Corner test catch", "corner-test-catch.stl", 1)], FRONT_DOWN, (125, 125))])
