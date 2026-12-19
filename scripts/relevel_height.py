#!/usr/bin/env python3
"""Re-level the height maps of materials.csv rows that carry depth=N.

The parallax march treats white as the wall's own plane and sinks everything
else behind it. A bake whose raised face is grey therefore draws the whole wall
some units behind its polygon, and at a corner its bands slide against the
next wall's (DOOM-0606). This stretches each height map so its raised face is
white and its deepest point black, and rewrites depth= to the relief that is
left, so the relief itself keeps its size.

The raised face is the 99th percentile, not the maximum: a rivet standing
proud of the face is flattened into it rather than holding the whole wall back.
Running it twice changes nothing.

All or nothing: every map and the CSV are written under a temporary name and
renamed into place only once all are written. A map levelled without its
depth= line written would look level to the next run, which would keep the old
depth and lose the correction for good.

    scripts/relevel_height.py [--dry] [NAME...]     default: every depth= row
"""
import os
import re
import sys

import numpy as np
from PIL import Image

from materials_csv import COLUMNS, HEIGHT, NAME

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "ultra")
CSV = os.path.join(ROOT, "materials.csv")


def relevel(path, depth):
    """Stretch one map. Return (the depth that keeps its relief the same size,
    the stretched image, or None when the map is already level)."""
    img = Image.open(path)
    a = np.asarray(img.convert("L"), dtype=np.float64) / 255.0
    lo, hi = float(a.min()), float(np.percentile(a, 99))
    if hi - lo < 1.0 / 255.0 or (lo == 0.0 and hi == 1.0):
        return depth, None
    out = np.rint(np.clip((a - lo) / (hi - lo), 0.0, 1.0) * 255.0).astype(np.uint8)
    return round(depth * (hi - lo), 1), Image.fromarray(out).convert(img.mode)


def commit(staged, lines):
    """Write every map and the CSV to .part files, then rename them all."""
    parts = [(path + ".part", path) for path, _ in staged] + [(CSV + ".part", CSV)]
    try:
        for (part, _), (_, img) in zip(parts, staged):
            img.save(part, format="PNG", optimize=True)
        with open(CSV + ".part", "w") as fh:
            fh.write("\n".join(lines) + "\n")
        for part, final in parts:
            os.replace(part, final)
    finally:
        for part, _ in parts:
            if os.path.exists(part):
                os.remove(part)


def main():
    args = sys.argv[1:]
    dry = "--dry" in args
    names = {a.upper() for a in args if not a.startswith("--")}
    with open(CSV) as f:
        lines = f.read().splitlines()
    staged = {}                                        # path -> image: rows may share a map
    matched = set()
    for i, line in enumerate(lines):
        col = line.split(",")
        m = re.search(r"depth=([0-9.]+)", line)
        if line.startswith("#") or len(col) < COLUMNS or not m or not col[HEIGHT]:
            continue
        if names and col[NAME].upper() not in names:
            continue
        matched.add(col[NAME].upper())
        old = float(m.group(1))
        path = os.path.join(ROOT, col[HEIGHT])
        new, img = relevel(path, old)
        if img is not None:
            staged[path] = img
        if new != old:
            lines[i] = line[:m.start()] + ("depth=%g" % new) + line[m.end():]
            print("%-9s depth %g -> %g" % (col[NAME], old, new))
    unmatched = sorted(names - matched)
    if unmatched:
        sys.exit("relevel_height: no depth= row named " + ", ".join(unmatched))
    if not dry and staged:
        commit(staged.items(), lines)


if __name__ == "__main__":
    main()
