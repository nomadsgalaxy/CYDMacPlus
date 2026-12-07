#!/usr/bin/env python3
"""Pulls the raw touch readings out of serial logs into recordings/.

  extract.py taps <serial log with "[touch] raw" lines> > recordings/taps.csv
  extract.py cal <serial log of a touchcal run> > recordings/calibration.csv

Only raw XPT2046 numbers and timing are kept, nothing else from the log.
"""
import re
import sys

kind, path = sys.argv[1], sys.argv[2]
lines = open(path, errors="replace").read().splitlines()
if kind == "taps":
    # The board printed one line per reading while touched (z > 250), every
    # 10 ms; a gap of more than 50 ms on the host's clock starts a new touch.
    print("touch,i,rx,ry,z")
    touch, i, last = 0, 0, None
    for l in lines:
        m = re.match(r"\s*([\d.]+) \[touch\] raw (\d+),(\d+) z (\d+)", l)
        if not m:
            continue
        t = float(m.group(1))
        if last is not None and t - last > 0.05:
            touch, i = touch + 1, 0
        last = t
        print(f"{touch},{i},{m.group(2)},{m.group(3)},{m.group(4)}")
        i += 1
elif kind == "cal":
    # Each target's median raw reading from a 5-point calibration.
    print("target_x,target_y,rx,ry")
    for l in lines:
        m = re.search(r"\[cal\] target \d at (\d+),(\d+): raw (\d+),(\d+)", l)
        if m:
            print(",".join(m.groups()))
