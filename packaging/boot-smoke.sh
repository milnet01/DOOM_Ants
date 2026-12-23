#!/usr/bin/env bash
#
# boot-smoke.sh -- the headless boot smoke (DOOM-0203), the one copy that
# build.yml's linux job and both modes of ci-local.sh run.
#
# Boots the built engine on the software renderer with SDL's dummy video and
# audio (no display, GPU or sound device needed), warps to E1M1, simulates TICS
# tics through the real game loop and exits via -bootsmoke. It catches what a
# build-only gate misses: WAD load, renderer init, level setup, the per-frame
# draw.
#
# Usage:  packaging/boot-smoke.sh <iwad> [log]
#   iwad   the game data file (CI uses Freedoom's freedoom1.wad)
#   log    where the engine's output is kept (default: smoke.log)
#
# The engine runs on its defaults, from a fresh config beside the log, as on a CI
# runner: never the user's ~/.doomrc, which would both steer the run and be
# rewritten when the engine exits.
#
# Exits 0 only when the engine itself exits 0 AND printed its OK line: with
# pipefail the engine's status, not tee's, decides, so a crash or a hang
# (timeout's 124) after the OK line still fails.
#
set -eo pipefail

[ $# -ge 1 ] || { echo "usage: $0 <iwad> [log]" >&2; exit 2; }
IWAD="$1"
LOG="${2:-smoke.log}"
REPO="$(cd "$(dirname "$0")/.." && pwd)"
CFG="$LOG.cfg"
TICS=105    # game tics the engine simulates before it exits
rm -f "$CFG"

SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
  timeout 120 "$REPO/linuxdoom-1.10/linux/linuxxdoom" \
  -iwad "$IWAD" -config "$CFG" -warp 1 1 -bootsmoke "$TICS" 2>&1 | tee "$LOG"
grep -q "bootsmoke: .* tics simulated OK" "$LOG"
