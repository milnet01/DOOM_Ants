# DOOM-0011 — Volumetric lighting (god-rays + fog) in the ray-traced view

**Status:** accepted (2026-07-21). Part built, and split: part 1 is
[DOOM-0310](DOOM-0310-fog-density-fields.md) (§4.3/§4.3a–c), part 2 is
[DOOM-0316](DOOM-0316-fog-light-sources.md) (§4.4). Part 3 (§4.6/§4.6a) is still to be extracted and remains in this document.

**Shipped:** L1, L1b, L1c, L1d, L1e, L2, L2b, L3, L3b and L4, plus the
DOOM-0272/0276/0281/0289/0292/0295/0296/0300 amendments. Fog costs **0.83 ms of a
14.96 ms megakernel** (2026-08-02). **Remaining layers: L5, L6.** L4's density term
and its gate are specified in DOOM-0310 §4.1/§4.4; its tint decision is settled (a torch
shaft is **not** tinted by the medium — `mediumTint` applies to the sky term only, user
2026-08-03).

*Historical status line, kept because the amendment log below is written against it:*
**L1 + L1b implemented and user-play-tested** (uniform-haze skeleton 84e8b35, base-density
tune e7753b3; fog-placement standard + sky-backdrop aerial fog 1345c92 — user 2026-07-25:
"looking fantastic… covers the mountains… outside and not inside"). **A 2026-07-25
amendment retargets the look at Silent Hill 2 (§4.3b, wisps) and softens the indoor
cutoff into an outdoor-proximity seep (§4.3a amendment); the perf gate rises to
≤ 15 % (§6). `/cold-eyes` has run **13 loops and CONVERGED** (2026-07-26) — loop 13 returned
**zero findings**, after two clean-of-CRITICAL-and-HIGH passes before it. Every code block in the
plan has been through `glslangValidator`. **The documents are ready to build from.** One item is
still genuinely blocking and cannot be settled at a desk: **Δ(L1b) is unmeasured**, and L1c's perf
gate is `8 % − Δ(L1b)`. Every code block in the plan has been
through `glslangValidator`. Loops 4–11 each had their worst finding inside the *previous* loop's
own fixes, which is why the fix ledger's pre-flight exists. **The `--max-loops` cap
of 5 is passed, so each further loop is an explicit user call.** The plan's **L1c and L1d tasks
were written on 2026-07-26** and first reviewed at loop 7. Original design
approved by the user
2026-07-21
(brainstorm), cold-eyes-converged 2026-07-23 (4 loops, below), scope-widened
2026-07-23: the volumetrics run whenever the **ray-traced path is engaged**, so they
cover **both Solid-RT and Ultra-RT**, not Ultra alone. The **rasterised** "Original"
view (Solid-raster / Ultra-raster) gets a **separate, faked** screen-space treatment
tracked as its own item (**DOOM-0238**, "match the RT look as closely as raster
allows", user 2026-07-23) — **out of scope here**. This spec is the RT technique only.

**2026-07-24 amendment (user play-test feedback on L1):** the L1 uniform haze read
wrong two ways — (1) the distant sky **mountains stayed crisp** (the march skips sky
pixels), and (2) the haze was **equally thick indoors and out**. The user asked for a
**standard** for where fog is thick vs thin. Approved direction (user 2026-07-24):
**fog follows open sky** — air that can see the sky is hazed, air under a roof is
clear — measured **per march sample** ("true volumetric", user's explicit pick over the
cheaper per-surface flag), plus **aerial-perspective fog on the sky backdrop** so the
mountains fade into haze. New design in **§4.3a** (the standard) and **§4.6a** (the sky
backdrop); build order revised in §7 (new **L1b**); INV-9/INV-10 added.

**2026-07-25 amendment (user play-test of L1b + a named art target).** L1b shipped and
reads right — the user confirmed the mountains are covered and the fog is "outside and
not inside". They then asked for two wrinkles, and named a reference: **Silent Hill 2**
(original PS2, 2001), supplying screenshots.
1. **Make the fog like SH2.** The L1b haze is *uniform*; SH2's defining quality is
   **near-white colourless fog full of billowing wisps of varying thickness, drifting
   slowly past**. Researched how SH2 actually builds it (§4.3b, sources cited there):
   distance fog **plus two animated layers at different scroll speeds and alphas**. The
   volumetric translation is **two octaves of drifting 3-D noise modulating density** —
   which, because we march a real volume, gives wisps genuine **depth** (they pass in
   front of and behind geometry) that SH2's 2-D planes could not. New **§4.3b**.
2. **Let a little fog seep into areas open to outside.** §4.3a's indoor value stops
   being a flat constant and becomes a **graded fade from the opening inward**, driven
   by a load-time flood-filled "distance to outdoor air" field (the user's pick from
   three offered options). Amendment appended to **§4.3a**.
The user also **raised the perf gate from ≤ 5 % to ≤ 15 %** of present-total (§6),
reasoning that a PS2 ran this look — a caveat on how far that comparison carries is
recorded in §6. Build order gains **L1c** + **L1d** (§7); **INV-9 amended**, **INV-11 /
INV-12** added; **Q16–Q22** added. SH2's player-reactive swirl is **deliberately not
taken** (DOOM is first-person — no body to swirl around); split out as **DOOM-0239**.

**2026-07-30 amendment (DOOM-0289 — L2's sun ray is deleted and baked into the field).**
L2 shipped correct and **19× over its share**: one shadow ray per march sample, measured
at **13.6 ms** against the entire rest of the fog's 0.7 ms, for **−15 fps at the shipped
default strength** — and `master` carries that regression today. This is DOOM-0276
repeating with the march's *other* ray, and it takes the same answer, because DOOM is
flat-mapped and `kSunDir` is a compile-time `const`: the visibility question is decided
at level load on the 2-D grid the seep field already owns. **The correction that makes it
non-obvious** is that sun visibility is an **interval** `[zLo, zHi]` per cell, not a
minimum height — in roofed air, rising both clears the wall ahead *and* meets the ceiling
above, and roofed air just inside a doorway is precisely where the good shafts are. The
field widens `RG16F → RGBA16F`; the shader's existing bilinear tap answers it with **no
new image, sampler, descriptor or second lookup**. New design at the end of **§4.4**;
build order gains **L2b** (§7); **INV-3 and INV-12 amended**, **INV-13** added;
**Q27–Q30** added, with **Q27 (a moving sun) closed by the user** the day it was asked —
DOOM 1 and 2 have no day/night cycle, so the fixed sun this scheme requires is settled
rather than deferred.

**Cold-eyes log (rule 14).** Three review campaigns have run over this document. The
**full loop-by-loop record** — every severity tally, every headline finding, and what each
would have cost if it had reached the implementer — lives in
`docs/specs/DOOM-0011-fix-ledger.md`, alongside the per-fix ripple tables.

| Campaign | Loops | Outcome |
|---|---|---|
| Original spec (2026-07-23) | 4 | **Converged** — polish only by loop 4 |
| 2026-07-24 amendment (fog follows open sky) | 3 | **Converged** — polish only by loop 3 |
| 2026-07-25 amendment (SH2 look + seep) | 13 | **Converged** — zero findings at loop 13 |
| 2026-07-30 amendment (DOOM-0289 sun-clearance field) | 3 (cap) | **Converged-by-cap, zero deferred.** loop 1 **C 3 · H 5 · M 7 · L 5** (20 verified / 2 not); loop 2 **C 2 · H 5 · M 10 · L 9** (26); loop 3 **C 4 · H 4 · M 10 · L 8** (26). Every verified finding at every severity was fixed in its own loop. **The trend is the finding:** draft defects fell 20 → 11 → 4 while *collateral from the previous loop's own fixes* rose 0 → 15 → 22 — loops 2 and 3 were mostly repairing loop 1's and loop 2's repairs, which is the ratio trigger for "sweep harder, do not loop again". The document is 2.7 k lines, well past this gate's one-to-three-loop design point; **if it is amended again, split it first** |

One lesson is repeated here because it shaped both documents: **for five loops running, the
worst findings were defects in the previous loop's own fixes** — shader code written into
the docs using symbols that were never declared anywhere. Code inside a doc has to be read
as code, not as prose.

---

This adds **single-scattering participating media** to the path tracer: light
visibly travelling *through the air* — dramatic **shafts** where a strong light
(sky through a doorway/hole, a torch in a dark room) meets darkness, **coloured fog
pooling low** in toxic/goo rooms, and a **thin global haze** on hell levels so fires
glow and soften. It reuses the existing emitter set and the SVGF half-res +
denoise machinery; it adds **one** new thing the engine does not have today — a
**directional sky term** (a "sun" vector) so sky light can form slanted shafts.

Keep the DOOM feel: stylised and a little exaggerated (the RT-DOOM look the user is
after, cf. DOOM-0193), not photoreal — and **cheap & smooth**: half-res, dithered,
denoised — informally "within a handful of FPS of today" (Ultra ~45 FPS, goo room ~40),
now formalised as the ≤ 15 % present-total gate of §6 —
tuned on the user's RX 6600 together. Start subtle.

**Depends on:**
- **DOOM-0009** (path tracer) — the RT back-end. This adds a **view-ray march**
  over `t ∈ [0, tHit]` in `shaders/pathtrace.comp` **mode 4** (NEE display) and
  **mode 6** (denoised play), the same two display modes DOOM-0181/0183 hook, right
  after the primary hit is resolved (`tHit` and the material flags are passed into the `marchFog` calls). Unlike those features there
  is **no existing shading point to extend** — the march is genuinely new code between
  the primary hit and the final composite.
- **DOOM-0009 / DOOM-0084** (emitter set + static slice; **DOOM-0119** cull) — the fog's light sources are the
  **existing** static emitters: the `Emitters` device-address buffer
  (14 floats/record, `pt_common.glsl:84-87`), sliced `[0, omniStart)` = oriented
  static wall/flat lights via `omniStart = pc.misc4.y` (`r_vulkan.cpp` `RecordRtTrace`). Fog
  scatters **only** sky + those big static lights (§4.4) — no new light system.

**Delivers / relates:**
- The **sky "sun" direction** added here (§4.4) is the first directional light in
  the engine; a future real-sky-shadows or god-rays-from-windows feature can reuse
  it. No existing item owns it.
- Complements **DOOM-0183** (glowing liquid): a goo pool now both *glows wet*
  (0183) **and** *thickens the fog in its room* (this). They share the liquid
  flag (`RB_FLAG_LIQUID_NUKAGE`, `rb_materials.h:17`) but are independent layers.

**Defers (explicitly NOT in this build):**
- **The rasterised fake** — screen-space shafts + colour fog for the Solid/Ultra
  *Original* (non-RT) view. Its own item **DOOM-0238** (user 2026-07-23), because
  the technique (screen-space post-process) shares almost nothing with the traced
  march. Sequenced after this ships.
- **Classic** (1997 software renderer) — no volumetrics; the software rasteriser
  can't and the user did not ask for it.
- **Multiple scattering / true GI through the medium** — v1 is single scattering
  only (one in-scatter event per march sample). Dense-media multi-bounce is far
  future.
- **Dynamic lights in fog** — fireball/sprite lights (`[omniStart, emitCount)`),
  muzzle flash (`misc2.z`), and the flashlight (`misc2.w`) do **not** scatter
  (perf + avoids combat-strobe noise in the air). User decision 2026-07-21.
- **Per-sector authored fog volumes** — v1 derives density from the level
  (hell flag) + the primary hit (liquid flag), not hand-placed volumes (§4.5, Q3).

**Scope:** the RT path only — `pathtrace.comp` modes 4 + 6, i.e. **RT engaged**
(`rb_rtdebug` ∈ {4, 6}) in **either** the Solid or the Ultra tier. Classic, and the
raster path (Solid/Ultra with RT off), stay **byte-identical**. The offline GI bake
(`bake.comp`) is untouched — fog is a **view-ray** term and never enters the bake
(INV-6).

---

**Citation convention — read this before following any `file:line` in this document.**
This is the project rule (`docs/standards/documentation.md` § *Citing code from docs*),
restated here because this document predates it and still carries many bare numbers.
The **symbol name or quoted code is authoritative; the line number is only a hint.**
Locate the site by the quoted token (`static_assert(sizeof(RtPushConstants) == 240)`,
`FlagLiquidFlats`, `if (committed && !isSky)`), then confirm the line — never edit at a raw
line number. This is not pedantry: `r_vulkan.cpp` is ~9000 lines and `pathtrace.comp` ~1340,
and both move under unrelated work, so every number here rots. Cold-eyes loops 2 and 3 both
re-anchored these citations; DOOM-0254/0263 then shifted `r_vulkan.cpp` by +4..+6 and
`pathtrace.comp` by +2, and loop 4 had to correct **50** of them again — three of which had
come to point at entirely unrelated constructs. **All line numbers in this document were
verified against commit `d925a29` (2026-07-26).** If HEAD has moved since, treat every
number as advisory, and record any drift you fix in `DOOM-0011-fix-ledger.md`.

## Contents

- §1 Goal — §2 Where this sits — §3 The problem, precisely — §4 Design
  (4.1 hook · 4.2 the march · **4.3 density & the fields — MOVED to
  [DOOM-0310](DOOM-0310-fog-density-fields.md), part 1 of 3** ·
  **4.4 light sources & shafts — MOVED to
  [DOOM-0316](DOOM-0316-fog-light-sources.md), part 2 of 3** ·
  4.5 area profiles ·
  4.6 half-res, denoise, composite · **4.6a fogging the sky backdrop (aerial
  perspective)**) —
  §5 Data & resources — §6 Performance budget — §7 Build order — §8 Invariants —
  §9 Alternatives considered — §10 Open questions

---

## 1. Goal

In the ray-traced view, make light **visible in the air**:

- **Shafts (§4.4)** — where sky light reaches the fog through a hole/doorway, or a
  torch lights the fog in a dark room, a visible beam forms (bright lit fog beside
  shadowed fog; the eye integrates the difference into a shaft).
- **Placement follows open sky (§4.3a)** — air that can see the sky is hazed; roofed air
  keeps only a low floor, with **a little seeping in through openings**. This is the single rule
  for where fog is thick vs thin.
- **The default look is Silent Hill 2 (§4.3b)** — **near-white, colourless**, filled
  with slowly drifting **billows of varying thickness**. Not a cool-blue distance haze.
- **Coloured fog by area (§4.5)** — the fog takes the colour of the level's
  sky, near-white under a grey one; **thick low fog** in nukage/goo rooms; a **thin extra
  haze** across hell levels, red like their skies.
- **Pooling (§4.3)** — fog is denser near the floor, so it settles into a layer
  rather than filling rooms uniformly. Kept **gentle**, since the SH2 look is vertically
  uniform (Q17).
- **Colour is the effect** — the in-scattered light is tinted by both the light
  making it (warm torch, sky-toned sky) and the medium it is in (the level's
  sky tint; goo adds density and no tint).

Cheap and smooth, subtle by default, tuned on hardware.

## 2. Where this sits

| Tier + RT state | Renderer | Touched by DOOM-0011? |
|-----------------|----------|-----------------------|
| Classic | paletted software | No |
| Solid or Ultra, RT **off** ("Original") | raster stack | No — faked separately in **DOOM-0238** |
| Solid or Ultra, RT **on** (`rb_rtdebug` 4/6) | path tracer | **Yes** — the view-ray march |

The gate is **RT engaged** (`rb_rtdebug` ∈ {4, 6}), **not** the tier label — so
toggling RT on in Solid gets the same volumetrics as Ultra. Modes 4 (NEE display)
and 6 (denoised play) get identical treatment (kept in lockstep, as with
DOOM-0181/0183). The headless verify mode (5), the debug views (1–3), and RT-off (0)
are untouched (§8 INV-7).

## 3. The problem, precisely

*(This section diagnoses the engine **as it stood before L1/L1b**, which have since
shipped — `marchFog` exists and sky pixels are fogged. It is retained as the derivation
of why the design looks the way it does; do not read it as current state.)*

Before L1, the path tracer was a **single-primary-ray megakernel** (`main()` at
`pathtrace.comp:816`). It shades the **first hit** and composites; the air between
camera and surface contributes **nothing**. Three concrete gaps:

1. **There is no air-march and no shading point to extend.** DOOM-0181/0183 hooked
   an *existing* primary-hit block; volumetrics instead needs **new** code that
   marches the segment `t ∈ [0, tHit]` (camera `pc.camPos.xyz`, primary ray built at
   `pathtrace.comp:831`; `tHit` and the material flags are resolved at the primary hit and
   passed into the `marchFog` calls, §4.6a) *before* the final colour is written.
2. **There is no directional sky light.** The sky is a positional backdrop
   (TLAS custom-index 2, the `isSky` test at `pathtrace.comp:870-871`) sampled by
   `skyPanorama()` (`:735`) plus a constant ambient `SKY_COLOR = vec3(0.20,0.26,0.40)`
   (`pt_common.glsl:31`). A project-wide search finds **no** sun/light-direction
   vector anywhere. Sky *shafts* need a direction (which way the light slants), so
   this spec **adds** one (§4.4).
3. **Fog cannot ride the denoised lighting channel.** The SVGF composite
   re-multiplies the denoised illumination by surface albedo —
   `L = albedo * illum + emis * emisMask * ga.a` (`svgf_composite.comp:123`). A
   view-ray fog term has **no** surface albedo; multiplying it by the wall's albedo
   would be wrong. Fog must be a **separate channel composited *after* that
   re-modulation** (§4.6), and the sky-passthrough path (`svgf_composite.comp:93-107`)
   must also receive the fog term (fog in front of visible sky).

## 4. Design

### 4.1 Where it hooks

A new function `marchFog(ray origin, ray dir, float tHit, uint ctrlFlags)` runs in **both**
mode 4 and mode 6, once the primary hit is known and **before** the value is written to
the output image. `ctrlFlags` is the hit's material flags, for the goo profile (§4.5). The
march takes nothing else from the hit: density must be a function of the sample point
alone, so the floor comes from `pc.fogFloorZ` outdoors and the camera's floor indoors
(§4.3 / Q3). It returns two quantities:

- **`inscatter`** (RGB) — light scattered *toward the eye* along the segment.
- **`transmittance`** (**scalar** for v1) — how much of the surface behind the fog
  survives to the eye (`exp(-∫σ dt)`). Scalar so `inscatter.rgb + transmittance` packs
  into the one `RGBA16F` fog target (§4.6); the coloured look comes from the **RGB
  `inscatter`**, not tinted absorption. Per-channel (coloured) transmittance is
  deferred — it needs a wider target (Q11).

The **compute** runs in the megakernel for both modes; the **apply**
(`outColor = surfaceColor · transmittance + inscatter`) happens **in-megakernel** for
mode 4 and in **`svgf_composite.comp`** for mode 6 — the exact sites and colour space
are pinned in §4.6. Non-RT paths never march (it lives only in the modes 4/6
megakernel). The bake never calls it (INV-6).

### 4.2 The march — single scattering, dithered, few steps

March `N` steps from the camera to the primary hit over `t ∈ [0, tHit]`:

- **Step count** `kFogSteps` (a compile-time `const`, **24 — and it stays 24**: L1c raised
  it to 40 on the banding hypothesis of §4.3b's "Step count and the wisps" note, and that
  raise was **measured, falsified and reverted on 2026-07-30** — the 40-vs-24 difference at
  the E1M1 spawn sat at or under the engine's own run-to-run noise) — fixed, not
  adaptive, for coherence and simplicity. `tHit` is clamped to `kFogMaxDist` (shipped value **2048** DOOM units,
  `pt_common.glsl:38` — load-bearing, since it is also the mountains' fade distance in
  §4.6a; tuned at L1c) so a
  long sightline down a corridor does not blow the step budget (steps past
  `kFogMaxDist` contribute negligibly for the target densities).
- **The samples are warped, not evenly spaced** (Q26, shipped 2026-07-27). Sample `i` sits at
  `t = tMax · s²` for `s = (i + jitter)/N`, and carries the substitution's Jacobian
  `dt = 2 · tMax · s / N`. Quadrature error scales as *sample spacing ÷ the density's e-fold
  range*, so an evenly-spaced march over 2048 units cannot resolve a layer that lives in the
  first few hundred — and buying accuracy with steps is a losing trade (64 uniform steps still
  band). §4.3c owns the measurement and the check that this does not starve the general fog.
  **The Jacobian is load-bearing**: drop it and every sample is weighted as if the march were
  still uniform, which silently rescales the whole fog instead of erroring.
- **Dither** per pixel (interleaved-gradient / blue-noise, reusing
  the frame counter `pc.misc3.x` on the mode-6 path) so the fixed step count does
  not band; the denoise (§4.6) then cleans the dither noise. This is the standard
  cheap-volumetrics recipe. Under the warp the jitter is applied to `s`, the position
  *within the warp*, not as an offset in `t` — jittering `t` directly would fight the
  redistribution the warp exists to do.
- At each sample point `p = origin + t·dir`:
  1. Evaluate **density** `σ(p)` (§4.3).
  2. Evaluate **in-scattered light** `Ls(p)` from the fog's sources (§4.4), each
     with a **phase function** `phase(cosθ)` weighting forward/back scatter.
  3. Accumulate `inscatter += transmittance · σ(p) · Ls(p) · dt` and then
     `transmittance *= exp(-σ(p) · dt)`.
- **Early-out** when `transmittance` falls below a small epsilon (thick fog occludes
  the rest of the march cheaply).

Phase: a **Henyey–Greenstein** phase with a mild forward bias `kFogAnisotropy`
(a `const`) — light scatters a little more toward its travel direction, which makes
sky/torch shafts read as beams rather than a flat glow. Isotropic (g=0) is the
fallback if HG reads busy (Q5).

### 4.3 Density & the fields — MOVED TO DOOM-0310

**§4.3, §4.3a, §4.3b and §4.3c were extracted on 2026-08-03 into
[`DOOM-0310-fog-density-fields.md`](DOOM-0310-fog-density-fields.md)** — part 1 of the
three-way split the user approved that day, on DOOM-0308's structural recommendation.
Part 2 (§4.4) is DOOM-0316. Part 3 (§4.6/§4.6a, resolve + composite) is still to be
extracted and remains below.

**Part 1 owns fog density and the two fields:** the single authoritative statement of
`σ`, the aerial layer, the floor layer, open-sky exposure and the outdoor-proximity seep,
the seep field's build and its `.r`/`.g` channels, and the wisps. It also owns
**INV-9, INV-11 and INV-12**, which are restated there in full — the ids are unchanged,
and §8 below no longer carries a second copy.

**Do not restate `σ` here, or in either sibling part.** This document carried **three**
incompatible statements of it — one self-declared authoritative and missing a shipped
term — and that is what forced the split. DOOM-0310 §4.1 is the only one, it was
reconciled against the shipped shader rather than by judgement, and the two superseded
statements were deleted rather than annotated.

**Where the old citations resolve.** This document still cites `§4.3`, `§4.3a`, `§4.3b`
and `§4.3c` in many places — those references are kept rather than rewritten, and this
table is what resolves them. The one exception already rewritten in place is §4.3b's
`σ_final`, because that statement was **deleted** and a pointer to it would dangle.

| cited as | now |
|---|---|
| §4.3 — density, height pooling, the per-sample reference | **DOOM-0310 §4.1** (σ) and **§4.2** (the aerial layer) |
| §4.3a — the open-sky standard, `skyExposure`, the seep | **DOOM-0310 §4.4** (the standard) and **§4.5** (the field) |
| §4.3b — the Silent Hill 2 look, the wisps, `kFogColor` | **DOOM-0310 §4.6** |
| §4.3b's `σ_final` | **DOOM-0310 §4.1** — and it is no longer stated the way §4.3b stated it |
| §4.3c — the two layers, the floor fog | **DOOM-0310 §4.3** |

**What a reader of this document still needs from part 1:**

- **σ itself: read [DOOM-0310 §4.1](DOOM-0310-fog-density-fields.md). It is not restated
  here, and that is deliberate.** An earlier draft of this very block wrote the formula out
  "for convenience" and immediately became the fourth incompatible copy — it dropped the
  distinction between the ray distance and the drift clock, which §4.1 needs a table to
  keep straight. **A partial σ is worse than a pointer**, because it reads as authoritative
  and is never updated when the real one moves. That failure is the whole reason this
  document was split.
- The **one property** §4.4 and §4.5 below actually depend on, which is a statement about
  *placement* rather than a formula: **`skyExposure` gates the sky-sourced terms only,
  never the area profiles.** Everything else about σ — its addends, its factors, their
  order — belongs to §4.1.
- The seep field is one `RGBA16F` image with **split ownership**: `.r`/`.g` are part 1's,
  `.b`/`.a` carry the sun-clearance interval and are DOOM-0316's (its INV-3). Its build, sampler,
  transform, cell-doubling rule and void ring are part 1's contract, inherited here
  unchanged.

### 4.4 Light sources & shafts — MOVED TO DOOM-0316

**§4.4 was extracted on 2026-12-30 into
[`DOOM-0316-fog-light-sources.md`](DOOM-0316-fog-light-sources.md)** — part 2 of the split. It
owns what lights the fog: the sky term, the sun interval on the seep field's `.b`/`.a`, the
fog-light bake, and the liquid mist that is still to be built. It restates the contract as the
code stands; the removed text, with its measurements and amendments, is
`git show 98ed99f:docs/specs/DOOM-0011-volumetric-lighting.md`.

**Where the old citations resolve.** Code comments and the other documents still cite `§4.4`.

| cited as | now |
|---|---|
| §4.4(a) — sky shafts, the ambient and directional shares | **DOOM-0316 §4.2** |
| §4.4's 2026-07-30 amendment (DOOM-0289) — the sun-clearance field | **DOOM-0316 §4.2** |
| §4.4(b) — torch shafts, the per-cell list | **DOOM-0316 §4.3** |
| §4.4's DOOM-0295 amendment — the held torch term | **DOOM-0316 §4.3** |
| §4.4's 2026-08-02 amendment (DOOM-0296), and D1 to D4 — the re-bake | **DOOM-0316 §4.3** |
| INV-2, INV-3, INV-13, INV-14, INV-15 | **DOOM-0316** INV-1 to INV-5, in that order |

### 4.5 Area profiles — clear / goo / hell

Three profiles select a density multiplier `areaMult`. The profile
density enters **DOOM-0310 §4.1's `σ`** (the single authoritative form) as the sum term
`Σ areaDensity(profile) · areaMult(profile)`, where `areaDensity` is **`kAreaDensity`**
for goo — a compile-time `const`, start `0.0020`, §5 — setting how thick a *fully*
profiled medium is, and `areaMult` is the per-profile weight below. (Hell is the exception: its density
is a **runtime** value on `misc6.w`, not `kAreaDensity`, because it varies per level.)

| Profile | `areaMult` | `mediumTint` | Source of the density |
|---|---|---|---|
| Clear (default) | `0` | the sky's | none — its *profile* contribution is exactly zero, so clear air is whatever DOOM-0310 §4.1's σ yields with the profile sum empty. **Do not restate σ's factors here** |
| Goo / nukage | `1.0` | the sky's | `kAreaDensity` (`const`) |
| Hell | `1.0` | the sky's | `misc6.w` (per-level, §5) |

The densities are first guesses, tuned at L4 (Q7).

**`mediumTint` belongs to the level, not to a profile (DOOM-0509).** It is the level's sky
tint: the average colour of the sky art above the horizon, worked out once at level load by
`RB_SkyTint` (`sky_tint.h`) and carried on `SeepXform.skyTint`. Its largest channel is 1, so
a tint never brightens the fog. A grey sky gives white; id's red skies give red. The same tint
colours the baked sky fill (`skyFill`, `pt_common.glsl`), at one luminance for every sky,
and the mist below the horizon (`skyMistColor`, `sky_panorama.glsl`) in both views.
*Test:* `tests/sky_tint_test.cpp`.


- **Clear (default).** Base density only. Subtle shafts, in the sky's colour.
- **Goo / toxic.** Where the **primary hit is flagged liquid nukage**
  (`RB_FLAG_LIQUID_NUKAGE = 8u`, `rb_materials.h:17`, set on the flat at
  `r_vulkan.cpp` `FlagLiquidFlats`), thicken density and add no
  tint of its own: a tint keyed on the primary hit turned a pool's whole march green.
  This is **primary-hit-keyed**: the room reads goo-foggy when you are looking at/across the goo. It does **not** know about goo behind you or
  around a corner (no per-sector volume in v1) — an accepted approximation (Q3);
  the honest alternative (a per-sector fog buffer) is deferred.
- **Hell.** A per-**level** flag: a **thin global haze** everywhere, in
  the level's sky tint. Detected CPU-side and crossed to the shader
  via a **new `rb_view_t` field** (§5) → the `misc6.w` lane. **v1 default rule
  (concrete, so L4 is testable):** a level is "hell" when the DOOM-1 episode is
  Inferno (`gamemode` registered/retail **and** `gameepisode >= 3`), **or** the
  DOOM-II map is in the hell run (`gamemode` commercial **and** `gamemap >= 20`),
  **or** the level uses a fire/hell sky. So L4 is checkable — E3M1 shows haze, E1M1
  does not. Exact thresholds and density are tuned on hardware (Q7).

Profiles compose: a goo room *on* a hell level gets both (thicker pool + red haze). **Densities
add** (DOOM-0310 §4.1's `Σ` term), and that room keeps the level's sky tint, since goo adds no
tint. It applies to the **sky** `Ls` contribution only (colour = light × medium); the torch term is
untinted by decision (§4.4(b), 2026-08-03).

**2026-07-25 — the user's steer on colour.** *"The fog must be lit with any relevant
colours but only where it makes sense. Like in Hell for example."* That is what this
section already specifies; the reconciliation with §4.3b's near-white base is set out
once, at the end of §4.3b — **not restated here**. Two consequences bind **L4**:
colour comes **from the level's own sky** (one tint on every level is the failure mode; a
grey sky must stay white), and the profile densities reach roofed rooms because §4.3a's
`skyExposure` gates only the **sky-sourced** haze, never `areaMult` — without that, hell
interiors would have no fog to tint and goo interiors none at all.

### 4.6 Half-res, denoise, composite

Fog is low-frequency, so compute it **cheaply and smooth it**:

- **Half-res march.** Mirror mode 6's existing even/even 2×2 half-res gate
  (`pathtrace.comp:1199`): march fog on one pixel in four, into a **new half-res fog
  target** (`inscatter.rgb` + scalar `transmittance` packed into one `RGBA16F`
  image). Mode 4 (NEE display) has **no** even/even gate and **no** SVGF upsample of
  its own, so a half-res mode-4 march would need its **own** dither + in-megakernel
  upsample; the simpler first cut is **full-res in mode 4**, half-res only in mode 6
  (Q4). **Mode 6's half-res is re-opened at L1c** — see §6 item 2 and Q18.
- **Denoise / upsample.** Fog **cannot** ride the SVGF illumination channel
  (albedo re-multiply, §3 gap 3). **What L1 actually shipped is a plain, un-guided bilinear** (`fetchFogBilinearPlain`,
  `svgf_composite.comp:53`, called at `:101` and `:129` — its own comment reads "plain
  bilinear (L1)"). The guided variant below is **L5 work, not shipped**. Two
  candidate paths (Q6): (a) a **bilateral upsample** of the half-res fog target guided by
  the gbuffer's **world position**, cheapest and self-contained; (b) run the existing
  edge-aware **a-trous** passes (`r_vulkan.cpp` `RecordRtTrace`) on the fog channel too. Start with
  (a); escalate to (b) only if the fog crawls/flickers. **There is no depth buffer to guide
  with** — `gpos` carries the primary hit's world position in `gp.xyz` and its *material
  id* in `gp.w`, so the guide compares hit **positions**, not depths. **At sky pixels** (the
  `gp.w < 0.0` sentinel of the sky-passthrough branch, `svgf_composite.comp:93`) there is no
  hit point to compare right at the sky/wall seam where shafts read — so there L5's upsample
  must **fall back to the plain bilinear fetch** already shipped (unguided), keeping
  the shaft-against-sky reconstruction smooth. (Until L5 lands, that "fallback" is simply
  what both branches already do.)
- **Composite — computed once, applied per-mode, always in linear radiance.**
  `marchFog` *computes* `inscatter`/`transmittance` in the megakernel for **both**
  modes; where they are *applied* differs by mode:
  - **Mode 4 (NEE display, no denoiser):** fold into `L` **in the megakernel**, before
    the mode-4 tonemap — `L = L * transmittance + inscatter`, then `colour =
    toneEncode(L)` (`pathtrace.comp:1080-1083`).
  - **Mode 6 (denoised play):** the megakernel writes fog to the half-res fog target;
    it is applied in `svgf_composite.comp` **after** the albedo re-multiply
    `L = albedo * illum + emis * … ` (`:123`, still linear) — `L = L * transmittance +
    inscatter`, then `toneEncode(L)` (`:133`).
  - **Both fold fog in linear radiance before the tonemap.** The mode-6
    **sky-passthrough** branch (`svgf_composite.comp:93-107`) is the trap: it stores a
    **display-encoded, fullbright** sky (`clamp(sky, 0, 1)`, deliberately *not*
    tonemapped, to match the raster sky), so fog must be folded in **in the same
    linear space** — treat the sky as linear, apply `sky * transmittance + inscatter`,
    then re-clamp/encode — so it matches at the sky/wall seam where shafts read.
    Compositing the two branches (or the two modes) in *different* colour spaces is the
    failure mode to avoid (Q9).

### 4.6a Fogging the sky backdrop (aerial perspective)

**Why the mountains stayed crisp before L1b (diagnosis; since fixed by 1345c92).** `marchFog` runs **only** inside the world-hit
branch (`if (committed && !isSky)`, `pathtrace.comp:874`; the terms are
defined at `:868-871`); it is called at
`pathtrace.comp:1080` (mode 4) / `:1209` (mode 6). A primary ray that hits
the sky — a true miss, or a committed hit on the sky-backdrop instance (custom-index 2)
— funnels to the sky `else` branch (`:1292-1339`; mode-6 sub-branch `:1301-1324`,
mode-4 `:1326-1337`) and **never marches**: no `tHit` is
computed, and in mode 6 the half-res fog target is **not written** for that pixel (it
keeps its one-time neutral clear, `r_vulkan.cpp` `ClearSvgfHistory`). So the distant mountains
receive **no distance-fog** — only `skyPanorama()`'s own screen-space horizon band
(`SKY_FOG_COL` mixed by `smoothstep(0.50,0.63,suv.y)`, `pathtrace.comp:763-764`) and a
one-texel bilinear leak at the sky/wall seam. That is why the mountains read sharp.

**The fix — aerial perspective on the sky (shipped in L1b, 1345c92; described here as the design).** A sky pixel is open-sky by definition
(§4.3a), so give it the **full** fog. A sky ray has no finite `tHit`, so integrate
analytically rather than marching. **Amended 2026-07-27 — the integral is now geometric,
not a fixed distance.** For an exponential layer the integral along a straight ray to
infinity has an exact closed form:

`∫₀^∞ D·exp(−(z₀ + rd.z·t − base)/H) dt  =  D·exp(−h₀/H) · H/rd.z`

— "density where you are, times `H/rd.z`". That one term is what makes the sky behave like a
real bank: look steeply up and the ray leaves the layer almost at once, so the peaks stay
clear; look along the horizon and it grazes for miles, so the skyline goes white. The old
form gave **every** sky pixel the same haze over a fixed `kFogSkyDist`, which can never let a
mountain rise out of the mist. `kFogSkyDist` survives as the layer's finite **horizontal
extent** — what a perfectly horizontal ray gets instead of an infinite path (2048 =
`kFogMaxDist`, so the skyline is never charged more air than the furthest wall the march
covers — Q24a's point, preserved).

**It must saturate SOFTLY.** The first cut wrote `min(H/rd.z, kFogSkyDist)`, which handed
every pixel within ~3° of the horizon the identical clamped value: a flat band of uniform
haze with a definite top edge, reported as *"the fog has a hard cut off line"*. Add the
reciprocals instead —

`1/path = rd.z / kFogPoolHeight + 1 / kFogSkyDist`

— and the path approaches `kFogSkyDist` at the horizon and `H/rd.z` looking up with no kink
anywhere between. `rd.z ≤ 0` (a below-horizon sky fill) falls out of the same expression.
**Any future clamp on a smoothly-varying visual quantity should be read as this defect until
proven otherwise:** a `min()` does not cap a gradient, it replaces part of it with a plateau,
and a plateau in a gradient has an edge. The helper is
`skyFogOpticalDepth(ro, rd, strength)` in `pathtrace.comp` — **not** `pt_common.glsl`, because
it reads `pc` and the GI bake includes that header (INV-6). Fold with the same
`sky = sky · transmittance + inscatter` used everywhere else:
- **Mode 6:** `svgf_composite.comp` **cannot** compute the sky fog itself — it
  `#include`s only `formulas.glsl` / `pbr_neutral_tonemap.glsl`, not `pt_common.glsl`,
  so it has no access to `kFogMaxDist` / `kFogBaseDensity` / the tints. So do it the
  cheap, plumbing-free way: have the **megakernel's mode-6 sky branch write the
  closed-form aerial fog into the half-res `fogImg`** for sky pixels (it already holds
  the `pt_common` consts) — the sky branch wrote **no** fog there before L1b — and the
  composite's **existing** fog fold on the sky-passthrough branch
  (`svgf_composite.comp:100-103`) then picks it up **unchanged**. No new composite-shader
  code, no duplicated consts (INV-5-consistent).
- **Mode 4:** in the megakernel sky branch, after `colour = skyPanorama(...)`
  (`pathtrace.comp:1328`), fold the closed-form fog in before the write.

Distant peaks fade into the haze colour; the near horizon matches the wall-line fog
because it is the **same medium**. Because the sky is always outdoors, this term needs
**no up-ray** and is cheap (a per-pixel closed form, no shadow ray). Fog-off
(`rb_fog == 0`) leaves `transmittance = 1, inscatter = 0` → `sky · 1 + 0`, so the sky
stays **byte-identical** (INV-7/INV-8). The existing `skyPanorama` `SKY_FOG_COL`
screen-space band (`:763-764`, mixed at `:771`) overlaps the real distance-fog and must be
reconciled so the horizon is not **double-hazed**; L1b halved it, and L1c re-judges it
against the near-white base (Q14).

**The sky's in-scatter tone follows `kFogColor` too (2026-07-25; SHIPPED).** Both closed
forms now in-scatter `kFogColor` (`pathtrace.comp`, the two `kFogColor * skyFogGain(dir)
* (1.0 - trans)` lines, each marked "L1c tone"). `skyFogGain` is the gain open-sky air gets in
the march, the sun's phase share included, so the sky's haze and the walls' change with
heading together. This passage said the swap was still owed
until 2026-08-03, when it had in fact landed with L1c. It had to move
alongside the foreground — otherwise the mountains haze **cool blue** while
everything in front of them goes near-white, producing precisely the sky/wall seam L1c's
own acceptance criterion is there to catch. Wisp-free (INV-10), but **not**
colour-frozen.

## 5. Data & resources

- **L1: one new image — a half-res fog target** (`RGBA16F`, §4.6) — **plus its descriptor
  bindings**: a megakernel **write** target and a `svgf_composite.comp` **read** input
  (mode 6). L1 adds no SSBO, light/emitter buffer or vertex data — it reuses the
  existing `Emitters` buffer + sky.
- **L3: the fog-light grid**, an SSBO at set 0, binding 6 (`FogLights` in
  `pathtrace.comp`, filled by `UploadFogLightGrid`). It holds `RB_FOG_LIGHTS_PER_CELL`
  lights per seep-grid cell, each `RB_FOG_LIGHT_FLOATS` = 8 floats: `(pos.xyz, reach)`
  and `(Le.rgb, vis)` (§4.4(b)).
- **Push constants — the two genuinely-free lanes.** DOOM-0183 grew
  `RtPushConstants` to **240 B** (`static_assert(sizeof==240)` in `r_vulkan.cpp` `RecordRtTrace`;
  `pcr.size = 240` in `CreateComputeLayout`) and consumed `misc6.x` (ripple time), `misc6.y` (wet
  toggle). The **only** free components were **`misc6.z` and `misc6.w`**. This feature
  uses **exactly those two**, needing **no** struct growth (L1 already wired `misc6.z`,
  in `RecordRtTrace`; `misc6.w` stays `0` until L4):
  - **`misc6.z` = `rb_fog` strength** — a small **uint** (0..3; `0` = off, which also
    *is* the on/off state), written/read exactly like `misc6.y = rb_wet`
    (`pc.misc6[2] = (uint32_t)rb_fog` in `RecordRtTrace`; the shader reads a `uint`).
  - **`misc6.w` = global haze density** — a **bit-cast float** (like `misc6.x` ripple
    time: bit-cast in on the C++ side, `uintBitsToFloat` in the shader); the
    hell-level haze from `rb_view_t` (§4.5), `0.0` on non-hell levels.
  - **`pc.fogFloorZ` = the outdoor fog layer's altitude** (added 2026-07-27) — a **bit-cast
    float** in world units, from `rb_mesh_t::fogFloorZ`, which `RB_BuildLevelMesh` sets to the
    lowest floor among the level's open-sky sectors (`0` if it has none, in which case nothing
    reads it: the seep field's open-sky mask is `0` everywhere, so no sample takes the
    outdoor branch — the up-ray this clause used to name was deleted by DOOM-0276). It
    costs **no push-constant budget** — it
    occupies the first of the two pad words `misc6`'s 16-byte alignment already forced, so the
    range stays 240 bytes and `-rtverify`'s 184-byte prefix is untouched. Per level, not per
    frame, but it rides the same push as everything else rather than earning a UBO.
  - Everything else is a **compile-time `const`** per house convention
    (DOOM-0181/0183 §5), each with a starting value so L2–L4 are buildable without a
    round-trip: `kSunDir` = `normalize(0.30, 0.30, 1.0)`, `kFogSteps` = 24
    (**the L1c raise to ~40 was measured, falsified and reverted 2026-07-30** — not open),
    `kFogBaseDensity` = 0.0033 (**the L1c ≈2× raise was tried and REVERTED 2026-07-30 —
    this is the shipped value, not an interim one**), `kFogMaxDist` = 2048,
    **`kFogSkyDist` = 2048** (the sky's GRAZE CLAMP since 2026-07-27, no longer "the sky's
    distance" — §4.6a), `kFogPoolHeight` = 112 (**outdoor** e-fold height),
    **`kFogIndoorPool` = 18** (roofed air keeps the shallower bank),
    `kFogAnisotropy` = 0.40, `kGooTint` = `(0.35, 0.85, 0.30)`,
    `kIndoorFogScale` = 0.05, the per-source
    strengths (**shipped 2026-08-02: `kSkyShaftStrength` = 0.85, `kTorchShaftStrength`
    = 0.047 — both were first guessed at 1.0 and this list said so until corrected**),
    **`kAreaDensity` = 0.0020** (§4.5's profile density), **`kFogFloorFallback`**
    and **`kTorchFalloff`** (§4.3/§4.4). **`kFogFloorFallback` was never needed** and is not in the
    tree — the outdoor reference is the per-level `pc.fogFloorZ` and the indoor one is
    camera-relative (§4.3).  **`kTorchFalloff` is discharged, corrected 2026-08-02:** it
    shipped as each light's baked **`softR2`** (`fog_light.h`), the softening radius
    SQUARED in the falloff denominator, so no constant of that name is owed. **`kFogDepthSigma`** (L5's bilateral guide, §4.6 — a
    distance in **world units** between two hit positions, not a depth ratio) is the **one
    exception: it is declared in `svgf_composite.comp` itself, NOT in `pt_common.glsl`**, because
    that shader includes only `formulas.glsl` and `pbr_neutral_tonemap.glsl` — the same limitation
    §4.6a leans on to justify computing the sky fog in the megakernel. **Shipped today** (`pt_common.glsl`, verifiable by grep): `kFogSteps`,
    **`kSkyAmbientFrac`** (= 0.65 — L2's ambient/directional split, §4.4(a)'s correction box;
    the most load-bearing constant in L2 and previously missing from this list),
    **`kWispSquashZ`**, **`kWispTexels`**,
    `kFogMaxDist`, **`kFogSkyDist`**, `kFogBaseDensity`, `kSunDir`, `kSkyShaftStrength`,
    `kTorchShaftStrength` (= 0.047),
    `kIndoorFogScale`, `kFogPoolHeight`, **`kFogIndoorPool`**,
    `kEyeAboveFloor`, `kFogAnisotropy`, `kGooTint`, **`kFogLightsPerCell`**
    (= 2 — L3's per-cell light budget, and the constant that bounds its per-sample cost),
    **`kIndoorSkyLight`** (= 0.45). `kAreaDensity` shipped with L4.
    **The 2026-07-25 constants belong to the same inventory:**
    `kFogColor` = `(0.55, 0.56, 0.56)`, `kWispAmp` = 0.6, `kWispWeight2` = 0.7,
    `kWispFreq1` = 1/512, `kWispFreq2` = 2.5·`kWispFreq1`, `kWispVel1` = `(8, 3, 1)`,
    `kWispVel2` = `(−3, 4, 0.3)` units/s (deliberately **slower** than `kWispVel1`, §4.3b), `kWispOffset2` = `(17.3, 5.1, 23.7)`,
    **`kFloorFogDensity`** = 0.010, **`kFloorFogPool`** = 24, **`kFloorFogRange`** = 256
    (§4.3c's second layer — `kFloorFogPool` ≪ `kFogPoolHeight`, `kFloorFogRange` ≪ `kFogMaxDist`;
    **none of the three is in the tree yet**; the arithmetic behind all three is in §4.3c, and
    Q25 owns them on hardware),
    `kSeepMax` = 0.5, `kSeepFalloff` = 192, `dMax` = `8 · kSeepFalloff` (the seep field's
    finite unreachable/void sentinel — §4.3a) (values derived in §4.3a/§4.3b; `kWispAmp`
    and `kWispWeight2` are owned by Q21 alongside `kWispFreq1`).
    **Four of the figures in the paragraph above are the values first written down, not
    the values that shipped** (corrected 2026-07-30 — this bullet is the implementer's
    lookup table, so a stale number here is read as authority): `kSeepMax` ships **0.9**
    and `kSeepFalloff` **384** (the DOOM-0281 re-tune, §4.3a), `kWispAmp` ships **1.0**
    and `kWispFreq1` **1/192** (L1c's tuning, §4.3b), and `kFogColor`, `kWispAmp`,
    `kWispWeight2`, the octave frequencies/velocities, `kSeepMax`, `kSeepFalloff` and
    `dMax` are all **in the tree now** rather than pending. **L1e shipped, so its three constants are in the tree too**
    (`kFloorFogDensity`, `kFloorFogPool`, `kFloorFogRange` — `marchFog` calls
    `floorFogDensity()`), and so is L4's `kAreaDensity`. `kTorchFalloff` shipped as
    the baked `softR2`.
    **The two octave velocities changed again on 2026-08-01 (DOOM-0300), and the reason
    matters more than the numbers**: `kWispVel1` ships **`15 · (8, 3, 1)`** and `kWispVel2`
    ships **`−kWispVel1`**, so the "deliberately slower second octave" noted above is no
    longer true and the pair is now *exactly* opposed. Both halves are measurements against
    Silent Hill 2 rather than taste — 15× because SH2's fog restructures in under ~2.2 s
    where ours needed 24 s to cross one noise cell, and exact opposition because a
    best-shift search over SH2 explains 0–1 % of its change by translation: that fog churns
    in place and has no wind. Exact opposition also makes DOOM-0300's per-level
    `wispAngle` safe, since rotating both by one angle leaves their sum identically zero.
    **DOOM-0289 adds three quantities (five `#define`s), and none is a `k*` shader const**
    (2026-07-30). The sun-clearance field is built C-side, so they live in `r_mesh.h`
    beside `RB_SEEP_DMAX`: **`RB_SUN_DIR_X/Y/Z`** (the mirror of `pt_common.glsl`'s
    `kSunDir` — the shader stays authoritative), **`RB_SUN_NEVER`** = 128 (the finite
    no-sun sentinel, Q28) and **`RB_SUN_MARCH_MAX`** = 32 (the march's backstop). The
    shader gains **no** new constant at all: it reads two more channels of a texture it
    already samples. Only the runtime **strength** and the **per-level haze** vary at
    runtime, so only they take lanes.
  - **Budget note (INV-5):** this consumes the **last two free components** of the
    shared RT push block. Any *further* RT push value must append the final
    `misc7 uvec4` (240 → 256 B, all that `DeviceHasRT` asks a device for; after that the block is
    full). This spec deliberately stays within the free lanes and does **not** add
    `misc7`, leaving that headroom for the future.
  - The fog lanes sit **beyond the 184-byte `-rtverify` prefix**
    (`static_assert(kRtVerifyPushBytes == 184)`, `r_vulkan.cpp`; `RB_RtVerify` stops before
    `misc6`), so **`-rtverify` is unaffected** (INV-7).
- **New `rb_view_t` field for the hell flag.** `rb_view_t` (`r_mesh.h:265-273`)
  currently carries only `x,y,z,angle,extralight,skytexnum`. Add one field
  (e.g. `float hazeDensity`), computed beside `view.skytexnum = skytexture`
  (`r_backend.c:181`) from `gameepisode`/`gamemap` + the sky, and written to
  `misc6.w`. (`r_backend.c` does not reference `gameepisode`/`gamemap` today; the
  compute brings them into scope.)
- **Runtime dial `rb_fog` — already shipped (`f8c6b1f`)**, `rb_detile`-style 0..3 value,
  `rb_wet`-style wiring. **Only the menu rows below remain unbuilt** (no `ef_fog` /
  `vid_fog` / `M_ChangeFog` exists in `m_menu.c` yet):
  `extern "C" { int rb_fog = 1; }` in `r_vulkan.cpp` (beside `rb_wet`) — a
  **subtle "Low" on by default**, matching the on-by-default effect siblings
  (`rb_wet=1`, `rb_filth=1`, `rb_detile=2`) so atmosphere is present out of the box
  (perf-gated at L6; flip to `0` for off-by-default if review prefers — Q10); a config
  row `{"rt_fog", &rb_fog, 1}` in `m_misc.c` defaults (`:275`, beside `rt_wet` `:274`);
  the value written to `pc.misc6[2]` (in `RecordRtTrace`, beside `misc6[1] = rb_wet`).
  `rb_fog` is a
  small **strength** integer (0..3, `0` = off), so the menu "Strength" row and the
  on/off state share it. **The 0..3 → density-multiplier mapping is
  `fogStrengthScale()` = `0.35` (Low) / `0.65` (Med) / `1.0` (High)**
  (`pt_common.glsl:65-67`) — load-bearing, since §4.3b's sky-transmittance arithmetic is
  quoted against it.
- **Menu rows — place like `rb_wet` (both menus, DOOM-0206 doubled them), behave like
  `rb_detile` (a 0..3 cycle with a name table, NOT a boolean).** `rb_wet` shows as a
  row in the legacy Effects menu **and** the crisp Video menu, so the fog row goes to
  the same two menus; but a multi-value strength dial is the `rb_detile` pattern
  (`M_ChangeDetile` cycles `0..2`, drawn via `detileNames[]`), not the boolean
  `rb_wet`/`M_ChangeWet` On-Off. That is **seven** edits + one string table, not two —
  adding only the menuitem arrays ships a blank/mislabelled row (or fails to compile):
  1. **Enums:** `ef_fog` in `effects_e` and `vid_fog` in `videoitem_e`
     (`m_menu.c:501-510` / `543-565`).
  2. **Menuitem arrays:** the row in `EffectsMenu[]` (`:512-520`) and `VideoMenu[]`
     (`:567-588`), both bound to `M_ChangeFog`.
  3. **Legacy inline draw:** a label + value pair in `M_DrawEffectsMenu` keyed on
     `ef_fog`, mirroring the `"De-tile:"` + `detileNames[rb_detile]` row
     (`m_menu.c:1464`), not the boolean `"Wet liquid:"` row.
  4. **Crisp label table:** a `videoLabels[]` entry for `vid_fog` (`m_menu.c:1494`).
  5. **Crisp value switch:** a `case vid_fog:` in `M_VideoCrispValue` returning
     `fogNames[rb_fog]`, mirroring `case vid_detile:` (`m_menu.c:1557`), not the
     `"On"/"Off"` `case vid_wet:`.
  6. **Shared handler + name table:** `M_ChangeFog` mirroring `M_ChangeDetile`
     (`rb_fog = (rb_fog + 1) % 4`), used by both menus, plus a new name table
     `char fogNames[4][6] = {"Off","Low","Med","High"}` — matching
     `detileNames`'s fixed 2-D form (`char detileNames[3][7]`, `m_menu_video.c`), not a
     `const char*[]`.
  7. **Forward declaration:** `void M_ChangeFog(int choice);` beside
     `void M_ChangeWet(int choice);` (`m_menu_local.h`). Without it the menuitem arrays
     reference an undeclared function and the file does not compile.
  So the "Strength" presentation Off/Low/Med/High maps to `rb_fog` 0..3. Placement =
  wherever `rb_wet` sits; mechanism = the `rb_detile` multi-value pattern.
- **Hotkey — already shipped (`f8c6b1f`), not L6 work.** `;` is wired at
  `i_video.c:479-487` (cycles `rb_fog` 0..3 and prints `Volumetric fog: <level> (RT
  only)`); the toggle chain now runs `i_video.c:412-487`. Retained here as the record of
  why that key: it was the free one — `;`
  (`SDLK_SEMICOLON`) is unused (`]`=de-tile, `[`=filth, `'`=wet, `` ` ``/`~`=RT view
  cycle — the same physical key — and `` \ ``=per-pass GPU profiler are taken;
  verified `i_video.c:425` / `:433`). Cycles `rb_fog` and prints `Volumetric fog: <level>`.

- **2026-07-24 amendment — no new runtime resource.** The open-sky standard (§4.3a)
  and the sky-backdrop fog (§4.6a) add **no push-constant lane, no SSBO, no new image**:
  `skyExposure` is read from the seep field's `.g` mask (DOOM-0276 replaced the up-ray this
  clause used to name), the sky
  fog is a per-pixel closed form, and `kIndoorFogScale` / `kFogMaxDist` are compile-time
  `const`s. So **INV-5 holds unchanged** — still 240 B, `misc6.z/.w` the only runtime
  lanes *in `RtPushConstants`*. (Note the composite-side fog gate is a **separate**
  pre-existing lane, not touched here: `svgf_composite.comp` has its own 120-byte
  `SvgfPC` struct — `static_assert(sizeof(SvgfPC) == 120)` in `r_vulkan.cpp` — and L1
  mirrors `rb_fog` into its free `misc3.y` since `SvgfPC` has no `misc6`, written at
  `r_vulkan.cpp` `RecordRtTrace`. That lane is out of scope for this "no new lane" claim, which is
  about the megakernel push block.) The **only** optional data addition is the fallback bit
  **`RB_MESH_OUTDOOR = 0x100`** on the existing per-vertex `flags` int — specified once
  in §4.3a and not restated here. **Not built:** L1b shipped the up-ray; the bit is
  retained as a standing perf lever (§4.3a, §6).

- **2026-07-25 amendment — two new sampled images; still no new push lane.**
  - **A 3-D noise volume** for the wisps (§4.3b) — `R8`, start `64³` (~256 KB),
    **generated on the CPU at startup** from a **fixed compile-time seed** with a uniform
    `[0,1]` value-noise generator (mean `0.5`, which §4.3b's mean-1 `wisp` form assumes) —
    **determinism is load-bearing, not incidental**: `-shotcompare`'s golden gate (§6) is
    only a valid pass/fail if the volume is byte-identical run to run, so a time- or
    address-seeded generator would silently turn that gate into noise. Built once after the
    Vulkan device exists, beside the other startup uploads. Not shipped as an asset —
    **no file enters the tree**, so the
    provenance/licence checklist in `docs/standards/assets.md` does not apply at all
    (that standard governs assets entering the repo, not data synthesised at runtime). Trilinear filtering, `REPEAT` wrap on
    all three axes. The two octaves are two taps at different scales, so **one** volume
    serves both; it is level-independent and built once.
  - **Host-side, per level (DOOM-0289):** two more `float[w·h]` arrays on `rb_seep_t`
    (`zLo`, `zHi`), their `std::vector<float>` mirrors on the Vulkan side, and the
    **retained** `rb_cellgeom_t` grid the clearance rebuild marches over (~16 B/cell).
    Worst case at `256×256`: ~1.0 MB of cell geometry and ~1.0 MB of float arrays, against
    the 512 KB texture — **the host allocations are the larger half**, worth stating
    because the texture is the part everyone counts. E1M1's 75×47 grid is ~110 KB all
    told, and all of it is freed with the field at level teardown.
  - **A 2-D outdoor-distance field** for the seep (§4.3a amendment) — **`RGBA16F`**, and
    the channel count has grown twice as the same grid answered more questions:
    `R16F` (L1d, distance alone) → `RG16F` (DOOM-0276 added the `.g` open-sky mask,
    2026-07-27) → **`RGBA16F` (DOOM-0289 added `.b`/`.a` = the sun-clearance interval
    `zLo`/`zHi`, 2026-07-30 — §4.4's amendment)**. Not `R8` at any width, because
    normalising `d` against `kSeepFalloff` would cap representable
    distance at 192 units, flooring `exp(-d/kSeepFalloff)` at `e⁻¹ = 0.368` and so
    `skyExposure` at ≈`0.22`, four times the intended indoor floor, everywhere).
    Covers the map's XY extent at `64`-unit cells (a large vanilla map stays well under
    `256×256`, i.e. ≤ 512 KB at four channels — ≤ 256 KB before DOOM-0289, ≤ 128 KB
    before DOOM-0276). **Rebuilt per level**, beside the existing mesh build, and
    re-flooded mid-play by DOOM-0281 when an opening flips.
    **One image, one sampler, one descriptor, one tap** — that is the whole reason each
    new question has been answered by widening this field rather than adding another
    resource: the tap is already inside the march loop, so a channel is free where a
    second lookup would not be.
  - **A small UBO carrying the field's world→texel transform** (map XY origin + inverse
    cell size + texel dimensions). This is **per-level runtime data**, so it can be
    neither a compile-time `const` nor a push lane (INV-5 is full) — without it the
    shader cannot turn `p.xy` into a texture coordinate and L1d stops at its first line
    of shader code. It rides the **same existing set 0** (`g.rtDsLayout`) as the two images —
    there is no new set; see the next bullet. Concretely: noise volume = binding 3, seep field =
    binding 4, this UBO = binding 5, continuing from the shipped bindings 0–2. INV-5 is
    about the **`RtPushConstants` block** and is unaffected by a UBO in a descriptor
    set.
  - **Neither BINDLESS sampled-image set can be appended to — so the new resources go on a
    FIXED set instead.** Both `set 1` and `set 3` end in a
    `VK_DESCRIPTOR_BINDING_VARIABLE_DESCRIPTOR_COUNT_BIT` bindless array
    (`set 1` binding 2 = the R8 material array, `r_vulkan.cpp` `CreateDescriptors`; `set 3`
    binding 1 = the bindless PBR array, `CreateHdSetLayout`), and Vulkan requires that binding
    to be the **highest** in its set — so a new `set 1` binding 3 or `set 3` binding 2
    is invalid without renumbering the bindless array. `set 1` binding 1 is **not** free
    either: it is the 2D HUD/menu overlay (`r_vulkan.cpp` `CreateDescriptors`), declared host-side
    even though no compute shader names it. And `g.dsLayout` is referenced by **four** pipeline
    layouts — at **set 1** in RT (`CreateRtComputePipeline`) and bake (`CreateBakePipeline`), at **set 0** in the shadow
    (`CreateShadowResources`) and raster-world (`CreatePipeline`) layouts — not just the bake. **But sets 0 and 2 have no such constraint** and are the right home: `g.rtDsLayout`
    (set 0) is three fixed bindings (`r_vulkan.cpp` `CreateRtComputePipeline`) and `g.svgfDsLayout`
    (set 2) is ten fixed bindings (`CreateSvgfDescriptorLayout`) — indeed **DOOM-0011 L1 already appended
    to set 2** (`fogImg` at binding 9, `pathtrace.comp:62`; `const uint32_t counts[10]`,
    `r_vulkan.cpp` `CreateSvgfDescriptorLayout`, "added without disturbing 0-8"). So: put the noise volume, the
    distance field and the transform UBO on **`g.rtDsLayout` (set 0)** as new bindings.
    **Two consequences that must ship with them:** (i) `g.rtDs` is allocated from a pool
    (`CreateRtComputePipeline`) sized only for `ACCELERATION_STRUCTURE` + `STORAGE_IMAGE`, so
    `COMBINED_IMAGE_SAMPLER` + `UNIFORM_BUFFER` pool sizes have to be added or the
    allocation fails; (ii) set 0 is the **same set the mode-5 `-rtverify` path binds**
    (`RB_RtVerify`), so the new bindings need `PARTIALLY_BOUND` (or dummy descriptors bound on
    that path) — otherwise "`-rtverify` is unaffected" (INV-6/INV-7) stops being true the
    moment the bindings are declared.
    This keeps the set **count at 4**, leaves the `-rtverify` bind site (`RB_RtVerify`) and the
    display bind site (`RecordRtTrace`) each binding the same four sets, and leaves the bake
    untouched by construction (INV-6). A separate fifth set (the
    `r_vulkan.cpp` `UploadSeepField` precedent) is the fallback if set 0 proves awkward.
  - **No new push-constant lane.** Wisp drift reuses **`misc6.x`** (DOOM-0183 ripple
    time, `r_vulkan.cpp` `RecordRtTrace`); everything else new (`kFogColor`, `kWispAmp`,
    `kWispWeight2`, the octave frequencies/velocities, `kSeepMax`, `kSeepFalloff`) is a
    compile-time `const` per house convention. **INV-5 holds unchanged** — still 240 B,
    with `misc6.z/.w` still the only fog runtime lanes.

## 6. Performance budget

**The budget at a glance.** Each layer has its own ceiling so that no early layer can quietly
eat the whole allowance and leave the later ones unbuildable. Only the last row is a
pass/fail gate; the rest are go/no-go spot-checks.

| Layer | Its own ceiling — unless marked † | Running total must stay under |
|---|---|---|
| **L1b** *(shipped)* | ≤ 4 % | 4 % |
| **L1e** | ≤ 0.5 % on top of L1b — pure ALU inside the existing loop, **no new ray** | 4 % — see ‡ |
| **L1c** | `8 % − Δ(L1b)` — whatever L1b left | 8 % |
| **L1d** | ≤ 1 % (the seep tap) | 9 % |
| **L2–L5** (+ **L2b**) | † **≥ 6 % reserved for them to share.** L2b spends none of it — it *returns* what L2 overspent | 15 % |
| **L6** | measures, adds nothing | **15 % — the formal pass/fail** |

‡ **L1e ships before the pending Δ(L1b) measurement**, and that measurement is a fog-**off** vs
fog-**on** A/B, not a per-layer one — so the Δ this table eventually records is Δ(L1b + L1e), and
that is the number L1c's `8 % − Δ(L1b)` gate reads. No other row moves. If the combined figure
overruns 4 %, the floor fog's three constants are the first lever to reach for: it is the only new
term added since L1b shipped, and its cost is arithmetic, not rays.

† The L2–L5 figure is a **floor, not a ceiling** — a promise *to* those layers. After L1c and
L1d have taken their slices, at least 6 % of the 15 % must still be unspent. All percentages are of
**present-total in milliseconds**, fog-off vs fog-on over the same walk. The prose below
derives these; the table is the version to check against.

> ### ⛔ MEASURED 2026-07-27 — the fog costs **+35 %**, and the 15 % gate is already blown
>
> The A/B this section has owed since L1b shipped, taken on the RX 6600 in E1M1 (Ultra, RT view,
> 50 % render scale, `\` profiler, one session, fog **High** then **OFF**):
>
> | | fog High | fog OFF | Δ |
> |---|---|---|---|
> | **present-total** | **32.53 ms** (median 32.84) | **24.15 ms** (median 24.36) | **+8.38 ms = +34.7 %** |
> | GPU megakernel | 21.21 ms | 13.27 ms | **+7.93 ms** |
> | GPU denoise+taau | 7.01 ms | 6.75 ms | +0.27 ms |
> | GPU blit | 0.29 ms | 0.28 ms | +0.01 ms |
> | CPU build | 3.61 ms | 3.51 ms | +0.10 ms |
>
> **Read it as Δ(L1b + L1d + L1e), not Δ(L1b).** The A/B is fog-off vs fog-on and all three had
> landed, exactly as footnote ‡ anticipated. **95 % of the cost is in the megakernel**, i.e. inside
> `marchFog` — not in the denoiser, not on the CPU, and not in L1d's texture tap (the seep fill is
> load-time and its runtime tap rides in that same figure without moving the CPU column).
>
> **Caveat, stated because it changes what the number can be used for:** the two halves were *not*
> the same walk — 74 samples with fog on against 18 with it off — so the present-total figure
> carries whatever the scene difference contributes. It is not precise enough to tune against. It
> is far more than precise enough for the decision it forces: an 8 ms step is not a walk artifact,
> and the per-pass split corroborates it independently.
>
> **Consequences, and neither is optional.** L1c's allowance was `8 % − Δ(L1b)`, which is now
> *negative*; and L1c would itself raise `kFogSteps` 24 → ~40 (**+67 % more samples, each carrying
> the up-ray**) and double the density. **A perf pass has to come before L1c**, not after it. The
> lever list below was written for exactly this moment; the up-ray is named there as the pole and
> the measurement agrees.

> ### ✅ RE-MEASURED 2026-07-27 after DOOM-0276 — the fog now costs **+4 %**, inside the gate
>
> Same RX 6600, same E1M1, same 50 % render scale, RT view, fog **High** vs **OFF**. Method
> tightened over the notice above: the camera **stands at the spawn point** instead of walking,
> both builds get an explicit `-iwad` (without it the DOOM-0060 chooser picked a *different game*
> across two otherwise-identical runs — DOOM-0280), each configuration is run **three times for 31
> profiler samples each**, and the pre-change build is measured in a git worktree at `8522b23` so
> the two are the same scene, same second, same machine state.
>
> | | fog High | fog OFF | Δ |
> |---|---|---|---|
> | **before** — present-total | 32.03 ms | 23.66 ms | **+8.37 ms = +35.4 %** |
> | **before** — GPU megakernel | 20.04 ms | 11.85 ms | +8.19 ms |
> | **after** — present-total | **24.53 ms** | 23.55 ms | **+0.98 ms = +4.2 %** |
> | **after** — GPU megakernel | **12.56 ms** | 11.75 ms | +0.81 ms |
>
> **The fog-off column is the control**, and it is the reason to trust the rest: DOOM-0276 touches
> only code inside the `rb_fog != 0` march, so fog-off *must* be unchanged — and its median is
> 12.19 ms of megakernel on both builds, to the hundredth. The before-column also reproduces the
> walk-based `+8.38 ms / +34.7 %` above to within 0.1 ms by a completely different sampling method.
>
> **Net on the frame that matters:** 32.03 → 24.53 ms present-total, **31.2 → 40.8 FPS**, and the
> feature lands at **+4.2 %** against its ≤ 15 % gate. **L1c is unblocked**, with roughly 11 points
> of gate left to spend — though the honest reading is that the fog is no longer where the frame
> goes: 23.6 ms of the 24.5 is everything else.
>
> **Look, checked before the number was believed** (`-shotverify`, same spawn view, both builds):
> mean-abs-error **2.93/255**, against **1.09/255** between two runs of the *same* build — so about
> 1.8 of real change, which is the roofline moving onto the 64-unit grid, and nowhere near what
> "the fog stopped being drawn" would score. Both sit under the project's own `-shotcompare` fail
> bar of 3.0. `-rtverify` PASS (rel-MSE 0.0796 %, white furnace 0.000000). **The doorway threshold
> is still a user play-test**, not a screenshot: that is where the half-cell error lives.

> ### ⛔ MEASURED 2026-07-30 — L2 blew the gate again, and `master` ships it
>
> Same shape of failure as the boxed notice two above, same cause (one ray per march
> sample), same fix available (a load-time field). E1M1 courtyard, **default
> `rt_fog = 1` (Low)** — not High — 50 % render scale, RT view:
>
> | | fps | GPU megakernel |
> |---|---|---|
> | pre-L2, fog **off** | 43 | 12.7 ms |
> | pre-L2, fog **Low** | 40 | 13.4 ms |
> | **L2 (`544ae84`), fog Low** | **25** | **27.0 ms** |
>
> The fog's own cost went **0.7 ms → 14.3 ms**, of which the sun ray is **13.6 ms** —
> **19× the entire rest of the fog**, for **−15 fps**. Against the ≤ 15 % gate that is
> roughly **+60 % of present-total** (derived from the fps and megakernel columns; the
> exact present-total A/B is L2b's Step 6, and it is the number that counts). At
> `rt_fog = 3` the megakernel is 26.5 ms against 15.4 ms with fog off.
>
> **Two things make this worse than the 2026-07-27 notice, not equivalent to it.**
> (i) It is measured at **Low**, the shipped default (Q10) — so it is live for anyone
> playing Ultra RT right now, not a High-only worst case. (ii) It **blocks L3**: torch
> shafts add their own per-sample work, and there is no honest way to measure that on
> top of a march that is already 19× over.
>
> **The fix is DOOM-0289 (§4.4's 2026-07-30 amendment)** — the ray becomes two more
> channels on the field the march already taps, so the 13.6 ms goes to approximately
> nothing and the fog should return to about its pre-L2 cost plus the HG phase (pure
> ALU). L2b carries the re-measurement; **L2 is not "done" until that number is in this
> section.**

> ### ✅ RE-MEASURED 2026-07-31 after DOOM-0289 (L2b) — the fog costs **+3.2 %**, and the gate passes
>
> RX 6600, E1M1 **standing at the spawn**, Ultra RT, 50 % render scale, explicit `-iwad`,
> `-noinput` on every run, the `` \ `` profiler enabled via `rt_profile` in a throwaway
> `-config` (a key press cannot reach a `-noinput` run). **Three runs per configuration**,
> ~121 profiler samples pooled per cell, **medians**. The pre-change build is a git
> worktree at `544ae84`, so both halves are the same scene, second and machine.
>
> | | present-total | vs its own fog-off | GPU megakernel | fps |
> |---|---|---|---|---|
> | **before** (`544ae84`) fog **off** | 24.88 ms | — | 14.41 ms | 40 |
> | **before** fog **Low** | 35.75 ms | +10.87 ms = **+43.7 %** | 24.50 ms | 28 |
> | **before** fog **High** | 35.93 ms | +11.05 ms = **+44.4 %** | 24.58 ms | 28 |
> | **after** (L2b) fog **off** | 22.46 ms | — | 12.22 ms | 44 |
> | **after** fog **Low** *(shipped default, Q10)* | 23.52 ms | +1.05 ms = **+4.7 %** | 13.17 ms | 42 |
> | **after** fog **High** *(the gate)* | **23.18 ms** | +0.71 ms = **+3.2 %** | 13.01 ms | 42 |
>
> **The gate is High ≤ 15 % and it lands at 3.2 %.** The 13.6 ms sun ray is gone: the fog's
> own megakernel share is **0.79 ms** where it was 10.17. On the frame that ships, Low goes
> **35.75 → 23.52 ms present-total, 28 → 42 fps**.
>
> **Low and High are within noise of each other after the change** (23.52 vs 23.18 ms), which
> is itself corroboration: `rb_fog` scales *density*, not sample count, so once the
> per-sample ray is gone there is little left for the dial to move. Reported rather than
> smoothed over — High measuring a shade cheaper than Low is a plausible early
> `trans < 0.003` break, not a result to lean on either way.
>
> #### ⚠ The fog-off control MOVED, and the explanation is a finding in its own right
>
> Task L2b's Step 8 makes fog-off the control on the grounds that this change touches only
> code inside the `rb_fog != 0` march. It moved anyway — **14.41 → 12.22 ms of megakernel**
> — which on its face invalidates the A/B. It does not, and the reason was measured rather
> than argued, on a third worktree at `b7f4329` (the commit *before* L2), same harness:
>
> | fog **off**, all three builds | megakernel | fps |
> |---|---|---|
> | pre-L2 `b7f4329` — no sun ray in the shader at all | **12.01 ms** | 45 |
> | L2 `544ae84` — ray present, never executed | **14.41 ms** | 40 |
> | L2b (this change) — ray deleted | **12.22 ms** | 44 |
>
> **L2's ray cost 2.40 ms per frame with fog switched OFF.** `rb_fog` is a *push constant*,
> not a spec constant (unlike the view mode, DOOM-0129), so the `rayQueryEXT` sat in the
> compiled megakernel on every pixel of every frame regardless of the dial, and a ray query
> costs registers whether or not control flow reaches it. Deleting it returns 2.19 of those
> 2.40 ms; the 0.21 ms residual against pre-L2 is the widened `RGBA16F` tap and run-to-run
> noise. **So the honest control is pre-L2 vs L2b — 12.01 → 12.22 ms — and it holds.**
>
> Two consequences worth carrying forward. **(i)** L2's regression was *larger* than the
> 2026-07-30 notice recorded: −15 fps with fog on, and ~5 fps more that nobody attributed to
> it because fog was off. **(ii) "It is inside a `rb_fog`-gated branch, so it cannot cost
> anything when fog is off" is false in this shader**, and any future layer that adds a ray
> query to `marchFog` must be measured with fog **off** as well as on. That is a standing
> correction to how this section's A/B is read, not a one-off.
>
> #### Method notes, both learned the hard way this session
>
> - **`-noinput` did not exist at `544ae84`.** It landed in `b23d609` (DOOM-0287), *after*
>   the L2 commit, so the older half silently ignored the flag, grabbed the pointer, and a
>   stray mouse movement turned its camera mid-run — caught by the user, not by the harness.
>   The fix is to **cherry-pick `b23d609` into any pre-DOOM-0287 worktree** before measuring;
>   it touches `i_video.c` only, nothing in the renderer. Both control worktrees here carry
>   it. Any future A/B against a commit older than `b23d609` needs the same step.
> - **Level-load fill:** 0.6–0.8 ms before, **0.8–0.9 ms after** on E1M1's 75×47 grid — the
>   clearance march adds **~0.2 ms** to a load-time pass, against L1d's ≤ 20 ms budget. The
>   field's own count is on the same line: **2937 no-sun cells of 3525, 572 of them
>   open-sky**.
> - **Clearance-only rebuild (Q30's number, and it settles Q30):** **0.08–0.18 ms**, typical
>   **0.12 ms**, measured on a live frame with a throwaway hook moving a sector plane between
>   two open heights (no opening flips, so only the clearance latch fires — the seep's
>   detector correctly stays silent). A 40-tic lift therefore costs ~40 × 0.12 ms spread over
>   a second, about **0.5 % of one frame each**. **No rate limit is needed**, and that is a
>   measurement rather than a budget — the Q22 lesson applied rather than relearned.

> ### The clearance march, verified against a falsifiable prediction (2026-07-31)
>
> The build line's no-sun count is a **weak** detector on its own and this is worth recording,
> because the obvious reading of it is wrong. An open-sky cell's interval only *empties*
> under a roof; a wall beside it merely raises `zLo`. So the count cannot respond to the sun
> at all for outdoor air — measured flat at **2937 across sun elevations from 19° to 87°**,
> which looks exactly like a march that is ignoring its input.
>
> **It is not. The statistic that must move is the lit band**, and it does, monotonically and
> in the direction geometry demands (mean `zLo` over genuine open-sky cells, E1M1, by
> temporarily varying `RB_SUN_DIR_Z`):
>
> | sun elevation | mean `zLo` |
> |---|---|
> | 19° | **109.7** — only high air is lit; low walls block the grazing ray |
> | 50° | 15.3 |
> | **67° (shipped)** | −12.7 |
> | 82° | −38.6 |
> | 87° | −38.6 — saturated at the own-column floor clamp |
>
> The cell arithmetic closes exactly and independently: of E1M1's 920 "outdoor" cells,
> **348 are genuine open-sky air and every one is lit**, and the other **572 are void cells
> outside the map** whose BSP leaf happens to name an outdoor sector — correctly blocked.
> 348 + 572 = 920.
>
> ⚠ **That 572 is why the open-sky no-sun count reads high, and it is not a defect.** The
> seep's `.g` mask takes its sky flag from the leaf's sector (INV-12, unchanged by L2b), so a
> cell out past the map edge can read "open sky" while the clearance correctly calls it
> solid. **One lookup, two verdicts** — the amendment's own rule, visible in the statistics.
>
> #### One correction to Task L2b Step 2, found by this check
>
> The plan specified nudging the void-test sample **a quarter cell** (16 units at
> `cell = 64`) off the linedef before `P_PointOnLineSide`. That is too large by an order of
> magnitude: the subsector is resolved at the **un-nudged** point, so the test is only
> meaningful while the nudged point is still in that leaf — and **BSP leaves are far smaller
> than a cell**. A 16-unit nudge pushes any cell centre within 16 units of one of its own
> segs outside its leaf, where "behind a seg" means "in the next room", not "in the void".
> Measured on E1M1: **588 open-sky cells falsely solid at 16 units, 572 at 1 unit, 542 with
> no nudge at all**. The shipped value is **`RB_SUN_NUDGE = 1.0f` world unit** — enough to
> break the exactly-on-the-line tie the nudge exists for (DOOM geometry is 64-unit aligned
> and so is the cell, so those ties are systematic), small enough that it cannot leave a leaf
> the point was comfortably inside.
>
> #### Look identity (Step 9's instrument)
>
> `-shotverify` on the same spawn view, both builds, 3840×2160, against the project's 3.0
> fail bar — and against a **same-build noise floor of 0.003/255** (two runs of one build;
> DOOM-0287's `-noinput` made this far more deterministic than the 1.09 DOOM-0276 measured
> against):
>
> | scene | mean-abs-error |
> |---|---|
> | E1M1 | **0.066/255** |
> | E1M3 | 0.079/255 |
> | E1M6 | 0.051/255 |
>
> So the change is real — ~20× the floor, i.e. the field genuinely drives the shaft rather
> than the channel being dead, which is the failure the plan warns to look for — and it is
> very small on all three.
>
> **Read with its limit:** the E1M1 spawn is roofed, where the directional term is mostly off
> in *both* builds, so this view can only bound how much moved, not confirm the outdoor
> shafts. **The doorway beam and a building's shadow on open air remain a user play-test**,
> exactly as §7's L2b row says.

**L3's measured cost** is in §4.4's DOOM-0295 amendment. It is a megakernel-pass figure, not
a present-total A/B, so L3's share of the L2–L5 reservation is unmeasured; the cumulative gate
is L6's.

- **Baseline & method:** the DOOM-0181/0183 §6 protocol — average the `` \ ``
  profiler (`rb_profile`, DOOM-0090 — the **backslash** key; `` ` ``/`~` is the RT view
  cycle, verified `i_video.c:425` / `:433`) present-total (ms, not FPS) over a fixed ~10 s walk of the **E1M1
  green-goo room** (a sky-hole/doorway scene too, for shafts), RT-on, 50 % render
  scale, with `rb_fog` **off** then **on** (same-walk A/B, the DOOM-0187 lesson).
- **Cost shape (measure, don't assert):** the march is `kFogSteps` samples/pixel,
  each with **up to two** shadow rays (as written: the open-sky up-ray, plus the sun ray L2 adds — but see the 2026-07-27 note below, the up-ray is gone; and since L3 the emitter term is a baked buffer read, not an evaluation over emitters) at **half-res**
  (¼ the pixels) + denoise. The shadow rays are the pole; half-res + few steps +
  dither + denoise is what makes it affordable.
  **Confirmed and then acted on, 2026-07-27:** the rays *were* the pole — measured at
  **7.9 of the fog's 8.2 ms** — and the up-ray is now gone (DOOM-0276, §4.3a amendment).
  Post-swap the march carries **zero** rays per sample until L2 adds the sun ray, which
  will make it the pole in its turn. Budget L2 against the ≈0.8 ms the fog costs now, not
  against the 8.2 ms it used to.
  **And it did, exactly as predicted — 13.6 ms, see the 2026-07-30 notice above.** The
  lesson is now general enough to state as a rule for this feature: **a per-sample ray is
  never affordable in this march**, at any resolution or step count, and the two times one
  has been added it has been ~90 % of the fog's cost. After DOOM-0289 the march is back to
  **zero rays per sample**, and L3 (torch shafts, §4.4(b)) should be designed on that
  basis — Q2's "optional single occlusion ray" is not optional-but-affordable, it is the
  same mistake a third time.
- **A dedicated GPU-timer slot needs the pool grown.** The RT profiler pool is sized
  `queryCount = 8` (`CreateCommandsAndSync` in `r_vulkan.cpp`) and the RT path **already writes all 8 indices
  0–7** (`vkCmdWriteTimestamp` calls in `RecordRtTrace`; the pool-size comment in `CreateCommandsAndSync` once said "5 used" but was itself stale). So a fog-pass timer takes **slot 8**, i.e. `queryCount = 9`, and **all three** sites move
  together: the pool size (`CreateCommandsAndSync`), **both** `vkCmdResetQueryPool` calls (`RecordRtTrace` and `RB_Vulkan_Present`, each hardcoding `0, 8`), and the `vkGetQueryPoolResults` readback (`RB_Vulkan_Present`).
  A small, contained change made **with** the perf layer (L6), not silently skipped.
- **Levers held ready** (measure before cutting): the `rb_fog` **strength** dial is
  the standing perf option (though a lower strength is not automatically cheaper), plus
  reduce `kFogSteps`; reduce the grid's `kFogLightsPerCell` (there is no per-sample emitter
  occlusion ray to drop — occlusion is baked, §4.4(b)); distance-gate the march
  (`kFogMaxDist`); make mode 4 half-res too; and — the biggest new lever —
  **swap the per-sample open-sky up-ray (§4.3a) for the near-free per-surface
  `RB_MESH_OUTDOOR` flag**, trading the doorway cutoff for whole-view granularity.
  **Post-L1d this lever is no longer perf-only:** the seep branches on `openSky`, so
  coarsening it to whole-view granularity also degrades the graded seep back toward the
  abrupt room-boundary step the user asked to soften. Re-judge the look, not just the
  frame time.
  **Superseded 2026-07-27 by DOOM-0276 — a third path was taken and this lever is spent.**
  The up-ray is gone, but not in favour of the whole-view flag: the open-sky test moved onto
  the seep field's own grid as a second channel, which keeps the per-sample granularity the
  paragraph above says must not be lost and coarsens only to a 64-unit cell (§4.3a
  amendment). Do **not** now also apply `RB_MESH_OUTDOOR` — there is no ray left to remove,
  and it would cost exactly the look this warning protects.
- **2026-07-24 amendment — the up-ray is the march's FIRST ray, and L1b spot-checks it.**
  *(Historical. It was also the march's LAST ray: DOOM-0276 removed it on 2026-07-27 and the
  march now casts none until L2. The reasoning below is why the check was demanded, and it
  was vindicated — the ray did turn out to be the pole.)*
  L1's `marchFog` did **zero** ray-queries per
  sample — the loop is just `density × strength × flat-sky-ambient`. The open-sky up-ray
  (§4.3a) adds **the first** ray-query, one per march sample: a `0 → 1` ray/sample jump
  ×`kFogSteps`×half-res, so expect a **large, not incremental** cost step (a ray-query is
  typically the priciest op in a march loop). (Mode 4's full-res march pays
  proportionally more, but mode 4 isn't the FPS-gated play path; L2 later adds a *second*
  ray, the sun shaft.) Because it lands in **L1b** (§7), that layer carried its **own
  hardware perf spot-check** on the RX 6600, using the §6 A/B method: measure the up-ray's
  **added present-total** (fog-off vs fog-on, same walk) — the goo room's ~40 FPS baseline
  is a pre-existing megakernel/denoiser cost, so the check is the *added* Δ, plus a
  confirmation that a **typical non-goo corridor scene** holds the same added share with
  the up-ray on. **That share is L1b's own ≤ 4 % slice (§7), not the whole-feature ≤ 15 %**
  — an early layer measured against the cumulative gate can pass while leaving every later
  layer unbuildable, which is the defect this split exists to prevent. (This criterion was originally "still holds 60 FPS"; the 2026-07-25
  amendment below relaxed that floor for RT-engaged scenes, so the share is now the only
  currency.) The up-ray passed and shipped; the `RB_MESH_OUTDOOR` fallback was
  not built. **L1b's measured Δ is not recorded here — record it, since L1c's step-count
  raise is budgeted against it.** The **formal cumulative gate stays L6** (now ≤ 15 %, see below); L1b's check is a go/no-go on which exposure method
  ships.
- **2026-07-25 amendment — the gate rises from ≤ 5 % to ≤ 15 % present-total (user
  decision 2026-07-25).** The user's reasoning: SH2 ran this look on a PS2, so a modern
  PC should afford it. Right in spirit, but it does **not** transfer literally — SH2's
  fog was **flat 2-D planes composited over the frame**, while ours is a **true 3-D
  march inside a path tracer that is already GPU-bound** (~45 FPS Ultra RT). The
  headroom is whatever the tracer leaves, not a PS2-sized gulf. The user was told this
  and chose ~15 % anyway. What the extra budget buys, **in priority order**:
  1. `kFogSteps` `24 → ~40` (§4.2/§4.3b) — the one that matters; structured wisps are
     expected to band at 24 (confirm, don't assume).
  2. **Promoting mode-6 fog from half-res to full-res** *if* the wisps read soft or
     blocky. **These two levers are NOT independent and must not be costed as if they
     were:** item 1 is ×1.67 on the step count and item 2 is ×4 on the pixels, and both
     multiply the per-sample up-ray that §4.3a calls the march's dominant cost — ~6.7×
     together, against a gate that rose only 3× (5 % → 15 %), before L2 adds a *second*
     ray per sample. So item 2 is **contingent on item 1's measured cost**, not a
     free-standing option; if both cannot fit, full-res may be restricted to the High
     strength setting. This **dissolves** the L5 upsample problem rather than solving it (no
     upsample, no guide, no sky-seam bilinear fallback). **Measure half-res
     first** — if half-res with wisps looks right, keep the cheaper path and bank the
     budget (Q18).
  3. A third noise octave, only if two read too regular.
- **The ≤ 5 % figure is superseded** wherever it appears in this section and in §7's L6
  row. The **method is unchanged** — same-walk A/B on present-total via the `` \ ``
  profiler, fixed E1M1 goo-room walk, 50 % render scale, `rb_fog` off then on. Only the
  threshold moves.
- **Conflict between the two gates, surfaced and resolved.** "≤ 15 % of frame time" and
  "a 60 FPS scene still holds 60 FPS" **cannot both bind**: 15 % of a 16.7 ms frame is
  2.5 ms, landing that scene near 52 FPS. The user was shown the concrete trade
  (`~45 → ~39 FPS` in Ultra RT) when choosing the budget and accepted it, so **for
  RT-engaged scenes the percentage governs and the 60 FPS floor is relaxed
  accordingly**. The floor still binds where it always did: **Classic and the raster
  path are untouched and must not move at all** (INV-7).
- **Gate (L6, the pass/fail):** measured at **`rb_fog = 3` (High)** — the worst case, so
  the gate cannot be passed by a cheap default and then blown by the user turning the dial
  up; the shipped default (Q10) is recorded alongside but is not the bar. The march adds
  **≤ 15 % to present-total** (ms; was ≤ 5 % before the 2026-07-25 amendment) vs the
  `rb_fog`-off RT-on baseline on the fixed
  goo-room walk — the same measurable bar DOOM-0181 held, at the raised threshold.
  ("Within a handful of FPS" was the user's informal phrasing on 2026-07-21; the
  **present-total percentage** is the actual test, because FPS is non-linear — a few
  FPS at 160 is trivial, at 40 it is > 10 %.) The goo room's existing ~40 FPS remains a
  pre-existing megakernel/denoiser cost (per DOOM-0183 framing), not fog's; the gate
  measures fog's **added Δ**. Per the 2026-07-25 amendment above, the 60 FPS floor no
  longer binds RT-engaged scenes — the ≤ 15 % share does.
- **Gate reliability:** the `-shotcompare` / `-rtverify` gates leaned on here were
  made config-independent and deterministic by DOOM-0208 (2026-07-23) — the historical
  staleness/instability recorded in its ROADMAP body is *resolved*, so they are
  reliable pass/fail gates now.

## 7. Build order

Each layer is independently play-testable (renderer look is a play-test call, per
DOOM-0181/0183). Look acceptance is **human play-test** throughout; **L1b and L1c each
carry a measured hardware spot-check** (a go/no-go on which variant ships — exposure
method at L1b, fog resolution at L1c). **L6** carries the formal cumulative pass/fail gate, and
**L2b** carries a gate of its own — it exists to undo a measured regression, so its number is
pass/fail rather than a go/no-go between variants.

| Layer | Scope | Verify | FPS-gate? |
|-------|-------|--------|-----------|
| **L1** *(shipped 84e8b35..e7753b3)* | The march skeleton: `marchFog` over `[0,tHit]`, constant base density, **isotropic single scatter from the sky only** (no direction yet — flat sky ambient), composited via a new half-res fog target + a **plain (un-guided) bilinear** upsample — the position-guided variant is L5, not this row — + the per-mode apply (§4.6: in-megakernel `toneEncode` for mode 4, `svgf_composite.comp:123`+sky-passthrough for mode 6). Full RGB, no colour profiles. | Air picks up a faint uniform glow; surfaces behind thick fog fade; sky still visible through fog; no NaNs; modes 4 & 6 match | no |
| **L1b** *(shipped 1345c92)* | **The fog-placement standard + the mountains** (2026-07-24 amendment). Two parts: **(i) sky-backdrop aerial fog** (§4.6a) — fog sky pixels over `[0,kFogMaxDist]`, folded on the sky-passthrough branch + mode-4 sky branch, reconciling the old `SKY_FOG_COL` band (Q14); **(ii) open-sky exposure gate** (§4.3a) — per-sample up-ray sky-visibility → `skyExposure` multiplier on density, with the `RB_MESH_OUTDOOR` flag path built in as the perf fallback. | Fog clears under a roof, mountains fade into haze — **full checklist below the table** | spot-check |
| **L1c** *(shipped)* | **The Silent Hill 2 look** (§4.3b, 2026-07-25 amendment): near-white `kFogColor`, ~~base density ≈2×~~ (**tried and reverted 2026-07-30 — `kFogBaseDensity` stays at `0.0033`; the wisps carry the look at the lower average density**), ~~`kFogSteps` 24→~40~~ (**measured, falsified and reverted 2026-07-30 — ships at 24**), **the sky closed form's in-scatter tone `SKY_COLOR` → `kFogColor`** (§4.6a — omit this and the mountains haze cool blue against a near-white foreground, which is the seam this row's own acceptance criterion exists to catch), the sky term's effective density/distance (`kFogMaxDist` or a sky-specific twin — §4.3b), and the **two-octave drifting wisps** off a CPU-generated 3-D noise volume (new sampled image, §5), drift time reusing `misc6.x`. | Near-white colourless fog with slow drifting billows that sit correctly in depth — **full checklist below the table** | spot-check (≤ 8 % cumulative, §6 table) |
| **L1d** *(shipped)* | **Outdoor-proximity seep** (§4.3a amendment, 2026-07-25): the load-time flood-filled distance field (new per-level 2-D texture, §5) + the graded indoor `skyExposure`. | Standing in a doorway onto a courtyard, **a little fog drifts in and thins as you walk deeper**; a **sealed** room that merely shares a wall with outdoors is **visually indistinguishable from the same room before L1d** — i.e. it shows the plain `kIndoorFogScale` floor and no seep (proves the fill is through-open-space, not straight-line); the outdoor look is **unchanged from L1c** (the seep touches only the indoor branch); level load adds **≤ 20 ms** on E1M1 (measure the flood fill directly; it runs once, beside the mesh build); **and the runtime seep tap adds ≤ 1 % present-total** on the §6 walk — INV-12's "single bilinear tap" is *per march sample*, inside the loop §6 calls the dominant cost, so it is not free merely because the fill is load-time | spot-check |
| **L1e** *(shipped)* | **The floor fog** (§4.3c, DOOM-0272): the second, short-range density term — three new constants, a third addend in the march's `sigma`, and the matching second addend in the sky closed form (§4.6a). **Outdoor half only**; the indoor half rides on L1d's seep, so this row lands *before* L1c and L1d — the letters are identifiers, not a sequence. | **The camera is yaw-only — there is no looking down** (`camUp` is world +Z at `r_vulkan.cpp` `RecordRtTrace`), so "mist at your feet" can only ever be judged from the **lower part of the view**, where the bottom row of the 3-D view is a 29° downward ray meeting the floor ~84 units ahead. Accept when: the near floor in the bottom third reads mistier than the same view before L1e, the far end of the courtyard is **no whiter than before** (that is the whole point of the range term), there is **no line along the skyline** where sky meets a distant wall, and indoors is unchanged from L1b | spot-check |
| **L2** *(shipped 544ae84 — the ray is superseded by L2b)* | **Sky shafts:** add `kSunDir` + the sky-visibility test per sample + HG phase. Shipped with an ambient/directional **split** (`kSkyAmbientFrac`), not the outright replacement §4.4(a) originally specified, and far over budget — the ray alone is **19× the rest of the fog** and about **4× the whole ≤ 15 % gate** (§6) — L2b replaces the per-sample ray with a load-time field. | A doorway/sky-hole open to sky throws a visible slanted beam; closed rooms stay clear; the beam moves correctly as the camera orbits | no — L2b carries the gate |
| **L2b** *(shipped)* | **The sun-clearance field** (§4.4's 2026-07-30 amendment, DOOM-0289): delete L2's per-sample sun ray; widen the seep field `RG16F → RGBA16F` with the `zLo`/`zHi` interval; build it in `RB_BuildSeepField`; widen and split DOOM-0281's re-flood (and fix its upload gate). **A pure perf change with a look-identity requirement** — it is not a new layer. | The shafts are **where they were before** (the field and the beam must agree about `kSunDir`); the doorway beam still reads; a building in the open still shadows the air beside it; **the sun ray's 13.6 ms is gone** and the whole fog is back inside the ≤ 15 % gate; a door opening updates its shaft in the same frame, and **a lift moving between two open heights updates it too** (the clearance is height-keyed, so DOOM-0281's flip detector alone is not enough); `-rtverify` green | **yes** — the regression it exists to fix |
| **L3** *(shipped)* | **Height pooling + torch shafts:** height-based density (per-sample floor reference — `pc.fogFloorZ` outdoors, the camera's floor indoors, **never** `hitP.z`; §4.3 / Q3); a per-cell torch list baked onto the seep grid at level load (≤ `kFogLightsPerCell` lights, ranked by unoccluded contribution and sight-tested), read by one indexed lookup per march sample — **no runtime emitter scan** (§4.4(b)). | Fog settles low into a floor layer; a torch in a dark room glows its surrounding air; dynamic/muzzle/flashlight do **not** scatter | no |
| **L3b** *(shipped)* | **Re-bake the fog-light grid when the map moves** (§4.4's 2026-08-02 amendment, DOOM-0296, INV-14): arm on `RB_UPD_MOVED` beside `g.clearanceDirty`; fire from inside `RecordSeepRefresh`, **after its clearance block and before the `!needUpload` early-out** (a settle frame early-outs, so a block at the end never runs), once planes have been still for `kFogLightSettle` — or after `kFogLightMaxWait` for a mover that never settles, which bakes without clearing the arm; bake through `StartFogLightBake`, which spreads the rows over frames (§4.4). **A defect fix, not a new layer** — no constant of the look moves. | Open a door onto a torch-lit room and the fog behind it picks up the torch **within ~`kFogLightSettle` (0.15 s) of the door finishing, at traced-frame granularity**, not on reload; shut it and the glow goes; a **second** L3 line prints with `lit` risen and returning (the load-time line always prints, so the second one is the signal). A **lift** between two already-open heights must also produce a second line — **its existence is the check, not the direction of any count** — which is the only fixture that catches a trigger keyed to the opening flip. On a **crusher** map the cap path fires every `kFogLightMaxWait`: judge whether the repeating fog snap reads acceptably, and if not suppress re-bakes while a cap-path mover runs rather than shortening the cap. **Exactly one** second line per door — a build that arms but never waits prints of order eighty. A **perpetual platform** settles twice per cycle and so bakes twice per cycle indefinitely without ever touching the cap: judge that snap too, it is the commoner mover. A still map prints **no second** line and is unchanged under `-shotcompare` (an **MAE ≤ 3.0** gate at 640 px, not bit-identity) | no — **4.1 ms (E1M1) / 2.9 ms (MAP01) bake+upload per settled move**, measured, against a ≤ 6 ms gate (§4.4) |
| **L4** *(shipped)* | **Area profiles + colour:** goo density via the primary-hit `RB_FLAG_LIQUID_NUKAGE`; hell haze via the new `rb_view_t` field → `misc6.w`; `mediumTint` colouring (light×medium) on the **sky term only**. | Goo rooms fill with thicker, low-pooling fog; hell levels gain a faint red haze; a torch shaft stays **warm** in goo (untinted — §4.4(b)); levels under a grey sky stay neutral | no |
| **L5** | **Denoise/quality pass:** dither tuning; escalate upsample→a-trous if it crawls (§4.6 Q6); phase/anisotropy tune. **May be largely dissolved** if L1c promotes mode-6 fog to full-res (§6 item 2) — with no upsample there is no upsample to harden; the dither/phase tuning still applies. | Fog is smooth, not grainy or crawling, in a slow pan; shafts hold their shape | no |
| **L6** | **Menu + profiler + perf** (the dial, `rt_fog` config row and `;` key already shipped, `f8c6b1f` — §5): both menu rows, the fog-pass profiler wiring (**`queryCount` 8 → 9**, fog on slot 8, and widen both resets + the readback — the pool is full, §6), the DOOM-0208 canonical-config pin (§8 INV-8), and the perf pass. | Toggle/strength flip cleanly through all four states off→low→med→high (matching `fogNames[4]`, §5); adds **≤ 15 % present-total** vs off (§6, raised from ≤ 5 % by the 2026-07-25 amendment); `-rtverify` **green**; if fog ships on-by-default (Q10) the `-shotcompare` golden is re-blessed with subtle fog, else fog-off stays byte-identical (INV-8); Classic + the raster path unmoved (INV-7) — the 60 FPS floor no longer binds RT-engaged scenes (§6, 2026-07-25) | **yes** |

**Footnote — the L1b/L1c "spot-check" FPS-gates:** *not* the formal perf gate (that stays
L6-only, §6). Each is an internal **go/no-go on which variant ships**: at **L1b** the exposure method
(the per-sample up-ray if it holds ≤ 4 %, the `RB_MESH_OUTDOOR` fallback if it doesn't);
at **L1c** the fog resolution (half-res vs full-res) within that layer's ≤ 8 %
allocation.

**Interim state (expected, not a regression):** L1 (shipped, 84e8b35..e7753b3) was a flat
**uniform** sky-ambient glow — the user play-test flagged it as too-uniform and
mountain-less, which **L1b** fixed (open-sky gating + sky-backdrop fog, 1345c92;
user-confirmed 2026-07-25). Post-L1b the haze is still **cool-blue and uniform**
(**L1c** makes it near-white and wispy) and cuts off **hard** at a roofline (**L1d**
adds the seep); it has **no** shafts (the directional term arrives at L2) and **no**
colour profiles (L4) — mirroring DOOM-0183's "sheen-before-ripple" staged interim.

### Acceptance detail — L1b and L1c

The other layers' Verify cells fit in a line. These two do not, so they live here.

**L1b — accept when:**

- Open, sky-exposed rooms stay hazy; step under a roof and the air **clears, with a mist wall
  at the threshold**.
- Distant **mountains fade into haze**, not crisp; the sky is still recognisable.
- Fog-off is byte-identical (INV-7/8).
- **Hardware perf spot-check** (§6): the up-ray's own added Δ fits **≤ 4 % present-total** —
  its slice of L1c's cumulative 8 %, *not* the whole-feature 15 % gate, which an early layer
  could pass while leaving every later layer unbuildable. Over 4 %, ship the
  `RB_MESH_OUTDOOR` fallback instead.
- **Record the measured Δ.** L1c's own allowance is `8 % − Δ(L1b)`, so this number is not
  optional bookkeeping — the next layer cannot be gated without it.

**L1c — accept when:**

- Fog reads **near-white and colourless**, not blue.
- **Outdoors at High, it is not too bright.** The user's 2026-07-26 verdict on the shipped fog was
  "slightly darker" (§4.3b) — and this layer pushes brightness *up*, so this is an acceptance
  item, not polish. Tune `kSkyShaftStrength`, or the value of `kFogColor`; never `kFogBaseDensity`.
- **Billows of visibly differing thickness drift slowly past**, and they sit correctly **in
  depth** — passing in front of *and* behind pillars and monsters as the camera turns.
- No banding at wisp boundaries; no crawl or strobe in a slow pan.
- With `kFogColor`, `kFogBaseDensity` and `kFogSteps` temporarily held at their L1b values,
  `kWispAmp = 0` is byte-identical to L1b — i.e. the wisp term alone is a no-op (INV-11).
- Fog-off is byte-identical (INV-8).
- **Distant sky is still readable at High strength** (the sky closed form shares
  `kFogBaseDensity` — §4.3b).
- **No visible discontinuity at the sky/wall seam** between wisped foreground and un-wisped
  sky (INV-10).
- **The mountains haze the same near-white as the foreground** — the proof that the
  `SKY_COLOR` → `kFogColor` swap landed.
- **Gate:** cumulative fog-off→fog-on Δ **≤ 8 %** present-total (§6 method and table). L5
  carries no gate of its own, so an upsample→a-trous escalation would otherwise go
  unbudgeted until L6 — which is why the reservation for L2–L5 is a floor, not a leftover.
- **Record L1b's Δ first.** L1c's own increment is `8 % − Δ(L1b)`; if L1b already exceeds
  8 %, the split is re-cut rather than L1c failing by construction.
- **This layer also decides half-res vs full-res.** Measure half-res **first**; promote mode-6
  fog to full-res only if the wisps read soft *and* the promotion still fits the 8 %
  allocation (§6, Q18).

## 8. Invariants

- **INV-1:** Fog is **single-scattering** along the **primary view ray** only —
  one in-scatter event per march sample, no secondary bounces, no path extension.
  It is composited as `surface·transmittance + inscatter` after the primary hit.
  *Test:* by diff: `marchFog` contains no `rayQueryProceed` loop that spawns a
  secondary bounce, and no call site extends a path.
  **Clarified 2026-08-02 (DOOM-0295) — this invariant is UNCHANGED, and the note exists
  only to stop a misreading.** L3 now evaluates its torch **radiance** once per
  `kTorchStride` march samples (§4.4(b)), which looks at a glance like it cuts the in-scatter rate.
  It does not: every sample still performs exactly one in-scatter event
  (`inscatter += trans · sigma · Ls · dt`, once per iteration). What is evaluated at
  the lower rate is one **addend of `Ls`** — how finely that addend's radiance is sampled
  along the ray, which this invariant has never constrained and which is a quadrature
  choice. The by-diff test above is untouched. It does not, however, test
  the sub-claim this clarification rests on, so one more falsifier joins it: *`marchFog`'s
  loop body contains exactly one `inscatter +=`.* That is what "one in-scatter event per
  march sample" means operationally, and it is checkable by grep.
- **INV-2:** *moved to DOOM-0316* — its INV-1, the fog's two light sources.
- **INV-3:** *moved to DOOM-0316* — its INV-2, the constant sun direction.
- **INV-4:** Fog is a **separate channel composited *after* the SVGF albedo
  re-multiply** (`svgf_composite.comp:123`) — it never rides `gillum`/`illum` (which
  is multiplied by surface albedo). `inscatter`/`transmittance` are **linear
  radiance**, folded in **before** the tonemap on **both** the surface path and the
  sky-passthrough branch (`:93-107`) in the *same* colour space, so the sky/wall seam
  matches (§4.6). *Test:* by diff: the fold sits **after** the albedo re-multiply, and
  `inscatter`/`transmittance` appear in no `gillum`/`illum` expression.
- **INV-5:** The two runtime values ride **`misc6.z` (fog strength) + `misc6.w`
  (haze density)**. This feature adds **no** struct growth and does not use
  `misc7`, which DOOM-0273 added later (`docs/standards/renderer.md` lists its
  lanes). The C++ `RtPushConstants`, the pipeline's push range and the GLSL push
  block are all `kRtPushBytes`. **But the gate is mirrored, not
  shared:** `svgf_composite.comp` has its own 120-byte `SvgfPC` and no `misc6`, so L1
  copies `rb_fog` into its free `misc3.y` (`r_vulkan.cpp` `RecordRtTrace`; read at
  `svgf_composite.comp:100`/`:128`). An implementer who plumbs only `misc6.z` gets a
  megakernel that marches and a composite that never folds. *Test:* the
  `static_assert`s on `RtPushConstants` compile; by reading, the fog gate is
  `misc6.z` in `pathtrace.comp` and `misc3.y` in `svgf_composite.comp`.
- **INV-6:** The GI bake (`bake.comp`) is **untouched** — fog is a view-ray term and
  never enters the bake (which computes surface irradiance). No double-count.
  *Test:* `rg -n 'marchFog|uNoiseVol' linuxdoom-1.10/shaders/bake.comp`
  finds nothing.
- **INV-7:** Ultra **and** Solid, **RT engaged only** (`rb_rtdebug` ∈ {4, 6}).
  Classic and the raster path (RT off) are **byte-identical by construction** — fog
  lives only in the RT megakernel, so no raster/Classic code is touched. (There is no
  golden test for *this* claim: `-shotcompare` renders the Ultra-RT view only and
  cannot exercise the raster path — that gate is INV-8's, below.)
  *Test:* `rg -n 'rb_fog|misc6|marchFog' linuxdoom-1.10/shaders/mesh.frag` finds nothing.
  The fog lanes sit
  beyond the 184-byte `-rtverify` prefix (`r_vulkan.cpp` `RB_RtVerify`), so **`-rtverify` is
  unaffected**; the headless verify mode (5), the debug views (1–3), and RT-off (0)
  are untouched.
- **INV-8:** Every fog cost is **`rb_fog`-gated** — `rb_fog == 0` skips the march
  entirely (the branch is not taken), so the RT path with fog off is byte-identical to
  today **by construction** (like INV-7 — no golden needed). Two *distinct*
  `-shotcompare` roles, not to be conflated: **(a)** the DOOM-0208 canonical config
  pins effect toggles to their **shipped defaults** (`rb_detile=2, rb_filth=1,
  rb_wet=1`, the `SHOT_DEFAULT` rows of `m_misc.c`'s `defaults[]`), so when fog ships it pins `rb_fog` to *its*
  shipped default (§5) and the golden is **re-blessed *with* subtle fog** — the gate
  then guards the fog *look* (exactly how DOOM-0183 re-blessed for wet). **(b)** The
  fog-*off* byte-identity is structural; if an empirical check is wanted, a temporary
  `-config` forcing `rb_fog=0` vs the pre-feature golden proves it — that is *not* the
  canonical run.
  *Test:* none automated; by reading `pathtrace.comp`: every `marchFog` call sits
  behind `pc.misc6.z != 0u`.

- **INV-9:** *moved to DOOM-0310* — density composition and the open-sky standard
  ([§8](DOOM-0310-fog-density-fields.md)). It owns the σ composition and the
  `skyExposure` gate, so it moved with them; the id is unchanged and it is not restated
  here. The one clause the sections below depend on: **`skyExposure` gates the
  sky-sourced addends ONLY, never `areaMult`.** §4.4's shafts and §4.5's profiles are
  both built on that split, and L4's "E3M1 shows haze" falsifier fails by construction
  if it is ever broken.
- **INV-10 (sky-backdrop fog, 2026-07-24):** sky pixels receive **aerial-perspective
  fog** (`skyExposure = 1`) along the ray's own slant path through the layer
  (`skyFogOpticalDepth`, §4.6a), folded as `sky · transmittance +
  inscatter` on the mode-6 sky-passthrough branch (`svgf_composite.comp:93-107`) and the
  mode-4 sky branch (`pathtrace.comp:1326-1337`), in the **same linear space** as every other
  fog fold (INV-4). Fog-off (`rb_fog == 0`) → `transmittance = 1, inscatter = 0`, so the
  sky is **byte-identical** to today (INV-7/INV-8). No up-ray and no new resource
  (INV-5) — the sky is outdoors by definition, and `pc.fogFloorZ` is a push-constant, not a
  resource. **Amended 2026-07-25, re-amended twice on 2026-07-27:** the closed form omits `wisp`,
  and its optical depth is `kFogBaseDensity · exp(−h₀/kFogPoolHeight) · fogStrengthScale · path`,
  where `h₀ = max(0, ro.z − pc.fogFloorZ)` and `1/path = rd.z/kFogPoolHeight + 1/kFogSkyDist` —
  the exact integral through an exponential layer, softly saturated at the horizon, so it is still
  a closed form with no loop but the haze varies with the sky pixel's **elevation** and has no
  plateau. **Amended again 2026-07-27 (§4.3c, DOOM-0272):** the optical depth is now a **sum of
  two** closed forms, the aerial one above plus the floor layer's (§4.3c) — omit the second and the
  skyline gains a step against the walls below it, which is the very seam this invariant
  exists to prevent. **The step's SIZE is the OUTDOOR pair — ≈0.17 optical depth / ≈16 % haze
  with the eye 65 u above `pc.fogFloorZ`, not the ≈0.46 / 37 % an earlier draft quoted here.**
  A sky pixel is open-sky by definition, so it takes the outdoor `baseZ`; 37 % is the *roofed*
  case and cannot apply to a sky ray. DOOM-0310 §4.3 derives both, and this addend is sized by
  the outdoor one. The floor addend inherits every exclusion listed here: no `wisp`, no up-ray,
  `skyExposure = 1`, `fogStrengthScale` applied once to the sum. A hard `min()` here is a defect, not a clamp (§4.6a). That is what lets a mountain rise out of the
  mist; a fixed distance never could. The wisp exclusion is
  **deliberate** (`wisp ≡ 1` for sky pixels) — a closed form requires constant density, and
  billow structure on the mountains would be sub-pixel anyway. The consequence to watch is the
  **sky/wall seam** between wisped foreground and un-wisped sky, which is an explicit L1c
  acceptance item (§7). *Test:* that acceptance row — "no visible discontinuity at the
  sky/wall seam" — plus, by diff, the sky branch never samples the noise volume (it takes only
  `ro`, `rd` and the strength).
- **INV-11:** *moved to DOOM-0310* — wisps.
- **INV-12:** *moved to DOOM-0310* — the seep field.

  [DOOM-0310 §8](DOOM-0310-fog-density-fields.md) owns the wisps and the seep field.
  Both are stated there in full, each with what breaks it and a test that runs; the ids
  are unchanged. Not restated here. Note for §4.4's reader: INV-12 governs the
  field's `.r`/`.g` channels, its build, its sampler and its void ring — INV-13's
  clearance interval rides the same image on `.b`/`.a` and inherits all of that.
- **INV-13:** *moved to DOOM-0316* — its INV-3, baked sun visibility.
- **INV-14:** *moved to DOOM-0316* — its INV-4, the fog-light grid's currency.
- **INV-15:** *moved to DOOM-0316* — its INV-5, baked torch selection.

## 9. Alternatives considered

**Also rejected, but argued where they arose:** §4.3a weighs the two other ways of grading
fog by outdoor-ness — per-sample sky-visibility rays, and the per-room `RB_MESH_OUTDOOR`
flag — and keeps the flag path only as L1b's perf fallback. This section indexes them; the
reasoning stays there.

- **Screen-space / post-process god-rays (radial blur from a bright source).**
  Rejected for the RT path: it is the *raster fake* (now **DOOM-0238**). In the
  traced view a real march gives correct off-screen-source shafts and volumetric
  occlusion that a screen-space blur cannot.
- **Froxel (volumetric texture) fog, à la Frostbite.** Rejected for v1: a 3D froxel
  grid + its own populate/scatter passes is a much larger system. A per-pixel march
  reuses the existing megakernel + SVGF and is enough for DOOM's room scales;
  revisit only if the per-pixel march proves too noisy/expensive (Q6).
- **Fog inside the SVGF illumination channel.** Rejected — the composite
  re-multiplies by albedo (`svgf_composite.comp:123`), which a view-ray term must not
  receive (INV-4).
- **Per-sector authored fog volumes.** Deferred: needs a per-sector attribute buffer
  the engine does not have (the seam carries only `skytexnum`). v1 derives density
  from the level (hell) + primary hit (liquid) instead (§4.5, Q3).
- **Growing the push block now (add `misc7`) for richer runtime control (sun dir,
  per-area colours as uniforms).** Rejected: v1 needs only two runtime scalars;
  colours/direction are `const`s. Keeping to `misc6.z/.w` preserves the last
  `misc7` uvec4 of headroom (INV-5).
- **Scattering dynamic + flashlight lights too.** Rejected by the user (2026-07-21):
  perf, plus fog strobing with the muzzle/flashlight would be combat noise.
- **Keeping L2's sun ray and paying for it elsewhere** (fewer `kFogSteps`, quarter-res
  fog, a shorter `kFogMaxDist` for the ray, or shipping `rb_fog = 0` by default).
  Rejected 2026-07-30: the ray is **13.6 ms against the fog's other 0.7 ms** (§6), so
  every one of these buys back a fraction of the cost by spending the look — fewer steps
  bands the wisps (Q26 measured that), quarter-res softens exactly the beam edge the
  feature exists to draw, and off-by-default deletes the feature rather than affording it.
  The field costs a channel on an image the march already samples, and the user chose it
  over a stopgap. **The general form of this rejection is in §6's cost-shape bullet: a
  per-sample ray is not affordable in this march at any setting.**

## 10. Open questions

- **Q1 (sun direction):** a single world-space `const` for all levels (v1), or
  per-level/per-sky tuning? Start `const`; the shaft angle is a look-tune (L2).
- **Q2 (torch-shaft cost) — CLOSED 2026-08-03, and the answer refuses the trade.** The
  question offered nearest-few with **no** occlusion ray (cheap, glows through thin walls)
  against one ray each (correct, costlier). L3 took neither: the sight test moved to the
  **level-load bake**, where a real `P_CheckSightTrace` per cell buys the correct answer at
  zero per-sample cost, so the term is occluded *and* cheaper than the cheap option
  (§4.4(b)). Worth stating rather than just ticking, because the trade looked forced and
  was not: it was only forced while the question was being asked per sample.
- **Q3 (density source + floor reference):** primary-hit-keyed goo density (v1, cheap,
  blind to goo behind/around corners) vs a per-sector fog buffer (correct, new plumbing).
  **CLOSED 2026-07-27 for the height-pooling floor reference:** it is *not* per pixel and not
  from the primary hit — that was the pass-3 defect (§4.3). Outdoor air references the per-level
  `pc.fogFloorZ`; roofed air references the camera's floor. Both are per-frame constants, so
  density is a function of the sample position alone. Revisit only if a map's interiors need a
  finer indoor reference than "the floor the player is standing on".
- **Q4 — CLOSED for mode 4 (§4.6):** mode 4 (display) marches **full-res**, matching the
  shipped code (mode 4 has no even/even gate). Revisit only if its full-res march proves
  too costly. **Mode 6's resolution is *not* settled here — it is Q18's**, re-opened at
  L1c; mode 6 marches half-res today.
- **Q5 (phase):** Henyey–Greenstein forward-bias vs isotropic — a shaft-shape tune
  (L2/L5).
- **Q6 (denoise path):** position-guided bilateral upsample (cheap, self-contained) vs
  routing the fog channel through the a-trous passes (`r_vulkan.cpp` `RecordRtTrace`). Start
  bilateral;
  escalate if the fog crawls (L5).
- **Q7 (hell-haze tuning):** the v1 hell rule (§4.5: Inferno E≥3 / DOOM-II map≥20 /
  fire-sky) is a concrete default so L4 is testable; the exact map thresholds and haze
  density are tuned on hardware at L4.
- **Q8 (tonemap headroom):** bright sky shafts must read strong without clipping to
  a flat white slab under the PBR-Neutral tonemap — verify at L2/L5 (same caution as
  DOOM-0183 Q7).
- **Q9 (sky fog encode point):** *L1b shipped this fold; L1c must re-check it once the
  foreground is wisped and the sky is not (INV-10).* The sky-passthrough branch stores a display-encoded
  fullbright sky (`svgf_composite.comp:93-107`); folding fog in linear (§4.6) means
  treating it as linear, compositing, then re-clamp/encode. **L1 (shipped, 84e8b35..e7753b3)**
  wired this fold with `rb_fog`-gated `fetchFogBilinearPlain`; the round-trip is a **no-op by
  construction** for an un-fogged pixel (`rb_fog==0` → `fog.a=1, fog.rgb=0` →
  `sky·1+0`), so the fog-off sky stays byte-identical (INV-7/INV-8). L1b re-verified this held once the sky-distance fog (§4.6a) began writing real values for
  sky pixels.
- **Q10 (fog on/off by default):** ship `rb_fog=1` (subtle "Low" on, matching the
  on-by-default effect siblings — the spec's current pick) vs `rb_fog=0` (off, user
  opts in). On-by-default means the DOOM-0208 golden is re-blessed *with* fog
  (§8 INV-8) — a review decision (§5).
  **Decided by the user 2026-09-25: on, at `rb_fog=2` ("Med").** Both defaults and the
  DOOM-0208 golden pin carry 2.
- **Q11 (coloured absorption):** v1 uses **scalar** transmittance (§4.1) so the fog
  target stays one `RGBA16F`; per-channel transmittance (green goo darkening the
  red/blue *behind* it, not just adding green inscatter) needs a wider target —
  deferred; revisit if neutral dimming reads wrong.
- **Q12 (indoor floor, 2026-07-24):** `kIndoorFogScale = 0` (roofed air totally clear)
  is **struck** (§4.3a — L3's torch shafts need something to light). The live question is
  *how* small the nonzero value should be; shipped `0.05`, re-judge at **L1d** once the
  seep changes what the indoor floor means.
- **Q13 — CLOSED (exposure method, 2026-07-24; decided at L1b, 1345c92):** per-sample up-ray (true volumetric, the user's
  pick, fills volume + doorway cutoff) vs per-surface `RB_MESH_OUTDOOR` flag (near-free,
  whole-view granularity). Decided by L1b's hardware perf spot-check (§6) — up-ray if it
  stays inside **L1b's own ≤ 4 % slice** (§7), flag otherwise. **Decided:
  the up-ray shipped in L1b (1345c92)** — this question is closed; the fallback remains
  documented as a standing perf lever.
- **Q14 (double-haze, 2026-07-24) — CLOSED 2026-07-27: the band is OFF whenever fog is on.**
  `skyPanorama`'s `SKY_FOG_COL` band is a **screen-space** wash pinned to the frame's vertical
  midpoint. It knows nothing about the world, so it cannot agree with real fog at any setting —
  L1b's `fog *= 0.5` only halved the mismatch, and it painted a grey ramp starting on the same
  screen row no matter where the camera stood. Shipped: `if (pc.misc6.z != 0u) fog = 0.0;`.
  The band existed to mask DOOM-0143's below-horizon row-clamp seam; real aerial fog now sits at
  ~98 % right at the horizon, which hides that seam far better. **Fog OFF is untouched**, so
  DOOM-0143's protection is intact there (INV-8). L1c's near-white base cannot re-open this — it
  changes the fog's colour, and the band no longer runs. Contributed to the "hard cut off line"
  report alongside the §4.6a hard clamp; both were fixed in the same pass.
- **Q15 (up-ray direction, 2026-07-24):** straight world `+Z` up (simplest, chosen) vs
  a small cone / toward `kSunDir`. Straight up can misclassify a roofed room with a
  tiny sky-hole directly overhead as "outdoors"; L1b shipped straight-up and nothing
  reads wrong so far; revisit at **L1d**, where the seep makes near-threshold air more
  visible and so more sensitive to a misclassification.
- **Q16 (seep reach, 2026-07-25):** `kSeepMax ≈ 0.5` and `kSeepFalloff ≈ 192` units are
  first guesses at "a little bit of fog comes in". Too far/strong and the interior
  becomes a second outdoors (defeating the L1b standard the user liked); too short and
  the seep is invisible. Look-tune at **L1d**.
- **Q17 (pooling vs wisps, 2026-07-25):** SH2 fog is vertically uniform, but L3 adds
  height pooling. Judge `kFogPoolHeight` **with** the wisps present — a strong pool plus
  strong wisps may read as soup. **L3**, after L1c.
- **Q18 (fog resolution, 2026-07-25):** keep mode-6 fog **half-res** with the wisps
  (cheaper, and L5's position-guided upsample must then hold up against structured
  density), or promote to **full-res** (dissolves the upsample problem entirely, but is
  **contingent on L1c's measured step-count cost** — §6 item 2, they are not independent
  levers)? **Measure half-res first at L1c** (§6).
- **Q19 (distance-field cell size, 2026-07-25):** `64`-unit cells match DOOM's flat grid
  and keep the texture tiny, but a doorway is often only ~64–128 units wide, so a coarse
  cell may smear the opening's edge. Finer cells cost load time + memory. Judge at
  **L1d**; bilinear filtering may make 64 sufficient.
- **Q20 (tints against a near-white base, 2026-07-25):** answered by DOOM-0509. The hell tint
  is no longer a picked constant: it comes from the level's sky (§4.5). `kGooTint` is unread.
- **Q21 (wisp scale + tiling, 2026-07-25):** `kWispFreq1 = 1/512` (one noise **texel** ≈ 512 DOOM units — the
  billow feature scale; the *binding* tiling period is octave 2's 13107 units, §4.3b) is a first guess at "billows read at room scale". Too large and the fog looks
  uniform again; too small and it reads as fog-coloured static. With a `64³` volume on
  `REPEAT` the tiling period is 13107 units (octave 2, the finer and therefore binding
  one) — longer than any vanilla map's sightline — but confirm no repetition is visible in
  a long outdoor sightline. **Q21 also owns `kWispAmp` and `kWispWeight2`**, whose starting
  values are first guesses judged by the same look call. Look-tune at **L1c**.
- **Q22 (doors and the seep field, 2026-07-25):** the distance field is built once at
  level load from **spawn-state** door heights, so a door that opens during play does not
  re-flood the field — a courtyard-facing room stays as clear as it was when shut.
  Rebuilding per door-move is far too costly — the fill is budgeted at ≤ 20 ms per level
  load (§7, L1d), which is invisible once but ruinous on every door in play. Treating door-sector linedefs as *open* at
  build time is **not** an available option — it is exactly the leak INV-12 forbids, so
  choosing it would require amending the invariant. v1 takes spawn-state; judge at
  **L1d** whether the difference is even noticeable in play.
  **ANSWERED 2026-07-27 by the L1d play-test this question asked for: it IS noticeable.** The user
  photographed a normally-closed E1M1 wall standing open onto the courtyard — *"the fog doesn't
  roll in though"*. Follow-up is **DOOM-0281**.
  **And the rejection above was wrong on its own terms.** It reasoned from the *budget* (≤ 20 ms
  per level load) rather than from a measurement: the fill actually costs **0.6 ms** on E1M1, 33×
  under that budget and a fortieth of a frame, so "ruinous on every door in play" does not survive
  contact with the number. The real obstacle is the **GPU re-upload** — `UploadSeepField` destroys
  and recreates the image, which is safe at level load only because the device is already drained
  — and the fix for that is a `vkCmdCopyBufferToImage` into the existing image, since the grid
  cannot change dimensions within a level. **The generalisable error: a cost rejected against a
  budget instead of against a measurement, in a document that elsewhere insists on measuring.**
  Note the third option this entry never listed, which is the one that should ship: re-flood on a
  **dirty flag** raised only when a sector movement makes `openrange` cross zero. It keeps INV-12
  exactly (connectivity is still decided by real openings, just re-decided), unlike the
  treat-doors-as-open option correctly rejected above.
  **CLOSED 2026-07-27 — that third option shipped as DOOM-0281, and the estimates above held.**
  The dirty flag is one cached open/shut bit per linedef, diffed only on frames where
  `RB_UpdateMeshHeights` already reported `RB_UPD_MOVED` (**0.0039 ms**, and never on a still
  map); the re-flood is the same **0.6–0.7 ms** fill, once per flip rather than once per frame
  of door motion; the upload is the `vkCmdCopyBufferToImage` into the existing image this entry
  predicted. One thing the entry did **not** anticipate and the user's wording did: a swapped
  field makes the fog *pop*, so the answer is eased across with a 0.32 s time constant — *"roll
  in"* was a requirement, not a turn of phrase. Proof it moves the right way: E1M1 spawns at 835
  sealed cells, one door opening drops it to 761, shutting it returns exactly 835. The spawn
  frame is bit-identical to the pre-change build (`-shotcompare` mae 0.000/255), so the whole
  mechanism is inert until something moves.
- **Q23 — CLOSED 2026-08-02, and the answer was neither option.** L3 shipped a third form
  this question never contemplates: the selection happens **at level load**, not per sample
  and not per ray. A per-cell list, ranked by unoccluded contribution, of at most `kFogLightsPerCell` (= 2)
  lights is baked onto the seep grid, so the march does **no** selection scan at all — one
  buffer read indexed by `fogLightCell(p.xy)`. The scan cost this question exists to bound
  is therefore zero at runtime, and the "amend §4.4(b) to match" directive below is
  discharged by `DOOM-0304` rather than by choosing between the two options. Left in place
  because the reasoning still documents *why* a runtime scan was avoided. Original text:
- **Q23 (torch-emitter selection, per sample or per ray? 2026-07-26):** §4.4(b) says pick the
  **nearest few** static emitters *to the sample*, which cuts the expensive phase evaluations
  from `steps × omniStart` to `steps × 4`. But the selection scan itself is still
  `steps × omniStart` — thousands of distance tests per pixel at ~40 steps. The alternative is
  to select **once per ray**, before the march loop, from the ray's midpoint: an `omniStart`-sized
  scan per *pixel* instead of per sample, at the cost of a stale pick on long rays that cross a
  room boundary. **Measure the scan alone at L3**; if per-sample selection does not fit L3's
  share, take the per-ray form and amend §4.4(b) to match. Reverting to "evaluate every emitter"
  is not an option — it is strictly more expensive than either. **L3.**
- **Q24a (the mountains are UNDER-hazed — user play-test 2026-07-27, evidence in hand):** the
  user asked whether the shipped look is right: *"The far walls are nearly white because of the
  mist / fog but the distant mountains are much clearer."* **It is not right, and the cause is
  arithmetic, not tuning.** Both paths use the same formula and the same `SKY_COLOR`, so the only
  difference is the distance each is given — and the sky backdrop is handed exactly
  `kFogMaxDist`, the same clamp a wall at 2048 units gets — identical haze for both. But the
  backdrop depicts terrain at
  effectively infinite distance, so it is systematically under-hazed against any surface at the
  clamp, and a nearer bright wall ends up looking *more* distant than the mountains behind it —
  aerial perspective inverted.
  **SHIPPED 2026-07-27** as `kFogSkyDist = 4096.0`, used by both sky closed forms in place of
  `kFogMaxDist`. **User-confirmed the same day:** *"the mountains now look much better in terms of
  mist / fog."* **Superseded later that day, and the constant now means something else.** The sky
  no longer has a fixed distance at all: §4.6a integrates the exact slant path through the layer,
  so haze varies with the sky pixel's elevation and the inversion cannot recur by construction —
  a horizon ray grazes the layer for longer than any wall ray, which is precisely what "further
  away" should mean. `kFogSkyDist` survives as the layer's finite **horizontal extent** — what a
  level ray gets instead of an infinite path — applied as a SOFT saturation, never a `min()`
  (§4.6a: a hard clamp put a flat plateau with a visible edge across the first ~3° of sky). It is
  back to 2048 (= `kFogMaxDist`) so the skyline is never charged more air than the furthest wall
  the march covers. The "halve it to cancel a density doubling" trick is **gone**: it only bites
  within a couple of degrees of the horizon (see Q24).
  The "slightly darker outside" note in §4.3b is a separate knob and **was answered on
  2026-07-27**: `kSkyShaftStrength` 1.0 → 0.85.
- **Q25 (floor-fog placement, 2026-07-27):** does the floor layer (§4.3c) need its own open-sky
  test, or does sharing the aerial layer's `skyExposure` suffice? Sharing is free and is what the
  amendment assumes. The risk: the floor fog is densest exactly where the aerial layer is thinnest
  — at your feet, under an overhang — so a §4.3a misclassification that is invisible today could
  become obvious. **Hardware, not review. DOOM-0272.**
- **Q26 (floor-fog range vs. the march's step count, 2026-07-27): CLOSED, and SHIPPED
  2026-07-27** — ahead of the floor fog itself, since it changes the accepted look on its own.
  `kFogSteps` = 24 over `kFogMaxDist` = 2048 gave 85-unit steps, so any short `kFloorFogRange`
  would have been resolved by two or three samples and banded. Raising the step count does **not**
  fix it (64 uniform steps still band at a 128-unit range); the march now warps its samples toward
  the camera instead — `t = tMax·s²` with the Jacobian, at the same 24 samples. Measurement,
  the check against the general fog, and the choice of exponent are in §4.3c; the loop contract
  is in §4.2.
- **Q24 (sky density after the L1c raise, 2026-07-26):** §4.3b's fork — give the sky term its own
  effective density/distance, or keep it sharing `kFogBaseDensity` and re-check the mountains
  after the ≈2× raise. L1c takes the second path, with "distant sky still readable at High" as
  its acceptance check. **Superseded in mechanism by Q24a (shipped 2026-07-27):** the sky now has
  its own distance, `kFogSkyDist`, so the resolution is to **lower that one constant** — not to add
  a second sky constant, and not to touch `kFogBaseDensity`, which would undo the foreground tuning
  L1c just did. **Re-opened 2026-07-27, wider than before:** since the sky's path is now geometric
  (§4.6a), `kFogSkyDist` no longer cancels a density change except within a degree or two of the
  horizon, so a doubling **will** move the mountains and there is no one-constant fix. The honest
  levers are `kFogPoolHeight` (a shallower layer clears the sky faster with elevation) or a
  sky-only density. Decide with the screenshot, not from the arithmetic. **L1c.**
- **Q27 (a moving sun, 2026-07-30) — CLOSED by the user the day it was asked.** Baking the
  sun into a load-time field (§4.4's amendment, INV-13) makes `kSunDir`'s constancy
  structural: a day/night cycle would need the field rebuilt per direction, and a *fast*
  one would not be affordable at all. Asked before the fix landed, exactly as DOOM-0289's
  ROADMAP body demanded. **Answer: "DOOM 1 + 2 doesn't feature a day / night cycle. So,
  that's fine."** — fixed sun, no door left open, INV-3 amended to say so. Re-opening this
  is a redesign, not a tune.
- **Q28 (`RB_SUN_NEVER` — how far light bleeds into a shadowed cell, 2026-07-30):** the
  never-sun sentinel is `zLo = ceil(own) + RB_SUN_NEVER`, `zHi = floor(own) −
  RB_SUN_NEVER`, and the value decides where the shaft edge falls between two cell
  centres: for a never-cell of column height `H` blended at weight `w` against a
  neighbour window of width `W`, the interval closes once
  `w·(H + 2·RB_SUN_NEVER) > (1−w)·W`. Starting
  value **128** puts the edge about a third of the way into the shadowed cell for a
  256-unit room — i.e. the edge lands about a **sixth of a cell short of the boundary**,
  pinching slightly, which is the conservative side of §4.3a's accepted half-cell error.
  **Both failure directions are visible, which is why this is a look-tune and not
  arithmetic:** too small and shafts bleed past the boundary into geometry that should
  shadow them; too large and they pinch to narrow stripes around cell centres. **It tunes
  the roofed and doorway edge only** — outdoors the shader's `|| openSky` term disables
  the upper bound, so only `zLo` binds there and a building's shadow edge is governed by
  the `zLo` blend alone. Judge at **L2b**, on the doorway beam, against the pre-change
  screenshot.
- **Q29 (does "an escaped `z` is never re-shadowed" ever show? 2026-07-30):** a starting
  height that has cleared a sky ceiling stays counted as sun-lit, so a structure taller
  than the sky sector it borders does not shadow across it (§4.4's amendment,
  approximation 3). **This is a claim about a height, not about the loop** — the cell
  march continues either way. It is the one of the three approximations where a real ray
  and the field can visibly disagree, and unlike the other two it is not bounded by the
  sun's steepness. **If L2b's play-test finds light where there should be shadow, look
  here first**, and the cheap fix is to keep tightening `hi` past an escape whenever a
  later cell's ceiling rises above the escape height. Not built speculatively — measure
  the defect before paying for it. **L2b.**
- **Q30 (clearance-rebuild cadence, 2026-07-30) — CLOSED: no rate limit.** The rebuild runs on
  every frame a plane moves; §6 has the measurement that settled it.
