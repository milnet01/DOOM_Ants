#!/usr/bin/env python3
"""Compare two ab_capture.sh frames against a same-build control.

    ab_diff.py <on.png> <off.png> <control.png> [<off-control.png>] [x0,y0,x1,y1,label ...]

SIGNAL is |on - off|; NOISE is |on - control|, where control is a second capture
of the ON settings. Quote the two together and never the first alone — a signal
only means something relative to what the harness moves on its own. With
-inspect -freeze the noise floor lands at 0.01/255.

That NOISE watches the ON arm only: harness wobble in the OFF arm reads as signal.
Pass a second capture of the OFF settings as <off-control.png> and NOISE becomes
the larger of the two arms' wobble, per pixel.

A region is x0,y0,x1,y1 in pixels of the full screenshot, which share the
cropped frame's coordinates (the crop takes rows off the bottom only). A region
must lie inside the cropped frame; one that does not is refused.

The block map exists so "where did it move" is READ rather than guessed; pick
the named regions from it afterwards, not from memory of the screenshot. The
per-channel means are what catch a coloured cast that a scalar delta hides
(DOOM-0330: a ceiling moved 4.53 overall but its GREEN channel rose 77%).

Built for DOOM-0330; nothing in it is specific to that.
"""
import os
import sys
import numpy as np
from PIL import Image

# Crop the HUD: it is not part of the look. The bar starts at ST_Y/ORIGHEIGHT =
# 0.84 of the frame (st_stuff.h); cutting at 0.805 also drops a strip of view
# above it. Kept, so numbers quoted before stay comparable.
STATUS_BAR = 0.805
USAGE = "usage: ab_diff.py <on.png> <off.png> <control.png> [<off-control.png>] [x0,y0,x1,y1,label ...]"


def fail(msg):
    print(f"ab_diff: {msg}", file=sys.stderr)
    sys.exit(2)


def load(path):
    try:
        a = np.asarray(Image.open(path).convert("RGB"), dtype=np.float32)
    except OSError as err:
        fail(f"cannot read frame {path}: {err.strerror or err}")
    return a[:int(a.shape[0] * STATUS_BAR)]


def parse_region(spec):
    """(x0, y0, x1, y1, label), or None when spec is not x0,y0,x1,y1,label."""
    try:
        x0, y0, x1, y1, label = spec.split(",", 4)
        return int(x0), int(y0), int(x1), int(y1), label
    except ValueError:
        return None


args = sys.argv[1:]
if len(args) < 3:
    fail("need three frames\n" + USAGE)
frames = args[:3]
# A fourth argument is a frame unless it reads as a region; a file of that name wins.
if len(args) > 3 and (parse_region(args[3]) is None or os.path.exists(args[3])):
    frames.append(args[3])
regions = args[len(frames):]
imgs = [load(p) for p in frames]
if any(a.shape != imgs[0].shape for a in imgs):
    fail("frames differ in size: " + ", ".join(f"{p} {a.shape[1]}x{a.shape[0]}" for p, a in zip(frames, imgs)))
on, off, ctrl = imgs[:3]
sig = np.abs(on - off).mean(axis=2)
noise = np.abs(on - ctrl).mean(axis=2)
if len(imgs) == 4:
    noise = np.maximum(noise, np.abs(off - imgs[3]).mean(axis=2))
H, W = sig.shape

print(f"frame {W}x{H} (status bar cropped)")
print("NOISE covers " + ("both arms" if len(imgs) == 4 else "the ON arm only (no <off-control.png>)"))
for name, d in (("SIGNAL on-vs-off ", sig), ("NOISE  on-vs-ctrl", noise)):
    print(f"{name}: mean {d.mean():6.2f}/255  max {d.max():6.1f}  "
          f"pixels>2: {100 * (d > 2).mean():5.1f}%")

# Quote this EFFECT line whenever NOISE is not near zero; the bounding box says
# where to crop. It counts the pixels the change moved that the control did not.
# The two rows above bury a hairline effect once the noise row rises (a same-build
# control moved up to 88/255 at one E1M1 yaw); on DOOM-0180's two noisy views this
# line isolated 480 and 900 px, all on the ceiling seam.
real = (sig > 20) & (noise < 5)
n = int(real.sum())
print(f"EFFECT moved-by-change-but-not-by-control: {n} px", end="")
if n:
    ys, xs = np.where(real)
    print(f"  x {xs.min()}-{xs.max()}  y {ys.min()}-{ys.max()}")
else:
    print()

# Block edges spread the remainder, so every row and column is in a block.
ys, xs = np.linspace(0, H, 9).astype(int), np.linspace(0, W, 13).astype(int)
for name, d in (("SIGNAL", sig), ("NOISE", noise)):
    print(f"\n{name} block map (mean delta/255, top row first):")
    for r in range(8):
        print("  " + " ".join(f"{d[ys[r]:ys[r + 1], xs[c]:xs[c + 1]].mean():5.1f}"
                              for c in range(12)))

if regions:
    print("\nregion                          signal  noise   meanRGB(on)         meanRGB(off)")
    for spec in regions:
        region = parse_region(spec)
        if region is None:
            fail(f"region {spec!r} is not x0,y0,x1,y1,label")
        x0, y0, x1, y1, label = region
        if not (0 <= x0 < x1 <= W and 0 <= y0 < y1 <= H):
            fail(f"region {label} {x0},{y0},{x1},{y1} is not inside the cropped {W}x{H} frame")
        a = on[y0:y1, x0:x1].reshape(-1, 3).mean(axis=0)
        b = off[y0:y1, x0:x1].reshape(-1, 3).mean(axis=0)
        print(f"{label:30s} {sig[y0:y1, x0:x1].mean():6.2f} {noise[y0:y1, x0:x1].mean():6.2f}"
              f"  ({a[0]:5.1f},{a[1]:5.1f},{a[2]:5.1f})   ({b[0]:5.1f},{b[1]:5.1f},{b[2]:5.1f})")
