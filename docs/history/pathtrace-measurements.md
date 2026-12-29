# pathtrace.comp and pt_common.glsl — measurement history

Genre: record

Why parts of `marchFog` in `linuxdoom-1.10/shaders/pathtrace.comp`, and the fog
constants in `linuxdoom-1.10/shaders/pt_common.glsl`, read the way they do: the A/B measurements
and defect stories behind them. Nothing here is a rule; the shaders' comments
state what is true now.

Each section is the comment as it stood in the shader before DOOM-0694 or
DOOM-0773 moved it here, verbatim.

## The fog phase normalisation (marchFog)

```glsl
    // The phase's forward gain, evaluated once: it depends on the VIEW ray and the sun, and
    // both are constant along the march.
    //
    // NORMALISED by 4*PI, and that factor is load-bearing. fogPhaseHG integrates to 1 over
    // the sphere, so its isotropic value is 1/(4*PI) = 0.0796 -- feeding it in raw (as the
    // implementation plan's sketch did) would have scaled L1c's signed-off fog brightness
    // down by 12.6x and read as "the fog went out", not as "the fog gained direction".
    // Normalised, g = 0 reproduces L1's flat term EXACTLY, and the shipped g = 0.40 spends
    // that same energy directionally: 3.89x looking into the sun, 0.67x across it, 0.31x
    // with it behind you.
```

## The goo profile loses its tint (DOOM-0330)

```glsl
    // DOOM-0330: the goo profile keeps its DENSITY here and has LOST its TINT, and the
    // asymmetry is the whole point. Both were keyed on the primary hit, which is §4.5's
    // declared relaxation -- but only the tint is visible enough for that to matter.
    //
    // Measured (E1M1 sector 0, `-warpto 1400 -3300 0`, rt_fog 2, three build A/Bs): with
    // kGooTint applied, a pool pixel's ENTIRE march returns green in-scatter, including the
    // air nowhere near the goo. Green is the tint's strongest channel (0.85), so the green
    // added almost exactly replaces the green the surface loses to extinction -- pinned at
    // 182 at the near edge and 182 at the far edge, while red and blue faded 109->150 and
    // 96->144 across the same span. The pool was fogged correctly the whole time; it was
    // fading into GREEN rather than grey, at a hue too close to its own to read as a fade.
    // Dropping the tint lands the pool within ~5 levels of the stone rim beside it at the
    // same distance (172,182,169 vs 177,180,172), and the user signed that off on hardware
    // from a real sightline.
    //
    // The density stays because the same A/B says it is NOT the defect -- forcing areaMult
    // to 0 moved the colour by one level -- and L4 added it deliberately so a goo room reads
    // thicker. Keyed on the hit it is still wrong in principle; it is just not wrong enough
    // to see, so it waits for the per-cell grid rather than being deleted on suspicion.
    //
    // This is HALF the fix. The tint is not gone for good: DOOM-0330 restores it as a
    // property of the AIR (a per-cell goo-ness grid sampled per march sample, the way
    // uSeepField already answers "is there sky above this XY"), which is what makes goo
    // light the fog AROUND it -- the glow the user actually asked for and which keying on
    // the primary hit could never produce. Do not re-add kGooTint here.
```

## The cloud's ground height (DOOM-0011 L3)

```glsl
    // DOOM-0011 L3, corrected 2026-07-27. The cloud's ground height USED to come from the
    // primary hit -- hitP.z when the hit faced up, else the camera's floor. That is the
    // defect the user photographed: standing on a ledge above a courtyard, every wall pixel
    // referenced the LEDGE (so its cloud sat high and hazed the walls) while every floor
    // pixel referenced the COURTYARD (so its cloud sat low, and the eye looked down over the
    // top of it and collected almost nothing). Two clouds, at two heights, in one view --
    // "a cloud on some surfaces, not all". The air at a point in space cannot depend on what
    // the ray eventually hits, so the reference is now chosen per SAMPLE POSITION:
    //   - open sky  -> pc.fogFloorZ, one altitude for the whole level (RB_BuildLevelMesh:
    //                  the lowest floor under open sky). A real fog bank has an altitude,
    //                  not a per-pixel one. Stand on a high ledge and you now correctly look
    //                  down onto the top of it.
    //   - roofed air -> the floor under the CAMERA. Still a per-frame constant, so the
    //                  invariant holds; a global altitude would be wrong indoors, where
    //                  rooms sit hundreds of units above and below the outdoor ground.
```

## The non-uniform march (DOOM-0011 Q26)

```glsl
    // DOOM-0011 Q26. The march is NOT uniform: sample i sits at t = tMax * s^2 with
    // s = (i + jitter)/N, and carries the substitution's Jacobian dt = 2 * tMax * s / N.
    // Quadrature error scales as (sample spacing / the density's e-fold RANGE), so a
    // uniform march spread over 2048 units cannot resolve a layer that lives in the first
    // few hundred -- measured on the exact integral, a 128-unit range bands at 17% mean /
    // 37% peak with 24 uniform samples, and STILL at 6%/13% with 64 (2.7x the up-rays for
    // no fix). Bunching the same 24 samples near the camera costs nothing and takes that
    // 128-unit case to 0.19%. Verified against the layer it is NOT for: the general fog is
    // near-uniform out to 2048 and might have been starved at distance, but comes out
    // BETTER at the shipped High density (10% vs 15%) and ~0.5% worse at the thinnest.
    // The Jacobian is load-bearing -- drop it and every sample is weighted as if the march
    // were still uniform, which silently rescales the whole fog rather than erroring.
    //
    // DOOM-0295: the torch term (L3) is the one part of the loop NOT evaluated per sample.
    // It is computed once per PAIR of samples and spent on both -- see the `i & 1` block
    // below -- so this carries it across the odd sample.
```

## The seep-field tap (DOOM-0276, DOOM-0289)

```glsl
        // §4.3a open-sky exposure standard. Both facts this sample needs -- IS there sky
        // above it, and how far is it from outdoor air -- ride the same seep field, so
        // this is ONE bilinear tap and no rays at all.
        //
        // DOOM-0276 put the .g channel here. Until 2026-07-27 `openSky` was a shadow ray
        // fired straight up per sample, and that ray was the single most expensive thing
        // in the fog: 24 samples x every fog pixel, measured at ~7.9 ms of an 8.4 ms
        // feature. It was also 3-D work on a 2-D question -- vanilla DOOM is flat-mapped,
        // R_PointInSubsector takes (x, y) alone and yields exactly one ceilingpic, so
        // "is there sky above this XY" is a pure function of XY and the field already
        // knows it. Cost of the swap: the roofline follows the 64-unit grid instead of
        // the wall, so it lands within half a cell of the real one.
        //
        // The mask MUST be its own channel. `d == 0` does mean outdoor, but a ROOFED cell
        // one step inside a doorway also carries a near-zero `d` (the portal it walks to
        // is seeded at zero), so any `d < eps` test would put the full outdoor bank inside
        // the first room behind every door.
        //
        // DOOM-0289 widened this tap from .rg to the whole vec4 and renamed the local:
        // `seep` shadowed the SeepXform block instance of the same name, so the rename is
        // part of the edit rather than cosmetic.
```

## The sun ray (DOOM-0289)

```glsl
        // DOOM-0011 L2: the sky term gains a DIRECTION. Whether the sun reaches this
        // sample decides whether it gets the directional share on top of the ambient; the
        // two shares sum to 1, so this REPLACES L1's flat ambient (spec §4.4(a) -- adding
        // a second full-strength term would in-scatter the sky twice) while still leaving
        // shadowed air lit, which is what an overcast sky does. See kSkyAmbientFrac.
        // L3 adds torch contributions to Ls here.
        //
        // DOOM-0289: the sun ray is gone. Visibility is the clearance INTERVAL baked at
        // level load (spec §4.4's 2026-07-30 amendment, INV-13) -- an interval and not a
        // threshold because in ROOFED air rising clears the wall ahead but meets the
        // ceiling above, and roofed air inside a doorway is where the shafts are. Same
        // bilinear tap that already answered openSky; no ray, no second lookup.
        //
        // The `|| openSky` is NOT slack. zHi is clamped at build time to the cell's own
        // ceiling to keep the field's dynamic range bounded, and in an OPEN-SKY cell that
        // ceiling is a sky plane, not a barrier -- a ray toward a distant wall passes
        // hundreds of units above a courtyard's sky flat. Without this term every such
        // sample fails the test and a horizontal seam appears across outdoor fog at the
        // sky-plane height, in exactly the shafts this task must leave unchanged.
```

## The torch term at half rate (DOOM-0295)

```glsl
        // DOOM-0011 L3: the torches. A plain ADDEND, with no indoor weighting of any kind
        // -- see kFogLightsPerCell on why the "faint outdoors, strong indoors" the user
        // asked for is a consequence of this line being an addition rather than a curve
        // written into it. Unlike the sky term this one is NOT tinted by kFogColor: a
        // torch has its own colour (the emitter's Le) and painting it near-white would
        // throw that away.
        //
        // DOOM-0295: evaluated at HALF the march's rate -- once per pair of samples, at the
        // pair's MIDPOINT, and spent on both. L3 measured 1.15 ms of megakernel at this spot
        // and the 2026-08-02 shaderstats A/B ruled out the two mechanisms that would have had
        // a free fix in them: the feature costs zero registers (96 VGPRs, 0 spilled, both with
        // it and without) and zero occupancy (the same subgroups/SIMD either way). What is left is plain issue cost -- ~100 VALU and 4 vector loads,
        // paid 24 times because the march loop is not unrolled -- so the only lever left is to
        // pay it fewer times.
        //
        // Halving the rate is safe HERE and would not be for the density terms above, which is
        // why this line moved and they did not. The torch term is the SMOOTH one: a windowed
        // inverse square whose peak is already capped by kTorchSoftR2. The density it
        // multiplies carries every sharp feature in the model (wisps, the floor layer's knee,
        // the seep grade at a threshold) and still gets every sample. Two things in the torch
        // term are NOT smooth and are tolerated rather than overlooked -- the cell's light LIST
        // changes at a fogLightCell boundary, and the phase argument swings fast on a ray that
        // passes close to a lamp. Both are sub-pixel-jittered by `jitter` and land in the
        // denoiser's input, which is where the measured error stayed: worst pixel 10/255,
        // against -shotcompare's kGoldenMAE bar of 3.0 mean.
        //
        // MIDPOINT rather than the pair's first sample, which is the whole reason this is a
        // quadrature change and not a bias: holding the even sample's value across both would
        // shift every torch shaft half a sample step toward the camera. Sampling the midpoint
        // is the standard second-order rule -- same error order as interpolating the two ends,
        // for one evaluation instead of two and no lookahead. `jitter` is inside sMid, so the
        // pair boundaries move per pixel exactly as the sample positions do; any residual
        // stepping lands as noise the denoiser already eats, not as a fixed ring. Second-order
        // holds where the pair's two dt weights are close, which is everywhere except the first
        // pair or two -- dt grows with s, so the near-camera pairs are weighted forward of their
        // midpoint. That is exactly the band the measured difference landed in, and it is why
        // the claim is "second order in s", not "exact".
        //
        // Index-space midpoint (i + 0.5), NOT the midpoint in t. The quadrature lives in s and
        // the Jacobian above converts it, so halving in s is what keeps the weighting right.
```

## The sky's ambient share (pt_common.glsl kSkyAmbientFrac)

```glsl
const float kSkyAmbientFrac  = 0.65;             // DOOM-0011 L2: how much of the sky's in-scatter is
                                 // AMBIENT (reaches air the sun cannot) vs DIRECTIONAL (only air with
                                 // an unoccluded sun ray). The two shares sum to 1, so the total energy
                                 // is L1c's and only its DISTRIBUTION changes; at 1.0 this term is
                                 // exactly L1c's flat ambient again, which is the falsifier.
                                 // Why not 0.0, which is what the plan's L2 sketch specified: a pure
                                 // directional term makes every sample the sun cannot see BLACK, and
                                 // indoors no sample can, so the whole Silent Hill haze the user signed
                                 // off on 2026-07-30 vanishes. Measured at the E1M1 spawn: mean frame
                                 // brightness fell 60.6 -> 17.9 (a 3.4x darkening) and the fog was
                                 // simply gone. The plan's "it must REPLACE or the sky is counted
                                 // twice" is sound about energy and wrong about the sky: it models the
                                 // sky as a sun DISC, while the art direction is an OVERCAST dome that
                                 // lights fog from every direction at once. Splitting the same energy
                                 // keeps both -- shadowed air stays milky, sunlit air gains the shaft,
                                 // and the beam reads as CONTRAST rather than as black-vs-white.
                                 // Raise toward 1.0 for flatter, more overcast air; lower toward 0.0
                                 // for a hard-edged clear-sky beam.
```

## The torch in-scatter gain (pt_common.glsl kTorchShaftStrength)

```glsl
// DOOM-0011 L3: static-emitter in-scatter gain. The plan carried 1.0 as a placeholder;
// this is what the arithmetic gives once the buffer's units are settled.
//
// SET AGAINST THE MEDIAN LIGHT, NOT THE BRIGHTEST -- and that was learned the expensive
// way. The bake stores radiant INTENSITY (Le x emitting area), and on E1M1 those run
// 0 .. 7987 median .. 83741: one lava-lit cluster is seventeen times a typical wall panel.
// Tuning against the maximum put the whole feature at the measurement noise floor (an A/B
// against the same build with this constant at 0 scored MAE 0.001/255 -- i.e. nothing) and
// a 1000x gain then proved the term was wired all along, just invisible on every ordinary
// light in the map. The median is the number a player sees.
//
// So: peak at the lamp = intensity/kTorchSoftR2 = 7.8 for a median light, times the phase
// (1.0 isotropic, 3.9 looking into it). The constant is 0.55 / (7.8 * 1.5), which put that
// peak at about 4x the sky's indoor in-scatter floor (kSkyAmbientFrac * kIndoorSkyLight *
// kFogColor * kSkyShaftStrength) when kSkyShaftStrength was 0.85: a floor of 0.137. At 0.55
// (DOOM-0536) the floor is about 0.089, so the peak is about 6x it. It was left there: the
// user asked for dimmer sky fog, not dimmer torches.
```

## The wisp speed and direction (pt_common.glsl kWispVel1, DOOM-0300)

```glsl
// DOOM-0300, and both halves of it are measurements rather than taste.
//
// SPEED. Silent Hill 2's fog was captured in PCSX2 (two scenes, the forest path) and its
// frame-to-frame change measured after a 12 px Gaussian blur, so grain could not flatter
// it: 82-84 % of the life in that fog is large-scale billowing, and it restructures
// completely in under ~2.2 s. Ours drifted 8 units/s across a 192-unit noise cell, so one
// cell took 24 s -- an order of magnitude too slow. The modulation was always there (the
// wisps swing the torch glow ~12.5 %), it just arrived far too slowly to read as weather,
// which is why the glow looked like a painted patch over fog that was moving. 15x puts one
// cell at ~1.5 s. Free: these are constants inside a lookup already being sampled.
//
// DIRECTION. The same capture found SH2's fog does NOT translate -- a +/-12 px best-shift
// search over consecutive frames explained 0 % of the change in one scene and 1 % in the
// other. There is no wind; it dissipates and reforms where it stands. So the two octaves
// are EXACTLY opposed, and their sum is identically zero -- at any speed, and under any
// rotation, which is what lets DOOM-0300's per-level heading be applied safely. What the
// eye sees is the beat between two counter-moving patterns of different frequency, and a
// beat has no direction to follow. Rolling the two vectors independently would break the
// cancellation and reintroduce exactly the net wind the reference does not have.
```

## The seep re-tune (pt_common.glsl kSeepMax, kSeepFalloff, DOOM-0281)

```glsl
// DOOM-0281 re-tune (2026-07-27), after the re-flood shipped and the fog still did not
// read as coming in. The mechanism was firing -- the play log shows the field going
// 835 -> 715 sealed cells as walls opened -- so the fault was entirely in these two
// numbers, and both were wrong in the same direction:
//
//   kSeepMax 0.5 put a 2x density STEP at every threshold. Air standing in a doorway
//   is outdoor air; capping it at half the outdoor density means fog visibly halves
//   the instant it crosses the opening, which is the opposite of seeping through it.
//   0.9 leaves a slight lip (a room is still not a courtyard) without the cliff.
//
//   kSeepFalloff 192 killed the grade within two door-widths: 21% of outdoor density
//   at 192 units in, 11% at 384, indistinguishable from a sealed room by ~600. A
//   player standing back in a room -- which is where players stand -- saw nothing.
//
// INV-12 is untouched, and by construction rather than by luck: dMax below is defined
// as 8 x kSeepFalloff, so the sealed/unreachable sentinel scales with the falloff and
// a sealed room stays exactly 8 e-folds out, i.e. at the kIndoorFogScale floor,
// whatever this number becomes.
```

## The fog bank's height at a roof edge (marchFog)

```glsl
        // The bank's height follows the seep grade too. A step here cut the fog off in a
        // straight wall under every roof edge, because density at eye height differs about
        // sevenfold between the two heights. Graded, the bank spreads under the roof and
        // settles to the shallow cloud deep inside; a sealed room reads dMax, so seepT is
        // about 0 and it keeps that cloud (INV-12). Squared so the height falls twice as
        // fast as the density's own grade: with plain seepT a whole roofed room next to
        // an opening washed out.
```

## The torch term at half rate: the spec's account (DOOM-0295)

This stood in `docs/specs/DOOM-0011-volumetric-lighting.md` §4.4 until 2026-12-29, when the
term went to a quarter of the march's rate. Verbatim:

**2026-08-02 amendment (DOOM-0295) — the torch term is integrated at HALF the march's
rate.** The change is one of *rate only*: `torchInscatter` is called once per **pair**
of march samples instead of once per sample. Selection, occlusion and tinting are exactly
as §4.4(b) above describes them and are untouched here. Implemented in `marchFog`
(`pathtrace.comp`, the `if ((i & 1) == 0)` block inside the `kFogSteps` loop).

The evaluation point is the pair's midpoint **in index space** (`i + 0.5`, with
`jitter` inside it, so pair boundaries move per pixel exactly as the sample positions
do), and the result is spent on both samples of the pair — except where the
`trans < 0.003` early-out ends the loop on an even `i`, which spends that midpoint
once. That case is worth ~0.3% of the ray by construction. Density, the seep grade and
the sky term are untouched and still get every sample.

**`kFogSteps` parity is NOT a precondition — the code removes the need for one.** On an
odd count the final even index has no partner, and offsetting it by half a step can
sample past `tMax` (whenever `jitter > 0.5`); the shipped expression drops the offset
for that index instead. Stated because §4.2 once scheduled `kFogSteps` 24 → **~40** at L1c
(since reverted) and "~40" invites an odd value, so the natural reading of a pairing scheme is that it
constrains the retune. It does not.

Why this term and not the others: it is the smooth one. A windowed inverse square whose
peak is capped by its softening radius (32 units or more) has no
feature finer than that radius, while
the density it multiplies carries every sharp thing in the model — the wisps, the floor
layer's knee, the seep grade at a threshold. Two things in the torch term are **not**
smooth, and are tolerated rather than overlooked: the cell's light **list** changes
discontinuously at a `fogLightCell` boundary, and the phase argument swings fast along a
ray that passes close to a lamp, which can be well inside 32 units. Both are jittered
per pixel and land in the denoiser's input, which is where the measured error stayed.

Midpoint rather than the pair's leading sample, because holding the leading value would
shift every shaft **half a sample step** toward the camera; the midpoint rule is
second-order, the same error order as interpolating both ends, for one evaluation
instead of two. Second-order **in `s`**, and only where a pair's two `dt` weights are
close: `dt = 2·tMax·s/N` grows with `s`, so the first pair or two are weighted forward
of their midpoint. That is the near-camera band — and near-camera and near-floor are the
same pixels from this viewpoint, which is exactly where the measured difference landed.
The claim is second-order, not exact.

Measured on an RX 6600 (Mesa 26.1.5), E1M1 nukage courtyard (`-warpto 1866 -3221 45`),
Ultra RT with HD art, 50% scale, `-noinput`, three runs of 21 samples each per build,
medians, idle machine. The floor build sets `kTorchShaftStrength = 0.0`, which makes the
whole torch loop dead code and is therefore a true feature-off floor, not a gain of zero
— **confirmed rather than assumed**, since this feature already has one falsified compiler
assumption on its record: `RADV_DEBUG=shaderstats` shows the floor build 640 bytes and 124
instructions smaller (28300 → 27660, VMEM 159 → 155), which is the loop leaving.

| `rt_fog` | before | after | floor | L3 before → after |
|---|---|---|---|---|
| `3` High | 15.29 ms | 14.97 ms | 14.14 ms | **1.15 → 0.83 ms** |
| `1` Low — **the shipped default** | 15.31 ms | 14.96 ms | — | **0.35 ms** recovered |

All figures are the megakernel pass alone, not whole-frame. Whole-frame went 38 → 39 fps
at High, which is a rounding step on a 0.32 ms saving and is quoted only so the order of
magnitude is visible. The High "after" re-measured at **14.96 ms** once the `kFogSteps`
parity guard landed — inside the 0.02 ms run-to-run agreement, i.e. the guard is free —
and 14.96 is the shipped build.

The saving holds at the shipped default and is marginally *larger* there, which is the
opposite of the intuition and worth recording: thinner fog never trips the
`trans < 0.003` early-out, so more samples run and there are more evaluations to halve.

**Halving the evaluations recovered 28%, not 50%, and the gap is the point.** L3's
1.15 ms is not purely per-evaluation cost: the floor build deletes the whole term, while
a rate halving keeps the `Ls += torchPair` addend on *every* sample, keeps the carried
register, and still makes half the buffer reads. Anyone applying this trick to another
term should predict ~28%, not ~50%, or they will over-promise by 1.8×.

**Which of 1.05 / 1.55 / 1.15 ms is L3's cost?** All three, in different contexts, and
the spec should not be the one record that omits the reconciliation. `1.05 ms` is
DOOM-0295's original headline, taken at a lighter viewpoint; `1.55 ms` is the same term
at this courtyard *before* the phase-function rewrite landed; `1.15 ms` is here and now,
after it. The ROADMAP bullet and `torchInscatter`'s comment both carry this; now so does
this spec.

Look A/B at 3840×2160, ripple clock pinned with `-rippletime 8`: MAE **0.055/255**,
worst pixel **10/255**, measured over the 99.6% of the frame a same-build control pair
holds stable (the excluded remainder is sprite animation on the game clock, plus the fps
readout). Control MAE is 0.0041/255, so the change is 13× the noise floor — and **55×
under `-shotcompare`'s `kGoldenMAE` bar of 3.0** (`kGoldenMAE` in `r_vulkan.cpp`), which is the
gate that decides whether a look change is acceptable. It is confined to near-floor fog,
mottled rather than banded. `-rtverify` INV-6 is identical either side (0.1091%, bar
0.50%), as it must be: this touches no direct-lighting path.

## The wet sheen that could not be seen (DOOM-0183 §4.4, replaced 2026-12-29 by DOOM-0538)

Measured by arithmetic, not by eye. The view is level and shows at most about
37° below it, so at a level floor `dot(n, V)` is at most about 0.6, and the
steepest ripple lifts it to about 0.75. Raised to `kWetSheenPower` 48, that is
about one millionth of full brightness. The old section, whole:

### 4.4 Wet sheen — a direct-light specular (no reflection rays)

The tracer has no specular term. Rather than pull in DOOM-0103's general GGX lobe
(F0/VNDF/MIS — a whole feature), this adds a **narrow, gated, direct-light**
highlight — the honest "cheap win":

- **Trigger:** a **nukage** hit (the liquid bit, §4.2) **or** a **goo puddle**
  (the DOOM-0181 goo-stain mask, §4.6). Lava and every other surface get no sheen.
- For a triggered hit, add a **Blinn-Phong-style specular** term: `spec =
  kWetSheenStrength · pow(max(dot(n, H), 0), kWetSheenPower)`, where `H` is the
  half-vector between the view direction and the **dominant light direction**, and
  `n` is the *rippled* normal (§4.5, nukage only — a puddle uses its un-rippled
  normal, §4.6). It is a highlight of *actual light sources* (flashlight, nearby
  lamp/emitter, muzzle) — **not** a mirror of the room. No reflection ray is cast
  (INV-3).
- **Dominant-light choice is an implementation decision** (Q2): the simplest cut
  is the **flashlight** (always present, reliable in dark goo rooms) plus the
  muzzle flash; a fuller cut sums the sheen over the NEE-sampled lights. Start with
  the dominant light; widen only if it reads sparse.
- Computed in the mode-4/6 block (where `mc.flags` is in scope) and added
  **after** `shadeSurface`, so it does not perturb diffuse GI and stays out of the bake.
- **Tightness/strength are compile-time `const`s** (`kWetSheenPower` high = a small
  sharp glint; `kWetSheenStrength` its brightness). Must respect the PBR-Neutral
  tonemap headroom so a glint reads bright without blowing to a white disc (Q7).
- **Fallback (drop-clean):** the sheen is the engine's *first* specular term, with
  no prior strength to inherit and a real tonemap blow-out risk (Q7). If it cannot
  be made to read bright-without-clipping, it **drops** without affecting the glow
  (§4.3, permanent) or the ripples (§4.5) — mirroring the L5 puddle drop path.

## The flat glow of a pool (DOOM-0302, replaced 2026-12-29 by DOOM-0860)

The trace showed a pool as one constant colour from 2026-08-02. The proportional
variant this comment rejects scaled that colour by the art's brightness, so the
art's own colours never showed and its dark blobs stayed dim. DOOM-0860 shows the
art itself and adds a share of the constant glow under it. The user asked for that after seeing the two views side by side: the
constant colour hid the art. The comment above `emisWeight`, whole:

```glsl
// DOOM-0302: how much of a material's Le this texel emits.
//
// DOOM-0084 localises self-emission to the BRIGHT texels of a surface, so a lamp glows
// from its lit top and not its dark metal stand. That is right for a lamp and wrong for
// a liquid: NUKAGE/LAVA flats are mottled, so the dark blobs of the texture fell below
// EMIS_MASK_LO and emitted NOTHING while the bright ridges emitted the full Le. A pool
// therefore glowed in patches that read as point lights scattered over it (user report,
// 2026-08-02) rather than as one sheet of glowing sludge.
//
// A liquid is the one case where the material Le is not derived from the texture at all
// but forced to a constant by name (kNukageLe / kLavaLe), so there is no dark-stand
// problem to solve and the whole surface emits evenly.
// A liquid emits FLAT, not proportionally to its own texel. A proportional variant was
// built and captured first, on the theory that only the mask's dead zone was at fault:
// smoothstep(0, HI) instead of smoothstep(LO, HI), so dark sludge emits less but never
// nothing. It did NOT fix the report -- NUKAGE's flat is mottled deeply enough that
// tracking its albedo at all reproduces the same field of dark blobs, just dimmer. The
// patchiness is the TEXTURE, so any texel-dependent weight keeps it and only a constant
// removes it. Recorded because it is the more conservative fix and it looks correct
// right up until you capture it.
// DOOM-0511: a liquid's weight is NEGATIVE (-1). The sign carries "show this glow flat"
// to shownEmission (formulas/shown_emission.glsl) through galbedo.a, where the
// composite cannot see MatCtrl.
```
