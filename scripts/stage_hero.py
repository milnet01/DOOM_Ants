#!/usr/bin/env python3
"""DOOM-0042 T17: stage a curated CC0 PBR set as an Ultra "hero" material.

Extracts the PBR maps from a Poly-Haven-style `.blend.zip` (or a folder of loose
maps), downscales to <=1024, converts the EXR normal/height to 8-bit PNG WITHOUT a
gamma transform (a normal map's RGB are vector components, not colour), and writes
them into assets/ultra/heroes/<family>/<doom_name>_<suffix>.png — the paths a hero
row in materials.csv points at. Also prints the ready-to-paste CSV row + LICENSES
line so provenance is recorded (every committed hero PNG traces to a CC0 source).

v1 uploads albedo/normal/AO/height (roughness/metallic are baked by DOOM-0103, not
here). Map name matching (Poly Haven convention):
  diff|albedo|col -> alb (sRGB)   nor_gl|normal -> nrm (linear, no gamma)
  ao              -> ao  (linear) disp|height|displacement -> hgt (linear)
A DirectX normal map (nor_dx) is used only when no OpenGL one exists, and then
with its green channel flipped. A packed ARM map is NOT unpacked: a source that
ships AO only inside one gets no AO map, and the script says so.

Usage:
  python3 scripts/stage_hero.py --zip "<lib>/Metal/metal_plate_02_4k.blend.zip" \\
        --name STARTAN3 --family tech --url https://polyhaven.com/a/metal_plate_02
  python3 scripts/stage_hero.py --dir path/to/loose/maps --name FOO --family stone --url ...
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile
import glob

from materials_csv import (ALBEDO, AO, COLUMNS, FLAGS, HEIGHT, NAME, NORMAL, SOURCE,
                           UV_SCALE)

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
HEROES = os.path.join(ROOT, "assets", "ultra", "heroes")
MAXPX = 1024
# Uncompressed bytes a --zip may unpack. A 4K EXR set runs to hundreds of MB;
# this refuses an archive that would fill the disk before any file is written.
MAX_EXTRACT_BYTES = 4 << 30

# suffix -> (regex over the source filename, is-sRGB, is-grayscale-single-channel).
# The normal map has no regex: pick_normal chooses it, preferring OpenGL over DirectX.
MAP_RULES = [
    ("alb", re.compile(r"(diff|albedo|_col|basecolor|base_color)", re.I), True,  False),
    ("nrm", None,                                                  False, False),
    ("ao",  re.compile(r"(_ao|ambient.?occl)",                     re.I), False, True),
    ("hgt", re.compile(r"(disp|height|displacement|_bump)",        re.I), False, True),
]


def magick(args):
    subprocess.run(["magick"] + args, check=True)


# DOOM-0755: ImageMagick picks a decoder by the file's content, not its name, so a zip
# member named .png could reach any of its coders. The prefix pins the one the name says.
CODERS = {".png": "png", ".jpg": "jpeg", ".jpeg": "jpeg", ".exr": "exr"}


def coded(path):
    return CODERS[os.path.splitext(path)[1].lower()] + ":" + path


def tint_to_doom(alb_path, wad_path, doom_name, chroma_keep=0.12):
    """Palette-lock: recolor the HD albedo to the DOOM texture's average COLOUR while keeping the
    HD luminance detail. tinted = HD_luma * (doom_mean / doom_luma), so the result carries DOOM's
    hue (STARTAN tan, FLAT14 blue, BROWNGRN green). A saturated DOOM colour gives one channel a
    large factor, so a bright texel can pass 255 there; the final clip then shifts its hue. A little of the HD map's own chroma is blended back so metals
    don't go dead-flat. Only the albedo is tinted; normal/height/AO are structure, left as-is."""
    # Imported here: only --tint-wad needs numpy and PIL, and the rest of staging
    # runs on a machine without them.
    import numpy as np
    from PIL import Image
    from pbr_derive import Wad, _LUM
    rgb, (w, h) = Wad(wad_path).image_rgb(doom_name)
    W = np.array(_LUM, np.float32)
    ref = np.asarray(Image.frombytes("RGB", (w, h), bytes(rgb)), np.float32).reshape(-1, 3)
    doom_mean = ref.mean(0)                             # DOOM average colour (r,g,b)
    doom_lum = max(float(doom_mean @ W), 1e-3)
    factor = doom_mean / doom_lum                       # hue direction, luminance-normalised
    src = np.asarray(Image.open(alb_path).convert("RGB"), np.float32)
    gray = (src @ W)[..., None]                         # HD luminance detail (HxWx1)
    tinted = gray * factor                              # DOOM hue * HD detail
    # The kept HD colour is rescaled so its mean luminance is DOOM's.
    src_lum = max(float(src.reshape(-1, 3).mean(0) @ W), 1e-3)
    out = (1.0 - chroma_keep) * tinted + chroma_keep * src * (doom_lum / src_lum)
    Image.fromarray(np.clip(out, 0, 255).astype("uint8")).save(alb_path)
    print("  tint <- DOOM %s palette (luma x mean-colour)" % doom_name)


def convert_map(src, dst, srgb, gray, flip_green=False):
    """Downscale to <=MAXPX and write 8-bit PNG. Non-sRGB maps (normal/ao/height) are
    passed through with NO colorspace transform so their raw values survive quantization.
    flip_green converts a DirectX normal map to the OpenGL convention the engine reads."""
    a = [coded(src)]
    if not srgb:
        a += ["-set", "colorspace", "RGB", "-colorspace", "RGB"]   # treat values as data, not colour
    if flip_green:
        a += ["-channel", "G", "-negate", "+channel"]
    a += ["-resize", "%dx%d>" % (MAXPX, MAXPX)]                    # '>' = only shrink, never enlarge
    if gray:
        a += ["-colorspace", "Gray"]
    a += ["-depth", "8", dst]
    magick(a)


def pick_normal(srcs):
    """(path, flip_green) for the normal map. The old single regex also matched
    nor_dx, and took whichever the glob listed first -- a DirectX map silently
    inverted all relief on that hero (DOOM-0413). OpenGL wins; DX is converted."""
    names = [(s, os.path.basename(s).lower()) for s in srcs]
    for s, n in names:
        if re.search(r"(nor_gl|normal_gl)", n):
            return s, False
    for s, n in names:
        if re.search(r"(_nor|normal)", n) and not re.search(r"(nor_dx|normal_dx|_dx\b)", n):
            return s, False
    for s, n in names:
        if re.search(r"(nor_dx|normal_dx)", n):
            return s, True
    return None, False


def collect_sources(zip_path, dir_path):
    tmp = None
    if zip_path:
        # On disk, in the gitignored derived/ dir, not the system temp dir: an
        # extracted 4K EXR set is hundreds of MB and /tmp is RAM on this machine.
        scratch = os.path.join(ROOT, "assets", "ultra", "derived")
        os.makedirs(scratch, exist_ok=True)
        tmp = tempfile.mkdtemp(prefix="hero_", dir=scratch)
        try:
            with zipfile.ZipFile(zip_path) as z:
                wanted = [i for i in z.infolist() if not i.is_dir()
                          and i.filename.lower().endswith((".png", ".jpg", ".jpeg", ".exr"))]
                total = sum(i.file_size for i in wanted)
                if total > MAX_EXTRACT_BYTES:
                    raise ValueError("%s would unpack %d bytes; the cap is %d"
                                     % (zip_path, total, MAX_EXTRACT_BYTES))
                for i in wanted:
                    z.extract(i, tmp)
        except BaseException:
            shutil.rmtree(tmp, ignore_errors=True)    # main's cleanup never sees this tmp
            raise
        files = glob.glob(os.path.join(tmp, "**", "*.*"), recursive=True)
    else:
        files = glob.glob(os.path.join(dir_path, "**", "*.*"), recursive=True)
    return [f for f in files if f.lower().endswith((".png", ".jpg", ".jpeg", ".exr"))], tmp


def main():
    ap = argparse.ArgumentParser(description="Stage a CC0 PBR set as a DOOM-0042 hero material")
    ap.add_argument("--zip", help="path to a .blend.zip (Poly Haven style)")
    ap.add_argument("--dir", help="folder of loose PBR maps (alternative to --zip)")
    ap.add_argument("--name", required=True, help="DOOM texture/flat name (e.g. STARTAN3)")
    ap.add_argument("--family", required=True, help="hero subfolder (e.g. tech, brownmetal, stone, floor)")
    ap.add_argument("--url", default="", help="CC0 source URL for the LICENSES line")
    ap.add_argument("--uvscale", default="1.0")
    ap.add_argument("--flags", default="pom", help="materials.csv flags (pom|noPom)")
    ap.add_argument("--tint-wad", help="WAD path; recolor the albedo to the DOOM texture's palette")
    args = ap.parse_args()
    if not args.zip and not args.dir:
        ap.error("need --zip or --dir")

    srcs, tmp = collect_sources(args.zip, args.dir)
    try:
        stage(args, srcs)
    finally:                                          # every exit path (DOOM-0413)
        if tmp:
            shutil.rmtree(tmp, ignore_errors=True)


def stage(args, srcs):
    outdir = os.path.join(HEROES, args.family)
    os.makedirs(outdir, exist_ok=True)
    rel = {}                                          # suffix -> repo-relative hero path
    for suffix, rx, srgb, gray in MAP_RULES:
        flip = False
        if suffix == "nrm":
            match, flip = pick_normal(srcs)
        else:
            match = next((s for s in srcs if rx.search(os.path.basename(s))), None)
        if not match:
            if suffix == "ao" and any(re.search(r"_arm", os.path.basename(s), re.I) for s in srcs):
                print("  ao   -- only a packed ARM map found; not unpacked, so no AO map")
            continue
        dst = os.path.join(outdir, "%s_%s.png" % (args.name, suffix))
        convert_map(match, dst, srgb, gray, flip)
        rel[suffix] = os.path.relpath(dst, os.path.join(ROOT, "assets", "ultra"))
        print("  %-4s <- %s%s" % (suffix, os.path.basename(match),
                                  "  (DirectX: green flipped)" if flip else ""))

    if "alb" not in rel:
        print("ERROR: no albedo/diffuse map found in the source", file=sys.stderr)
        sys.exit(1)

    if args.tint_wad:
        tint_to_doom(os.path.join(ROOT, "assets", "ultra", rel["alb"]), args.tint_wad, args.name)

    row = [""] * COLUMNS            # the unset columns stay empty
    row[NAME], row[SOURCE] = args.name, "hero"
    row[ALBEDO], row[NORMAL] = rel.get("alb", ""), rel.get("nrm", "")
    row[AO], row[HEIGHT] = rel.get("ao", ""), rel.get("hgt", "")
    row[UV_SCALE], row[FLAGS] = args.uvscale, args.flags
    print("\nCSV row:\n" + ",".join(row))
    print("\nLICENSES lines:")
    for suffix in ("alb", "nrm", "ao", "hgt"):
        if suffix in rel:
            print("%s  %s  CC0" % (rel[suffix], args.url or "<source-url>"))


if __name__ == "__main__":
    main()
