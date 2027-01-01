<!-- ants-spec-format: 1 -->
# DOOM-0316 — Fog light sources and liquid mist (DOOM-0011 volumetrics, part 2 of 3)

**Status:** built, and within its speed budget (§6). The user kept the look as built (§10).
**Kind:** implement.
**Source:** ROADMAP DOOM-0316 (the user's requests of 2026-08-04, and the split approved on DOOM-0308).
**Pairs with:** DOOM-0310 (part 1, fog density).

<!-- Layman: Green slime and lava will have their own coloured mist hanging over them, and water will have plain mist, wherever you look from. -->

**Parent:** [DOOM-0011](DOOM-0011-volumetric-lighting.md) keeps the goal, the scope, the shared
invariants and the whole-feature speed gate. A bare §N here means this document; the others are
written with their id.

## Contents

- §1 Goal — §2 Where this sits — §3 The problem, and what the user decided
- §4 Design: 4.1 the two sources · 4.2 the sky and its shafts · 4.3 the fog-light bake ·
  4.4 the liquid table · 4.5 the liquid-air field · 4.6 its density · 4.7 its tint · 4.8 its glow
- §5 Data & resources — §6 Performance budget — §7 Captures — §8 Invariants —
  §9 Alternatives considered — §10 Open questions — §11 What checks this —
  §12 Cross-doc impact — §13 Cold-eyes loop log

## 1. Goal

Say what lights the fog in the ray-traced view, and give each liquid its own air: thicker mist over
slime, lava and water, coloured over slime and lava, decided by where the air is and not by what the
player looks at.

## 2. Where this sits

| Part | Owns |
|---|---|
| DOOM-0310 (part 1) | how thick the air is (σ), the seep field's grid and its `.r`/`.g`, the wisps, the fog's base colour |
| **DOOM-0316** (this, part 2) | what lights the air: the sky term, the sun interval (`.b`/`.a`), the fog-light bake; and liquid air |
| DOOM-0317 (part 3) | half resolution, the upsample, the composite, the sky backdrop |
| DOOM-0011 (umbrella) | goal, scope, speed gate, the hell haze (§4.5) |

**Ray-traced view only.** The fog march is `marchFog` in `pathtrace.comp`. The rasterised view has
none: `mesh.frag` hazes only the sky. Fog there, liquid mist included, is **DOOM-0238**'s.

**Invariants moved from the umbrella.** They are renumbered here. A citation of the old id, in code
or elsewhere, resolves by this table.

| DOOM-0011 | here | subject |
|---|---|---|
| INV-2 | INV-1 | two sources only |
| INV-3 | INV-2 | the sun's direction is a constant |
| INV-13 | INV-3 | sun visibility is baked |
| INV-14 | INV-4 | the fog-light grid follows the map |
| INV-15 | INV-5 | the march picks no lights |

## 3. The problem, and what the user decided

Mist that hangs over a liquid belongs to the air, not to the surface a player looks at. Keyed on the
surface the view ray lands on, it is lost as soon as the player looks across a pool at a wall. So the
march reads a field that knows which air is near liquid (§4.5), and each liquid sets its own
thickness, colour and glow (§4.4).

**Decided by the user:**

- 2026-08-03: a torch keeps its own colour through coloured air; the air's tint does not touch it.
- 2026-08-04: water gets thicker fog only, with no glow.
- 2026-08-04, from two captures: both mechanisms — the pool as a lamp, and a field that knows which
  air is near liquid — with each liquid's membership set separately.
- 2026-08-04: Medium is the default fog strength.
- 2026-08-05 (DOOM-0330): slime should light the air around it, but the look stays muted.
- 2026-12-25 (DOOM-0321): "The more atmospheric it is, the better".

Everything else in §4.4–§4.8 is this document's recommendation.

**Out of scope:** the rasterised view (DOOM-0238); coloured lamps and light through coloured glass
(DOOM-0849); goo puddles spilled on floors, which are a painted layer with a glow of their own
(DOOM-0181) and not a liquid sector.

## 4. Design

### 4.1 The two sources

Light enters the fog from two places only: the **sky** (§4.2) and the **static emitters** (§4.3).
Things' lights, the muzzle flash and the flashlight never light it. Their absence is not a
filter: the march reads one baked list, and that list is built from static emitters alone.

### 4.2 The sky and its shafts

A march sample at `p` takes, before the fog-light term:

```glsl
Ls = kFogColor * mediumTint * kSkyShaftStrength
   * (kSkyAmbientFrac * skyLight + (1.0 - kSkyAmbientFrac) * sunLit);
```

- **The two shares sum to 1.** `kSkyAmbientFrac` is the dome's share, the rest is the sun's.
  Shadowed air therefore stays lit, as under an overcast sky.
- **`mediumTint`** is the level's sky tint (DOOM-0509, DOOM-0011 §4.5). It colours this term only.
- **`skyLight`** fades from 1 outdoors to `kIndoorSkyLight` in sealed air, along the seep grade. In
  the sourced-light-only mode (DOOM-0650) sealed air falls to 0, and the grade is also multiplied by
  how much outdoor air the cell can see (`uSkyVis`, DOOM-0651).
- **`sunLit`** is `sunPhaseGain` of the view direction where the sun reaches `p`, else 0. Roofed air beside
  sunlit air also takes `kSunSpill` of it, times the square of the grade (DOOM-0536).
- **A level with no sky** has no sun share and no spill. Its dome share stays.

**The sun reaches `p`** when `p.z >= zLo && (p.z <= zHi || openSky)`. `zLo` and `zHi` are the
seep field's `.b` and `.a`, baked per cell by `RB_BuildSeepField`:

- From the cell, walk the grid along the sun's fixed heading. The ray climbs at the slope that
  `RB_SUN_DIR_X/Y/Z` give. Each cell crossed limits which starting heights still pass its floor and ceiling.
- Reaching a sky cell yields the window of heights that escape there. The stored interval is the
  hull of all non-empty windows, so the walk does not stop at the first sky cell.
- A cell whose centre is in a wall, in the void, or in a shut door blocks the walk. The ring around
  the grid is open.
- The interval is clamped to the cell's own floor and ceiling. A cell with no window stores an
  interval that is empty by `RB_SUN_NEVER` on each side. The sentinel is finite so the bilinear tap
  blends it safely.
- `|| openSky` is part of the rule: under open sky the clamp height is no barrier, and without
  the term a seam crosses outdoor fog at the sky-plane height.

**Kept current.** An opening that opens or shuts re-floods the whole field. Any other plane move
rebuilds the intervals alone (`RB_RefreshSunClearance`). Intervals snap; they are never eased, because a
blend of two intervals is neither.

**Accepted errors.** Shadow edges follow the grid, to about half a cell. The hull lights the gap
between two separate windows. A ray that has escaped is not tested again.

### 4.3 The fog-light bake

**Which lights.** `ClusterStaticLights` merges the static emitter triangles that share a lattice cell
(`RB_FOG_LIGHT_CLUSTER`), a sector and the way they face (`FogLightFacing`) into one point light. Lamps
on the two sides of a wall, or round a pillar, stay apart. The light stands off its surface in the
room's air (`FogLightStand`): the map's sight test calls a point on a wall's own line blocked. Its strength is the sum of radiance × area. Its reach is
where that falls to `RB_FOG_LIGHT_CUTOFF`, capped at `RB_FOG_LIGHT_MAXREACH`.

**Which air.** For each seep cell that holds air, the bake scores the lights in reach, tests sight
from the cell to the light's surface with `P_CheckSightTrace`, and keeps the best
`RB_FOG_LIGHTS_PER_CELL`. Each slot holds position, reach, colour × visible fraction, and a softening
radius squared.

**The softening** (`FogLightSoftR2`, DOOM-0321) grows with the light's area. Air is never lit more than a
few times brighter than the surface lighting it, so a lava sheet does not act as one lamp.

**The march** (`torchInscatter`) sums a cell's slots, with a windowed inverse square and the phase
function, times `kTorchShaftStrength`. `torchBlend` blends the four nearest cells by distance, so a lamp
one cell sees and the next does not fades across instead of drawing a line. A cell with no air
counts as dark: left out, its share would go to cells across a wall. It is evaluated once per `kTorchStride` samples, at the group's
midpoint, and added to `Ls` untinted.

**When it re-bakes** (`fog_bake_timer.h`):

| Event | What happens |
|---|---|
| level load | one whole bake |
| any plane moves (`RB_UPD_MOVED`) | arms the timer, whether or not an opening changed |
| planes still for `kFogLightSettle` | re-bake, spread over frames; dropped if a plane moves first |
| never still | re-bake every `kFogLightMaxWait`, spread over frames, from a copy of the heights at its start |

The new grid snaps in whole. The timer runs only on traced frames. The bake does not depend on the fog
setting, so switching fog on never shows a stale grid. It runs after the seep field's own refresh, and
no frame of a spread bake may take over 6 ms; the `RB_Vulkan: DOOM-0011 L3 fog lights` line prints the
longest.

### 4.4 The liquid table

One table in `liquid_fog.h`, readable by a unit test:

```c
typedef struct {
    float density;   /* σ in the liquid's own air, before the fog dial */
    float tint[3];   /* hue of sky-lit mist; largest channel is 1 */
    float glow;      /* fog-only gain on the surface's own light; 0 = no fog light */
} rb_liquid_fog_t;

/* The row for a flat name, or NULL when the flat gives no mist. */
const rb_liquid_fog_t* RB_LiquidFog(const char* flat);
```

| Liquid | Flats | density | tint | glow |
|---|---|---|---|---|
| slime (nukage) | `NUKAGE1`–`3` | 0.002 | (0.705, 1.0, 0.675) | 4 |
| lava | `LAVA1`–`4` | 0.0015 | (1.0, 0.6, 0.4) | 1 |
| water | `FWATER1`–`4`, `SWATER1`–`4` | 0.002 | (1, 1, 1) | 0 |

Density and tint were picked from pictures, and the user kept them (§10). Blood and `SLIME01`–`08` have no row (§10 Q3).

Surface light stays where it is: `kNukageLe` and `kLavaLe` in `r_vulkan.cpp`. The table never changes it.

### 4.5 The liquid-air field

A second per-cell image on the seep grid, `uLiquidAir`, built by `RB_BuildLiquidAir`. It uses the same
size, transform and sampler.

| Channel | Holds |
|---|---|
| `rgb` | density × tint × nearness |
| `a` | the height of the cell's floor |

Because the largest tint channel is 1, the density is the largest of `rgb`, and the shader needs no
liquid table.

**Nearness** is `clamp(1 − d / RB_LIQUID_FOG_REACH, 0, 1)`, with
`RB_LIQUID_FOG_REACH` = 128 map units. `d` is
the distance from the cell's centre to the liquid **through open space**: 0 inside a liquid sector,
otherwise found as the seep field finds outdoor air — the same openings and the same
`RB_SeepFlood`, started from the openings that border a liquid sector and stopped at the reach. Mist
therefore spills over a pool's edge and through a doorway, never through a wall.

- One flood runs per table row present on the level. The row with the greatest density × nearness wins the cell.
- A cell in a wall or the void stores `rgb` 0 and the mean floor of its neighbours that hold air.
- A gutter narrower than a cell still counts: no cell centre need fall in it, because `d` is measured
  to its openings.

**Kept current** at level load and whenever the fog-light bake starts (§4.3), as `uSkyVis` is. It snaps.
That also catches a floor that turns into or out of a liquid in play: the engine changes a floor's
picture only as part of a floor move (`p_floor.c`, `p_plats.c`).

**A level with no liquid** clears `g.liquidMist`. The play view then runs a build of the fog pass (DOOM-0317
§4.2) that has no mist code: `kFogMode` on a dry level, `kFogMistMode` on one with liquid. A flag in one
shared build is what the first form did, inside the trace, and it slowed dry levels too (§6). Mode 4 marches
inside its own trace, so there a flag, the spare `w` of `SeepXform.skyTint`, decides.

### 4.6 Its density

In `marchFog`, for each sample, once the sky's light `Ls` is known (§4.2):

```glsl
float sigma = drySigma;
if (levelHasMist) {                                // §4.5: constant in the fog pass
    vec4  liquidAir = texture(uLiquidAir, worldToSeepUV(p.xy));
    vec3  mist = liquidAir.rgb * (strength * exp(-max(0.0, p.z - liquidAir.a) / kLiquidFogPool));
    float mistSigma = max(mist.r, max(mist.g, mist.b));
    if (mistSigma > 0.0)                           // §4.7
        Ls *= (drySigma + mist) / (drySigma + mistSigma);
    sigma += mistSigma;
}
sigma *= wisp(p, wispO1, wispO2);
```

`strength` is the fog dial, and `drySigma` the sample's σ without the mist, before the wisp.
`kLiquidFogPool` = 32 map units, so the mist lies on the pool.

`mistSigma` joins DOOM-0310 §4.1's profile sum, beside the hell
haze: **outside** the open-sky gate, **inside** the fog dial and the wisps. A sealed slime room so
keeps its mist. No part of the fog reads the surface behind it.

**Accepted error.** Sky pixels use a closed form (DOOM-0317 §4.5) and take no liquid mist. Where a
wall seen through the mist meets the sky, the wall is misted and the sky is not, from any distance.
The step grows with the density (§10 Q1).

### 4.7 Its tint

The factor on `Ls` (§4.6) colours the sky's light by the mist's share of the air at the sample. It
runs before the fog lights are added, so it multiplies `mediumTint` on the sky term only. The fog-light term stays untinted (§3). Water's tint is white,
so the factor is 1.

### 4.8 Its glow

`ForceLiquidEmissive` gives slime and lava their surface light, so both are static emitters and fog
lights. `FillFogGains` then hands the table's glow to the fog-light bake, where it multiplies the
liquid's fog strength alone. The surface, the light it casts on walls, and the baked bounce do not
see that gain. The surface itself shows its art plus a small share of its light (DOOM-0860). Water is
not an emitter and does not become one.

Thicker air over a pool also shows more of the pool's own light, so tune density before the glow.

## 5. Data & resources

Set 0 of the traced pipeline (`g.rtDsLayout`):

| Binding | Holds |
|---|---|
| 4 | the seep field, RGBA16F; `.b`/`.a` are this part's |
| 5 | `SeepXform`; `skyTint.w` is 1 when the level has liquid mist, else 0; only mode 4 reads it |
| 6 | `FogLights`: per cell, `RB_FOG_LIGHTS_PER_CELL` × (position, reach; colour × visibility, softening) |
| 7 | `uSkyVis`, R16F |
| 8 | `uLiquidAir`, RGBA16F |

- **Memory:** 8 bytes a cell, at most 512 KiB at `RB_SEEP_MAXDIM` squared, and the same again in the shared
  staging buffer.
- Every dispatch of the pipeline binds set 0, `RB_RtVerify` included, so binding 8 is always valid: a
  one-cell placeholder stands in before a level loads, as for binding 4.
- No push constant, no config key, no menu row, no new dependency.

## 6. Performance budget

**At most 0.3 ms added to the traced pass** (the trace and the fog pass after it) on the RX 6600, and none on a level with no
liquid. The work is one texture tap and one exponential a sample, at the fog's existing half
resolution. No mist value lives from one sample to the next.

**Met.** Medians of the trace line on 2026-12-31, middle of three rounds, in ms. "Fog pass" is the same
build without the mist:

| Spot | Before both | Fog pass | With mist |
|---|---|---|---|
| E1M1 slime courtyard | 10.93 | 9.98 | 10.04 |
| E1M1 roofed slime room | 11.68 | 10.74 | 10.81 |
| E2M1, no liquid | 8.59 | 7.78 | 7.80 |
| courtyard, fog off | 9.76 | 9.70 | 9.70 |

Inside the trace the same mist cost about 0.5 ms, and 0.2 ms on a dry level: a value held across the
march's loop raises the whole trace's register use, fog on or off. Keep the march in its own pass.

How to measure:

- A throwaway `-config` with `rt_profile 1`, `rt_pace 0`, `render_scale_dynamic 0`, `render_scale 50`,
  `rt_fog 3`. A 3840×2160 window on a private display, with `-noinput`.
- Before and after builds, runs interleaved, three each. Compare medians of the trace line, which covers the fog pass.
- Spots: the E1M1 slime courtyard (`-warp 1 1 -warpto 1866 -3221 45`), and a level with no
  liquid as the control. Repeat the courtyard with `rt_fog 0`; it must not move.

Processor side: building the field must keep the frame that does it within the 6 ms of §4.3. If it does
not, build it on the frame before the bake starts. The bake's printed line counts it.

## 7. Captures

**Spots.** Slime under open sky: E1M1 `-warpto 1400 -3300 0`. Slime under a roof: E1M1
`-warpto 3274 -3353 200`. Lava: E4M3 `-warpto 190 786 190`. Water under open sky: DOOM II MAP01,
beside the pool around (200, −300). Water under a roof: DOOM II MAP02, around (1500, 1100). Hell haze
with no change expected away from liquid: E3M1 `-warpto 192 -1400 90`.

Capture in the traced view with `-inspect -freeze -devshot`, not `-shotverify`, which pins the fog
setting.

## 8. Invariants

Numbered from 1; §2 maps the umbrella's old ids.

- **INV-1** — Fog is lit by the sky and by static emitters only. Things' lights, the muzzle flash and the
  flashlight never light it.
  *Test:* by diff, `torchInscatter` reads `fogLights` and no emitter list, and `ClusterStaticLights` reads
  `g.staticEmit` only.
  *Breaks when:* a moving light's record reaches the bake, or the march reads a push-constant light.

- **INV-2** — The sun's direction is a compile-time constant, the same in `kSunDir` and `RB_SUN_DIR_X/Y/Z`.
  The interval is baked from it, so a sun that moves would need a rebuild per direction.
  *Test:* `tests/shader_mirror_test.cpp`; and
  `rg -n 'sunDir' linuxdoom-1.10/shaders linuxdoom-1.10/r_vulkan.cpp` → no output.
  *Breaks when:* one copy is edited, and beams and their shadows point different ways.

- **INV-3** — Sun visibility is read from the baked interval by §4.2's rule, `|| openSky` included, and never
  traced. The interval is rebuilt when any plane moves.
  *Test:*
  `sed -n '/^vec4 marchFog/,/^}/p' linuxdoom-1.10/shaders/pathtrace.comp | grep -c rayQuery` → 0.
  By hand: shutting the door of a sunlit room removes its shaft.
  *Breaks when:* the walk stops at the first sky cell, treats a cell inside a wall as air, stores
  an unclamped interval, or the shader drops `|| openSky`.

- **INV-4** — The fog-light grid describes the map as it stands. Any plane move arms a re-bake, not only one
  that changes an opening. It runs when planes settle, or at the wait cap if they never do, after the seep
  field's refresh of that frame.
  *Test:* `tests/fog_bake_timer_test.cpp` for the timing. By hand, from the bake's printed line: one door
  gives exactly one new line; a lift between two open heights gives one; a crusher gives one per cap.
  *Breaks when:* the trigger is an opening change, or the timer block sits after `RecordSeepRefresh`'s
  `needUpload` return and never runs. Nothing catches a bake over an unrefreshed field.

- **INV-5** — Which fog lights reach a sample, and whether each is blocked, is settled by the bake. The march
  scans no emitter list and casts no ray for one.
  *Test:*
  `sed -n '/^vec3 torchInscatter/,/^}/p' linuxdoom-1.10/shaders/pathtrace.comp | grep -cE 'rayQuery|emitCount'` → 0.
  *Breaks when:* a per-sample shadow ray or light pick is added.

- **INV-6** — The fog at a point does not depend on the surface behind it.
  *Test:* `tests/shader_guards_test.cpp`: `marchFog` takes no material flags and names no
  `LIQUID_` constant.
  *Breaks when:* a per-pixel material key returns, and a pool's mist vanishes for rays that end on a wall.

- **INV-7** — Water adds density only: its glow is 0 and its tint is white.
  *Test:* `tests/liquid_fog_test.cpp`.
  *Breaks when:* the liquids are folded into one row, or a water flat becomes an emitter.

- **INV-8** — Mist reaches a cell only through open space.
  *Test:* `tests/liquid_fog_test.cpp`: a sealed room sharing a wall with a pool gets none.
  *Breaks when:* nearness is measured as a straight line.

- **INV-9** — A level with no liquid makes the same picture as before the field, and the march skips the tap.
  *Test:* a capture of a dry level against a build without the field, and clauses in `tests/shader_guards_test.cpp`: the tap
  sits behind `levelHasMist`, and `g.liquidMist` picks the fog pipeline.
  *Breaks when:* the flag is left set from the last level, or a dry level runs the build with the mist.

- **INV-10** — The glow column changes the fog only: not the liquid's surface, the light it casts, or the
  baked bounce.
  *Test:* `tests/fog_light_test.cpp`: the gain multiplies `fogI` and nothing else.
  *Breaks when:* the gain is folded into `kNukageLe`, and the pool's surface blows out.

- **INV-11** — Every row's largest tint channel is exactly 1.
  *Test:* `tests/liquid_fog_test.cpp`.
  *Breaks when:* a tint is tuned freely. A larger value brightens the mist; a smaller one makes the shader read
  too low a density from §4.5's image.

## 9. Alternatives considered

- **Raise the slime's own light.** Its surface and the walls around it brighten too.
- **Raise `kTorchShaftStrength`.** It lifts every lamp on the map with the pool.
- **Keep the primary-hit key and add water to it.** Most rays over a pool end on a wall and would still miss it.
- **Another seep channel.** All four are used.
- **A 3-D fog volume.** More memory and more upkeep for a layer the grid plus a height falloff already describes.
- **A liquid id per cell, with the table in the shader.** Ids cannot be blended between cells, so pool edges
  would step.
- **Height above the pool rather than the cell's floor.** It needs the source pool's height per cell, and a
  blend of two pools' heights is wrong for both.

## 10. Open questions

Look questions for the user, answered from pictures at §7's spots. The user saw the mist and kept it
as built (2027-01-01), so each default stands until they say otherwise.

| # | Question | Default |
|---|---|---|
| Q1 | How thick is the mist over each liquid? | §4.4's densities |
| Q2 | Should slime and lava mist carry colour of its own, or only the pool's light? | A mild tint, as in §4.4 |
| Q3 | Should blood and the brown `SLIME` floors have mist? | No |
| Q4 | How far past the pool's edge, and how high, does it reach? | 128 and 32 map units |
| Q5 | Is the glow right once the air is thicker? | Leave it at 4 for slime and 1 for lava |
| Q6 | Does Medium still read well with the new mist? | Yes, keep Medium |

## 11. What checks this

| Rule | What catches a breach |
|---|---|
| INV-1 | **nothing** — read by diff |
| INV-2 | `tests/shader_mirror_test.cpp` |
| INV-3 | **nothing automatic** — the command in §8, and a capture |
| INV-4 | `tests/fog_bake_timer_test.cpp` for the timing; the trigger and the order by hand |
| INV-5 | **nothing automatic** — the command in §8 |
| INV-6, INV-9 | `tests/shader_guards_test.cpp`; the picture by hand |
| INV-7, INV-8, INV-11 | `tests/liquid_fog_test.cpp` |
| INV-10 | `tests/fog_light_test.cpp` |
| The softening's ceiling, which lamps merge, where the light stands and the blend between cells (§4.3) | `tests/fog_light_test.cpp` |
| The 0.3 ms (§6) | **nothing automatic** — measured by hand (§6) |

## 12. Cross-doc impact

- **DOOM-0310** owns σ and the profile sum that the mist joins (its §4.1), and points here for the mist.
- **DOOM-0011** §4.5 keeps the hell haze and points here for the liquids.

## 13. Cold-eyes loop log

Rows live in [the review record](../reviews/DOOM-0316-fog-light-sources-loop-log.md).
