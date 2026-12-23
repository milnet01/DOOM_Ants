#!/usr/bin/env bash
#
# windows-smoke.sh — run the *Windows* build on this Linux box, without cutting
# a release. Cross-builds the .exe, then boots it under Wine on a virtual
# screen and asserts the engine actually reached the end of its boot smoke.
#
# CI runs only the --syntax-only half (build.yml's windows-syntax job): it never
# links the .exe or runs it. This script does both, so a Windows-only break shows
# up before a release is cut rather than during it (DOOM-0324).
#
# Usage:
#   packaging/windows-smoke.sh                 # build + boot + assert
#   packaging/windows-smoke.sh --no-build      # reuse mingw/doom_ants.exe
#   packaging/windows-smoke.sh --syntax-only   # compile check alone, no Wine
#   packaging/windows-smoke.sh --iwad=path.wad # pick the data file
#   packaging/windows-smoke.sh --tics=N        # boot-smoke tics to simulate (default 35)
#   packaging/windows-smoke.sh --keep          # keep the sandbox for poking at
#
# On a clean checkout this stages mingw-deps/prefix (packaging/mingw-deps.sh,
# which downloads) and generates the embedded shader/font headers first. Both
# are no-ops on a tree that has been built before.
#
# Exit codes — deliberately distinct, so a partial pass can't read as a pass:
#   0  the engine booted, simulated its tics and exited cleanly -- or, with
#      --syntax-only, the compile sweep passed (the engine is not run then)
#   1  the build (or syntax sweep) failed, or the test's own setup did (Xvfb, Wine)
#   2  the engine never reached the boot-smoke line — it died or hung early
#   3  the engine booted fine but never exited. EXPECTED under Wine: its
#      SDL_mixer teardown hangs, while real Windows exits cleanly (DOOM-0325)
#   4  the engine booted fine, then exited with a non-zero code -- a real
#      failure in teardown, NOT the accepted Wine hang, so never read as 3
#      (DOOM-0413; it used to share 3)
#   5  SKIP: the build passed, but the engine was not run -- wine or Xvfb is
#      missing, or no IWAD was found (DOOM-0392; it used to exit 0)
#   6  the HD pack reader's own test fails as a Windows program (DOOM-0632)
#
# SAFETY: everything runs on a private Xvfb display and in a throwaway
# WINEPREFIX under the sandbox dir, so the game can never appear on the user's
# screen or steal focus, and teardown kills only this run's wineserver -- never
# `wine` by name, which would end a game the user is playing.
#
# No -e on purpose: each failure below exits with its own code (1-6 above), so
# every command that can fail is checked by hand.
set -uo pipefail

REPO="$(cd "$(dirname "$0")/.." && pwd)"
ENG="$REPO/linuxdoom-1.10"
# shellcheck source=packaging/windows-dlls.sh
source "$REPO/packaging/windows-dlls.sh"   # WIN_PREFIX, WIN_RUNTIME_DLLS

BUILD=1
SYNTAX_ONLY=0
KEEP=0
TICS=35
IWAD=""
for arg in "$@"; do
  case "$arg" in
    --no-build)    BUILD=0 ;;
    --syntax-only) SYNTAX_ONLY=1 ;;
    --keep)        KEEP=1 ;;
    --tics=*)      TICS="${arg#--tics=}" ;;
    --iwad)        echo "windows-smoke.sh: --iwad needs =path, e.g. --iwad=../wads/doom.wad" >&2; exit 1 ;;
    --iwad=*)      IWAD="${arg#--iwad=}" ;;
    *) echo "windows-smoke.sh: unknown flag '$arg'" >&2; exit 1 ;;
  esac
done

# ---- 0. preconditions --------------------------------------------------------
# Both of these exist on a machine that has built the tree before, which is why
# they went unnoticed until this ran on a clean checkout (a CI runner):
#   - the upstream SDL2 / SDL2_mixer / Vulkan headers the sweep compiles against
#   - the generated *.spv.h / *.ttf.h headers rb_shaders.cpp and r_vulkan.cpp #include
# Both steps are no-ops once satisfied, so this costs nothing on a warm tree.
command -v x86_64-w64-mingw32-gcc >/dev/null || {
  echo "windows-smoke.sh: mingw cross-compiler not found" >&2; exit 1; }

if [ "$SYNTAX_ONLY" = 1 ]; then
  "$REPO/packaging/mingw-deps.sh" --headers-only || exit 1
else
  "$REPO/packaging/mingw-deps.sh" || exit 1
fi

echo "==> Generating the embedded shader / font headers..."
make -C "$ENG" generated >/dev/null || { echo "FAIL: could not generate the embedded headers"; exit 1; }

# ---- 1. compile sweep --------------------------------------------------------
# -fsyntax-only over every TU catches the whole class that bit us (a POSIX-only
# call, a header glibc supplies transitively and mingw does not) in seconds,
# with no linking and no staged import libraries. Worth running even when the
# full build follows, because it reports EVERY broken file rather than stopping
# at the first one make happens to schedule.
echo "==> Syntax-checking every source file against the Windows compiler..."
INC=(-I"$WIN_PREFIX/include" -I"$WIN_PREFIX/include/SDL2" -I"$ENG")
# DOOM-0452: the standards and defines come from the Makefile, which owns them;
# a hard-coded copy here drifted to -std=gnu++20 without -Wall, so this gate was
# not checking the tree with the flags the real build uses.
mkvar() { make -s --no-print-directory -C "$ENG" "print-$1"; }
CSTD=$(mkvar CSTD); CXXSTD=$(mkvar CXXSTD); DEFS=$(mkvar DEFS); OPTFLAGS=$(mkvar OPTFLAGS)
[ -n "$CSTD" ] && [ -n "$CXXSTD" ] && [ -n "$DEFS" ] \
  || { echo "FAIL: could not read CSTD/CXXSTD/DEFS from the Makefile"; exit 1; }
# DOOM-0452: one TU per job, as many jobs as the Makefile's RAM cap allows
# (JOBS), since the heaviest TU needs a few hundred MB even syntax-only.
check_tu() {
  case "$1" in
    *.c) cc=x86_64-w64-mingw32-gcc; std=$CSTD ;;
    *)   cc=x86_64-w64-mingw32-g++; std=$CXXSTD ;;
  esac
  out=$($cc -fsyntax-only -Wall $std $DEFS $SW_INC "$1" 2>&1) && return 0
  # Output with no "error" line (a missing compiler, a crash) shows its last lines.
  errs=$(grep error <<<"$out" | head -5)
  printf -- '--- %s\n%s\n' "${1##*/}" "${errs:-$(tail -5 <<<"$out")}"
  return 1
}
export -f check_tu
export CSTD CXXSTD DEFS SW_INC="${INC[*]}"   # the include paths hold no spaces
SWEEP_FAIL=0
printf '%s\0' "$ENG"/*.c "$ENG"/*.cpp \
  | xargs -0 -n1 -P "$(mkvar JOBS)" bash -c 'check_tu "$1"' _ || SWEEP_FAIL=1
[ "$SWEEP_FAIL" = 0 ] || { echo "FAIL: the Windows compiler rejects the tree (see above)"; exit 1; }
echo "    all translation units compile for Windows."
[ "$SYNTAX_ONLY" = 1 ] && { echo "PASS (syntax only)."; exit 0; }

# ---- 2. link -----------------------------------------------------------------
EXE="$ENG/mingw/doom_ants.exe"
if [ "$BUILD" = 1 ]; then
  echo "==> Cross-building doom_ants.exe..."
  make -C "$ENG" windows >/dev/null || { echo "FAIL: the Windows build did not link"; exit 1; }
fi
[ -f "$EXE" ] || { echo "FAIL: $EXE missing (drop --no-build?)" >&2; exit 1; }

# ---- 3. can we actually run it? ----------------------------------------------
for t in wine Xvfb; do
  command -v "$t" >/dev/null || {
    echo "SKIP: '$t' not installed — compile check passed, but the engine was not run."
    echo "      (openSUSE: zypper install wine xorg-x11-server-Xvfb)"
    exit 5; }
done

# Resolve the data file. The engine needs one; it is not in the repo.
# ci-local.sh's boot smoke has its own IWAD search list, which is not the same
# as this one. When adding a place to look, check both.
if [ -z "$IWAD" ]; then
  for cand in "$REPO/wads/doom.wad" "$REPO/wads/doom2.wad" "$REPO/wads/doom1.wad" \
              /usr/share/games/doom/freedoom1.wad /usr/share/doom/freedoom1.wad; do
    [ -f "$cand" ] && { IWAD="$cand"; break; }
  done
fi
[ -n "$IWAD" ] && [ -f "$IWAD" ] || {
  echo "SKIP: no IWAD found — compile + link passed, but the engine was not run."
  echo "      Pass one with --iwad=/path/to/doom.wad"
  exit 5; }

# ---- 4. sandbox --------------------------------------------------------------
# Under packaging/build, not /tmp: /tmp is RAM on some machines, and the Wine
# prefix alone is a few hundred MB.
mkdir -p "$REPO/packaging/build"
SANDBOX="$(mktemp -d -p "$REPO/packaging/build" winsmoke-XXXXXX)"
XVFB_PID=""
cleanup() {
  # Kill ONLY this run's wineserver, addressed through our own throwaway
  # prefix. Never `pkill wine` -- that would end a game the user is playing.
  [ -n "${WINEPREFIX:-}" ] && WINEPREFIX="$WINEPREFIX" timeout 20 wineserver -k >/dev/null 2>&1
  [ -n "$XVFB_PID" ] && kill "$XVFB_PID" 2>/dev/null
  if [ "$KEEP" = 1 ]; then echo "    sandbox kept: $SANDBOX"; else rm -rf "$SANDBOX"; fi
}
trap cleanup EXIT
# A closed terminal or Ctrl-C must still tear the sandbox, the prefix and Xvfb
# down: exiting from the signal handler runs the EXIT trap above (DOOM-0413).
trap 'exit 129' HUP
trap 'exit 130' INT
trap 'exit 143' TERM

STAGE="$SANDBOX/game"
mkdir -p "$STAGE"
cp "$EXE" "$STAGE/" || exit 1
for dll in "${WIN_RUNTIME_DLLS[@]}"; do
  [ -f "$dll" ] || { echo "FAIL: missing runtime DLL '$dll'" >&2; exit 1; }
  cp "$dll" "$STAGE/" || exit 1
done
cp "$IWAD" "$STAGE/game.wad" || exit 1

# Classic (software) renderer: the boot smoke is about the game loop, and this
# keeps the check meaningful on a machine with no GPU (a CI runner) as well as
# on this one. `renderer 0` is RB_CLASSIC.
printf '%s\t%s\n' renderer 0 screenblocks 10 use_mouse 0 > "$STAGE/smoke.cfg"

# A private display. Xvfb picks the number itself (-displayfd) and reports it
# once it owns it, so there is no window between checking a number is free and
# taking it -- the old probe of /tmp/.X11-unix raced a concurrent run and
# ignored lock files (DOOM-0413).
DISPFILE="$SANDBOX/display"
Xvfb -displayfd 3 -screen 0 1280x800x24 3>"$DISPFILE" >/dev/null 2>&1 &
XVFB_PID=$!
for _ in $(seq 1 50); do
  [ -s "$DISPFILE" ] && break
  kill -0 "$XVFB_PID" 2>/dev/null || break
  sleep 0.1
done
[ -s "$DISPFILE" ] || { echo "FAIL: Xvfb did not start" >&2; exit 1; }
DISP=":$(tr -d '[:space:]' < "$DISPFILE")"

export WINEPREFIX="$SANDBOX/wineprefix"
export DISPLAY="$DISP"
export WINEDEBUG=-all
echo "==> Booting the Windows build under Wine (display $DISP, throwaway prefix)..."
# About 30 s on a busy machine at low priority, and past 60 s on a busier one.
timeout 300 wineboot -i >/dev/null 2>&1 \
  || { echo "FAIL: wineboot could not set up the Wine prefix $WINEPREFIX (exit $?)" >&2; exit 1; }

# ---- 4b. the HD pack reader, as Windows runs it (DOOM-0632) -------------------
# rb_hdpack.h reads ultra.hdpack through fopen, fseek and ftell, where Windows
# differs from Linux (text mode, a 32-bit long). The boot below is Classic and
# opens no pack, so the reader's own test is run here as a Windows program.
echo "==> Running the HD pack reader's test under Wine..."
# The test also reads the baker's source. Wine's Z: drive is this machine's root.
# shellcheck disable=SC2086  # OPTFLAGS is several flags
x86_64-w64-mingw32-g++ "$CXXSTD" $OPTFLAGS -static "-DDOOM_TESTS_ROOT=\"Z:$ENG\"" "$ENG/tests/hd_pack_test.cpp" -o "$STAGE/hd_pack_test.exe" \
  || { echo "FAIL: hd_pack_test does not build for Windows"; exit 1; }
PACK_LOG="$SANDBOX/hd_pack_test.log"
if ! ( cd "$STAGE" && timeout 120 wine hd_pack_test.exe ) > "$PACK_LOG" 2>&1; then
  echo "FAIL: the HD pack reader's test fails as a Windows program."
  tail -20 "$PACK_LOG" | sed 's/^/    /'
  exit 6
fi
echo "    $(tail -1 "$PACK_LOG")"

LOG="$SANDBOX/smoke.log"
START=$(date +%s)
( cd "$STAGE" && timeout 90 wine doom_ants.exe -iwad game.wad -config smoke.cfg -bootsmoke "$TICS" ) > "$LOG" 2>&1
RUN_RC=$?
ELAPSED=$(( $(date +%s) - START ))

# ---- 5. verdict --------------------------------------------------------------
# Two independent facts, reported separately: did the engine finish its work,
# and did the process then go away. Collapsing them into one boolean is how a
# shutdown hang gets normalised into "the smoke passes".
if ! grep -q "tics simulated OK" "$LOG"; then
  echo "FAIL: the engine never reached the end of its boot smoke (rc=$RUN_RC, ${ELAPSED}s)."
  tail -20 "$LOG" | sed 's/^/    /'
  exit 2
fi
echo "    $(grep 'tics simulated OK' "$LOG")"

if [ "$RUN_RC" -eq 124 ]; then
  echo "FAIL: booted and simulated $TICS tics, but the process never exited (${ELAPSED}s)."
  echo "      Known, and it is Wine's fault, not the engine's: SDL_mixer teardown"
  echo "      hangs under Wine, while real Windows exits cleanly. The compile+boot"
  echo "      result above still stands. DOOM-0325."
  exit 3
fi
if [ "$RUN_RC" -ne 0 ]; then
  echo "FAIL: booted and simulated $TICS tics, then exited with code $RUN_RC."
  exit 4
fi

echo "PASS: the Windows build boots, simulates $TICS tics and exits cleanly (${ELAPSED}s)."
exit 0
