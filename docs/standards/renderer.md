# Renderer & Shaders Standard

Genre: standard

Phase 2 evolves DOOM's renderer toward a real hardware path tracer while keeping
the original playable. This standard covers the seam that makes that possible,
how shaders are built, and the one shared resource that bites when it isn't
tracked: the path tracer's push-constant lanes. The *why* behind the core
choices is owned by ADR `docs/decisions/0001-renderer-language-and-api.md`; this
is the working rulebook.

## The three tiers

The player picks one of three ways to draw the world, from the in-game menu:

| Menu name | `rendermode_t` | What it is |
|-----------|----------------|------------|
| **Classic** | `RB_CLASSIC` | the original 1997 software renderer, on the CPU |
| **Solid** | `RB_RASTER3D` | the Vulkan backend with the original textures, upscaled; rasterised or ray-traced view |
| **Ultra** | `RB_RT3D` | the Vulkan backend with HD replacement art; rasterised or ray-traced view |

Solid and Ultra are the **same Vulkan backend** today. The tier picks the
art; the Ray Tracing setting (`rt_mode`: the menu row and the `~` key) picks
raster or traced *within* that backend, in both tiers (DOOM-0617). Don't
assume they are separate code paths.

## The seam

- The engine stays **C**. The Vulkan backend is **C++** (`r_vulkan.cpp`),
  isolated behind the plain-C `renderer_backend_t` function-pointer seam in
  `r_backend.h`. C code never sees C++ or Vulkan types directly.
- A side effect of the software renderer that the 3D backends skip
  (e.g. automap `ML_MAPPED` marking) must be **replicated** in the backend —
  Solid/Ultra bypass `R_RenderPlayerView`, so anything it did as a side effect
  won't happen for free.

## Shaders

- **GLSL, compiled ahead-of-time to SPIR-V** — never compiled at runtime.
- The Makefile runs `glslc --target-env=vulkan1.2 -O` on each shader in
  `linuxdoom-1.10/shaders/`, then `xxd -i -n <name>_spv` embeds the SPIR-V as a
  C byte array (`*.spv.h`) that `rb_shaders.cpp` `#include`s. The shipped binary is
  **self-contained** — no runtime shader files.
- `--target-env=vulkan1.2` is a **floor**, not a pin (the path tracer needs
  SPIR-V 1.5 for `VK_KHR_ray_query` + `buffer_reference`) — see the dependencies
  standard's Permanent constraints.
- Shared shader code lives in `pt_common.glsl` and `shaders/formulas/`,
  `#include`d by the shaders. The Makefile has `glslc` write each shader's
  include graph (`-MD`), so a new `#include` needs no Makefile edit.

## Push-constant lanes — a scarce shared resource

The compute path tracer packs all its per-frame scalars into a handful of
`uvec4` push-constant lanes (`misc`, `misc2` … `misc7` in `pathtrace.comp`)
rather than churning descriptors. **There is no free lane.** Two rules:

1. **Before reusing a lane, check its actual usage sites — not the struct
   comment.** The inline comments drift (e.g. `misc2`'s struct comment still
   describes only x/y, but `.z`/`.w` carry the muzzle-flash and flashlight state).
   Grep how each component is read in `pathtrace.comp` / `pt_common.glsl` before
   assuming a slot is spare.
2. **When you add a field, document it in both places** — the `PC` struct comment
   *and* the map below.

Current allocation (verify against `pathtrace.comp` before relying on it):

| Lane | x | y | z | w |
|------|---|---|---|---|
| `misc` | mode | width | height | numWall (flat-id offset) |
| `misc2` | emitter count | probe count | muzzle-flash strobe (float bits; 0 = not firing) | flashlight on/off |
| `misc3` | sample-seed base | mode 5: samples per pixel. Mode 6: new-view columns (left low 16 bits, right high 16 bits) | mode 5: estimator (0 = power-NEE, 1 = brute-force). Mode 6: samples per pixel in those columns | SVGF frame parity (`RecordRtTrace`, indexes the G-buffer ping-pong in `pathtrace.comp`) |
| `misc4` | sprite material base (numWall+numFlat) | omniStart | REJECT matrix dimension, `g.rejectSectors` (DOOM-0119 cull, 0 = off) | sky wall-tex bindless id (0xFFFFFFFF = procedural sky) |
| `misc5` | world-grime overlay bindless id | de-tile quality (0 off / 1 2-tap / 2 4-tap) | dirt-colour texture bindless id | filth master toggle |
| `misc6` | ripple/wisp time (float bits, seconds) — **shared**: DOOM-0183 liquid ripples *and* DOOM-0011 fog-wisp drift, so it must stay written unconditionally | bit 0 wet toggle (`rb_wet`); bit 1 room light off (`RoomLightOff`, DOOM-0642); bit 2 surface glow off (`GlowOff`) | fog strength `rb_fog` 0..3 (DOOM-0011) | hell-haze density (float bits; DOOM-0011, reserved 0 until L4) |
| `misc7` | surface detail (DOOM-0273; 1 on, 0 off or no maps made) | specular on/off (DOOM-0103, `SpecularLane`) | surface-map base in `materialTex[]` (`RB_MaterialCount()`) | HD mip bias, float bits: log2(display / render height) (DOOM-0598) |

In mode 6, `misc3.y = 0` gives every pixel the base `NEE_SAMPLES` count.

Beside the `uvec4` lanes sit two bare `uint` scalars, `fogFloorZ` and `wispAngle` — both
bit-cast floats, both per-level rather than per-frame. They are not a sixth lane: they are
the two pad words `misc6`'s 16-byte alignment forced anyway, spent instead of wasted, which
is why `misc7` starts at byte 240.

| Scalar | Contents |
|--------|----------|
| `fogFloorZ` | outdoor fog-layer altitude, world units (DOOM-0011; `rb_mesh_t::fogFloorZ`) |
| `wispAngle` | fog-wisp drift heading, radians, seeded per map (DOOM-0300; `rb_mesh_t::wispAngle`) |

`misc5`/`misc6` are the DOOM-0179/0181/0183/0011 lanes; the earlier lanes are
DOOM-0009/0100 foundations; `misc7` is DOOM-0273's. **`misc6` is full and so are both pad
words** — DOOM-0300 spent the second one. `misc7` brought the range to 256 B, all
that `DeviceHasRT` asks a device for (Vulkan promises 128), so no lane can be appended and
no slot is free.

## RT correctness gate

Any change to the ray-tracing path is verified with the headless `-rtverify`
self-test (the **INV-6** check, DOOM-0009 build step 4d) on the reference GPU
(AMD RX 6600) before it ships. A shipped RT change means `-rtverify` passed.

## The north star

Everything above serves one goal: a Quake-RTX-class overhaul that **still reads
as DOOM**. Effects get tuned with the user against that feel — brighter and
truer light, not a different game.
