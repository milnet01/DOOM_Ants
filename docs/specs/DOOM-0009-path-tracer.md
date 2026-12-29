# DOOM-0009 — Hardware path tracer (Stage 2)

**Status:** accepted (2026-06-25). Part built: §7 says which build steps have shipped.
**§2 settings model revised 2026-06-27** (three tiers + a per-tier ray-tracing
toggle, art bound to the tier); revision re-run through `/cold-eyes` to clean (3
cold passes, see the loop log below). Design contract for the
Stage-2 renderer.
**Depends on:** DOOM-0008 (Stage 1 raster 3D: meshes, materials, sprites, UI
composite) shipped; DOOM-0026 renderer-backend seam; ADR
`docs/decisions/0001-renderer-language-and-api.md`.
**Feeds:** DOOM-0010/0011/0012 (Stage 3: dynamic lights, volumetrics, the 60 FPS
performance pass), DOOM-0042 (HD art theme), DOOM-0043/0044 (scene lights,
flashlight).
**Evidence base:** `docs/research/DOOM-0009-performance.md` (cited cost survey +
DOOM-native optimisations) and `docs/research/3d-renderer-approaches.md`. Binding
decisions live here; the research docs are the "why".

---

## Contents

- [1. Goal](#1-goal)
- [2. Settings model — three tiers, ray tracing a toggle inside the two 3D tiers](#2-settings-model--three-tiers-ray-tracing-a-toggle-inside-the-two-3d-tiers)
- [3. Architecture](#3-architecture)
- [4. Lighting model](#4-lighting-model)
  - [4.1 Static GI bake + dynamic delta](#41-static-gi-bake--dynamic-delta)
  - [4.2 Emission model (from DOOM-0008 spec)](#42-emission-model-from-doom-0008-spec)
  - [4.3 DOOM-native optimisations (from the research doc)](#43-doom-native-optimisations-from-the-research-doc)
  - [4.4 Integrator](#44-integrator)
- [5. Shading curves (Vestige Formula Workbench)](#5-shading-curves-vestige-formula-workbench)
- [6. Invariants](#6-invariants)
- [7. Build order (cheapest-first; each step independently verifiable)](#7-build-order-cheapest-first-each-step-independently-verifiable)
- [8. Performance budget (planning; measure on the RX 6600)](#8-performance-budget-planning-measure-on-the-rx-6600)
- [9. Open questions (each names the build step that must close it)](#9-open-questions-each-names-the-build-step-that-must-close-it)
- [Cold-eyes loop log](#cold-eyes-loop-log)

## 1. Goal

Light DOOM's existing 3D scene (the Stage-1 mesh) with a real hardware
**Monte-Carlo path tracer** — global illumination, ray-traced shadows, derived
emissive surfaces — so the world looks physically lit while still **feeling like
DOOM**. Stage 2 ships when a path-traced frame converges to a reference image
(white-furnace verified) and muzzle-flash dynamic shadows are visible, at an
**interactive ≥ 30 FPS at 1080p** on the reference GPU (AMD RX 6600 / RDNA2 /
RADV). The hard **60 FPS floor is deferred to DOOM-0012** — Stage 2's bar is
*correct and interactive*, not *fast*.

Non-goals for Stage 2 (deferred to Stage 3): moving/coloured/flickering dynamic
lights beyond the muzzle flash (DOOM-0010), volumetrics (DOOM-0011), and the full
performance pass to a hard 60 FPS floor (DOOM-0012). Stage 2 must be *correct and
playable*; Stage 3 makes it *fast and rich*.

## 2. Settings model — three tiers, ray tracing a toggle inside the two 3D tiers

Per the **2026-06-27 direction decision** (superseding the 2026-06-25 model, in
which ray tracing was orthogonal to a free-floating Classic/HD *art* toggle), the
player picks a **render tier**, and the art set is **bound to the tier**:

- **Classic** — the 1997 software renderer: fully original art and lighting, no ray
  tracing, no flashlight. Untouched by Stage 2.
- **Solid** — 3D (Vulkan) with the **original 1993 art** and original-style
  lighting. Ray Tracing On/Off. Player flashlight available (DOOM-0044).
- **Ultra** — 3D (Vulkan) with the **HD PBR art set** (DOOM-0042) plus modern
  lighting — scene lights so rooms are never unintentionally black (DOOM-0043),
  volumetrics/god rays (DOOM-0011), dynamic lights (DOOM-0010) — and the same
  player flashlight (DOOM-0044). Ray Tracing On/Off.

**Ray tracing is a toggle inside each 3D tier, not a tier.** Each 3D tier
renders with RT *off* (raster lighting) or RT *on* (path-traced GI + ray-traced
shadows), so with Classic there are **five looks in all**. This spec is the
**RT-on back-end** both tiers share: Solid-RT-on and Ultra-RT-on differ only in the
art set and the modern-lighting layer the tier loads, never in the integrator.
DOOM-0170 is the shared RT-off back-end.

**Scope.** This spec delivers only the shared RT-on back-end (build order §7). The
features that define the Ultra tier ship under their own items, each owning its
own RT-off/on behaviour: HD PBR art (DOOM-0042), scene lights + ambient floor
(DOOM-0043), the player flashlight (DOOM-0044, shared with Solid), and dynamic and
volumetric lighting (DOOM-0010/0011, Stage 3 per §1 Non-goals).

**Dark rooms, per tier.** In Stage 2 the only observable difference between
Solid-RT-on and Ultra-RT-on is the art set. With RT **on**, **Solid** leaves unlit
rooms dark (the flashlight, DOOM-0044, is the answer) and **Ultra** gets scene
lights + a gentle ambient floor (DOOM-0043); broader dynamic-atmosphere lighting
(DOOM-0010: flickering lamps, coloured lights) stays an Ultra feature. The
**muzzle flash** is the exception: it lights the room in both 3D tiers, RT on or
off, as Classic does via `extralight`; with RT on this spec adds its ray-traced
shadows (§4.1). With RT **off**, DOOM-0170 is canonical (user request 2026-07-09):
it extends dynamic point lights and baked-probe bounce to both 3D tiers (DOOM-0170
§4.1/§4.2), and owns the call on softening pitch-black Solid rooms (its §9 Q1).

**Menu and persistence.** The Video menu has one row per axis, each stored under
its own `m_misc.c` default:

- **Renderer:** Classic / Solid / Ultra — the tier, `rendermode` (config key
  `renderer`). The enum names the tier: `RB_RASTER3D` is Solid and `RB_RT3D`
  is Ultra. The menu steps through `cycleOrder[]` (Classic, Solid, Ultra), which
  deliberately differs from the enum's declaration order.
- **Ray Tracing:** Off / Effects / Full — `rt_mode` (DOOM-0617), in both 3D
  tiers; the `~` key flips between Off and the last traced mode. Greyed out on a
  GPU lacking `VK_KHR_acceleration_structure` + `VK_KHR_ray_query` (INV-11).
- **Upscaler:** the image-reconstruction method for the traced render (§4.4),
  config key `upscaler`. Shipped: Off / TAAU. FSR 2 / FSR 3.1 are future
  entries; §9 tracks them.

## 3. Architecture

Inline **`VK_KHR_ray_query` in a compute megakernel** (per ADR 0001 and the RADV
survey: ray-query is mature on RADV and matches the megakernel plan; the RT
pipeline path is a later option, not Stage 2). One dispatch over screen pixels.

- **Acceleration structure:** the level is many **BLASes**, not compacted (DOOM-0808).
  Every triangle on no plane known to move is in one built with `PREFER_FAST_TRACE` alone,
  which traces faster for never having to update. Each moving sector's triangles are in
  one of their own, built `PREFER_FAST_TRACE | ALLOW_UPDATE` and refit in place. If a
  sector outside that set does move, the level is rebuilt as one updatable BLAS. A **TLAS
  rebuilt every traced frame** over these, the sky and one sprite instance; the sprites are a
  throwaway triangle-soup BLAS rebuilt each traced frame (`RecordSpriteBlasAndTlas`, DOOM-0100;
  amended 2026-12-12: first designed as per-sprite instance transforms). **Moving sectors (doors/lifts)** animate via DOOM-0049's
  per-vertex plane-height patching (`RB_UpdateMeshHeights`) — and because that
  *moves vertices*, the affected sector's BLAS must be **refit** each active
  frame: a rigid TLAS instance transform cannot express a non-rigid wall-height
  change. Only moving sectors refit; static geometry never does. **The cited
  research docs diverge here:** `DOOM-0009-performance.md` §2 says "a new
  instance transform — **no BLAS refit**" — true only for *rigid* motion (billboards, monsters)
  — while `3d-renderer-approaches.md` says "per-sector BLAS refit per frame"; the
  latter wins for DOOM doors, whose wall-height change is non-rigid. This
  deliberately **overrides perf §2's [HIGH]-confidence "no BLAS refit"** — that finding
  rests on the premise "Nothing in classic DOOM deforms", which DOOM-0049's
  per-vertex patching disproves (door walls do deform). (DOOM-0008 §Approach and
  §Geometry both state this — moving sectors → per-sector BLAS refit; this spec's §3 is what they defer to.) The
  *only* part left open (§9) is the **granularity**, not whether to refit.
- **Materials → bindless** *(shipped — build step 1, 2026-06-25)*. The Stage-1
  single R8 atlas (which packed walls, flats *and* sprites — `rb_atlas_t::numsprite`)
  has been migrated to a bindless array-of-textures (`VK_EXT_descriptor_indexing`,
  core Vulkan 1.2): one image per texture/flat/sprite with native REPEAT wrap,
  indexed by material id from the hit shader. The R8-index + PLAYPAL-LUT decode (LUT
  supplied by `r_mesh.c` `RB_PlayPal`, applied in the mesh/overlay shaders), vertex
  plumbing, and staging upload carried over; "1 atlas + manual UV-wrap" became "N
  images + native wrap".
  This is the seam DOOM-0042's HD PBR set plugs into (INV-9).
- **Memory:** VMA (Vulkan Memory Allocator; the many image/buffer allocations of the
  RT work). RADV AS structures are fat (~137 B/tri vs ~45 on NVIDIA — estimate, confirm
  with RRA, the Radeon Raytracing Analyzer) —
  trivial for one DOOM map, but budget VRAM for large external WADs. Compaction
  is out for the world BLAS (see above); on E1M2 it saved about 90 KiB.
- **Colour:** light in **linear** space (sRGB→linear after the PLAYPAL lookup,
  treat palette colour as albedo); do **not** bake COLORMAP light-diminishing into
  albedo (it double-darkens once GI runs). Tonemap with Khronos **PBR Neutral**
  (preserves DOOM's saturated palette). *PBR Neutral supersedes DOOM-0008's earlier
  ACES default — a reconciliation `docs/specs/DOOM-0008-3d-renderer.md`
  §"The path tracer" already records
  (`aces_tonemap`, a DOOM-0008 Workbench-formula name not yet in engine code,
  predated the PBR-Neutral choice and is retired as the default operator, returning
  only as an optional "filmic" toggle, never the Stage-2 default).* A
  "vanilla-tint" post pass that quantises
  the HDR result back through COLORMAP/PLAYPAL is an optional toggle, not the model.

## 4. Lighting model

DOOM's derived emission is ~95% **static** (sector-lightlevel glow, bright/lamp/
computer emissive textures, sky sun). Only the muzzle flash is dynamic in Stage 2.
So split static from dynamic (the central performance lever):

### 4.1 Static GI bake + dynamic delta
- **Bake** a converged static-GI solution once per level load (the same ray-query
  integrator, run **synchronously at level load** — `RunGiBake` blocks, waiting
  idle between each of its 3 bounces) into a **sector-keyed irradiance
  cache** (§4.3). The steady-state (player not firing) frame is then a cache
  lookup + primary visibility — near-zero ray cost.
- **Dynamic delta:** when a muzzle flash is active, path-trace its **ray-traced
  shadows** for the few active frames only (dynamic-light gating), composited over
  the baked static. Idle frames stay cheap; firing frames pay for the delta.
  Note `player->extralight` is only the *gating signal* (a positionless `int`
  screen-brighten); the flash's **world position** is the view eye
  (`camPos` = `viewx`/`viewy`/`viewz`) offset **forward** along the view direction
  and **dropped** below it to the gun barrel (`muzzle = camPos + camDir·MUZZLE_FORWARD
  − (0,0,MUZZLE_DROP)`, `pathtrace.comp` `muzzleFlashDelta`), while `player->extralight`
  (set to 1/2 by the weapon fire states in `p_pspr.c`) stays the positionless on/off +
  brightness gate. So the delta has a real world origin — one that swings with the view
  — to cast shadows from, even though `extralight` itself carries no position.

### 4.2 Emission model (from DOOM-0008 spec)
- Sector `lightlevel` seeds a surface emissive term (brighter sectors emit more).
- Known light/lamp/computer textures + bright sector specials become stronger
  emitters, sampled by next-event estimation (NEE). Per-texture emissive strength
  = mean linear luminance of the texture's palette colours above a threshold,
  precomputed once at atlas/material build (no per-frame cost).
- **Sky** is a bounded sky-light + miss-shader environment (NOT emissive geometry,
  which drowns the denoiser). A ray that hits a sky-flat surface is a miss into the
  sky environment. **HDRI option:** the sky environment may be sampled from an
  Outdoor HDRI (the user's asset library) for realistic outdoor sky light + a
  directional sun extracted from the HDRI's brightest region; falls back to a
  procedural sky tint + sun when no HDRI is selected. (Spec-originated, not from
  the cited survey — both research docs treat sky as bounded sky-light only.
  Art-set-agnostic: helps both Classic and HD art.)

### 4.3 DOOM-native optimisations (from the research doc)
- **REJECT-driven light selection:** use DOOM's `REJECT` sector-visibility lump to
  cull, per shading point, the emissive sectors that provably cannot be seen — a
  conservatively-culled, tiny NEE candidate set instead of a CDF over all lights.
  REJECT is sector-to-sector visibility, *not* point-exact occlusion, so a
  surviving candidate still casts a shadow ray to confirm the actual light path.
  (In the shipped code this cull gates the **omnidirectional sprite-light** NEE loop —
  `pt_common.glsl`; the GI bake passes it off.)
- **Sector-keyed irradiance cache:** key the cache by `(subsector, height band)`
  rather than a uniform world hash grid. DOOM sectors are exactly the regions of
  piecewise-constant lighting bounded by walls, so a few probes per subsector
  capture the low-frequency irradiance with far fewer probes and **no thin-wall
  leak** (the failure mode of DDGI — dynamic diffuse global illumination). This *is* what the §4.1 bake fills. The *keying* by
  `(subsector, height band)` is settled; the *storage granularity* (per-vertex
  irradiance vs per-subsector probe volume) is the §9 open item.
- **Palette quantisation as a free denoiser:** when the vanilla-tint post pass is
  on, residual sub-quantum noise collapses to the same palette index, so the
  denoiser can target a looser convergence threshold.

### 4.4 Integrator
The pipeline, in order:

- 1 path/pixel (≈ primary hit + live direct/NEE shadow rays + a *cached* indirect
  lookup — the indirect bounce is baked, §4.1/§4.3, not traced live per pixel) +
  temporal accumulation + motion-vector reprojection
- NEE (next-event estimation) — **no MIS**: the shipped integrator is pure-Lambert,
  so there is no BSDF-light sampling to weight (MIS returns only if the GGX/VNDF
  specular path below lands)
- Lambertian diffuse + cosine sampling (GGX/VNDF specular gated to measured need —
  matte DOOM art rarely needs it)
- Firefly clamp + NaN guards (Russian-roulette termination is moot while the live
  path stays single-bounce)
- **Half-resolution lighting trace.** The live, noisy direct/NEE shadow-ray
  lighting is cast for one pixel per 2×2 block: the fixed even/even sample,
  *straight* half-res, not checkerboard. It is the biggest ms lever, and near-free
  on matte art.
  - It applies to the live *direct* trace only; the indirect bounce is already
    baked into the GI cache (§4.3).
  - The G-buffer and albedo stay full-res, for sharp edges and demodulation.
  - The denoiser reconstructs it with a joint-bilateral upsample at the temporal
    stage, guided by the full-res G-buffer, which then feeds the à-trous spatial
    pass. That pass IS the A-SVGF spatial filter, not a separate stage.
  - The specular lobe is the exception: since DOOM-0597 every pixel traces NEE for
    its own highlight, and only the matte sum is half-res (DOOM-0103 §4.2).
- **A-SVGF** (adaptive spatiotemporal variance-guided filtering) denoise
  (purpose-built for the muzzle-flash sudden-light case; clean-room from the paper,
  Q2RTX as readable GPL reference). *On disk this ships as three passes that keep
  the shorter `svgf_*` file names — `svgf_temporal` + `svgf_atrous` +
  `svgf_composite`; the adaptive **A** is the step-6 anti-ghosting history-clamp
  inside `svgf_temporal`, not a separate stage.*
- **Upscale last** — decoupled, denoise-before-upscale, jitter-consistent (the
  upscaler is fed the same per-frame sub-pixel jitter the path tracer used).

No ReSTIR in Stage 2 (few lights; its reservoirs are RDNA2's worst register case).

**Upscaler — player-selectable method (2026-06-28 decision).** The final upscale is a
settings axis, not a fixed choice: **custom TAAU** (temporal anti-aliasing upsampling) ·
**FSR 2** · **FSR 3.1** (AMD FidelityFX Super Resolution). All three consume the *same*
engine inputs (motion vectors + depth + jitter + exposure), so the upscale plumbing is
built once (for TAAU) and each FSR backend is then wired behind that same resource
contract. Offering both FSR generations is a *player look/cost preference*, not a fixed
quality ladder (FSR 2 tends sharper/more-aliased, FSR 3.1 more temporally stable); their
relative GPU cost on the RX 6600 is **measured in the step-7 perf pass** (§8), not assumed
here — note the well-known FSR 3 cost is *frame generation* (deferred below), not the
upscaler, so "FSR 2 is lighter" is not assumed without measurement. **FSR 3.1** is the
current FidelityFX Super Resolution upscaler (the exact FidelityFX SDK version is pinned
at integration, per the latest-dependency rule) and the recommended default on the
RX 6600 (RDNA2, the §8 target); **FSR 4** is RDNA4-exclusive (ML, hardware-gated — per
AMD's stated FSR 4 requirements) and therefore not an option on this GPU, so FSR 3.1 is
the ceiling here. The selected method persists as its own `m_misc.c` default alongside
the tier + RT axes (§2). **Frame generation is explicitly out of scope for DOOM-0009:**
FSR 3's frame-gen hooks the present/swapchain, needs HUD/UI composition handling, and is
coupled to frame pacing — none of which has a clean seam while the engine is present-
locked to the 35 Hz tic. It ships as its own roadmap item (**DOOM-0088**) gated behind
the render-rate decouple (DOOM-0048, now shipped — so the gate is cleared and DOOM-0088
is unblocked), not here. The upscaler integrates the FidelityFX SDK (MIT-licensed,
GPL-v2-compatible — confirm against the SDK LICENSE at integration).

## 5. Shading curves (Vestige Formula Workbench)

**INV-7 (generated curves stay generated):** a curve exported from the Formula
Workbench lives in `linuxdoom-1.10/shaders/formulas/formulas.glsl` (safe-math
NaN-guarded), is compiled by `glslc`, committed, and never edited by hand;
coefficient drift is regression-locked by the Workbench harness. Other shader code
and tuning constants are hand-written, and this rule does not cover them. Curves to
author there:
GGX/VNDF sample+PDF, cosine-hemisphere PDF, MIS power-heuristic weight, Russian-
roulette survival probability, A-SVGF temporal-blend α + edge-stopping weights,
sRGB↔linear, exposure/tonemap (PBR Neutral). The safe-math guards matter here
specifically: one NaN becomes a firefly the denoiser then smears. Workbench at
`/mnt/Games/Scripts/Linux/3D_Engine/`; requests tracked in that project's
`DOOM_Ants_Feedback.md` as `3D_E-0006…0010`.

## 6. Invariants

**INV-6/7/8 continue DOOM-0008's INV-6/7/8** (same numbers, same intent) — this
spec fills the threshold DOOM-0008 INV-6 deferred, and **tightens INV-8's test**
to *every tier path* **and** a validation-layer-equipped box (DOOM-0008's INV-8
read "level-load + play + exit on the dev machine"). **INV-9/10/11 are new to
Stage 2.** (INV numbers are per-spec: DOOM-0026's INV-1..5 are a separate series
with different meanings — don't conflate across specs.)

- **INV-6 (unbiased):** the light picking (NEE) is unbiased up to Russian-roulette/clamp:
  converged, it matches a brute-force reference that sums every light, within
  **0.5% rel-MSE**. The bar is this spec's choice, not a research figure. This is the
  threshold DOOM-0008 INV-6 defers here.
  *Test:* `-rtverify`, at the invocations in the table below, prints
  `[rtverify] VERDICT: PASS` and exits 0. `tests/rt_verdict_test.cpp` checks the rule
  for the first two lines here (`rt_verdict.h`). A pass needs all of these:
  - the light picking is within the bar of the reference;
  - at least 1/20 of the view's pixels get direct light;
  - doubling the reference's samples moves it by less than the bar, and the picking is
    judged against the doubled one;
  - the white furnace's worst pixel is within 1e-3 of 1.0;
  - no sample is non-finite.

  | `gamemode` | NEE spp | reference spp, doubled | measured 2026-12-29 | invocation |
  |---|---|---|---|---|
  | any but `commercial` | 16384 | 8192 | 0.0088% | `-iwad doom.wad -warp 1 1 -noinput -rtverify` |
  | `commercial` | 262144 | 131072 | 0.2571% | `-iwad doom2.wad -warp 1 -noinput -rtverify` |

  The sample count depends on the `gamemode`; the bar does not. More samples can only
  tighten the check, where a looser bar could hide a real fault.

  **The score belongs to a map and a camera.** `RB_RtVerify` takes its view from the first
  ready present, so another `-warp` gives another number. Run anywhere else,
  `-rtverify` is a diagnostic, not this gate.

  **Reading a run that does not pass.** It prints how far each picture moved over the last
  half of its samples. An error of more than four times the two shifts together prints
  `FAIL`: the picking settled on the wrong answer, or the reference has not settled at a
  few pixels close to a light. Raise the reference's samples to tell which. A smaller error
  prints `INCONCLUSIVE`, since noise alone could explain it: raise the count of whichever
  picture moved more. Never raise the bar.

  **What it does not cover.** Both pictures light a point through `sampleEmitter`, so a
  fault there shows in neither. The sprite lights' own resampling loop (DOOM-0120) is not
  mirrored. The run prints how many sprite lights it covered; at both starts above that was 0
  (2026-12-29).

  The older counts, the readings behind them and a bias-extrapolation gate that failed are
  in [`rtverify-sample-counts.md`](../history/rtverify-sample-counts.md).

- **INV-7 (generated curves stay generated):** §5.
  *Test:* none automated; by diff: `formulas.glsl`, whose header says DO NOT EDIT,
  changes only by a fresh Workbench export.
- **INV-8 (validation-clean):** zero Vulkan validation-layer errors over a
  multi-second run on every tier path. Must be exercised on a box with
  `VK_LAYER_KHRONOS_validation` installed — the layer was not installed on the dev
  box during early Stage-1 bring-up (ROADMAP DOOM-0008 progress note), so this
  invariant needs a fresh check on a layer-equipped machine.
  *Test:* none automated; with the layer installed, play each tier with ray tracing off
  and on; any `R_Vulkan [validation]` line is a breach.
- **INV-9 (art-set agnostic):** §2.
  *Test:* none automated; by reading `pathtrace.comp`: the integrator has no branch on
  the tier.
- **INV-10 (toggle parity):** switching Ray Tracing Off→On→Off mid-game leaves the
  scene correct each time (reuses the `RB_SetMode` level-rebuild + screen-wipe path
  from the DOOM-0026 seam, hardened by the DOOM-0051 mid-game-switch fix); RT-Off
  (raster) output — in either Solid or Ultra — is unchanged by any RT-only code.
  *Test:* none automated; by eye: press `~` to Off, On and Off standing still; a changed
  raster picture or a broken traced one is a breach.
- **INV-11 (graceful fallback):** on a non-RT GPU, "Ray Tracing: On" is
  unselectable and the engine stays on Solid/Classic; no crash, no half-state.
  *Test:* `linuxdoom-1.10/tests/gfx_settings_test.cpp` asserts that without ray tracing
  the Ray Tracing row and `~` stay Off; the launch on a non-RT GPU is checked by hand.

## 7. Build order (cheapest-first; each step independently verifiable)

*Status audited against on-disk code 2026-07-04: steps 1–5 shipped (step 3 as
NEE-only — see step 3); step 6 shipped bar the FSR upscaler backends (TAAU only on
disk); step 7 ongoing (DOOM-0090). MIS and Russian-roulette appear in `formulas.glsl`
but are **N/A for the shipped pure-Lambert NEE-only integrator**, not pending work
(the DOOM-0092 research decision); they would return only if a future GGX-specular /
multi-bounce path lands (§4.4).*

1. **Bindless materials** — *shipped 2026-06-25* (the materials path is now
   bindless-only, no atlas fallback — `r_vulkan.cpp`). Migrated atlas →
   array-of-textures; Solid output unchanged (INV-10). Verified: screenshot parity
   with the atlas path.
2. **BLAS + TLAS** — *shipped* (`g.blas`/`g.tlas` in `r_vulkan.cpp`; ray-query
   traversal `rayQueryInitializeEXT` in `pathtrace.comp`/`pt_common.glsl`, plus a
   per-frame sprite BLAS and a static sky BLAS as extra TLAS instances).
   White-furnace + intersection test (INV-6/8).
3. **Direct lighting only:** — *shipped (NEE-only).* NEE + firefly clamp + NaN guards
   via ray-query with a genuine `REJECT`-culled light set (`pt_common.glsl` reads the
   packed REJECT bitmatrix fed by `RB_RejectMatrix`) are wired. **MIS is N/A** — the
   shipped integrator is pure-Lambert with a cosine-hemisphere bounce, so there is no
   BSDF-light sampling for MIS to weight (the DOOM-0092 research decision); **Russian-
   roulette is likewise moot** — the live path is single-bounce (indirect is baked,
   §4.1), so there is nothing to terminate. Both remain library-only `formulas.glsl`
   functions (`mis_power_heuristic`, `rr_survival`, no call sites) held for a possible
   future GGX-specular / multi-bounce path. Reference-image regression (INV-6).
4. **Static GI bake** — *shipped* into the sector-keyed cache at level load (§4.1,
   §4.3): `bake.comp` runs a 3-bounce ping-pong per level into one SH-L1 irradiance
   probe per subsector; the megakernel reads the baked `probeBuf` (not live-traced).
5. **Dynamic delta:** — *shipped.* `muzzleFlashDelta()` (`pathtrace.comp`) casts a
   ray-traced shadow from a gun-barrel point light, composited over the baked static
   and gated on `extralight` (set by the weapon fire states, §4.1). Verify: a
   muzzle-flash shadow whose *direction tracks the muzzle position* as the player
   rotates (a positionless screen-brighten would fail this — it guards the §4.1
   derivation).
6. **Half-res direct/NEE trace + A-SVGF** — *shipped* (50% render-scale default;
   three real SVGF passes `svgf_temporal`/`svgf_atrous`/`svgf_composite`, §4.4), then
   **upscale** — *TAAU shipped; FSR 2 / FSR 3.1 backends pending.* The upscale
   plumbing is built once behind the TAAU resource contract (`taau.comp`); the FSR
   backends wire in behind that same contract (frame generation excluded — DOOM-0088,
   itself gated behind DOOM-0048).
   Verify: stable image; no visible trailing/smearing of the flash highlight in the
   frames after it ends (the A-SVGF history clamp), screenshot-compared frame N vs N+3.
7. **Perf pass** — *ongoing (DOOM-0090)* toward the 60 FPS floor; reassess a runtime
   hash cache + optional ReSTIR GI against measured noise (this tips into Stage 3 /
   DOOM-0012).

## 8. Performance budget (planning; measure on the RX 6600)

Stage-2 target: **1080p @ ≥ 30 FPS interactive** on the RX 6600 (the §1 ship bar);
the hard 60 FPS floor is formally owned by DOOM-0012. The ≥ 30 figure is a
spec-chosen, conservative Stage-2 floor: Stage 2 gates on *correctness*, not the
final frame rate. (The research's "60 FPS trivially met" is an optimistic,
unmeasured estimate — ≥ 30 is the safe bar until it's measured on the RX 6600.) Must-measure-before-committing (no
published RADV numbers): A-SVGF ms @ 1080p (research plans ~2–3 ms — the number to
beat); the leaned cache/bake ms; AS
build/refit ms (worst case to budget: an open door's per-frame BLAS refit
coinciding with a muzzle-flash dynamic-delta trace — the two costs stack); the
per-level static-bake time; and the ReSTIR-GI register/occupancy cost on RDNA2
(the gate for the step-7 reassessment). Lean the
megakernel hard (split
shading out of traversal, wave32, opaque-only geometry + separate alpha sprites,
early-terminate shadow rays, one live RayQuery) — RDNA2 runs BVH traversal as
shader code, so occupancy/registers dominate. Build on **Mesa ≥ 25.2 (26.0
preferred** — the BVH-builder/codegen wins land at 25.2; `ds_bvh_stack_*`
traversal speedups are RDNA3/4-only, per the research doc).

## 9. Open questions (each names the build step that must close it)

*Three of the four below were **resolved on disk** as their build steps shipped
(audited 2026-07-04); the choice each made is recorded inline. Only the
spp/render-scale exposure remains genuinely open.*

- **Bake storage** (build step 4) — **resolved: per-subsector SH-L1 probe.** The bake
  writes one spherical-harmonic (L1) irradiance probe per subsector (`bake.comp`,
  `RunGiBake`), keyed triangle → subsector → probe via `triSsBuf` — not the per-vertex
  alternative.
- **Moving-sector AS granularity** (build step 5) — **resolved: one BLAS per moving
  sector, all refit together (DOOM-0808).** An in-place `ALLOW_UPDATE` refit
  (`RecordRefitAS`) re-reads the patched vertex buffer on any frame `RB_UpdateMeshHeights`
  flags a moving door/lift. One BLAS for all the movers was tried and is slower to trace: it spans
  the map, so every ray searches it. §3 had settled *that* a refit is needed; this settles
  the *granularity*.
- **HDRI sun extraction** (soft gate — step 5 shipped without it) — **still open,
  deferred to DOOM-0043:** brightest-texel vs a fitted directional; the procedural sun
  suffices for Stage 2, so the extraction defers to DOOM-0043 (deliberate scene lights).
- **Quality sub-setting** (the Stage-2 menu rework, §2) — **partially resolved.** An **upscaler**
  menu control shipped (`M_ChangeUpscaler`, `rb_upscaler`) but today cycles only
  **Off / TAAU**; FSR 2 / FSR 3.1 are future entries on that same control (the method is
  settled in §4.4 — TAAU shipped, FSR pending). The
  **Ray Tracing** axis is its own menu row (`rt_mode`, DOOM-0617), and the Video
  menu also carries **Trace Quality** and **Render Scale** rows. **Still open:** the
  FSR 2 / FSR 3.1 entries.

---

## Cold-eyes loop log

**3-lane partition each loop:** (A) spec vs the two research docs, (B) spec vs
sibling specs (DOOM-0008/0026, ADR-0001, ROADMAP), (C) spec vs cited engine code.
Each loop briefed cold — no prior-loop findings handed to the reviewers.

- **Loop 1** — 0 CRITICAL, 6 HIGH, 10 MEDIUM + lows. Substantive: broken `§2.5`
  xref; "playable frame rate" unquantified; the "Ray Tracing" menu item described
  as existing (code has a 3-way cycle); `extralight` is positionless; ACES↔PBR
  tonemap conflict; INV-6/7/8 shared with DOOM-0008 unflagged; the moving-sector
  AS claim physically wrong (vertices move ⇒ BLAS refit). All verified + fixed.
- **Loop 2** — mostly self-inflicted nits from loop-1 edits (bare `DOOM-0008 §`
  placeholders, `4096 spp` unjustified, `137 B/tri` lost its baseline, INV-9 stated
  twice) + `aces_tonemap` still un-marked in DOOM-0008's curve list. Fixed.
- **Loop 3** — §3-asserts-vs-§9-open contradiction on moving-sector AS resolved
  (rigid → instance, non-rigid → refit); FPS/4096-spp wording corrected; INV-8
  tightening + INV-10 repoint to `RB_SetMode`. Lane C (doc-vs-code) **clean**.
- **Loop 4** — Lane C **clean** again. FPS framing de-attributed from the research;
  refit override of the [HIGH] "no refit" finding made explicit; A-SVGF budget,
  bake keying/storage split, per-spec INV note. Fixed.
- **Loop 5** — polish + 2 real sibling drifts: DOOM-0008 header never flipped to
  Shipped; its Workbench list named only the retired `aces_tonemap`. Fixed. No
  design defects; no CRITICAL across any loop.

*(Looped per global rule 14. Severity converged loop-over-loop — substantive in
loop 1, polish-only by loop 5, with doc-vs-code clean for the final three loops.)*

### 2026-06-27 — §2 tier-model revision re-review (3 cold passes)

§2 was rewritten (RT becomes an On/Off toggle inside *both* 3D tiers; the art set
is bound to the tier — Solid = original art, Ultra = HD PBR; "Solid/Ultra" is no
longer a synonym for "RT off/on"). Re-looped per rule 14, same 3-lane partition,
each pass briefed cold.

- **Pass 1** — 0 CRITICAL. Enum-order misstatement in §2 (listed cycle order as if
  it were the `rendermode_t` declaration order; flagged by all three lanes);
  `RB_PlayPal` mis-described as performing the PLAYPAL decode (it only supplies the
  LUT — decode is in the shaders); §2 implied this spec delivers the whole Ultra
  tier; "four configs" phrasing echoed the retired art×RT matrix. All verified +
  fixed.
- **Pass 2** — ROADMAP DOOM-0009 bullet still stated the retired "Solid=RT-off,
  Ultra=RT-on" model (annotated to the 2026-06-27 model); §3/§7 described the
  bindless-materials migration (build step 1) as future when it shipped 2026-06-25
  (marked shipped); §2 ambiguities resolved (Stage-2 Solid-vs-Ultra difference is
  art-set only; DOOM-0043's ambient floor scoped — **subsequently set Ultra-only**
  by the 2026-06-27 user decision (Solid leaves unlit rooms dark, the flashlight is
  the answer; revisit at playtest — see §2); the two player axes persist as two
  `m_misc.c` defaults). Fixed.
- **Pass 3** — Lane C **clean**. ROADMAP DOOM-0009 status `💭`→`🚧` (shipped +
  in-flight work); tonemap-supersession reworded to the reconciled state
  (DOOM-0008 already records it); "five looks" qualified as the eventual target
  matrix. Fixed. Lane A's residual findings were pre-existing §3/§4 research-
  fidelity nits outside this revision's scope (muzzle world-position source for
  build step 5; "exact"→"conservative" REJECT wording; DOOM-0008 cross-ref anchor)
  — captured as a roadmap doc-fix follow-up rather than reopening previously-
  converged sections.

*(Edited surface converged: doc-vs-code clean, no CRITICAL/HIGH left on the §2
model. No prior-pass findings handed to reviewers — each pass cold.)*
- **2026-06-28 — §4.4 upscaler-method decision (2 cold passes, 2 lanes each)** — Recorded the player-selectable upscaler decision (custom TAAU / FSR 2 / FSR 3.1; frame-gen deferred to DOOM-0088, gated behind DOOM-0048). Loop 1 (2 lanes): 1 HIGH (§9 dangling "build step 6-d" — §7 has flat steps 1-7), 2 MED (§2 upscaler axis dangling; "no ghosting" untestable), several LOW (A-SVGF/spp/TAAU/FSR/VMA/RRA/DDGI unexpanded; FSR currency/license referents; jitter-consistent undefined). All verified + fixed. Loop 2 (2 lanes): loop-1 fixes held (none resurfaced); surfaced introduced-by-edit nits (m_misc 2-vs-3 defaults, "step 6 perf pass" → step 7, §7-6 frame-gen echo) — all fixed — plus PRE-EXISTING drift orthogonal to the upscaler decision: spec stale vs shipped 6a/6b (formulas/ now exists — fixed; build-step statuses, §2 tier×RT prose repeated 3-4x, A-SVGF vs svgf_* shader naming) — bundled onto DOOM-0081. Per user direction (move on when only verified polish remains, no structural/architectural findings), stopped the loop.
- **2026-06-28 — §4.4 6-c half-res reconcile (1 quick cold pass)** — Reconciled §4.4 for the build-step-6c scope decision: the live indirect bounce is baked (§4.1/§4.3), so "half-res indirect" became "half-res LIGHTING" — the live direct/NEE shadow-ray trace is cast for one even/even pixel per 2×2 block, reconstructed in the denoiser (joint-bilateral upsample at the temporal stage → à-trous), G-buffer + albedo full-res. One quick cold pass (1 lane): 2 HIGH (§7 step 6 still said "indirect"; §4.4's "+1 indirect bounce" cost formula contradicted the baked-cache reality), 1 MED (à-trous-vs-A-SVGF read as two stages not one), 2 LOW (sample-placement unspecified; sentence density). All verified + fixed: §7 step 6 → "Half-res direct/NEE trace"; line 217 → "cached indirect lookup … baked, not traced live"; à-trous named as the A-SVGF spatial filter; pinned "fixed even/even sample, straight half-res". Per user direction (move on when only verified polish remains), did not re-loop.
- **2026-07-04 — DOOM-0057 + DOOM-0081 reconciliation (5 cold passes)** — Closed the two deferred doc-fix bundles: DOOM-0057 (align DOOM-0008 §Approach with §Geometry + this spec's §3 on moving-sector AS) and DOOM-0081 (six §3/§4/§7 polish nits). Loop 1 (2 lanes, DOOM-0008 + DOOM-0009): DOOM-0057 confirmed clean by both lanes; surfaced the now-stale §3 "DOOM-0008 is split" parenthetical + pre-existing DOOM-0008 drift (seam described as `R_VulkanBackend()` vs shipped `RB_Vulkan_*` set; settings-model superseded by §2). Loop 2: all loop-1 accuracy fixes held; found H1 — my §7 shipped-status audit now conflicted with §9's "gates step N" framing. Loop 3: §7↔§9 reconciled clean; fixed M1 (upscaler menu is Off/TAAU, not a 3-way method axis), M2 (§7-6 frame-gen cite DOOM-0048 → DOOM-0088), M3 (MIS/RR reframed **N/A** not "pending", per DOOM-0092 — resolves DOOM-0124). Loop 4: verified clean; fixed DOOM-0008 stage-table row + §2 shipped-vs-target note + INV-6 DOOM-0122 coverage-gap disclosure. Loop 5: **0 CRITICAL/HIGH**, doc-vs-code clean; last fix = supersession banner on DOOM-0008's integrator prose (MIS/RR/multi-bounce). **Verified against disk each loop:** muzzle origin (`pathtrace.comp` `muzzleFlashDelta`), synchronous `RunGiBake`, per-subsector SH-L1 bake, whole-BLAS coarse refit, `mis_power_heuristic`/`rr_survival` uncalled, Off/TAAU menu. Deferred by scope decision (surgical doc-fix, not a rewrite): §2 tier×RT prose collapse + §4.4/§3 sentence density + TOC → **DOOM-0168**; residual DOOM-0008 seam/settings-model drift → **DOOM-0167**. Stopped at the rule-14 max-loop cap with only those tracked readability items outstanding.
- **2026-11-11 — DOOM-0597 per-pixel highlight (no reviewer dispatched; implementation fold-back)** — §4.4's half-res lighting gains one exception: every pixel traces NEE for its own specular highlight, and only the matte sum stays one per 2×2 block (DOOM-0103 §4.2 owns the detail). A shared highlight shimmered on far floors at render scale 50.
- **2026-12-26 — DOOM-0808 split world BLAS (no reviewer dispatched; implementation fold-back)** — §3 and §9: the level's still triangles have a BLAS that never updates, and each moving sector has a small one that refits. Measured in the traced view at render scale 50: the trace pass is faster on E1M1 (about 1.2 ms) and E2M2 (about 0.5 ms) and slower on MAP24 (about 0.45 ms).
- **2026-12-29 — DOOM-0419 self-test conditions (no reviewer dispatched for the text; implementation fold-back)** — INV-6 restated: a pass needs 1/20 of the view lit and is judged against the doubled reference, the Doom II reference takes four times the samples, and a run whose error noise could explain says so. The derivation of the older counts moved to `docs/history/rtverify-sample-counts.md`.
