#!/usr/bin/env bash
#
# appimage-inner.sh — the half of build-appimage.sh that runs inside the Ubuntu
# container: builds SDL and the Vulkan loader (appimage-libs.sh), compiles the program,
# and bundles both, so nothing needs a newer glibc than that release has (DOOM-0823).
#
# /work/tree is the engine's sources with the generated headers already in them,
# /work/stage what goes into the AppImage, /tools the pinned AppImage toolchain.
#
# Usage:  appimage-inner.sh <output file name>
#
set -euo pipefail

OUT="/work/$1"
ENG=/work/tree/linuxdoom-1.10
STAGE=/work/stage
APPDIR=/work/AppDir

# `file` is what appimagetool needs.
bash /work/appimage-libs.sh /work/src
DEBIAN_FRONTEND=noninteractive apt-get install -y -qq --no-install-recommends file

# This release has no glslc. The Makefile still asks it for its version, to
# compare with the stamp beside the shaders and to record in the program; answer
# with the host's, and fail if make tries to compile a shader.
cat > /usr/local/bin/glslc <<STUB
#!/bin/sh
[ "\$1" = --version ] && exec cat $ENG/shaders/glslc.version
echo "appimage-inner.sh: the shader headers are out of date" >&2
exit 1
STUB
chmod +x /usr/local/bin/glslc

# The commit stamp was written on the host, which has the git repository.
make -C "$ENG" -o linux/build_stamp.h

mkdir -p "$APPDIR/usr/bin/assets" "$APPDIR/usr/share/soundfonts" \
         "$APPDIR/usr/share/applications" "$APPDIR/usr/share/licenses/doom_ants" \
         "$APPDIR/usr/share/icons/hicolor/256x256/apps" "$APPDIR/apprun-hooks"
cp "$ENG/linux/linuxxdoom"      "$APPDIR/usr/bin/doom_ants"
cp "$STAGE"/soundfont/*         "$APPDIR/usr/share/soundfonts/"
cp "$STAGE/doom_ants.desktop"   "$APPDIR/usr/share/applications/"
cp "$STAGE/doom_ants.png"       "$APPDIR/usr/share/icons/hicolor/256x256/apps/"
cp -R "$STAGE/ultra"            "$APPDIR/usr/bin/assets/ultra"   # beside the binary: rb_asset_set_exe_dir
cp "$STAGE/LICENSE-LZ4.txt"     "$APPDIR/usr/share/licenses/doom_ants/"

# Runtime hook: use the bundled soundfont for music, and look for the WAD next
# to the .AppImage file (so dropping a WAD beside it and double-clicking works,
# regardless of the launcher's working directory). Both respect a user override.
SF_NAME="$(basename "$STAGE"/soundfont/*)"
# The here-document is unquoted: a plain $NAME is filled in now, at build time,
# and \$NAME is written out for the AppImage to read when it runs.
cat > "$APPDIR/apprun-hooks/doom_ants-env.sh" <<HOOK
if [ -z "\$DOOM_SOUNDFONT" ]; then
    export DOOM_SOUNDFONT="\$APPDIR/usr/share/soundfonts/$SF_NAME"
fi
if [ -z "\$DOOMWADDIR" ] && [ -n "\$APPIMAGE" ]; then
    export DOOMWADDIR="\$(dirname "\$APPIMAGE")"
fi
HOOK

# Bundle dependent libraries, then package (explicit runtime = no network
# fetch, which otherwise hangs appimagetool).
export NO_STRIP=1 ARCH=x86_64
# SDL2 (sdl2-compat) opens SDL3 by name when it starts, so linuxdeploy cannot see it.
/tools/linuxdeploy.AppImage --appimage-extract-and-run \
    --appdir "$APPDIR" \
    --executable "$APPDIR/usr/bin/doom_ants" \
    --library /usr/local/lib/libSDL3.so.0 \
    --desktop-file "$APPDIR/usr/share/applications/doom_ants.desktop" \
    --icon-file "$STAGE/doom_ants.png"
/tools/appimagetool.AppImage --appimage-extract-and-run \
    --no-appstream --runtime-file /tools/runtime-x86_64 \
    "$APPDIR" "$OUT"
