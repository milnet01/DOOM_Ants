#!/usr/bin/env bash
#
# mingw-deps.sh — stage the Windows cross-build's third-party dependencies into
# mingw-deps/prefix/.
#
# The distro ships the mingw-w64 toolchain but not mingw builds of SDL2,
# SDL2_mixer or the Vulkan loader, so those three come from upstream. This
# script is the SINGLE SOURCE OF TRUTH for which versions: mingw-deps/README.md
# and the Windows CI job (.github/workflows/build.yml) both call it rather than
# repeating the URLs, so the two cannot drift apart.
#
# Usage:
#   packaging/mingw-deps.sh              # stage; no-op if already staged
#   packaging/mingw-deps.sh --force      # discard and re-stage
#   packaging/mingw-deps.sh --headers-only   # skip the import libraries + DLLs
#
# --headers-only exists for the CI syntax gate, which compiles every
# translation unit but never links: it needs the headers and nothing else, so
# it skips the dlltool step and the runtime DLLs.
#
set -euo pipefail

# Latest stable within the SDL2 line at the last refresh (2026-08-05). The
# engine is SDL2, not SDL3, so "latest" here means latest 2.x. Bumping any of
# these means re-running packaging/windows-smoke.sh before committing; see
# docs/standards/dependencies.md.
SDL2_VER=2.32.10
SDL2_MIXER_VER=2.8.2
VULKAN_VER=1.4.350.0

# SHA-256 of each download at the versions above (DOOM-0413, user decision
# 2026-09-25). A version tag can be moved; a fingerprint cannot. Bumping a version
# means updating its fingerprint too: a mismatch stops the script and prints the
# fingerprint it actually got, which is the value to paste here once the new file
# has been checked.
SDL2_SHA256=83a5d74012311edc3c0d40ea6faecbe57ad692aa033fa5dc273cc937e3938ff2
SDL2_MIXER_SHA256=6872029bcca09b12985750d38de8865c66fbef5567715f0e4d89533ccaf3a0f2
VULKAN_HEADERS_SHA256=70270d10bf2c1e074a06ee37a50b75d332993d1b80a1d9526eeed2da6d82ed22
VULKAN_DEF_SHA256=9ba339b7f5ee2df28487698a6840ecf095fac58b415c2c89ad9f161e9d316378

REPO="$(cd "$(dirname "$0")/.." && pwd)"
PREFIX="$REPO/mingw-deps/prefix"

FORCE=0
HEADERS_ONLY=0
for arg in "$@"; do
  case "$arg" in
    --force)        FORCE=1 ;;
    --headers-only) HEADERS_ONLY=1 ;;
    *) echo "mingw-deps.sh: unknown flag '$arg'" >&2; exit 1 ;;
  esac
done

if [ "$FORCE" = 1 ]; then rm -rf "$PREFIX"; fi

# Each run records the versions it staged in this file. A prefix staged at
# other versions is discarded, so bumping a version above re-stages instead of
# shipping the old DLLs.
STAMP="$PREFIX/.versions"
WANT="SDL2=$SDL2_VER SDL2_mixer=$SDL2_MIXER_VER Vulkan=$VULKAN_VER"
if [ -d "$PREFIX" ] && [ "$(cat "$STAMP" 2>/dev/null)" != "$WANT" ]; then
  echo "mingw-deps: $PREFIX was not staged at $WANT; re-staging."
  rm -rf "$PREFIX"
fi

# Already staged? Test for what THIS mode produces, not just the headers -- a
# previous --headers-only run leaves the headers in place with no import
# libraries, and a full run must not mistake that for a complete prefix.
STAGED=0
if [ -f "$PREFIX/include/SDL2/SDL.h" ] && [ -f "$PREFIX/include/vulkan/vulkan.h" ]; then
  if [ "$HEADERS_ONLY" = 1 ] || [ -f "$PREFIX/lib/libvulkan-1.a" ]; then STAGED=1; fi
fi
if [ "$STAGED" = 1 ]; then
  echo "mingw-deps: already staged at $PREFIX (--force to re-stage)."
  exit 0
fi

WORK="$(mktemp -d -t doom-ants-mingw-deps-XXXXXX)"
trap 'rm -rf "$WORK"' EXIT

# Every fetch goes through this. GitHub's release CDN returns a transient 503
# often enough to matter: on 2026-08-12 a single one on the first URL turned the
# whole Windows CI job red (run 31622988836) with nothing wrong in the tree.
# --retry-all-errors covers the connection-reset case too, which a bare --retry
# (HTTP status codes only) does not.
# The third argument is the expected SHA-256; a download that does not match is
# refused, never unpacked.
fetch() {
  curl -fsSL --connect-timeout 20 --max-time 600 --retry 5 --retry-delay 3 --retry-all-errors \
    -o "$1" "$2"
  local got
  got="$(sha256sum < "$1" | cut -d' ' -f1)"
  if [ "$got" != "$3" ]; then
    echo "mingw-deps.sh: $2" >&2
    echo "  SHA-256 $got" >&2
    echo "  expected $3 -- refusing it. After a version bump, check the new file" >&2
    echo "  and record this fingerprint beside the version at the top of the script." >&2
    exit 1
  fi
}

echo "==> Downloading SDL2 $SDL2_VER, SDL2_mixer $SDL2_MIXER_VER, Vulkan-Headers $VULKAN_VER..."
fetch "$WORK/sdl2.tar.gz" \
  "https://github.com/libsdl-org/SDL/releases/download/release-$SDL2_VER/SDL2-devel-$SDL2_VER-mingw.tar.gz" \
  "$SDL2_SHA256"
fetch "$WORK/sdl2_mixer.tar.gz" \
  "https://github.com/libsdl-org/SDL_mixer/releases/download/release-$SDL2_MIXER_VER/SDL2_mixer-devel-$SDL2_MIXER_VER-mingw.tar.gz" \
  "$SDL2_MIXER_SHA256"
fetch "$WORK/vulkan-headers.tar.gz" \
  "https://github.com/KhronosGroup/Vulkan-Headers/archive/refs/tags/vulkan-sdk-$VULKAN_VER.tar.gz" \
  "$VULKAN_HEADERS_SHA256"

tar xzf "$WORK/sdl2.tar.gz"          -C "$WORK"
tar xzf "$WORK/sdl2_mixer.tar.gz"    -C "$WORK"
tar xzf "$WORK/vulkan-headers.tar.gz" -C "$WORK"

SDL2_SRC="$WORK/SDL2-$SDL2_VER/x86_64-w64-mingw32"
MIXER_SRC="$WORK/SDL2_mixer-$SDL2_MIXER_VER/x86_64-w64-mingw32"
VULKAN_SRC="$WORK/Vulkan-Headers-vulkan-sdk-$VULKAN_VER/include"

echo "==> Assembling $PREFIX..."
mkdir -p "$PREFIX/include" "$PREFIX/lib" "$PREFIX/bin"
cp -R "$SDL2_SRC/include/SDL2"   "$PREFIX/include/"
cp -R "$MIXER_SRC/include/SDL2/." "$PREFIX/include/SDL2/"
cp -R "$VULKAN_SRC/vulkan"       "$PREFIX/include/"
cp -R "$VULKAN_SRC/vk_video"     "$PREFIX/include/"

if [ "$HEADERS_ONLY" = 1 ]; then
  echo "$WANT" > "$STAMP"
  echo "    headers only — import libraries and DLLs skipped (no link stage)."
  exit 0
fi

cp "$SDL2_SRC"/lib/*.a    "$PREFIX/lib/"
cp "$MIXER_SRC"/lib/*.a   "$PREFIX/lib/"
cp "$SDL2_SRC"/bin/SDL2.dll "$PREFIX/bin/"
cp "$MIXER_SRC"/bin/*.dll "$PREFIX/bin/"

# The Vulkan loader (vulkan-1.dll) ships with the user's GPU driver, so only an
# import library is needed — generate it from Khronos' official .def rather than
# bundling a DLL we would then have to keep current.
command -v x86_64-w64-mingw32-dlltool >/dev/null || {
  echo "mingw-deps.sh: x86_64-w64-mingw32-dlltool not found (install the mingw-w64 binutils)" >&2
  exit 1; }
fetch "$WORK/vulkan-1.def" \
  "https://raw.githubusercontent.com/KhronosGroup/Vulkan-Loader/vulkan-sdk-$VULKAN_VER/loader/vulkan-1.def" \
  "$VULKAN_DEF_SHA256"
x86_64-w64-mingw32-dlltool -d "$WORK/vulkan-1.def" -l "$PREFIX/lib/libvulkan-1.a" -D vulkan-1.dll
echo "$WANT" > "$STAMP"

echo "    staged: headers, import libraries and runtime DLLs."
