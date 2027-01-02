# shaders/formulas

Tuning math for the DOOM-0009 path tracer, kept out of the shader bodies so the
constants and curves have one authored source (the project's no-magic-constants
rule). Two provenances live here:

## Generated — `formulas.glsl`

The Vestige **Formula Workbench** export of the scalar closed-form curves (BRDF
terms, PDFs, exposure, sRGB encode, …), from `library.json` beside it. **Do not
hand-edit either file's curves into the shaders** — edit `library.json` and
regenerate:

```
# formula_workbench is Vestige's tools/formula_workbench, built as build/bin/formula_workbench
formula_workbench --export-glsl linuxdoom-1.10/shaders/formulas/library.json --out <tmp> --tier full
cp <tmp>/formulas.glsl linuxdoom-1.10/shaders/formulas/formulas.glsl
```

`library.json` is DOOM_Ants' own copy of Vestige's library
(`formula_workbench --dump-library`), so DOOM's tuned looks do not change
Vestige's defaults or ExperiRays' exports. It differs from Vestige's in
`edge_stopping_normal` at sigmaN 64, and in the DOOM formulas:
`doom_temporal_alpha` (the SVGF blend, with its roughness floor),
`doom_flashlight_cone` (the flashlight's smoothstep cone, in both 3D views), and
`doom_edge_stop_exponent` with `doom_luminance_stop_scale` (the three
`edge_stopping_*` curves in log form, for the a-trous pass). To re-fit an edge stop,
change the curve and its log form together; `tests/specular_test.cpp` compares them.
A formula Vestige adds or fixes reaches DOOM only when it is copied in.

The file banner records the Workbench version + library hash. Output is
name-sorted and deterministic, so a regenerate diffs cleanly. The path tracer
`#include`s the combined `formulas.glsl` and `glslc -O` strips the functions a
given shader doesn't call.

Currently consumed: `exposureEv` (EV → linear exposure gain), `linearToSrgb`
(IEC 61966-2-1 display encode) and `bloomKneeQuadratic` (both bloom bright
passes; threshold and knee are parameters because DOOM picks them from
`kBloomPresets` at runtime). The export wraps each division in `safeDiv`, which
the hand-written copy it replaced did not. Neither guard can fire for DOOM's
inputs: `4*knee + 1e-4` is never 0 for a non-negative knee, and
`max(peak, 1e-4)` never is. `specular.glsl` combines `ggxDistributionParam`,
`smithGgxVisibility` and `fresnelSchlickMetallic`, which takes a colour `f0` so a metal
reflects in its own colour (Vestige 3D_E-0813; DOOM-0517). More of the library (GGX/VNDF, Fresnel-Schlick,
MIS power heuristic, RR survival, …) comes online as later DOOM-0009 steps land.

## Hand-written — `light_pick.glsl`

The traced view's light picks: `neeCellList`, `neePickStatic`, `neePickOmni` and
`sprListHas`, with the `NEE_*` layout names. `tests/nee_glsl.h` compiles this file as
C++ for `tests/nee_sampling_test.cpp` and `tests/light_grid_test.cpp`. The buffers'
writers are `nee_sampling.h` and `light_grid.h`; the spec is
`docs/specs/DOOM-0653-cell-light-pick.md`.

## Hand-written — `shadow_ray.glsl`

`shadowRay`, the start, direction and length of the ray from a lit point to a light.
`tests/shadow_ray_test.cpp` compiles this file as C++.

## Hand-written — `pbr_neutral_tonemap.glsl`

Khronos **PBR Neutral** tone mapper. It is a piecewise, cross-channel `vec3`
operator, which is outside the Workbench's *scalar* curve-fit scope — the
Workbench README's "copy as hand-written GLSL" category (like the VNDF basis
transform). Provenance + the ACES/Reinhard rationale are in the file header.

## Hand-written — `fixed_colormap.glsl`

DOOM-0455's invulnerability and light-amp visor in the 3D views: the
`RB_FIXED_*` mode codes, `fixedInvert`, `visorShade`, `visorLitFade` and the
visor's look constants. Hand-written look calls, not Workbench curves. The
spec is `docs/specs/DOOM-0455-fixed-colormap-3d.md`.

## Hand-written — `model_fade.glsl`

DOOM-0631's model-to-sprite fade: the flag bits that carry a model's share of
the pixels and `modelFadeKeeps`, the ordered dither both views test. The bits
mirror `RB_MESH_FADE_*` in `r_mesh.h`.

## Hand-written — `spectre_bend.glsl`

DOOM-0508's rasterised Spectre: `spectreMasked`, `spectreBend` and the bend
and darkening constants. `composite.frag` shows the bent, darkened scene and
`bloom_extract_raster.comp` thresholds the same value (DOOM-0550). Look
calls, not Workbench curves.

## Hand-written — `shown_emission.glsl`

DOOM-0511's `shownEmission`: how bright an emitter looks on screen, apart
from the light it casts. Above `kShownGlowMax` a surface shows its own
texture at that brightness, so a bright red light stays red. A liquid shows
its texture that way too, plus `liquid.glsl`'s share of its glow. A hand-tuned
look cap, not a Workbench curve.

## Hand-written — `emis_weight.glsl`

How much of a light texture's own pixel glows: `emissiveMask`, its display-encoded
twin `emissiveMaskShown`, and the `GLOW_WHOLE` flag bit. Both views use it, so a
lamp's lens glows and its rim does not. A look cut-off, not a Workbench curve.

## Hand-written — `lamp_gain.glsl`

DOOM-0867's lamp glow in the rasterised view: how a lamp tells the bloom pass how
much brighter it is than the screen can show. `kLampBloomShare` is a look call.
`haloAtDistance` dims a far light's halo in both views, so a far panel's strips
stay apart; `kHaloFullRange` is a look call too.
`tests/bloom_threshold_test.cpp` compiles this file as C++.

## Hand-written — `raster_lights.glsl`

The rasterised view's point lights: how a surface or a Thing reads the light grid,
each light's falloff, and how the sum is rolled off. `tests/light_glsl_test.cpp`
compiles this file as C++. The specs are `docs/specs/DOOM-0170-raster-performance-mode.md`
and `docs/specs/DOOM-0652-shared-light-grid.md`.

## Hand-written — `liquid.glsl`

How nukage, lava and goo puddles look in both views: the ripple, how smooth
they are to the highlight, and their glow. Look calls, not Workbench curves.
The spec is `docs/specs/DOOM-0183-glowing-wet-liquid.md`.

## Hand-written — `liquid_art.glsl`

DOOM-0860's `liquidArt`: a nukage or lava flat's own art, read without its
64-unit repeat showing. Same spec.

## Hand-written — `surface_detail.glsl`

DOOM-0273's read of a wall's or flat's derived surface map: `surfHas`,
`surfSample`, `surfRoughness`, and the height parallax (`surfParallaxUV`
stepped for the traced view, `surfOffsetUV` one sample for the rasterised
one). The maps come from `surface_derive.h`. `kSurfHeightScale` is a
look call, not a Workbench curve. The spec is
`docs/specs/DOOM-0273-solid-surface-detail.md`.

## Hand-written — `specular.glsl`

DOOM-0103's specular lobe: `specBrdf` (GGX × height-correlated Smith ×
Schlick, from the Workbench curves above) and `specOn`, the setting and
lava gate every caller checks first. `kSpecF0` and `kSpecRoughMin` are look
calls, not Workbench curves. `tests/specular_test.cpp` compiles this file as
C++ and checks it against the published formulas. The spec is
`docs/specs/DOOM-0103-specular-lobe.md`.
