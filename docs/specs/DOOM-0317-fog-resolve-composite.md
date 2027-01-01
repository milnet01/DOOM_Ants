<!-- ants-spec-format: 1 -->
# DOOM-0317 — Fog resolve, composite and the sky's fog (DOOM-0011 volumetrics, part 3 of 3)

Describes: current

**Status:** shipped. This document states the contract as the code stands.
**Kind:** doc.
**Source:** ROADMAP DOOM-0317 (the split the user approved on DOOM-0308).
**Pairs with:** DOOM-0310 (part 1, fog density), DOOM-0316 (part 2, fog light and liquid mist).

<!-- Layman: How the fog is worked out at a quarter of the cost, blended into the finished picture, and carried on into the sky behind it. -->

**Parent:** [DOOM-0011](DOOM-0011-volumetric-lighting.md) keeps the goal, the scope, the shared
invariants and the whole-feature speed gate. A bare §N here means this document; the others are
written with their id.

## Contents

- §1 Goal — §2 Where this sits — §3 The problem, and what the user decided
- §4 Design: 4.1 which pass does what · 4.2 the fog pass · 4.3 the upsample · 4.4 the fold ·
  4.5 the sky's fog · 4.6 the sky's optical depth
- §5 Data & resources — §6 Performance budget — §7 Build order, and captures — §8 Invariants —
  §9 Alternatives considered — §10 Settled and open questions — §11 What checks this —
  §12 Cross-doc impact — §13 Cold-eyes loop log

## 1. Goal

Say how the fog that parts 1 and 2 define reaches the screen: where it is marched, how a half-size
result becomes a full-size one, at what point it joins the picture, and how the sky behind the level
gets the same fog.

## 2. Where this sits

| Part | Owns |
|---|---|
| DOOM-0310 (part 1) | how thick the air is |
| DOOM-0316 (part 2) | what lights the air, and liquid mist |
| **DOOM-0317** (this, part 3) | half resolution, the upsample, the fold into the picture, the sky's fog |
| DOOM-0011 (umbrella) | goal, scope, speed gate, the march's step rule (its §4.2), the hell haze (its §4.5) |

**Ray-traced view only.** The rasterised view has no fog march; its fog is **DOOM-0238**'s.

**Invariants moved from the umbrella.** They are renumbered here. A citation of the old id or
section, in code or elsewhere, resolves by this table.

| DOOM-0011 | here | subject |
|---|---|---|
| §4.6 | §4.1 to §4.4 | half resolution, upsample, composite |
| §4.6a | §4.5, §4.6 | the sky backdrop |
| INV-4 | INV-1 | fog is a separate channel, folded in linear light |
| INV-10 | INV-2 | the sky's fog |
| Q4, Q6, Q9, Q14, Q18, Q24, Q24a, Q24b | §10 | the same ids |

## 3. The problem, and what the user decided

Three things make the fold hard:

- **Fog has no surface colour.** The denoiser works on light with the surface's colour divided out,
  and the composite multiplies it back. Fog sent that way would be tinted by the wall behind it.
- **A half-size fog image does not know where edges are.** Stretched plainly, it smears a far
  surface's thick fog over a near one.
- **The sky is never marched.** It has no hit distance, and it is stored ready for the screen, not as
  light. Without its own fog, distant mountains stay crisp behind a hazed level.

**Decided by the user:**

- 2026-07-24: the mountains fade into the haze.
- 2026-07-27: after the sky's path was lengthened, "the mountains now look much better in terms of
  mist / fog".
- 2026-09-25: the sky's fog takes the level's sky tint (DOOM-0310 Q32).

Everything else in §4 was settled by measurement or by the code.

**Out of scope:** the march itself, its density and its light.

## 4. Design

### 4.1 Which pass does what

| | Mode 4 (raw display) | Mode 6 (denoised play) |
|---|---|---|
| Surface fog marched | inside the trace, every pixel | in the fog pass, one pixel in four |
| Sky fog worked out | inside the trace, every pixel | inside the trace, one pixel in four |
| Stored | nowhere | `fogImg`, half size |
| Folded | `pathtrace.comp` | `svgf_composite.comp` |

Both hold the same two values: `inscatter` (rgb, linear light added by the air) and `transmittance`
(alpha, the share of what is behind that survives).

**The composite cannot work out fog itself.** It does not include `pt_common.glsl`, where the fog's
constants live. So the trace writes the sky's fog into `fogImg`, and the composite only reads.

### 4.2 The fog pass

Mode 6 splits the work in two, because a march inside the trace left three lanes in four idle.

1. **The trace** writes `fogImg` from the even/even pixel of each 2×2 block. A surface block gets its
   pending ray, `encodeFogRay`: the direction in rgb, and `min(tHit, kFogMaxDist) + 2` in alpha. A sky
   block gets finished fog (§4.5).
2. **The fog pass** is a second, half-size dispatch of `pathtrace.comp`, built as `kFogMode`, or as
   `kFogMistMode` on a level with liquid (DOOM-0316 §4.5). `resolveFog` marches each pending block and
   writes the fog over it.

Finished fog has alpha 0 to 1, so **alpha above 1.5 means the block still waits**.

- The pass runs only in mode 6 with fog on, behind a barrier after the trace.
- It dithers by the full-size pixel, `2 * block`, as mode 4 does.
- `tHit` is the whole length from the eye. Past a Spectre, both modes add the distance to the Spectre
  and march along the bent direction from the eye.
- With fog off, the trace stores (0, 0, 0, 1) for a surface, and nobody reads the image.
- `ClearSvgfHistory` clears `fogImg` to (0, 0, 0, 1), so an unwritten texel changes nothing.

### 4.3 The upsample

Fog texel `j` was marched at full-size pixel `2j`, a point sample and not a block average. So the
composite's pixel `p` reads at `p / 2`, with no half-pixel offset.

**Surface pixels** (`fetchFog`) blend the four nearest texels. Each weight is the plain bilinear one times
`exp(-d / kFogDepthSigma)`, where `d` is the distance between that texel's hit point and this pixel's. A
texel that saw the sky counts for nothing. The guide is the **world position** in `gpos`; its `w` is a
material id and says nothing about depth.

**Sky pixels** have no hit point, so they take the plain bilinear blend (`fetchFogBilinearPlain`). So
does a surface pixel whose four texels all saw the sky.

**Both clamp to `fogTexelHi`**, the last texel written this frame. A lowered render scale makes that
smaller than the image, and the rest holds an older frame.

`kFogDepthSigma` is declared in `svgf_composite.comp`, the one fog constant outside `pt_common.glsl`.

### 4.4 The fold

```glsl
L = L * transmittance + inscatter;     // linear light, before exposure and tone-mapping
```

- **A surface, mode 6:** after the composite has multiplied the colour back and added the specular
  light, the glow and the light-amp visor. The glow held back for bloom (`emisExcess`) is dimmed by the
  same transmittance.
- **A surface, mode 4:** after the glow, before `toneExposeEncode`.
- **The sky, both modes:** the stored sky is display-encoded. It is decoded with `srgbToLinear`, folded,
  then put through `toneExposeEncode`. Folded without the decode, the same fog came out about 2.5 times
  darker on the sky than on a wall.

**With bloom on**, a surface leaves the composite as linear light and `rt_tonemap.comp` encodes it later
(DOOM-0345). The fogged sky is still encoded in the composite, on both variants; DOOM-0345 INV-4 owns
that rule.

**With fog off** neither fold runs, so the sky goes to the screen as stored, with no decode and no
tone-map.

### 4.5 The sky's fog

A sky pixel is open air by definition, so it takes the full outdoor fog, worked out without a march:

```glsl
trans     = exp(-skyFogOpticalDepth(eye, dir, strength));                // §4.6
inscatter = kFogColor * fogMediumTint() * skyFogGain(dir) * (1.0 - trans);
```

`fogMediumTint`, and the `sunPhaseGain` inside `skyFogGain`, are the march's own. So the sky and a far wall
haze in one colour, at one brightness, and change together as the player turns.

**What the sky leaves out:**

| Left out | Why | What shows |
|---|---|---|
| wisps | a closed form needs smooth density, and billows at that distance are too small to see | none reported |
| the hell haze | it would bury the sky | a step at the skyline on hell levels |
| liquid mist | the closed form knows no map position | a step where misted wall meets sky (DOOM-0316 §4.6) |

**The old horizon band is off while fog is on.** `skyPanorama` mixes in a grey band below the horizon
(`skyHorizonHaze`) to hide the sky texture's edge. It is fixed to the screen and cannot agree with real
fog. With fog off it stays.

### 4.6 The sky's optical depth

`skyFogOpticalDepth` is the sum of two closed forms, one for each layer of DOOM-0310's outdoor fog,
times the fog dial. `h0` is the eye's height above `pc.fogFloorZ`, never below 0. `z` is the ray's
upward slope. Each layer's density at the eye is its own floor density, falling off with `h0`.

| | Looking up (`z > 0`) | Looking level or down |
|---|---|---|
| **aerial layer** | density at the eye × path, with `1/path = z/kFogPoolHeight + 1/kFogSkyDist` | exact: thicker as the ray falls to the layer's base, then constant out to `kFogSkyDist` |
| **floor layer** | density at the eye ÷ `(z/kFloorFogPool + 1/kFloorFogRange)`, exact | exact: the fall to the base, then a tail that fades with `kFloorFogRange` |

- **The path saturates softly.** `kFogSkyDist` is how far the layer reaches sideways, so a level ray gets
  that and a steep ray gets `kFogPoolHeight / z`. Adding the reciprocals joins the two with no kink. A
  `min()` in its place gave every pixel near the horizon one value, and the user saw the edge of that flat
  strip as "a hard cut off line".
- **Up and down meet at the horizon.** Both tend to the same value as `z` nears 0.
- **Two quotients lose their precision**, and each has a series for that spot: the aerial one near the
  horizon, and the floor one where the slope down is `kFloorFogPool / kFloorFogRange`, which is well
  inside the view.
- **The floor layer is needed.** Without it the sky is clearer than the foot of the wall below it.
- `kFogSkyDist` equals `kFogMaxDist`, so the skyline never passes through more air than the furthest wall
  the march covers.
- The function sits in `pathtrace.comp`, not `pt_common.glsl`: it reads the push block, and the light bake
  includes that header.

**Accepted error.** Between the horizon and straight up, the soft path is shorter than the exact one over
`kFogSkyDist`, by 23 % at most, so the aerial haze there is a little thin.

**A change to `kFogBaseDensity` moves the mountains too.** `kFogSkyDist` cancels it only close to the
horizon. `kFogPoolHeight` is the lever for how fast the sky clears with height.

## 5. Data & resources

| Item | Where | Holds |
|---|---|---|
| `fogImg`, RGBA16F | set 2 binding 9 in `pathtrace.comp`, set 0 binding 9 in `svgf_composite.comp` | inscatter and transmittance, or a pending ray |
| fog dial | `misc6.z` in the trace, `misc3.y` in the composite's own push block | 0 is off; DOOM-0011 INV-5 owns the pair |

- **Memory:** 8 bytes for each 2×2 block. The image is half the denoiser images' size, rounded up.
- No image, binding or push lane beyond these.

## 6. Performance budget

No budget of its own. The whole fog is held to DOOM-0011 §6's gate, and the fog pass's own timings are in
DOOM-0316 §6. The trace's timer covers the fog pass too.

**Keep the march out of the trace in mode 6.** A value held across the march's loop raises the whole
trace's register use, whether fog is on or off (DOOM-0316 §6).

## 7. Build order

None: all of it is built.

### 7.1 Captures

Capture in the traced view with `-inspect -freeze -devshot` and a throwaway `-config` that sets
`rt_fog 3`.

- **Skyline and mountains:** the E1M1 slime courtyard, `-warp 1 1 -warpto 1866 -3221 45`. Look for a line
  where the sky meets a wall, and a flat strip along the horizon.
- **Red sky:** E3M1, `-warpto -600 576 300`. The sky's fog and the ground's are both red.
- **Fog off:** the same spots with `rt_fog 0`, against a build without the change. They must match.

## 8. Invariants

Numbered from 1; §2 maps the umbrella's old ids.

- **INV-1** — Fog never enters the denoised light. It is folded after the surface's colour is multiplied
  back, in linear light, before exposure and tone-mapping, on surfaces and sky alike.
  *Test:* read `svgf_composite.comp`'s `main`: the surface fold follows `L = albedo * illum`, and the sky
  branch calls `srgbToLinear` before its fold. In `pathtrace.comp`, no store to `gillum` reads fog.
  *Breaks when:* fog is added to `illum`, or the sky is folded while still display-encoded.

- **INV-2** — A sky pixel gets fog from the closed form alone, in both modes, with the march's own tint and
  sun gain. It reads no wisps, no hell haze and no liquid mist.
  *Test:* `tests/shader_guards_test.cpp` for the shared terms; and
  `sed -n '/^float skyFogOpticalDepth/,/^}/p' linuxdoom-1.10/shaders/pathtrace.comp | grep -cE 'wisp|misc6\.w|uLiquidAir'`
  → 0.
  *Breaks when:* one mode gets its own formula, or the march's tint changes and the sky's does not.

- **INV-3** — The sky's optical depth is smooth in the view direction: no clamp on the upward path, and the
  two halves meet at the horizon.
  *Test:* `sed -n '/^float skyFogOpticalDepth/,/^}/p' linuxdoom-1.10/shaders/pathtrace.comp | grep -v '//' | grep -c 'min('`
  → 1, the downward half's, whose remainder is added back. By eye, §7's skyline capture.
  *Breaks when:* a `min()` caps the upward path, or one half changes without the other.

- **INV-4** — In mode 6 the trace never marches fog. It leaves a pending ray, and the fog pass resolves every
  pending block before the composite reads it. The pass runs in mode 6 with fog on, and at no other time.
  *Test:* `tests/shader_guards_test.cpp`: `shadeFeed` does not call `marchFog`, the dispatch sits behind the
  barrier and the gate, and the length goes out and comes back with the same offset.
  *Breaks when:* the offset changes on one side, or the composite reads a ray's direction as fog.

- **INV-5** — The upsample reads only texels written this frame.
  *Test:* `tests/shader_guards_test.cpp`: `fogTexelHi` uses the frame's size, and no fetch clamps to the
  image's.
  *Breaks when:* the render scale drops, and the right and bottom edges show an older frame's fog.

- **INV-6** — A surface pixel takes no fog from a texel that saw the sky, unless all four did.
  *Test:* read `fetchFog`: a texel with `gq.w < 0.0` is skipped, and the fallback needs a weight sum of
  almost 0.
  *Breaks when:* the guide reads `w` as a depth, or the skip goes, and a pale fringe hugs every outline
  against the sky.

## 9. Alternatives considered

- **Fog inside the denoised light.** The composite would multiply it by the wall's colour.
- **The denoiser's own spatial passes for the fog.** More work for a channel the guided blend already keeps
  clean.
- **Full-size fog in mode 6.** Four times the marching for a soft effect.
- **Half-size fog in mode 4.** It has no upsample of its own, and it is a check view.
- **A fixed distance for the sky.** Every sky pixel then takes the same haze, and no mountain can rise out
  of the mist.
- **Marching the sky.** The closed form gives the same answer with no loop.
- **The fog's constants in the composite.** Two copies would drift apart.

## 10. Settled and open questions

The ids are the umbrella's, since the shaders cite some of them.

| # | Question | Answer |
|---|---|---|
| Q4 | Does mode 4 march at full size? | Yes |
| Q6 | Guided blend, or the denoiser's spatial passes? | Guided blend; go further only if the fog is seen to crawl |
| Q9, Q24b | In which colour space does the sky take fog? | Linear: decode, fold, encode (§4.4) |
| Q14 | Does the old horizon band double the haze? | It is off while fog is on (§4.5) |
| Q18 | Half or full size in mode 6? | Half |
| Q24 | Does thicker fog cost the mountains? | Yes (§4.6); the raise that asked was reverted |
| Q24a | Why were the mountains clearer than the walls? | The sky had a wall's distance; it now has its own path (§4.6) |
| **Q33** | Should a sky pixel next to an outline ignore texels that saw a surface, as INV-6 does the other way round? | **Open: DOOM-0864.** Today it blends them in, so a thin strip of sky along the outline takes the wall's fog |

## 11. What checks this

| Rule | What catches a breach |
|---|---|
| INV-1 | **nothing automatic** — read by diff |
| INV-2 | `tests/shader_guards_test.cpp`; the command in §8 |
| INV-3 | **nothing automatic** — the command in §8, and a capture |
| INV-4, INV-5 | `tests/shader_guards_test.cpp` |
| INV-6 | **nothing automatic** — read by diff |
| The fogged sky keeps its encode (§4.4) | DOOM-0345 INV-4's own check |

## 12. Cross-doc impact

- **DOOM-0011** §4.6 and §4.6a, INV-4, INV-10 and the questions in §2's table become pointers here.
- **DOOM-0310** and **DOOM-0316** point here where they named part 3.
- `docs/standards/renderer.md` keeps the push-lane table; nothing in it moves.

## 13. Cold-eyes loop log

Rows live in [the review record](../reviews/DOOM-0317-fog-resolve-composite-loop-log.md).
