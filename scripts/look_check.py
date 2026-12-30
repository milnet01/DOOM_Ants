#!/usr/bin/env python3
"""Compare DOOM_Ants with its saved pictures, in every tier and view (DOOM-0202).

Plays linuxdoom-1.10/tests/goldens/look.txt through play_script.py in Classic, Solid and
Ultra, the last two both rasterised and ray traced, and holds each picture against the one
in tests/goldens/look/. A picture that has none is saved there: look at it, then commit it.
After a change meant to alter the look, delete the pictures it alters and run this again.

Usage:  look_check.py <outdir> [--tier NAME]... [--exe FILE]

It needs a developer build (make DEV=1 O=linux-dev), and a ray-tracing graphics card for the
3D tiers. <outdir> must be new; it keeps the full-size pictures and the engine's output.
Exit status: 0 every picture matches or was saved, 1 one does not or a run failed.
"""

import argparse
import os
import subprocess
import sys

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
GOLDENS = os.path.join(os.path.dirname(HERE), "linuxdoom-1.10", "tests", "goldens")
TIERS = ["classic", "solid", "solid+rt", "ultra", "ultra+rt"]
WIDTH = 480             # the saved pictures' width: small enough for git
# The largest mean difference, of 255, that passes. The same build repeats exactly, so this
# only leaves room for another graphics driver's rounding.
LIMIT = 1.0
# The mean over the worst 1/64 of the picture: a small thing drawn wrong hides in the whole.
TILE_LIMIT = 8.0


def small(path):
    """The picture at WIDTH, as numbers."""
    with Image.open(path) as im:
        rgb = im.convert("RGB")
        return np.asarray(rgb.resize((WIDTH, round(rgb.height * WIDTH / rgb.width)), Image.BOX), dtype=np.uint8)


def worst_tile(diff):
    """The largest mean of diff over an 8 by 8 grid of tiles."""
    return max(tile.mean() for row in np.array_split(diff, 8) for tile in np.array_split(row, 8, axis=1))


def compare(shot, golden):
    """One line on how shot compares with golden, and whether that passes."""
    now = small(shot)
    if not os.path.exists(golden):
        os.makedirs(os.path.dirname(golden), exist_ok=True)
        Image.fromarray(now).save(golden, optimize=True)
        return "saved: look at it, then commit it", True
    with Image.open(golden) as im:
        saved = np.asarray(im.convert("RGB"))
    if saved.shape != now.shape:
        return "FAIL the saved picture has another shape", False
    diff = np.abs(saved.astype(np.int16) - now)
    good = diff.mean() <= LIMIT and worst_tile(diff) <= TILE_LIMIT
    return "%s mean %.2f, worst tile %.2f" % ("ok  " if good else "FAIL", diff.mean(), worst_tile(diff)), good


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("outdir")
    p.add_argument("--tier", action="append", choices=TIERS)
    p.add_argument("--exe")
    args = p.parse_args()
    if os.path.exists(args.outdir):
        p.error("%s exists; name a new folder" % args.outdir)
    good = True
    for tier in args.tier or TIERS:
        name = tier.replace("+", "-")
        out = os.path.join(args.outdir, name)
        run = subprocess.run([sys.executable, os.path.join(HERE, "play_script.py"),
                              os.path.join(GOLDENS, "look.txt"), out, "--tier", tier]
                             + (["--exe", args.exe] if args.exe else []),
                             stdout=subprocess.PIPE, text=True, check=False)
        if run.returncode:
            print("%s: FAIL the run went wrong\n%s" % (tier, run.stdout))
            good = False
            continue
        for shot in sorted(f for f in os.listdir(out) if f.endswith(".png")):
            line, held = compare(os.path.join(out, shot), os.path.join(GOLDENS, "look", name + "-" + shot))
            print("%s %s: %s" % (tier, shot[:-4], line))
            good = good and held
    return 0 if good else 1


if __name__ == "__main__":
    sys.exit(main())
