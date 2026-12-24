#!/usr/bin/env bash
#
# appimage-libs.sh — build the AppImage's own SDL and Vulkan loader, inside the Ubuntu
# container (DOOM-0823). That release's packages are years old: its SDL lacks today's
# controllers and Wayland fixes, and its Vulkan headers lack names the engine uses.
#
# Installs into /usr/local, where the compiler, pkg-config and linuxdeploy find them.
# build-appimage.sh names the versions and downloads the sources into <dir>.
#
# Usage:  appimage-libs.sh <dir with the .tar.gz sources>
#
set -euo pipefail

SRC="$1"
B="$(mktemp -d)"

export DEBIAN_FRONTEND=noninteractive
apt-get update -qq
# SDL loads its window, sound and controller back-ends from the player's system, but
# only those whose headers it finds here: a package dropped from this list drops a
# back-end without a word. The loop after SDL3 checks for the ones that matter.
apt-get install -y -qq --no-install-recommends \
    build-essential cmake ninja-build pkg-config ca-certificates \
    libasound2-dev libpulse-dev libpipewire-0.3-dev \
    libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxfixes-dev libxi-dev libxss-dev libxtst-dev \
    libwayland-dev libxkbcommon-dev libdecor-0-dev libegl-dev libgles-dev libgl-dev \
    libdrm-dev libgbm-dev libdbus-1-dev libibus-1.0-dev libudev-dev libusb-1.0-0-dev

for a in "$SRC"/*.tar.gz; do
    name="$(basename "$a" .tar.gz)"
    mkdir "$B/$name"
    tar -xzf "$a" -C "$B/$name"
done

# build <archive name> [cmake option...]
build() {
    local name="$1" src
    shift
    src=("$B/$name"/*/)
    echo "==> $name"
    cmake -S "${src[0]}" -B "$B/$name/out" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX=/usr/local -DCMAKE_INSTALL_LIBDIR=lib "$@"
    cmake --build "$B/$name/out" -j "${JOBS:-4}"
    cmake --install "$B/$name/out" >/dev/null
    ldconfig
}

build Vulkan-Headers -DVULKAN_HEADERS_ENABLE_TESTS=OFF -DVULKAN_HEADERS_ENABLE_MODULE=OFF
build Vulkan-Loader -DVULKAN_HEADERS_INSTALL_DIR=/usr/local -DBUILD_TESTS=OFF
build SDL3 -DSDL_STATIC=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF
for want in SDL_VIDEO_DRIVER_X11 SDL_VIDEO_DRIVER_WAYLAND SDL_AUDIO_DRIVER_PIPEWIRE \
            SDL_AUDIO_DRIVER_PULSEAUDIO SDL_AUDIO_DRIVER_ALSA SDL_JOYSTICK_HIDAPI \
            HAVE_LIBUDEV_H HAVE_LIBDECOR_H HAVE_DBUS_DBUS_H; do
    grep -rqsE "^#define $want 1" "$B/SDL3/out" --include=SDL_build_config.h ||
        { echo "appimage-libs.sh: SDL was built without $want" >&2; exit 1; }
done
build sdl2-compat -DSDL2COMPAT_TESTS=OFF -DSDL2COMPAT_STATIC=OFF
# sdl2-compat calls its pkg-config file sdl2-compat; the builds below ask for sdl2, and
# must not find an old SDL from one of Ubuntu's packages.
ln -s sdl2-compat.pc /usr/local/lib/pkgconfig/sdl2.pc
[ "$(pkg-config --variable=prefix sdl2)" = /usr/local ] ||
    { echo "appimage-libs.sh: pkg-config finds another SDL2" >&2; exit 1; }
# FluidSynth only fills SDL_mixer's buffers, so it gets no sound or MIDI driver. Ubuntu's
# own package links libjack, which linuxdeploy never bundles and a player may not have.
gcem=("$B"/gcem/*/include)
build FluidSynth -DGCEM_INCLUDE_DIR="${gcem[0]}" -Denable-alsa=OFF -Denable-aufile=OFF \
    -Denable-dbus=OFF -Denable-jack=OFF -Denable-ladspa=OFF -Denable-libsndfile=OFF \
    -Denable-network=OFF -Denable-openmp=OFF -Denable-oss=OFF -Denable-pipewire=OFF \
    -Denable-pulseaudio=OFF -Denable-readline=OFF -Denable-sdl3=OFF -Denable-systemd=OFF
# The game's music is MIDI, through FluidSynth, linked so that linuxdeploy finds it.
build SDL2_mixer -DSDL2MIXER_VENDORED=OFF -DSDL2MIXER_DEPS_SHARED=OFF -DSDL2MIXER_SAMPLES=OFF \
    -DSDL2MIXER_MIDI=ON -DSDL2MIXER_MIDI_FLUIDSYNTH=ON -DSDL2MIXER_MIDI_TIMIDITY=OFF \
    -DSDL2MIXER_OPUS=OFF -DSDL2MIXER_MOD=OFF -DSDL2MIXER_GME=OFF -DSDL2MIXER_WAVPACK=OFF

rm -rf "$B"
