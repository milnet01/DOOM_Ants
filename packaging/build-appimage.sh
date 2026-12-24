#!/usr/bin/env bash
#
# build-appimage.sh — package the Linux build as a single self-contained
# AppImage (DOOM-0007 follow-up). The result runs on a fresh distro with no
# dependency install: SDL2, SDL2_mixer, FluidSynth, a compact General-MIDI
# soundfont and Ultra's HD art are bundled, so the game (and its music) work out
# of the box. Only a DOOM .wad is needed, which is not redistributable.
#
# The program is compiled, and the libraries are gathered, inside a container of
# the Ubuntu release appimage-floor.sh names, so the AppImage runs on that release
# and anything newer (DOOM-0823). The host compiles the shaders, bakes the art and
# stages the files; appimage-inner.sh does the rest in the container. Needs podman
# or docker, plus glslc and xxd on the host.
#
# Usage:  packaging/build-appimage.sh [VERSION]
#   VERSION    version label for the output filename (default: dev)
#   SOUNDFONT  env override for the bundled .sf2 (default: FluidR3_GS, ~3 MB)
#
set -euo pipefail

VERSION="${1:-dev}"
SOUNDFONT="${SOUNDFONT:-/usr/share/sounds/sf2/FluidR3_GS.sf2}"

REPO="$(cd "$(dirname "$0")/.." && pwd)"
PKG="$REPO/packaging"
BUILD="$PKG/build"
TOOLS="$PKG/tools"
# shellcheck source=packaging/ultra-art.sh
source "$PKG/ultra-art.sh"
# shellcheck source=packaging/fetch-pinned.sh
source "$PKG/fetch-pinned.sh"
# shellcheck source=packaging/appimage-floor.sh
source "$PKG/appimage-floor.sh"
# shellcheck source=packaging/progress.sh
source "$PKG/progress.sh"
OUT="$BUILD/doom_ants-$VERSION-x86_64.AppImage"

# The stamp release.sh writes beside the AppImage names the commit it was built
# from. This run replaces the AppImage, so the old stamp would describe another
# build; only release.sh, which knows the commit, writes a new one (DOOM-0392).
rm -f "$OUT.commit"

# 1. Fetch the AppImage toolchain (cached under packaging/tools, git-ignored).
#
# DOOM-0259: pinned to release tags with recorded hashes. These are downloaded
# and then EXECUTED, so the build has to know what it is running; the rolling
# `continuous` tag it used before could change under us between two builds of
# the same commit, and nothing would notice.
#
# To move a pin: change the tag, run this script, and copy the sha256 it prints
# on the mismatch (fetch-pinned.sh). Verify the new hash against the upstream release page before
# committing it -- copying whatever came down defeats the point.
LINUXDEPLOY_TAG=1-alpha-20251107-1
LINUXDEPLOY_SHA=c20cd71e3a4e3b80c3483cef793cda3f4e990aca14014d23c544ca3ce1270b4d

APPIMAGETOOL_TAG=1.9.1
APPIMAGETOOL_SHA=ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0

RUNTIME_TAG=20251108
RUNTIME_SHA=2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d

mkdir -p "$TOOLS"

# fetch <name> <url> <sha256>: a checked tool in the cache, made executable.
fetch() {
    fetch_pinned "$TOOLS/$1" "$2" "$3"
    chmod +x "$TOOLS/$1"
}

fetch linuxdeploy.AppImage \
      "https://github.com/linuxdeploy/linuxdeploy/releases/download/$LINUXDEPLOY_TAG/linuxdeploy-x86_64.AppImage" \
      "$LINUXDEPLOY_SHA"
fetch appimagetool.AppImage \
      "https://github.com/AppImage/appimagetool/releases/download/$APPIMAGETOOL_TAG/appimagetool-x86_64.AppImage" \
      "$APPIMAGETOOL_SHA"
fetch runtime-x86_64 \
      "https://github.com/AppImage/type2-runtime/releases/download/$RUNTIME_TAG/runtime-x86_64" \
      "$RUNTIME_SHA"

# The libraries the container builds from source (appimage-libs.sh), as the Ubuntu
# release's own are years old. Latest stable at the last refresh (2026-12-24); SDL2
# is sdl2-compat on SDL3, which is what current distributions ship. To move one:
# change the version and its hash, checked against the hash GitHub lists for the file.
SDL3_VER=3.4.22
SDL3_SHA=60311d7eb782ba4db8dcf29c01c25e04071973a464a31dd96016dcdbe3ec9427
SDL2COMPAT_VER=2.32.76
SDL2COMPAT_SHA=36494b2094f0db24abdc8881c00ac584dc2e2b610d32cb2ffcd6aeac61eea936
FLUIDSYNTH_VER=2.6.4
FLUIDSYNTH_SHA=ee31ce876b17ab2d0e65f8f53269e99994e9b0621bf870dfdd1d2da750a10f9f
# FluidSynth's maths header, at the commit that FluidSynth release names as its submodule.
GCEM_VER=012ae73c6d0a2cb09ffe86475f5c6fba3926e200
GCEM_SHA=34ab0ee87a9eb26d3087fa9b49c2572ea8ee03db0c9705b83648301a3a3fc172
SDL2_MIXER_VER=2.8.2
SDL2_MIXER_SHA=938dff531d00ace2296557a6599abe6f34599e2f34f0a4a08a397e2ccac8b8f7
VULKAN_VER=1.4.370.0
VULKAN_HEADERS_SHA=e5c30210ffe513138552c12f5e3cc98224c9982df6ed93a4b7c76e7a8524ac1e
VULKAN_LOADER_SHA=9cee8f35624609197e5d9893867bd49b6be2c527099925bf782c916883abaff3
LIBSDL="https://github.com/libsdl-org"
KHRONOS="https://github.com/KhronosGroup"

# source_file <name> <version> <url> <sha256>: a checked source in the cache.
# LIB_SOURCES collects "<name>=<cached file>" for the container.
LIB_SOURCES=()
source_file() {
    fetch_pinned "$TOOLS/$1-$2.tar.gz" "$3" "$4"
    LIB_SOURCES+=("$1=$TOOLS/$1-$2.tar.gz")
}
source_file SDL3 "$SDL3_VER" \
    "$LIBSDL/SDL/releases/download/release-$SDL3_VER/SDL3-$SDL3_VER.tar.gz" "$SDL3_SHA"
source_file sdl2-compat "$SDL2COMPAT_VER" \
    "$LIBSDL/sdl2-compat/releases/download/release-$SDL2COMPAT_VER/sdl2-compat-$SDL2COMPAT_VER.tar.gz" "$SDL2COMPAT_SHA"
source_file SDL2_mixer "$SDL2_MIXER_VER" \
    "$LIBSDL/SDL_mixer/releases/download/release-$SDL2_MIXER_VER/SDL2_mixer-$SDL2_MIXER_VER.tar.gz" "$SDL2_MIXER_SHA"
source_file FluidSynth "$FLUIDSYNTH_VER" \
    "https://github.com/FluidSynth/fluidsynth/archive/refs/tags/v$FLUIDSYNTH_VER.tar.gz" "$FLUIDSYNTH_SHA"
source_file gcem "$GCEM_VER" "https://github.com/kthohr/gcem/archive/$GCEM_VER.tar.gz" "$GCEM_SHA"
source_file Vulkan-Headers "$VULKAN_VER" \
    "$KHRONOS/Vulkan-Headers/archive/refs/tags/vulkan-sdk-$VULKAN_VER.tar.gz" "$VULKAN_HEADERS_SHA"
source_file Vulkan-Loader "$VULKAN_VER" \
    "$KHRONOS/Vulkan-Loader/archive/refs/tags/vulkan-sdk-$VULKAN_VER.tar.gz" "$VULKAN_LOADER_SHA"

# 2. On the host: the generated headers (shaders, font, commit stamp) and the baker
#    that packs the HD art (ultra-art.sh).
ENGINE=""
if   command -v podman >/dev/null 2>&1; then ENGINE="podman"
elif command -v docker >/dev/null 2>&1; then ENGINE="docker"
else echo "build-appimage.sh: needs podman or docker" >&2; exit 1
fi
progress_total 4   # headers, staging, container build, floor check
make -C "$REPO/linuxdoom-1.10" generated hdpack linux/build_stamp.h
progress_step

# 3. A clean tree for the container, so its objects never mix with the host's.
mkdir -p "$BUILD"
WORK="$(mktemp -d "$BUILD/appimage.XXXXXX")"
RUN_PID=""
# A container outlives its podman client, so it is killed by name.
cleanup() {
    "$ENGINE" kill "doom-${WORK##*/}" >/dev/null 2>&1 || true
    [ -z "$RUN_PID" ] || kill "$RUN_PID" 2>/dev/null || true
    wait
    rm -rf "$WORK"
}
trap cleanup EXIT

mkdir -p "$WORK/tree" "$WORK/stage/soundfont" "$WORK/src"
( cd "$REPO" &&
  { git ls-files -z linuxdoom-1.10
    find linuxdoom-1.10/shaders linuxdoom-1.10/assets linuxdoom-1.10/linux/build_stamp.h -type f \
        \( -name '*.spv.h' -o -name '*.spv.h.d' -o -name glslc.version \
           -o -name '*.ttf.h' -o -name build_stamp.h \) -print0
  } | tar --null -T - -cf - ) | tar -xf - -C "$WORK/tree"
cp "$PKG/appimage-libs.sh" "$PKG/appimage-inner.sh" "$WORK/"
for f in "${LIB_SOURCES[@]}"; do cp "${f#*=}" "$WORK/src/${f%%=*}.tar.gz"; done
cp "$SOUNDFONT"             "$WORK/stage/soundfont/"
cp "$PKG/doom_ants.desktop" "$PKG/doom_ants.png" "$WORK/stage/"
stage_ultra_art "$WORK/stage/ultra"
stage_lz4_notice "$WORK/stage/LICENSE-LZ4.txt"

progress_step

# 4. Compile and package in the container.
IMAGE="docker.io/library/ubuntu:$APPIMAGE_UBUNTU"
"$ENGINE" pull -q "$IMAGE" >/dev/null 2>&1 || "$ENGINE" image inspect "$IMAGE" >/dev/null 2>&1 ||
    { echo "build-appimage.sh: cannot pull $IMAGE and there is no local copy" >&2; exit 1; }
# In the background: the shell runs no trap until a foreground job ends.
"$ENGINE" run --rm --name "doom-${WORK##*/}" -v "$WORK":/work:Z -v "$TOOLS":/tools:ro,Z \
    "$IMAGE" bash /work/appimage-inner.sh "${OUT##*/}" &
RUN_PID=$!
wait "$RUN_PID"
RUN_PID=""
progress_step

# 5. Check what was built before it takes the output name.
( cd "$WORK" && "$WORK/${OUT##*/}" --appimage-extract >/dev/null )
check_glibc_floor "$APPIMAGE_GLIBC" "$WORK/${OUT##*/}" "$WORK/squashfs-root"
mv "$WORK/${OUT##*/}" "$OUT"
progress_step

echo "Built: $OUT"
