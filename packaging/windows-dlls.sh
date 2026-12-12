# shellcheck shell=bash
# Where the staged Windows dependencies live, and the runtime DLLs doom_ants.exe
# needs beside it, in ONE place (DOOM-0452). Sourced by mingw-deps.sh (which stages
# the prefix), windows-build.sh (which ships the DLLs in the zip) and
# windows-smoke.sh (which stages them to run the game under Wine). The Makefile's
# `windows` target names the same prefix as WIN_PREFIX, relative to linuxdoom-1.10.
# vulkan-1.dll is deliberately absent: the GPU driver provides it.
#
# Requires REPO (the repository root) to be set by the caller.
# shellcheck disable=SC2034  # consumed by the scripts that source this file
WIN_PREFIX="$REPO/mingw-deps/prefix"
# libwinpthread comes from the system's mingw-w64 toolchain, not from the prefix;
# this is where openSUSE's mingw64 cross packages install it, the machine that
# builds and runs the Windows release. CI's Ubuntu job only syntax-checks, so it
# never reads this list.
# shellcheck disable=SC2034
WIN_RUNTIME_DLLS=(
  "$WIN_PREFIX/bin/SDL2.dll"
  "$WIN_PREFIX/bin/SDL2_mixer.dll"
  "/usr/x86_64-w64-mingw32/sys-root/mingw/bin/libwinpthread-1.dll"
)
