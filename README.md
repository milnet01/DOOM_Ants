# DOOM_Ants

A modern, ray-traced reimagining of id Software's **DOOM**, built on the
original GPL source code.

> Still plays like DOOM — just with the lights turned on.

DOOM_Ants is the 1993 shooter DOOM, running on today's Linux and Windows PCs.
You can play it looking like the original, or in true 3D with modern lighting.
It is free, and it is for anyone who loves DOOM and wants to see it in a new
light.

## Get it and play

Latest release: **0.8.0**.
Download it from the [Releases](https://github.com/milnet01/DOOM_Ants/releases)
page. You also need a DOOM `.wad` file, which holds the game's levels, art and
sound. [Freedoom](https://freedoom.github.io/) (`freedoom1.wad` or
`freedoom2.wad`) is free and works, as do the shareware `doom1.wad` and retail
`doom.wad` / `doom2.wad`. Keep the file's name, because the game looks for it.
DOOM Ants includes none of them.

- **Windows:** unzip the download, put your `.wad` in the same folder as
  `doom_ants.exe`, and run `doom_ants.exe`. Keep the other files beside it. It
  needs `vulkan-1.dll`, which comes with your graphics driver.
- **Linux:** put your `.wad` in the same folder as the `.AppImage` file, mark
  that file as executable (`chmod +x`), and run it. It needs a system with
  glibc 2.35 or newer, which is Ubuntu 22.04 or anything of its age or later
  (`ldd --version` shows yours). On an older one,
  [build it yourself](#building-from-source).

The game starts full screen; add `-windowed` for a window. A mouse and keyboard
or a game controller both work. If it finds both DOOM and DOOM 2, it asks which
to play.

To choose which key or controller button does what, open **Options**, then
**Controls**. Pick a row, then press the key or button you want. Each action
keeps its newest two keys and its newest two buttons, and the menu draws the
buttons as they look on your controller.

With a controller, hold the left shoulder button to bring up the weapon wheel.
Point the right stick at a weapon and let go of the button to switch to it. To
keep your weapon, let go without pointing, or press the right face button
(circle on PlayStation, B on Xbox). The game does not pause, and the left stick
still moves you.

## Choose how it looks

The game starts in Classic. To change that, open **Options**, then **Video**,
then **Renderer**. There are three choices, and **what separates Solid from
Ultra is the artwork**:

- **Classic** — the original look, drawn by the processor as in the 1997 code,
  but at twice the resolution. No added lighting effects. Widescreen is
  optional.
- **Solid** — true 3D with DOOM's **own** textures, plus bumps and depth worked
  out from them. Pick this if you want the game to still *look like DOOM*.
- **Ultra** — true 3D with HD artwork on some walls, floors and ceilings, plus
  grime. Surfaces without HD artwork yet keep DOOM's own.

Solid and Ultra each have two ways of drawing the world. Press `~`, or use
**Ray Tracing** in the Video menu, to switch between them:

- **Rasterised** — the fast view. It has coloured light from lamps, soft shading
  in corners and a flashlight that casts shadows. Solid starts here, and it is
  currently the smoothest way to play.
- **Ray-traced** — follows light around the room, for truer shadows and bounced
  light. It also adds drifting fog. Ultra starts here.

Press `F` to switch the flashlight on in Solid or Ultra. The Controls menu can
move this and the `~` switch to other keys.

Solid needs a graphics card with a working driver for Vulkan, the graphics
system the 3D views use. Ultra, and ray tracing in Solid, need a card with
hardware ray tracing; the game is developed and tested on an AMD RX 6600. The
Renderer row offers only what your card can run.

## About the project

In 1997 id Software released the source code to DOOM. It's a brilliant
piece of 1990s engineering: it fakes 3D with a clever 2D trick and draws
every pixel on the CPU. **DOOM_Ants** takes that code and modernises it in
two stages:

1. **Make it run today.** Get the 1997 engine compiling and playing on
   modern 64-bit Linux (and Windows), replacing the ancient X11 graphics /
   OSS sound code with SDL2. ✅ *Done — the engine builds and plays.*
2. **The spin.** Evolve the renderer toward *true* 3D with hardware ray
   tracing (and path tracing where it's feasible), dynamic and volumetric
   lighting, HD materials, and a solid frame-rate floor (60 FPS rasterised,
   a steady 30 ray traced) — without losing the
   feel of the original. 🚧 *In progress.*

See [`ROADMAP.md`](ROADMAP.md) for the plan and [`CHANGELOG.md`](CHANGELOG.md)
for what's shipped.

## Building from source

This section is for people who want to compile the game. The newest source holds
work that is not released yet; the Unreleased section of
[`CHANGELOG.md`](CHANGELOG.md) lists it. The sections above describe the release.

**Dependencies (Linux):** a C++23 compiler, `make`, the dev
packages for **SDL2**, **SDL2_mixer** and the **Vulkan** loader + headers,
plus **`glslc`** and **`xxd`** — the build compiles the shaders and embeds
them, so it needs both. [`packaging/ci-deps.txt`](packaging/ci-deps.txt) is the
authoritative list and names the Debian/Ubuntu package for each. The project's
own checks build on Ubuntu 24.04, so its GCC 13 is new enough.

The [`mold`](https://github.com/rui314/mold) linker is optional — the build
uses it automatically when it's installed and falls back to the default
linker when it isn't.

```sh
git clone https://github.com/milnet01/DOOM_Ants.git
cd DOOM_Ants/linuxdoom-1.10
make                     # builds linux/linuxxdoom
make test                # builds and runs the unit tests (plain `make` does not)
./linux/linuxxdoom -iwad /path/to/doom.wad
```

Handy flags: `-iwad <file>` picks the game data. Without it, the game
reopens the last one you played, or else looks in the folder that `$DOOMWADDIR`
names, or in the current folder. `-warp` jumps
straight into a level — one number for DOOM 2 (`-warp 7`), two for DOOM 1
(`-warp 1 7` for episode 1, map 7).

**For music** on Linux, you'll also want a General MIDI soundfont (a file of
instrument sounds) installed — the game looks for
`/usr/share/sounds/sf2/FluidR3_GM.sf2` by default, and `$DOOM_SOUNDFONT`
overrides that path. Without one, expect sound effects but possibly no music.
The AppImage carries its own soundfont. On Windows, music plays through
Windows' built-in MIDI synth, so no soundfont is needed or used.

Windows builds are made on Linux with the mingw-w64 cross-compiler:
`packaging/mingw-deps.sh` fetches what it needs, then `make windows` builds it.

## Disclaimer

We do not condone piracy. DOOM Ants includes no DOOM game data. Use
Freedoom, or the doom.wad or doom2.wad from a copy you own. DOOM is a
trademark of id Software LLC, a ZeniMax Media company. DOOM Ants is not
affiliated with or endorsed by id Software, ZeniMax or Bethesda.

The game shows the same notice under **About** on its main menu.

## Licence

GPL v2, inherited from the original DOOM source. See [`LICENSE.TXT`](LICENSE.TXT).
Original code © id Software; see [`README.TXT`](README.TXT) for the 1997
release notes.
