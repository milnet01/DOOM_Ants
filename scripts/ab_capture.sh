#!/bin/bash
# Headless A/B look capture — one deterministic frame at a map coordinate.
#
# Built for DOOM-0330 (does the goo light the pool walls?) but nothing in it is
# specific to that: it is the general shape of "toggle one thing, photograph the
# same view twice, and be able to trust the difference".
#
# The two flags that make it a MEASUREMENT rather than a screenshot are
# -inspect -freeze (needs `make DEV=1`): monsters ignore you, nothing moves, and
# nothing takes health off you. With them the same-build noise floor is
# 0.01/255 with 0.0% of pixels moving; without them a walking zombie alone moves
# ~15% of the frame, which is indistinguishable from the effect under test.
#
# Always capture a same-build CONTROL (run it twice with identical settings) —
# it is the cheapest validity check there is, and a control that cannot move
# proves the harness before it proves the effect.
#
# To find an <x> <y> <deg> without walking there, run scripts/viewpoints.py
# <iwad> <map>: it lists standable spots by feature (sky, liquid, doors, ...).
#
#   usage: ab_capture.sh <outdir> <name> <x> <y> <deg> [extra doom args...]
#   env:   any experiment gate you have compiled in, e.g. RB_NOLIQUIDLE=1
#          DOOMCFG=<path>  override the temp config (default: ~/.doomrc, fog off)
#          ONSCREEN=1      run on the user's real display instead of a private one
#          MAP="2 1"       episode and map to warp to (default "1 1"); MAP=6 for a doom2 map
#          IWAD=doom2.wad  the game data file in wads/ (default doom.wad)
#
# By default the engine runs on a PRIVATE GPU-backed display (xwfb-run + cage, the
# same recipe as demoreel --gpu), so no window opens on the user's desktop and the
# Vulkan tiers still get the real graphics card. WAYLAND_DISPLAY is pointed at a name
# that cannot resolve rather than unset: unset, SDL falls back to wayland-0 and the
# window lands on the real desktop. The window there is the engine's own size, not
# the display's, so compare private captures only with private captures.
#
set -e
REPO="$(cd "$(dirname "$0")/.." && pwd)"
[ $# -ge 5 ] || { echo "usage: $0 <outdir> <name> <x> <y> <deg> [extra doom args...]" >&2; exit 2; }
OUT="$1"; NAME="$2"; X="$3"; Y="$4"; DEG="$5"; shift 5
# Both paths are used after the cd below, so make them absolute first.
mkdir -p "$OUT"; OUT="$(cd "$OUT" && pwd)"
[ -z "${DOOMCFG:-}" ] || DOOMCFG="$(realpath -- "$DOOMCFG")"
cd "$OUT"

# NEVER point the engine at ~/.doomrc — it rewrites the user's live config on
# exit. Copy it and override there. Fog off by default so a surface-lighting A/B
# is not contaminated by the fog term.
CFG="${DOOMCFG:-}"
if [ -n "$CFG" ] && [ "$CFG" = "$(realpath -m -- ~/.doomrc)" ]; then
    echo "FAIL $NAME — DOOMCFG is ~/.doomrc, which the engine rewrites on exit; point it at a copy"; exit 1
fi
if [ -z "$CFG" ]; then
    CFG="$OUT/doomrc-ab"
    # Drop any rt_fog line and append one, rather than rewrite it in place: a
    # ~/.doomrc with no rt_fog line left the substitution matching nothing, and
    # the capture ran at the engine default while this said fog was off (DOOM-0413).
    [ -f ~/.doomrc ] || { echo "FAIL $NAME — no ~/.doomrc to copy; set DOOMCFG"; exit 1; }
    # grep exits 1 when every line was an rt_fog line; anything else is an error.
    grep -v '^rt_fog[[:space:]]' ~/.doomrc > "$CFG" || [ $? -eq 1 ]
    printf 'rt_fog\t\t0\n' >> "$CFG"
fi
# The tier check below reads $CFG; a missing file would read as "not Ultra".
if [ ! -f "$CFG" ] || [ ! -r "$CFG" ]; then
    echo "FAIL $NAME — config $CFG is not a readable file"; exit 1
fi

# Read before the run: the engine rewrites its config on exit. No row means Classic.
ASKED="$(awk '$1 == "renderer" { v = $2 } END { print v + 0 }' "$CFG")"

rm -rf dev-shots
# Ultra silently renders PALETTED art without this; the log line below is the check.
export DOOMASSETDIR="$REPO/assets/ultra/"
WRAP=()
if [ -z "${ONSCREEN:-}" ]; then
    if ! command -v xwfb-run >/dev/null || ! command -v cage >/dev/null; then
        echo "FAIL $NAME — private display needs xwfb-run and cage (or set ONSCREEN=1)"; exit 1
    fi
    # The engine's own timeout sits INSIDE the wrap. Killing xwfb-run from outside
    # leaves cage, Xwayland and the engine running; letting the engine exit first
    # makes xwfb-run tear its display down. The outer timeout is only a backstop.
    WRAP=(timeout -k 5 -s TERM 60
          xwfb-run -c cage -s '\-geometry' -s 1920x1080 --
          env WAYLAND_DISPLAY=doom-ab-no-wayland SDL_VIDEODRIVER=x11)
fi
"${WRAP[@]}" timeout -s TERM 40 "$REPO/linuxdoom-1.10/linux/linuxxdoom" \
    -iwad "$REPO/wads/${IWAD:-doom.wad}" -config "$CFG" \
    -warp ${MAP:-1 1} -warpto "$X" "$Y" "$DEG" \
    -inspect -freeze -noinput -devshot 150 "$@" > "$OUT/$NAME.log" 2>&1 || true

if [ ! -f dev-shots/shot-0001.png ]; then
    echo "FAIL $NAME — no shot written"; tail -5 "$OUT/$NAME.log"; exit 1
fi
# DOOM-0624: a run that fell back to another tier still writes a picture. A Classic one
# is a different size, and was once taken for a sizing fault. The capture's own note
# lists the settings it was drawn with.
DREW="$(awk '$1 == "renderer" { v = $2 } END { print v }' dev-shots/shot-0001.txt 2>/dev/null || true)"
if [ "$DREW" != "$ASKED" ]; then
    echo "FAIL $NAME — the config asked for renderer $ASKED, the picture was drawn by renderer ${DREW:-unknown} (0 Classic, 1 Ultra, 2 Solid)"; exit 1
fi
mv dev-shots/shot-0001.png "$OUT/$NAME.png"
# Only Ultra (renderer 1) loads HD art, so only Ultra owes the log line — EnsureHdMaterials
# returns immediately on any other tier, so this guard is fatal to a Solid capture unless it
# is conditional. The tier comes from the config the caller chose (DOOMCFG), never from a
# flag: without an explicit DOOMCFG a capture inherits whatever tier was last played in,
# which is how a "Solid" measurement silently becomes an Ultra one.
if grep -qE '^renderer[[:space:]]+1[[:space:]]*$' "$CFG"; then
    grep -m1 'HD load done' "$OUT/$NAME.log" \
        || { echo "!! $NAME: no HD load line — Ultra rendered PALETTED art"; exit 1; }
fi
echo "OK $NAME.png"
