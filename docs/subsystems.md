# DOOM_Ants — subsystem map

What each part of `linuxdoom-1.10/` does. `.indie-review/partition.json` lists the files of each
part, one review lane per part; add a new source file there when you make one.

The Ants tools read this file, so keep the shape: one bullet per part, its name and the dash
on the first line, wrapped lines indented by two spaces.

## Module map (linuxdoom-1.10/)

- `vulkan-renderer` — The 3D renderer for Solid and Ultra: device, pipelines, light lists,
  bakes, the rasterised and ray-traced frames, and which tier runs. Specs: DOOM-0008, DOOM-0009,
  DOOM-0170.
- `level-mesh` — Turns a level into triangles for the 3D renderer: walls, floors, movers,
  sprites, models and real wall depth.
- `surface-shaders` — Shaders that light a surface. What both views share is in
  `shaders/formulas/`.
- `image-shaders` — Shaders that clean, enlarge and show the finished image, and draw flat
  things over it.
- `hd-assets` — Loads HD textures, their material rows and models, and makes surface detail from
  the original art.
- `software-renderer` — The 1997 software renderer, which is Classic, and the texture tables
  every tier reads.
- `play-simulation` — Monsters, movers, weapons and collision. Demos and net games depend on it
  staying exact.
- `savegames` — Writes and reads savegames. What a file may hold is checked before it is
  trusted.
- `start-and-network` — Start-up, the game loop, demos, level changes and multiplayer.
- `platform-layer` — The SDL2 layer: window, input events, sound and music.
- `controls-and-menus` — Key and controller bindings, the weapon wheel, the menus, the config
  file, and text drawn at full resolution.
- `screens-and-hud` — What is drawn over or between play: messages, status bar, automap, score
  screens.
- `wad-and-memory` — Reads WAD files, which are untrusted input, and the zone memory allocator.
- `developer-tools` — Captures, scripted play and speed records.
- `build-and-release` — The build, the release scripts, the CI workflow and the scripts that
  make art and test data.
- `tests` — The test programs `make test` builds and runs.
