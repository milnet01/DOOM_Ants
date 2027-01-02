<!-- ants-spec-format: 1 -->
# DOOM-0103 — Let light gleam off surfaces: a specular lobe in both of Solid's views

**Status:** accepted (2026-10-26). B1 to B6 are built and the user accepted the look; the
review findings still open are on the roadmap item.
**Kind:** feature.
**Source:** ROADMAP DOOM-0103 (user request 2026-06-29; joint design with
DOOM-0273 chosen by the user 2026-10-26, after the DOOM-0511 play-test).
**Blocked by:** DOOM-0273 (`docs/specs/DOOM-0273-solid-surface-detail.md`),
for roughness, the surface normal and the reserved setting lanes.
**Pairs with:** DOOM-0273.

**Layman:** Today light in the ray-traced view spreads over every surface like
chalk and never shines. After this, a glowing wall or a lamp leaves a soft
gleam on the floor and on the edges of stone, which moves as you walk, so a
red light makes a dark room read red.

## Contents

1. Goal
2. Where this sits
3. Scope decisions
4. Design
5. Data & resources
6. Performance budget
7. Build order
8. Invariants
9. Alternatives considered (and rejected)
10. Open questions
11. What checks this
12. Cross-doc impact
13. Cold-eyes loop log

## 1. Goal

Surfaces reflect direct light as a glossy highlight as well as a matte wash.
In the ray-traced view, the static light surfaces, the sprite lights, the
flashlight and the muzzle flash each leave a GGX highlight, shadowed by the
rays the view already casts. In the rasterised view, the point lights and the
flashlight leave a cheap highlight. Roughness comes from DOOM-0273's surface
map, or from an HD material's own map. A highlight keeps its light's colour. One setting turns it off, and then
every frame is as it was.

## 2. Where this sits

1. **Light is matte everywhere.**
   - The static loop in `shadeSurface` (`pt_common.glsl`) adds
     `albedo * (1.0 / PI) * c` per sample, clamped by `FIREFLY_MAX`.
   - `flashlightDelta` and `muzzleFlashDelta` (`pathtrace.comp`) are
     Lambert too.
   - The GI probes (`giIrradiance`) carry irradiance only.
   - `mesh.frag` has no specular term.
2. **The only gleam was the liquid sheen.** `wetSheen` (`pathtrace.comp`,
   DOOM-0183; gone since DOOM-0538) was a Blinn-Phong term, `kWetSheenPower` 48, for the flashlight
   and muzzle flash only, on flagged liquids and goo puddles. DOOM-0183 INV-3
   says "no GGX/VNDF/MIS lobe (that is DOOM-0103)".
3. **The denoiser assumes matte light.** `gillum` holds illumination divided
   by albedo, and `svgf_composite.comp` rebuilds `albedo * illum` plus the
   emission. `svgfReprojectPrev` (`formulas/svgf_shared.glsl`) reprojects
   by surface position, which is wrong for a highlight that moves with the
   view. The à-trous passes blur `gillum` spatially. A highlight put in
   `gillum` would also be tinted by albedo in the composite, so it needs its
   own channel.
4. **The static NEE samples half the pixels.** Mode 6 traces NEE on one
   pixel of each 2x2 block, `NEE_SAMPLES` per pixel, each with one shadow
   ray from `sampleEmitter`. A specular term evaluated on those samples needs
   no extra ray. DOOM-0597 later had every pixel trace NEE for its highlight
   (§4.2).
5. **The formulas exist with fixed parameters.** `formulas/formulas.glsl`,
   the Vestige Formula Workbench export, has `ggxDistribution`,
   `schlickGeometry`, `fresnelSchlick` and `ggxVndfPdf`. Each has its
   roughness or F0 baked in: alpha 0.25, k 0.125, F0 0.02. DOOM-0009 §5
   (INV-7) requires every shading curve to come from that export.
   `bloomKneeQuadratic` shows the export can take parameters.
6. **The rasterised view's lights include the light walls.**
   `RebuildStaticPointLightCache` (`r_vulkan.cpp`) packs the static emitters,
   REDWALL1 among them, into each subsector's nearest-16 list (centroid, Le,
   reach). `mesh.frag` loops over that list with Lambert `ndl`.

**Files this touches:** `shaders/formulas/formulas.glsl` (regenerated),
`shaders/formulas/specular.glsl` (new), `shaders/pt_common.glsl`,
`shaders/pathtrace.comp`, `shaders/bake.comp`, `shaders/svgf_temporal.comp`,
`shaders/svgf_composite.comp`, `shaders/mesh.frag`, `r_vulkan.cpp`,
`m_misc.c`, `m_menu.c`, `shaders/formulas/README.md`,
`tests/specular_test.cpp` (new), `Makefile`.
All under `linuxdoom-1.10/`.

## 3. Scope decisions

- **The tiers, in the user's words on 2026-10-26.**
  - Solid's ray-traced view "must be rt but can use some cheaper methods to
    help keep performance up. But rt is preferred."
  - The rasterised views get "nice bells and whistles but done in a cheap /
    fake way".
  - In Ultra's ray-traced view a fake is fine where "a person [cannot tell]
    the difference between rt and the cheap / fake way".

  So the traced highlight is ray traced, but it reuses the shadow rays the
  view already casts and adds none. The rasterised highlight is Blinn-Phong
  with no shadow.
- **Direct light only.** Reflections of the room are DOOM-0104. The GI
  probes stay matte.
- **Dielectric here.** This spec gives every surface F0 0.04. DOOM-0517
  adds metal on top (2026-11-04): `specF0(albedo, metal)` from the HD
  metallic map, and a metal's direct light has no matte part. With
  `specular` 0, metal is matte, so INV-4 still holds.
- **Nukage and goo puddles take the lobe; lava does not** (DOOM-0538). They
  are as smooth as `kWetRoughness` (`formulas/liquid.glsl`). Lava reads
  molten, not wet (DOOM-0183 INV-9).
- **The highlight keeps the light's colour.** It must not repeat
  DOOM-0511's white-out (INV-5).
- **Out of scope:** the GI bake, the sky, Classic, metal, reflections.

## 4. Design

### 4.1 The formulas

The Vestige session regenerates `formulas.glsl` with parameterised versions,
because DOOM-0009 INV-7 forbids hand-written curves:

```glsl
float ggxDistributionParam(float NdotH, float alpha);
float smithGgxVisibility(float NdotV, float NdotL, float alpha);  // includes 1/(4 NdotV NdotL)
float fresnelSchlickF0(float cosTheta, float f0);
```

These are the names Vestige 3D_E-0813 shipped (2026-11-04). The existing
fixed versions stay, because something may call them. `specBrdf` uses
`fresnelSchlickMetallic(float cosTheta, vec3 f0)` in place of `fresnelSchlickF0`,
so a metal's highlight takes its colour (DOOM-0517).

`formulas/specular.glsl` (new, hand-written, as `shown_emission.glsl` is)
combines them:

```glsl
// Specular radiance factor for one light direction. Multiply by the light's
// radiance and NdotL. Returns 0 when v is zero.
// roughness is DOOM-0273's perceptual roughness. f0 is specF0(albedo, metal):
// kSpecF0 for a dielectric, the albedo for a metal (DOOM-0517).
vec3 specBrdf(vec3 n, vec3 v, vec3 l, float roughness, vec3 f0);
// False when setting is 0 or matFlags marks lava.
// Every caller of specBrdf checks it first.
bool specOn(uint setting, uint matFlags);
const float kSpecF0       = 0.04;
const float kSpecRoughMin = 0.35;   // floor: no tight, sparkly lobes on derived normals
```

`alpha = max(roughness, kSpecRoughMin)^2`. The floor keeps the lobe wide
enough that six samples and a short history resolve it, and stops normals
made from luma from sparkling.

**What each caller passes `specOn`.** A shared include cannot read a push
block, so the setting is an argument.

- Modes 4 and 6 (`pathtrace.comp`): `pc.misc7.y` and `h.mc.flags`. On nukage
  with `rt_wet` 0 the setting passed is 0, so it reads as matte sludge.
- Mode 5: the constant 1 and `ctrl[id].flags`. It pushes only the first
  `kRtVerifyPushBytes` (184) of `RtPushConstants` and does not reach `misc7`.
- `bake.comp`: 0 for both.

`shadeSurface`, `directNEEVerify` and `directAllLights` take the two values
as parameters, because they cannot see `ctrl[]`.

**Roughness and normal, by surface.**

- Where `surfHas(id)`: DOOM-0273's `surfRoughness` and surface normal.
- An HD material (`usePBR == 1`) with a roughness map, `maps[2]`: that map,
  and the normal it is lit with today. DOOM-0273 INV-6 keeps `surf` calls off it.
  `kHdMaps` (`r_vulkan.cpp`) uploads it as a linear map, with `RB_MET`
  (2026-11-03). Its images count against `kHdBudgetMB` like the other maps.
- Anything else, such as a sprite or `surface_detail` 0: roughness 1.0 and
  the normal it is lit with today.

So the lobe runs in Solid and Ultra alike; only the source of roughness
differs.

### 4.2 The traced view

**Where it is evaluated.**

- **Static NEE (`shadeSurface`).** It gains the eye position, the
  roughness and `specOn`'s two inputs (§4.1). Each sample adds `specBrdf(n, v, wi, r) * c` to a separate
  specular sum, alongside today's matte sum. It uses the same `wi` and the
  same shadow ray. Each sum is clamped per channel by `FIREFLY_MAX`
  separately.
- **Sprite lights (RIS).** A candidate's target is `risTarget`: the
  brightest channel of its clamped matte part plus a stand-in for its
  highlight, the light reflected as if matte with colour `f0`. The survivor
  adds its matte part and its real `specBrdf` term with the same weight.
  With the lobe off, the stand-in is 0 and the pick is the matte one
  (INV-4). A surface with no matte part, such as full metal, still picks a
  light and shows its highlight.
- **Flashlight and muzzle flash.** `flashlightDelta` and `muzzleFlashDelta`
  each return a specular part beside today's matte part, using the same
  shadow ray.
- **The bake.** `bake.comp` calls `shadeSurface` with the setting off, so
  `specOn` skips the lobe. The bake stays view-independent
  (DOOM-0183 INV-8).
- **The verify path (mode 5).** `directNEEVerify` and `directAllLights` add
  the same `specBrdf` term, so `-rtverify` (DOOM-0009 INV-6) covers the lobe.
  An estimator that disagreed with its brute-force reference would fail it.
  Mode 5 has no maps, so it uses roughness `kSpecRoughMin` and the view
  direction `-dir`.

**The specular channel.**

- `pathtrace.comp` writes the specular sum to a new G-buffer image, `gspec`
  (rgba16f, set 2), at the pixels that trace NEE. It is **not** divided by
  albedo: a dielectric highlight is the light's colour, not the surface's.
  Its alpha carries the lobe's roughness.
- With the lobe enabled, each surface pixel traces NEE for its own highlight
  (DOOM-0597). Every pixel that traces also stores a matte sample in `gillum`.
  `svgf_temporal.comp` averages valid matte samples in a 3×3 neighbourhood
  (DOOM-0565). With the lobe off (`specOn` false), only the even/even pixel of
  each 2×2 block traces.
- It then blends `gspec` with its own history, `hspec[2]`, ping-ponged by the
  same parity as `hcol[2]`, at a faster rate than
  `gillum`: `doomTemporalAlpha(newHist, roughness)` from `formulas.glsl`,
  whose floor is 0.2 for a tight lobe (B2, 2026-11-03). A rough lobe takes
  the matte light's 0.03 floor instead, blended in by
  `smoothstep(0.4, 0.8, roughness)`: its highlight barely moves with the eye
  (DOOM-0565, 2026-11-09). The matte blend is the same curve at roughness 1. Disocclusion and the
  anti-ghost gradient test reject history exactly as they do for `gillum`.
- `hspec.a` holds the highlight's second luminance moment. Its first moment
  is the luminance of `hspec.rgb`, since the blend and the luminance are
  both linear. Their variance is the highlight's own.
- The temporal pass writes the blended highlight and that variance to
  `satrous[0]`. The à-trous passes filter `satrous[2]` beside `atrous[2]`
  (DOOM-0565). They use the same kernel and the same normal and plane stops.
  The luminance stop reads the highlight's own level and variance. The
  highlight has one more stop, the bump stop (DOOM-0603): `pathtrace.comp`
  packs the shading normal's tilt from the geometric normal into `gnorm.w`,
  and a tap whose tilt differs is weighted down by `sigB` in
  `svgf_atrous.comp`. It also takes no tap from another material, read
  from `gpos` (DOOM-0597): two materials on one plane pass every other
  stop. The matte light uses neither. (Amended 2026-11-12 by DOOM-0603
  and DOOM-0597; the highlight had only the stops above.) The two
  channels never take each other's samples, and the highlight never meets
  albedo there. With the setting off, the temporal, à-trous and composite
  passes skip the highlight, and its history is cleared when the setting
  comes back on (DOOM-0678, DOOM-0768).
- `svgf_composite.comp` adds the last `satrous` as `spec`:
  `L = albedo * illum + spec + shownEmission(…)`.
- Mode 4 (no denoiser) adds the specular sum straight to the pixel, in the
  same order. Modes 4 and 6 keep the agreement DOOM-0439 set, apart from the
  black-texel case above.

### 4.3 The rasterised view (`mesh.frag`)

Inside the existing point-light loop and the flashlight block:

```glsl
float ndh = max(dot(N, normalize(L + V)), 0.0);
pspec += pow(ndh, specN) * specNorm * ndl * col * att;   // only where ndl > 0
```

- `specN` is `specExponent(r)`. `specNorm` is the normalised Blinn-Phong
  factor `(specN + 8) / 8`, so a broad highlight is faint and a tight one
  bright.
- Each light's highlight takes its own gain, `POINT_LIGHT_GAIN` or
  `PICKUP_LIGHT_GAIN`. After the loop, `pspec` rolls off on its brightest
  channel, so many lights cannot stack to white (DOOM-0868). Then
  `direct += kRasterSpecStrength * pspec * specCol`, where `specCol` is
  `specF0(albedo, metal)`: 0.04 on plaster, as the traced lobe. B5 found an
  unweighted highlight washed dark texels grey (2026-11-04).
- In the flashlight block, the highlight is scaled by `lit * sh`, so it
  takes the beam's cone and its existing shadow.
- World surfaces only: sprites get no raster highlight.

- `N` is DOOM-0273's surface normal, and `r` the roughness §4.1 names.
- `specExponent` maps roughness to a Blinn-Phong exponent, so a rough
  floor's highlight is broad, the same way GGX makes it broad. It lives in
  `formulas/specular.glsl`.
- The term goes into `direct`, never `ambient`, so SSAO does not darken it
  and the raster bloom treats it as direct light (DOOM-0331 INV-4).
- The term is gated on the setting, and on the liquid as the traced views'
  is: lava takes none, nor does nukage with `rt_wet` 0 (DOOM-0538).
- There is no shadow on the point lights' highlight, as the point lights
  have none.
- The `SINGLE_TARGET` weapon overlay is unchanged: the weapon is a psprite,
  and both blocks skip `FLAG_PSPRITE`. The specular code also sits inside
  `#ifndef SINGLE_TARGET`, as DOOM-0273's `surf` code does (its INV-7).

### 4.4 The setting

- **Config key `specular`**, 0 = off, 1 = on, default 1. It sits beside
  `surface_detail`, with a menu row in the same list.
- **Traced view:** `misc7.y`, which DOOM-0273 reserves.
- **Rasterised view:** `SceneUbo.flags.y`, which DOOM-0273 reserves.

### 4.5 Failure modes

- **A highlight that lags the view.** History is reprojected by surface
  position, so a moving highlight trails. The faster blend and the anti-ghost
  test limit the trail. If the user can see it, the next step is a
  reflected-direction reprojection, a later item, not queued.
- **Noise.** Six samples on a wide lobe are noisy. The
  roughness floor, the temporal blend and the highlight's own à-trous pass
  are the defence. The floor alone fell short: on 2026-11-09 the user
  reported film grain on E1M1's `CEIL3_5` ceiling beside the light panels,
  and a floor of 0.6 measured no change there. That ceiling has no
  roughness map, so it is fully rough, and the lobe doubles its brightness.
- **Haze over normal-map detail.** The normal stop reads the geometric
  normal, so it cannot see a normal map's bumps, and the highlight's filter
  averaged them into a haze. The bump stop is the defence. On 2026-11-12, at
  E1M1 `dev-shots/shot-0072.txt`'s spot with the user's settings, floor
  detail measured 0.036 before and 0.050 after, against 0.061 with the lobe
  off. Flicker there went from 0.148 to 0.152. A tighter `sigB` of 0.05
  measured 0.055 and 0.171. The user chose 0.12 over 0.2 by eye on
  2026-11-12.
- **White-out.** A bright light's highlight goes through the same tone map
  that turned DOOM-0511's panels white. The specular sum is clamped per
  channel, so a red light's highlight stays red. INV-5 checks it on the test
  scene.
- **Bloom.** A floor highlight above the bloom threshold blooms. That is
  expected of direct light (DOOM-0331). No bloom constant changes.
- **Liquids in Solid.** `FlagLiquidFlats` flags the liquid flats in both
  tiers (DOOM-0661), so a nukage flat gleams in Solid as in Ultra.

## 5. Data & resources

- **One G-buffer image,** `gspec`, rgba16f at the traced render size. Its
  history is a ping-ponged pair of the same size, `hspec[2]`, and its
  à-trous ping-pong another, `satrous[2]` (binding 12, DOOM-0565).
- **Config:** one new key, `specular` (§4.4).
- **Push constants and `SceneUbo`:** no growth. The lanes DOOM-0273 adds
  are used.
- **Formulas:** a regenerated `formulas.glsl` (§4.1).
- No new file format, save-game field, command-line flag or dependency.

## 6. Performance budget

Measured with the `\` profiler at the same render scale, on the RX 6600,
before and after, with `specular` 1 and `surface_detail` 1:

- **Traced view, E1M1 start, 50% scale:** the megakernel grows by at most
  0.8 ms and the temporal pass by at most 0.3 ms. That is this feature's
  share under DOOM-0279.
- **Rasterised view, DOOM-0170 reference (1920x1080, 100%, E1M1 start):**
  the scene pass (`profMs[1]`) grows by at most 0.4 ms, and the frame rate
  stays at or above 60 (DOOM-0170 INV-2). The user raised this from 0.3 ms
  on 2026-11-05, after B6 measured +0.39 ms at 1920x1200.
- **The highlight's à-trous pass (DOOM-0565)** has no budget yet. On
  2026-11-09, at an 854x400 render under load 4 to 10, the a-trous pass
  measured 1.28 to 1.49 ms against 0.87 to 0.97 before (medians of two
  interleaved runs each). Re-time it under this section's conditions.
- **Per-pixel highlights (DOOM-0597)** cost the megakernel 2.0 ms on
  2026-11-11: E1M1 shot-0058's spot, the user's settings, render scale 50,
  three interleaved runs a side judged by frameledger `compare`. The user
  chose that over a 2-sample version costing 1.2 ms, which kept under half
  of the shimmer cut.
- **Light for a turning view (DOOM-0565)**, 2026-12-31, the user's settings,
  two E1M2 spots, two interleaved runs a side on a busy machine. Averaging
  every pixel's matte light cost about 0.1 ms. A new strip about a sixth of
  the view wide added about 2 ms to the megakernel; one half the view wide
  added no more. Do not loosen the bump stop there instead: it cut the grain
  further, but washed out grooves and rims as they came into view.
- **The bump stop (DOOM-0603)** measured 0.2 ms more on the frame's GPU span
  on 2026-11-12, at the same spot and settings as the line above. frameledger
  `compare` judged that unchanged.

## 7. Build order

Each step ends with `make DEV=1` and `make test` green. DOOM-0273's B1 to B4
come first.

- **B1 — the formulas.** The Vestige session adds the parameterised exports;
  `formulas.glsl` is regenerated; `specular.glsl` is written.
  *Verify:* INV-1 passes, and fails against a stand-in that ignores alpha.
- **B2 — the setting and the channel.** §4.4, `gspec`, its history and the
  composite add, with the specular sum still zero. *Verify:* INV-4's captures
  match.
- **B3 — the traced lobe.** §4.2's evaluation sites. *Verify:* `-rtverify`
  passes; INV-2 and INV-3's scrapes pass and fail against mutated shaders.
- **B4 — the look.** The user plays the test scene and E1M1 with the setting
  on and off. *Verify:* INV-5's measurement; the user's verdict on noise and
  trailing (§4.5).
- **B5 — the rasterised view.** §4.3. *Verify:* INV-6's scrape; §6's raster
  measurement.
- **B6 — closing checks.** INV-4's captures on the finished build, §6's
  traced measurement, the §12 edits.

**Test scene:** E2M1, `-warp 2 1 -skill 3 -warpto 424 382 352`, the corridor
of STONE2 walls and FLOOR5_2 floor leading to the REDWALL1 cross
(`dev-shots/shot-0026.png` is the before).

## 8. Invariants

- **INV-1** — `specBrdf` follows the GGX model with the given roughness, and
  is 0 when the view direction is zero. `specOn` is false when the setting is
  off or the material is flagged lava, and every call of `specBrdf` sits
  behind it.
  *Test:* `tests/specular_test.cpp` compiles `specular.glsl` and
  `formulas.glsl` as C++ through a small GLSL shim, so no mirror copy exists.
  It evaluates `specBrdf` at fixed angles and roughnesses against GGX and
  height-correlated Smith in their tangent forms (Walter 2007, Heitz 2014)
  times Schlick, and checks the floor, the zero-view case and both `specOn`
  cases. It checks `kSpecLavaFlag` against `rb_materials.h`'s lava bit.
  It also scrapes `pt_common.glsl` and `pathtrace.comp`: every `specBrdf(`
  call is inside a statement or block guarded by `specOn(`.
  *Breaks when:* roughness is ignored (the old fixed alpha 0.25), the floor
  is dropped, a zero case returns light, or a call site skips `specOn` and
  lava gleams.

- **INV-2** — The bake never adds specular light.
  *Test:* `tests/specular_test.cpp` scrapes `bake.comp`: every
  `shadeSurface` call passes `specSet` 0, and `specBrdf(` does not appear.
  *Breaks when:* the bake passes a real setting, which bakes one
  camera's highlights into the probes.

- **INV-3** — The specular channel is never divided by albedo. The à-trous
  passes filter it only in its own images, never mixed with the matte
  light. (Amended 2026-11-09 by DOOM-0565; it read "skips the à-trous
  passes".)
  *Test:* `tests/specular_test.cpp` scrapes the shaders: `gspec` is written
  in `pathtrace.comp` with no division by `albedo`. `satrous` is read in
  `svgf_composite.comp` without multiplying by `albedo`.
  `svgf_atrous.comp` never names `albedo`, its specular sum takes the
  specular samples, and neither sum takes the other's.
  *Breaks when:* the highlight takes the surface's colour, so a red light on
  a brown floor gleams brown, or the matte light leaks into it.

- **INV-4** — With `specular` 0, every frame in both views matches the build
  before this change, with `surface_detail` set either way.
  *Test:* `scripts/ab_capture.sh`, old build against new, at E1M1's start and
  the test scene, in each view, both `surface_detail` values. Each pair
  differs by no more than a same-build control pair.
  *Breaks when:* a site adds the specular term without checking the setting,
  or the composite adds an uninitialised `satrous` (the à-trous output it adds
  since DOOM-0565).

- **INV-5** — A red light's highlight stays red. On the test scene, in
  Solid's traced view, take a capture with `specular` 1 minus one with
  `specular` 0. Over the floor in front of the cross, that difference's mean
  has a red channel at least four times its green and blue.
  *Test:* manual. Capture each with
  `AT="424 382 352" /mnt/Emulators/.claude/Scratchpad/DOOM_Ants/scratch/doom0511/cap.sh <name>` (Solid, `-rtview 6`; a
  local script, untracked). The floor's pixel box is picked on the first
  pair at B4 and written into this invariant.
  *Breaks when:* the highlight bypasses the per-channel clamp and the tone map
  turns it white.

- **INV-6** — In the rasterised view the highlight goes into `direct`, uses
  the surface roughness, and skips the weapon.
  *Test:* `tests/specular_test.cpp` scrapes `mesh.frag`: the Blinn-Phong term
  is added to `direct`, `ambient` is not assigned in that block, its exponent
  comes from `specExponent(`, and both blocks holding it keep their
  `FLAG_PSPRITE` skip.
  *Breaks when:* the term goes into `ambient`, or the weapon overlay gleams.

- **INV-7** — Each formula has one copy: `specBrdf` and `specExponent` are
  defined only in `shaders/formulas/specular.glsl`.
  *Test:* `grep -rlE "^(vec3 specBrdf|float specExponent)\(" linuxdoom-1.10/shaders`
  → `linuxdoom-1.10/shaders/formulas/specular.glsl`, alone.
  *Breaks when:* a shader pastes its own copy.

## 9. Alternatives considered (and rejected)

- **Extra rays sampled from the GGX lobe, with MIS.** The full method from
  DOOM-0009 §4.4. It costs more rays per pixel, and the user asked Solid's
  traced view to use cheaper methods where it can (§3). Sampling the lights
  and reusing their shadow rays is ray traced and adds none.
- **Fold specular into `gillum`.** It would have to be divided by albedo,
  which fails on dark texels, and the à-trous passes would blur it into a
  smear. DOOM-0565 filters it in its own à-trous images instead, edge-stopped
  by its own luminance.
- **An analytic area-light highlight with no shadow (representative point or
  LTC).** Free of noise, but a highlight would show through walls. That is
  the kind of difference a player can see.
- **Keep DOOM-0183's `wetSheen` on liquids.** Done at first; DOOM-0538 gave
  liquids the lobe instead, because the sheen could not be seen
  (DOOM-0183 §4.4).
- **Hand-write the GGX terms.** DOOM-0009 INV-7 requires Workbench exports.

## 10. Open questions

- **The constants** `kSpecRoughMin`, `kSpecHistoryAlpha` and
  `kRasterSpecStrength`, and the roughness-to-exponent map, are look calls.
  They are tuned with the user at B4 and B5.
- **The Workbench names and signatures** (§4.1) are the Vestige session's to
  settle. The request is sent before B1.

## 11. What checks this

| Rule | What catches a breach |
|------|----------------------|
| INV-1 | `tests/specular_test.cpp` |
| INV-2 | `tests/specular_test.cpp` (scrape) |
| INV-3 | `tests/specular_test.cpp` (scrape) |
| INV-4 | **manual** — the §8 capture recipe, run at B2 and B6 |
| INV-5 | **manual** — the §8 region measurement, run at B4 |
| INV-6 | `tests/specular_test.cpp` (scrape) |
| INV-7 | the §8 grep, run at B6; **nothing** stops a later copy |
| DOOM-0009 INV-6 | `-rtverify`, at B3 |
| §6 budgets | **manual** — the profiler, at B5 and B6 |

Each scrape is run once against a mutated shader to see it fail. Rebuild with
`make test` before trusting either result: `make` does not rebuild tests.

## 12. Cross-doc impact

- `docs/specs/DOOM-0273-solid-surface-detail.md` — supplies the roughness,
  normal and lanes. Its INV-7 test also admits the highlight's `ndh`, a
  point-light and flashlight term (B5, 2026-11-04).
- `docs/specs/DOOM-0183-glowing-wet-liquid.md` — INV-3's "Every non-liquid
  surface takes **no** specular term" and INV-5's byte-identical clauses now
  hold with `specular` 0 only, and each gains that qualifier. Its INV-8 holds through INV-2 here.
- `docs/specs/DOOM-0009-path-tracer.md` — no clause changes. §4.4's "GGX/VNDF
  specular gated to measured need" is met by direct-light evaluation without
  lobe sampling, so "NEE — no MIS" still holds.
- `docs/specs/DOOM-0042-ultra-hd-pbr-materials.md` — its HD roughness map
  is now uploaded and read here (§4.1). Its "wet metal" look still waits on
  metal, which §3 defers.
- `docs/standards/renderer.md` — no change: the lanes are DOOM-0273's.
- `shaders/formulas/README.md` — the new include and the new exports.
- `CHANGELOG.md` — an Added entry when this ships.

## 13. Cold-eyes loop log

Rows live in `../reviews/DOOM-0103-specular-lobe-loop-log.md`.
