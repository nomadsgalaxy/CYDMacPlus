#!/usr/bin/env python3
"""Touch simulator for the Tiny Mac's touch screens.

Replays Anthony's recorded taps (recordings/taps.csv: raw XPT2046 readings,
10 ms apart) at new targets, with the aim error measured in his calibration
(recordings/calibration.csv), and feeds the raw readings through the
firmware's own mapping, touch tracking and keyboard, built for the PC from
firmware-classic/src (host.cpp). The old T9 keypad is ported here to compare.

  touchsim.py report          typing and navigation numbers, new vs T9
  touchsim.py tune            sweep the keyboard's touch tunables
  touchsim.py model           what the recordings say about a tap

Options: --trials N per password, --pace (aim error x), --dropout (chance a
reading reads as lifted), --bias (px the finger lands low), --seed.
"""
import argparse
import collections
import csv
import difflib
import os
import random
import re
import statistics as st
import string
import subprocess

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
SRC = os.path.join(ROOT, "firmware-classic", "src")
BUILD = os.path.join(ROOT, "build", "touchsim")
W, H, EDGE, TICK = 320, 240, 10, 10
Z_DOWN, Z_UP = 400, 250


def build_host():
    exe = os.path.join(BUILD, "kbhost")
    srcs = [os.path.join(HERE, "host.cpp"), os.path.join(SRC, "keyboard.cpp")]
    deps = srcs + [os.path.join(SRC, "keyboard.h"), os.path.join(SRC, "touch_math.h")]
    if not os.path.exists(exe) or any(os.path.getmtime(d) > os.path.getmtime(exe) for d in deps):
        os.makedirs(BUILD, exist_ok=True)
        subprocess.run(["c++", "-O2", "-std=c++17", "-o", exe] + srcs, check=True)
    return exe


def run_host(lines):
    p = subprocess.run([build_host()], input="\n".join(lines) + "\n", capture_output=True, text=True, check=True)
    return p.stdout.splitlines()


# ---------------------------------------------------------------- the model

def default_cal():
    """Anthony's fit, read from touch_math.h so the two can't drift apart."""
    src = open(os.path.join(SRC, "touch_math.h")).read()
    m = re.search(r"TouchCal c = \{([^}]*)\}", src)
    return [float(v.strip().rstrip("f")) for v in m.group(1).split(",")]


def touch_apply(cal, rx, ry):
    """Same as touch_apply() in touch_math.h (for the T9 port)."""
    a, b, c, d, e, f = cal
    fx, fy = a * rx + b * ry + c, d * rx + e * ry + f
    if fx < -8 or fx > W - 1 + 8 or fy < -8 or fy > H - 1 + 8:
        return None
    x = round((fx - EDGE) * (W - 1) / (W - 1 - 2 * EDGE))
    y = round((fy - EDGE) * (H - 1) / (H - 1 - 2 * EDGE))
    return min(max(x, 0), W - 1), min(max(y, 0), H - 1)


def screen_to_raw(cal, sx, sy):
    a, b, c, d, e, f = cal
    fx = sx * (W - 1 - 2 * EDGE) / (W - 1) + EDGE
    fy = sy * (H - 1 - 2 * EDGE) / (H - 1) + EDGE
    det = a * e - b * d
    u, v = fx - c, fy - f
    return (e * u - b * v) / det, (a * v - d * u) / det


def fit_axis(pts, target):
    """Least squares v = k0*rx + k1*ry + k2; returns the residuals."""
    n = len(pts)
    sxx = sum(p[0] * p[0] for p in pts); sxy = sum(p[0] * p[1] for p in pts); sx = sum(p[0] for p in pts)
    syy = sum(p[1] * p[1] for p in pts); sy = sum(p[1] for p in pts)
    r = [sum(v * p[0] for v, p in zip(target, pts)), sum(v * p[1] for v, p in zip(target, pts)), sum(target)]
    m = [[sxx, sxy, sx], [sxy, syy, sy], [sx, sy, n]]

    def det(a):
        return (a[0][0] * (a[1][1] * a[2][2] - a[1][2] * a[2][1]) - a[0][1] * (a[1][0] * a[2][2] - a[1][2] * a[2][0])
                + a[0][2] * (a[1][0] * a[2][1] - a[1][1] * a[2][0]))
    d = det(m)
    k = []
    for col in range(3):
        t = [row[:] for row in m]
        for i in range(3):
            t[i][col] = r[i]
        k.append(det(t) / d)
    return [k[0] * p[0] + k[1] * p[1] + k[2] - v for p, v in zip(pts, target)]


class Model:
    def __init__(self):
        self.cal = default_cal()
        touches = collections.defaultdict(list)
        for row in csv.DictReader(open(os.path.join(HERE, "recordings", "taps.csv"))):
            touches[int(row["touch"])].append((int(row["rx"]), int(row["ry"]), int(row["z"])))
        # Taps only: the long touches in the recording were drags and holds.
        self.taps = []
        for t in touches.values():
            if len(t) > 16:
                continue
            tail = t[len(t) // 2:] if len(t) >= 4 else t
            cx, cy = st.median(p[0] for p in tail), st.median(p[1] for p in tail)
            self.taps.append([(rx - cx, ry - cy, z) for rx, ry, z in t])
        # Aim error: the calibration's residuals, scaled up for the 3 fitted
        # parameters per axis (5 points leave 2 degrees of freedom).
        cal = list(csv.DictReader(open(os.path.join(HERE, "recordings", "calibration.csv"))))
        pts = [(int(c["rx"]), int(c["ry"])) for c in cal]
        rx_ = fit_axis(pts, [int(c["target_x"]) for c in cal])
        ry_ = fit_axis(pts, [int(c["target_y"]) for c in cal])
        dof = len(cal) - 3
        self.sigma = ((sum(v * v for v in rx_) / dof) ** 0.5, (sum(v * v for v in ry_) / dof) ** 0.5)

    def tap(self, out, t, sx, sy, rng, opt):
        """Appends one tap aimed at (sx, sy) to `out` as (ms, z, rx, ry); returns the time after it."""
        lx = sx + rng.gauss(0, self.sigma[0] * opt.pace)
        ly = sy + rng.gauss(0, self.sigma[1] * opt.pace) + opt.bias
        bx, by = screen_to_raw(self.cal, lx, ly)
        for dx, dy, z in rng.choice(self.taps):
            if rng.random() < opt.dropout:
                z = 0
            out.append((t, z, round(bx + dx), round(by + dy)))
            t += TICK
        return t

    @staticmethod
    def wait(out, t, ms):
        end = t + ms
        while t < end:
            out.append((t, 0, 0, 0))
            t += TICK
        return t


# ---------------------------------------------------------------- passwords

WORDS = ("blue kettle sunflower harbor maple river quiet canoe orange tiger falcon cedar copper "
         "violet summer winter garden pepper rocket silver meadow lemon otter bridge").split()


def passwords(rng, n):
    out = []
    styles = ["human", "human", "router_caps", "router_hex", "router_words", "random", "random"]
    while len(out) < n:
        s = styles[len(out) % len(styles)]
        if s == "human":
            w = rng.choice(WORDS)
            p = rng.choice([w.capitalize(), w]) + rng.choice(["", "-", "_", "."]) + \
                rng.choice(WORDS).capitalize() + str(rng.randint(1, 2026)) + rng.choice(["", "!", "#", "?", "$", "*"])
        elif s == "router_caps":   # e.g. 8Q4KXJ2M on a sticker
            p = "".join(rng.choice(string.ascii_uppercase + string.digits) for _ in range(rng.choice([8, 10, 12, 16])))
        elif s == "router_hex":
            p = "".join(rng.choice("0123456789abcdef") for _ in range(rng.choice([10, 16])))
        elif s == "router_words":  # e.g. quietcanoe482
            p = rng.choice(WORDS) + rng.choice(WORDS) + str(rng.randint(100, 999))
        else:
            chars = string.ascii_letters + string.digits + "!@#$%^&*()-_=+[]{};:'\",.<>/?\\|`~ "
            p = "".join(rng.choice(chars) for _ in range(rng.randint(8, 24)))
        if 8 <= len(p) <= 24:
            out.append(p)
    return out


# ---------------------------------------------------------------- the new keyboard

def load_layout():
    pages = collections.defaultdict(list)
    for l in run_host(["L"]):
        if l.startswith("K "):
            p, x, y, w, h, kind, ch = map(int, l.split()[1:])
            pages[p].append(dict(x=x, y=y, w=w, h=h, kind=kind, ch=chr(ch)))
    return pages


KB_CHAR, KB_SHIFT, KB_PAGE, KB_DEL, KB_SPACE, KB_OK, KB_CANCEL, KB_SHOW = range(8)


def next_tap(text, i, state, last_shift, pages):
    """What a typist taps next, looking at the keyboard (its page and shift
    state) but not at the text: (key, quick, types_a_character)."""
    page, shift, caps = state

    def find(p, kind, ch=None):
        return next(k for k in pages[p] if k["kind"] == kind and (ch is None or k["ch"] == ch))

    if i == len(text):
        return find(page, KB_OK), False, False
    c = text[i]
    if c == " ":
        return find(page, KB_SPACE), False, True
    want = [0] if c.isascii() and c.isalpha() else [p for p in (1, 2) if any(k["ch"] == c for k in pages[p])]
    if page not in want:  # 123 / #+= / abc toward the right page
        dest = want[0]
        step = dest if (page != 0 or dest == 0) else 1
        return find(page, KB_PAGE, chr(step)), False, False
    if page == 0:
        run = 0
        while i + run < len(text) and text[i + run].isupper():
            run += 1
        if c.isupper() and not caps:
            if run >= 3 and shift and last_shift:
                return find(0, KB_SHIFT), True, False   # second tap of a double-tap: caps lock
            if not shift or run >= 3:
                return find(0, KB_SHIFT), False, False
        if c.islower() and (caps or shift):
            return find(0, KB_SHIFT), False, False
        return find(0, KB_CHAR, c.lower()), False, True
    return find(page, KB_CHAR, c), False, True


class Host:
    """The host program kept running, for typists that look at the screen."""

    def __init__(self, tuning=None):
        self.p = subprocess.Popen([build_host()], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1)
        if tuning:
            self.send([f"P {' '.join(map(str, tuning))}"])

    def send(self, lines):
        self.p.stdin.write("\n".join(lines) + "\n")

    def ask(self, line, prefix):
        self.send([line])
        self.p.stdin.flush()
        while True:
            l = self.p.stdout.readline()
            if l.startswith(prefix):
                return l.split()

    def close(self):
        self.p.stdin.close()
        self.p.wait()


def run_qwerty(model, pws, trials, opt, pages, tuning=None):
    """Types each password `trials` times; returns [(typed, joined)] and each trial's duration."""
    rng = random.Random(opt.seed)
    h = Host(tuning)
    res, durs = [], []
    for pw in pws:
        for _ in range(trials):
            h.send(["R 1"])
            out, t = [], 0
            t = Model.wait(out, t, 200)
            start, i, last_shift = t, 0, False
            for _ in range(4 * len(pw) + 10):
                q = h.ask("Q", "Q")
                if q[4] == "1":
                    break
                key, quick, types = next_tap(pw, i, (int(q[1]), q[2] == "1", q[3] == "1"), last_shift, pages)
                out = []
                t = Model.wait(out, t, rng.uniform(60, 120) if quick else rng.uniform(opt.gap[0], opt.gap[1]))
                t = model.tap(out, t, key["x"] + key["w"] / 2, key["y"] + key["h"] / 2, rng, opt)
                t = Model.wait(out, t, 40)
                h.send([f"S {a} {b} {c} {d}" for a, b, c, d in out])
                i += types
                last_shift = key["kind"] == KB_SHIFT
            durs.append(t - start)
            e = h.ask("E", "T ")
            res.append((bytes.fromhex(e[1]).decode() if e[1] != "-" else "", int(e[2])))
    h.close()
    return res, durs


# ---------------------------------------------------------------- the old T9 keypad (wizard.cpp before the QWERTY)

T9_LETTERS = [" 0", ".,-_@'!?1", "abc2", "def3", "ghi4", "jkl5", "mno6", "pqrs7", "tuv8", "wxyz9"]
T9_SYMBOLS = [" ", ".,?!", "@#$", "%&*", "-_+", "=/\\", "()[]", "{}<>", ":;'\"", "~`^|"]


def t9_group(mode, k):
    if mode == 2:
        return str(k)
    if mode == 3:
        return T9_SYMBOLS[k]
    g = T9_LETTERS[k]
    return g.upper() if mode == 1 else g


def t9_key_rect(i):
    return (6 + (i % 3) * 74, 58 + (i // 3) * 40, 70, 36)


def hit(r, x, y):
    return r[0] <= x < r[0] + r[2] and r[1] <= y < r[1] + r[3]


def t9_plan(text):
    """(key index, presses, wait_before) per step; key 9 is the mode key, 10 is the 0 key."""
    steps, mode, last = [], 0, None
    for c in text:
        best = None
        for m in range(4):
            switches = (m - mode) % 4
            for k in range(10):
                g = t9_group(m, k)
                if c in g:
                    cost = switches + g.index(c) + 1
                    if best is None or cost < best[0]:
                        best = (cost, m, k, g.index(c) + 1, switches)
        _, m, k, presses, switches = best
        for _ in range(switches):
            steps.append((9, 1, False))
            last = None
        idx = 10 if k == 0 else k - 1
        # Same key as the letter before: wait for it to commit (the user waits a beat).
        steps.append((idx, presses, last == idx))
        mode, last = m, (idx if len(t9_group(m, k)) > 1 else None)
    steps.append(("ok", 1, False))
    return steps


def t9_streams(model, pws, trials, opt):
    rng = random.Random(opt.seed)
    trials_out = []
    for pw in pws:
        plan = t9_plan(pw)
        for _ in range(trials):
            out, t = [], 0
            t = Model.wait(out, t, 200)
            start = t
            for key, presses, wait in plan:
                r = (232, 178, 82, 36) if key == "ok" else t9_key_rect(key)
                for p in range(presses):
                    gap = rng.uniform(1000, 1600) if (wait and p == 0) else rng.uniform(opt.gap[0], opt.gap[1])
                    t = Model.wait(out, t, gap)
                    t = model.tap(out, t, r[0] + r[2] / 2, r[1] + r[3] / 2, rng, opt)
            t = Model.wait(out, t, 1100)
            trials_out.append((pw, out, t - start))
    return trials_out


def t9_taps(cal, readings):
    """The old wizard tap(): z > 400 counts as down, the first 2 down readings
    are dropped, a tap ends after 2 readings up; yields (ms, x, y)."""
    good = bad = 0
    xs, ys = [], []
    for ms, z, rx, ry in readings:
        p = touch_apply(cal, rx, ry) if z > Z_DOWN else None
        if p:
            good, bad = good + 1, 0
            if good > 2 and len(xs) < 32:
                xs.append(p[0]); ys.append(p[1])
        elif good:
            bad += 1
            if bad >= 2:
                if xs:
                    yield ms, sorted(xs)[len(xs) // 2], sorted(ys)[len(ys) // 2]
                good = bad = 0
                xs, ys = [], []


def t9_type(cal, readings):
    """wizard_keypad() as it was: returns (text, joined)."""
    text, mode, last_key, last_ms, cycle = "", 0, -1, 0, 0
    for ms, x, y in t9_taps(cal, readings):
        if hit((232, 178, 82, 36), x, y):
            return text, True
        if hit((232, 138, 82, 36), x, y):
            return text, False
        if hit((232, 58, 82, 36), x, y):
            continue
        pending = last_key >= 0 and ms - last_ms < 900
        for i in range(12):
            if not hit(t9_key_rect(i), x, y):
                continue
            if i == 9:
                mode, last_key = (mode + 1) % 4, -1
            elif i == 11:
                text, last_key = text[:-1], -1
            elif len(text) < 63:
                g = t9_group(mode, 0 if i == 10 else i + 1)
                if i == last_key and pending and len(g) > 1:
                    cycle = (cycle + 1) % len(g)
                    text = text[:-1] + g[cycle]
                else:
                    cycle = 0
                    text += g[0]
                last_key = i if len(g) > 1 else -1
                last_ms = ms
            break
    return text, False


# ---------------------------------------------------------------- navigation

# The wizard's other screens: the network list (5 rows of 30 px, buttons 36 px
# tall), Couldn't Join, the touch check, the phone setup's Cancel, and the
# keyboard's Cancel and Join.
NAV_TARGETS = [("network row %d" % r, (4, 40 + r * 30, 312, 29)) for r in range(5)] + [
    ("Rescan", (4, 200, 74, 36)), ("Other...", (82, 200, 74, 36)), ("Use Phone", (160, 200, 82, 36)),
    ("Skip", (246, 200, 70, 36)), ("Try Again", (40, 150, 110, 32)), ("Other Network", (170, 150, 110, 32)),
    ("touch: Try Again", (24, 198, 124, 36)), ("touch: Looks Good", (172, 198, 124, 36)),
    ("phone: Cancel", (116, 200, 88, 34)), ("Cancel (keyboard)", (0, 0, 64, 34)), ("Join (keyboard)", (224, 190, 96, 50)),
    # Bluetooth (the -bt build): the picker's buttons, the device list, the pairing screen's buttons.
    ("picker: Bluetooth", (112, 200, 96, 36)), ("picker: Cancel (bt)", (216, 200, 96, 36)),
    ("bt: device row 1", (4, 40, 312, 29)), ("bt: device row 3", (4, 100, 312, 29)),
    ("bt: Scan Again", (40, 200, 110, 36)), ("bt: Done", (170, 200, 110, 36)),
    ("bt: Forget", (40, 150, 110, 36)), ("bt: Cancel", (170, 150, 110, 36))]


def nav_trials(model, trials, opt):
    rng = random.Random(opt.seed + 1)
    out = []
    for name, r in NAV_TARGETS:
        for _ in range(trials):
            rd, t = [], 0
            t = Model.wait(rd, t, 100)
            t = model.tap(rd, t, r[0] + r[2] / 2, r[1] + r[3] / 2, rng, opt)
            Model.wait(rd, t, 100)
            out.append((name, r, rd))
    return out


def nav_report(model, opt, trials):
    tr = nav_trials(model, trials, opt)
    lines = []
    for _, _, rd in tr:
        lines.append("N")
        lines += [f"S {a} {b} {c} {d}" for a, b, c, d in rd]
        lines.append("E")
    new = [l for l in run_host(lines) if l.startswith("U")]
    per = collections.defaultdict(lambda: [0, 0, 0])
    for (name, r, rd), u in zip(tr, new):
        taps = [tuple(map(int, p.split(","))) for p in u.split()[1:]]
        old = list(t9_taps(model.cal, rd))
        per[name][0] += len(taps) == 1 and hit(r, *taps[0])
        per[name][1] += len(old) == 1 and hit(r, old[0][1], old[0][2])
        per[name][2] += 1
    return per


# ---------------------------------------------------------------- reports

def score(pws, trials, typed, durs):
    ok = chars = errs = 0
    conf = collections.Counter()
    for i, (text, done) in enumerate(typed):
        pw = pws[i // trials]
        good = text == pw and done
        ok += good
        chars += len(pw)
        sm = difflib.SequenceMatcher(None, pw, text, autojunk=False)
        for op, a0, a1, b0, b1 in sm.get_opcodes():
            if op == "equal":
                continue
            errs += max(a1 - a0, b1 - b0)
            if op == "replace" and a1 - a0 == b1 - b0:
                for a, b in zip(pw[a0:a1], text[b0:b1]):
                    conf[(a, b)] += 1
            elif op == "delete":
                for a in pw[a0:a1]:
                    conf[(a, "(lost)")] += 1
            elif op == "insert":
                for b in text[b0:b1]:
                    conf[("(extra)", b)] += 1
            else:
                conf[(pw[a0:a1], text[b0:b1])] += 1
        if not done:
            conf[("Join", "(missed)")] += 1
    n = len(typed)
    ms_per_char = sum(durs) / chars
    return dict(success=ok / n, char_acc=1 - errs / chars, ms_per_char=ms_per_char, conf=conf, n=n)


def show(name, s):
    print(f"  {name:8s} passwords typed exactly: {100 * s['success']:5.1f}%   characters right: "
          f"{100 * s['char_acc']:5.1f}%   {s['ms_per_char'] / 1000:4.2f} s per character   ({s['n']} trials)")
    top = ", ".join(f"{a!r}->{b!r} x{c}" for (a, b), c in s["conf"].most_common(6))
    if top:
        print(f"           most common mistakes: {top}")


def cmd_report(opt):
    model = Model()
    rng = random.Random(opt.seed)
    pws = passwords(rng, opt.passwords)
    pages = load_layout()
    print(f"Model: {len(model.taps)} recorded taps; aim error sigma {model.sigma[0]:.1f} x {model.sigma[1]:.1f} px "
          f"(x{opt.pace} pace), dropout {opt.dropout}, finger {opt.bias:+.0f} px low, gaps {opt.gap[0]}-{opt.gap[1]} ms")
    typed, durs = run_qwerty(model, pws, opt.trials, opt, pages)
    show("QWERTY", score(pws, opt.trials, typed, durs))
    t9 = t9_streams(model, pws, opt.trials, opt)
    show("old T9", score(pws, opt.trials, [t9_type(model.cal, rd) for _, rd, _ in t9], [d for _, _, d in t9]))
    print("  Taps on buttons and lists (hit exactly once):            new    old")
    for name, (a, b, n) in nav_report(model, opt, opt.trials * 4).items():
        print(f"    {name:20s} {100 * a / n:41.1f}% {100 * b / n:5.1f}%")


def cmd_tune(opt):
    model = Model()
    pws = passwords(random.Random(opt.seed), opt.passwords)
    pages = load_layout()
    rows = []
    for settle in (1, 2, 3):
        for lift in (0, 1):
            for zk in (0, 50):
                for rel in (2, 3, 4):
                    for zd in (280, 400):
                        t = (settle, lift, zk, rel, 0, zd)
                        typed, durs = run_qwerty(model, pws, opt.trials, opt, pages, t)
                        s = score(pws, opt.trials, typed, durs)
                        rows.append((s["success"], s["char_acc"], t))
    rows.sort(reverse=True)
    print("settle lift z_keep release bias_y z_down: passwords exact, characters right")
    for s, c, t in rows[:12]:
        print(f"  {t}: {100 * s:5.1f}%  {100 * c:5.2f}%")


def cmd_model(opt):
    m = Model()
    lens = [len(t) for t in m.taps]
    first = [abs(complex(t[0][0], t[0][1])) for t in m.taps if len(t) >= 4]
    print(f"{len(m.taps)} taps, {min(lens)}-{max(lens)} readings (median {st.median(lens)}, 10 ms each)")
    print(f"first reading off the settled point by a median {st.median(first):.0f} raw units "
          f"(about {st.median(first) / 12.5:.0f} px)")
    zs = [z for t in m.taps for _, _, z in t]
    print(f"pressure: {sum(z <= Z_DOWN for z in zs)} of {len(zs)} readings at or under {Z_DOWN}")
    print(f"aim error from the calibration: sigma {m.sigma[0]:.1f} px across, {m.sigma[1]:.1f} px down")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=["report", "tune", "model"])
    ap.add_argument("--trials", type=int, default=10, help="tries per password")
    ap.add_argument("--passwords", type=int, default=70)
    ap.add_argument("--pace", type=float, default=1.25, help="aim error, times the calibration's")
    ap.add_argument("--dropout", type=float, default=0.02, help="chance a reading reads as lifted")
    ap.add_argument("--bias", type=float, default=0.0, help="px the finger lands below where it aims")
    ap.add_argument("--gap", type=float, nargs=2, default=(150, 400), help="ms between taps")
    ap.add_argument("--seed", type=int, default=1)
    opt = ap.parse_args()
    {"report": cmd_report, "tune": cmd_tune, "model": cmd_model}[opt.cmd](opt)


if __name__ == "__main__":
    main()
