# DOOM-0183 — Glowing, wet nukage (and glowing lava)

**Status:** **Implemented (L1–L6, commit ecf9a6c) — awaiting hardware play-test.**
Design approved by the user 2026-07-17 (scope: "cheap wins first" — glow + wet
look now, **true mirror reflections deferred to DOOM-0103**; green nukage gets the
full wet treatment; lava gets glow + cast-light only). Build + `make test` green.
Remaining before shipped: the human-run L6 gate — on-hardware look (E1M1 goo room +
a lava map), `-rtverify` green, and the ≤ 5 % perf measurement — then tune the `k*`
constants, graduate DOOM-0083, and update CHANGELOG.

**Cold-eyes log** (rule 14 — looped until convergence, 2026-07-17):
- **Loop 1** — CRITICAL 0 · HIGH 2 · MEDIUM 4 · LOW 6 · INFO 2, all verified & fixed.
  Headline: the glow's `allowFaint` claim was wrong (it doesn't guarantee emission)
  → reworked to a forced-constant `Le` path; the §4.6 goo-puddle case broke the
  "all non-liquid byte-identical" framing → carved out across INV-3/5/§2/§4;
  `rb_wet` can't disable the CPU-side glow → toggle scope clarified.
- **Loop 2** — HIGH 1, verified & fixed: `misc2.z`/`.w` are muzzle-flash/flashlight,
  not the "reserved" lanes a stale comment claimed → the time+toggle now take a new
  `misc6` lane (no free lane exists in modes 4/6).
- **Loop 3** — 0 findings (scoped confirm of the push-constant rework). **Converged.**

This is the **first** of the goo work. It makes green nukage read as a *glowing,
wet, rippling liquid* and makes lava *glow and cast coloured light* — using only
cheap techniques (a direct-light highlight and a procedural ripple
normal) and **no reflection rays**. The heavy "you can
see the room mirrored in the goo" capability stays DOOM-0104.

> **Framing correction from the DOOM-0183 cheaper-RT research (2026-07-17).**
> A background survey (id Software's DOOM: The Dark Ages SIGGRAPH 2025 talk +
> the broader field) confirmed the goo room's ~40 FPS is the **megakernel +
> denoiser**, not any surface effect — and that the real perf wins are
> whole-engine, not per-feature. Those were captured as their **own** roadmap
> items (DOOM-0188 reduced-res GI trace, DOOM-0189 world-space radiance cache,
> DOOM-0190 async/2-frames, DOOM-0191 A-SVGF denoiser, DOOM-0192 ReSTIR
> far-future) and are **out of scope here**. The one research finding this
> feature *acts on*: an emissive liquid should light its surroundings through
> the **existing NEE emitter path**, not a new light system, and ReSTIR is
> overkill for a handful of pools (measure first). This spec stays lean.

**Depends on:**
- **DOOM-0009** (path tracer) — the RT back-end. This hooks the primary hit in
  `pathtrace.comp` **mode 4** (NEE display) and **mode 6** (denoised play), the
  same two modes DOOM-0181 hooks, at the same shading point (after the material
  is resolved, alongside the `applyGrime` call). Cast-light reuses the NEE
  emitter set (`ComputeMaterialEmissive` → `g.matEmissive[id]` →
  `BuildStaticEmitterSet`, `r_vulkan.cpp`).
- **DOOM-0042** (Ultra HD PBR materials) — provides the per-material control
  SSBO (`MatCtrl ctrl[]`, `pathtrace.comp:73`) whose `flags` bitfield
  (`bit0 pom, bit1 noPom, bit2 sprite`) carries the new **liquid bit**. Note the
  liquid bit rides `ctrl[]`, which is populated for **every** material (paletted
  included — `InitHdDefault` seeds an all-paletted set), so nukage/lava need **no**
  HD hero; they are paletted and still read the flag.

**Delivers / subsumes:**
- **DOOM-0083** (green slime/nukage emits a faint green glow) — this feature
  *delivers* it: the nukage green `Le` + cast-light (§4.3) is exactly DOOM-0083's
  scope, done here as the glow layer. DOOM-0083 graduates when DOOM-0183 ships.
- Lava glow + cast-light is **new** to this feature — no existing item owns
  lava-*flat* lighting. (DOOM-0084 covers free-standing sprite light *objects* —
  floor lamps, torches, burning barrels — a different surface class; it remains
  its own item and does **not** cover lava flats.)

**Defers (explicitly NOT in this build):**
- **True reflections** — the room mirrored in the goo — needs reflection rays
  (**DOOM-0104**). The wet highlight here is *direct light only* (§4.4).
- **Water and blood** (`FWATER*`/`SWATER*`, `BLOOD*`) — untouched; the mechanism
  extends to them later by flagging their flats.
- **A liquid replacement texture** (hand-authored wet normal-map art) — v1 uses a
  *procedural* ripple normal (no asset, animates for free); revisit if it reads
  flat (§9).
- **ReSTIR** emissive-light sampling — far-future **DOOM-0192**; a few pools do
  not need it.

**Scope:** every view of Solid and Ultra (INV-5). Classic stays
**byte-identical**. Lava takes the glow alone, and a floor carrying a DOOM-0181
green-goo puddle a light wet touch (§4.6). A wall or an ordinary floor takes no
new work and no new look.

---

## Contents

- §1 Goal — §2 Where this sits — §3 The problem, precisely — §4 Design
  (4.1 hook · 4.2 liquid identity · 4.3 glow + cast-light · 4.4 wet highlight ·
  4.5 ripples · 4.6 puddles) — §5 Data & resources — §6 Performance budget —
  §7 Build order — §8 Invariants — §9 Alternatives considered — §10 Open questions

---

## 1. Goal

Make the **green toxic sludge** (the source nukage
pool *and* the DOOM-0181 goo puddles that pool near it) read as a **glowing, wet,
gently rippling liquid** instead of a flat green floor; and make **lava** glow and
throw warm coloured light. Keep the DOOM feel — stylised, a little exaggerated to
match the ray-traced-DOOM look the user is after (see DOOM-0193 glow dial-up), not
photoreal — and keep it cheap: no reflection rays, no new light system, no new art.

Four layered effects, each liquid-gated:

- **Glow + cast-light (§4.3)** — nukage self-lights green and casts green light on
  nearby geometry; lava the same in orange. Reuses the existing emitter path.
- **Wet highlight (§4.4)** — a bright, tight highlight where a light (flashlight,
  lamp, muzzle) bounces toward the eye. A *direct-light* specular, on nukage
  **and goo puddles** (not lava).
- **Ripples (§4.5)** — a scrolling procedural wave normal wobbles the nukage
  surface so the highlight shimmers and the diffuse lighting ripples. Nukage only.
- **Puddle wet (§4.6)** — the DOOM-0181 green-goo puddles get the highlight + a faint
  glow (but **no** ripples — they are a thin film, not a deep pool).

Lava takes **only** the glow + cast-light (it reads molten and hot, not wet) —
no highlight, no ripples (user, 2026-07-17). Water and blood take nothing this build.

## 2. Where this sits

| Tier + RT state | Renderer | Touched by DOOM-0183? |
|-----------------|----------|-----------------------|
| Classic | paletted software | No |
| Solid, or Ultra with RT **off** | raster stack (DOOM-0170) | **Yes** (DOOM-0538) — flagged liquid surfaces, plus Ultra's goo-puddle floors (§4.6) |
| Solid or Ultra with RT **on** (`rb_rtdebug` 4/6) | path tracer | **Yes** — the same |

Modes 4 (NEE display) and 6 (denoised play) get identical
treatment. The offline GI bake (`bake.comp`) shares only `pt_common.glsl` and never
samples `ctrl[]`/the ripple branch, so the **view- and time-dependent** wet
effects (highlight, ripples) cannot touch the bake. The
**cast-light `Le`** (§4.3) *does* enter the shared emitter set, so the baked
bounce and the directly-traced frame agree on the green/orange glow (INV-8).

## 3. The problem, precisely

Today, in the RT view:

1. **Nukage is a flat green floor.** It has no glow (DOOM-0083 unbuilt), no
   highlight (the tracer shades with **albedo + normal + AO only** — there is *no*
   specular term anywhere yet; verified 2026-07-16, DOOM-0181 §"Defers"), and no
   motion. It reads as painted concrete, not liquid.
2. **Lava is a flat orange floor** — same, no glow, no cast light.
3. **The only "is this liquid?" signal is a crude albedo guess.** `applyGrime`
   early-returns on a saturated-green albedo (`g > r·1.15 && g > b·1.15`,
   DOOM-0181 INV-10) purely to avoid painting dirt on goo. That guess (a) also
   fires on any green *wall* and (b) cannot tell the *source pool* from a *painted
   puddle* — so it is unfit to drive a visual effect. We need a **surface-true**
   liquid signal.

The fix is a proper per-material **liquid bit** set from the flat *name* at level
build (§4.2), driving each effect below, with the crude albedo guess retired as a
detection mechanism (it stays only as DOOM-0181's dirt-guard).

## 4. Design

### 4.1 Where it hooks

Same primary-hit shading point as DOOM-0181, in **both** `pathtrace.comp` mode 4
and mode 6 (kept in lockstep). After the material `id` and control record
`mc = ctrl[id]` are resolved and the surface normal `n`, world hit `hitP`, and
albedo are computed, the liquid path runs in this order:

1. **Ripple** (§4.5) — if nukage, perturb `n` *before* lighting, so the wobble
   rides into both the diffuse shade and the highlight.
2. **Shade** — the existing `shadeSurface` diffuse NEE + self-emission (unchanged;
   the green/orange `Le` from §4.3 is already in `g.matEmissive[id]`, so glow +
   cast-light come "for free" through the normal emitter path).
3. **Wet highlight** (§4.4) — nukage, and a §4.6 goo puddle, set how smooth the
   surface is to DOOM-0103's highlight.

The rasterised view (`mesh.frag`) takes the same steps, and adds the glow itself
(`addLiquidGlow`), since it has no emission term.

Each view shows the liquid's own art lit by its own glow, plus
`kLiquidGlowShare` of its `Le` (`liquidGlowShown`): the whole `Le` hid the art
under a plain sheet of colour. The trace scales that art by `kShownGlowMax`, as
for any glowing wall. The `Le` floor keeps the art's dark blobs lit (§4.3).

Each view reads that art through `liquidArt` (`formulas/liquid_art.glsl`,
DOOM-0860), which hides the art's repeat: every patch of a pool slides the art by
its own amount, and patches meet along the art's bright ridges. Ultra's HD nukage
is read the same way by `liquidArtHd`, and its other maps slide with the colour.
It is always on. `rt_detile` (DOOM-0181) does not reach a liquid: nukage's rows in
`assets/ultra/materials.csv` carry `noDetile`.

### 4.2 Liquid identity — a per-material bit from the flat name

- **`MatCtrl.flags` gains two bits** (the field already exists,
  `pathtrace.comp:76`; `bit0 pom, bit1 noPom, bit2 sprite` are used, bits 3+ free):
  - **`bit3 = LIQUID_NUKAGE`** — green toxic sludge (full wet treatment).
  - **`bit4 = LIQUID_LAVA`** — lava (glow + cast-light only).
- **Set on the CPU at material build**, where the `ctrl[]` SSBO `flags` are
  assembled (DOOM-0042 T8 path, `r_vulkan.cpp`), by an **allow-list of flat
  names** taken from the engine's own animation table (`p_spec.c animdefs[]`):
  - Nukage: **`NUKAGE1`, `NUKAGE2`, `NUKAGE3`** (all three animation frames — the
    live flat cycles via `flattranslation`/DOOM-0066, and each frame is its own
    material id, so all three carry the bit).
  - Lava: **`LAVA1`–`LAVA4`**.
- **Deliberately NOT flagged in v1** (INV-2): water (`FWATER1-4`, `SWATER1-4`),
  blood (`BLOOD1-3`), and the DOOM II `SLIME01-12` flats — several `SLIME*` frames
  are dry rock / hazard-stripe floor, not liquid, so a blanket "SLIME = liquid"
  would mis-flag them. Extending to water/blood later is a one-line allow-list
  addition per flat.
- **The shader reads the bit** off `mc.flags` (available for paletted nukage/lava
  too — the record exists for every material). This **replaces the albedo-green
  guess** as the effect trigger; DOOM-0181's guess stays only as its own dirt-guard.

### 4.3 Glow + cast-light — reuse the emitter path

- **Nukage and lava get a guaranteed, constant material emissive `Le`** — a fixed
  green for nukage (`kNukageLe`), orange for lava (`kLavaLe`) — **forced** for the
  allow-listed flats in `ComputeMaterialEmissive` (`r_vulkan.cpp`), written
  into `g.matEmissive[id]`. This is a **new forced-constant path**, *not* the
  existing `derive_material_le` fallback: that routine's `allowFaint`
  (DOOM-0157, `emissive_derive.h`) is **conditional** (it returns 0 unless the
  tile holds a texel over `kBrightValue`) and **per-texel
  derived** (`Le = Σ bright texels / total × kEmissiveScale`) — so it
  neither guarantees emission nor gives a controllable colour. Forcing a constant
  `Le` for the named liquids sidesteps the peak-region gate entirely — the exact
  "may need a per-flat allow-list or a lowered threshold" case DOOM-0083 flagged —
  and makes the glow tunable.
- **This is the entire cast-light mechanism.** A material with `matEmis > 0`
  (a) **enters the NEE emitter set** via `BuildStaticEmitterSet` (which reads
  `g.matEmissive` directly, *unmodulated*), so it casts soft coloured light on
  neighbours; and (b) **self-glows on the primary ray**, where the term is
  `shownEmission(matEmis[id], albedo, emisWeight(mc, albedo))` (`emisWeight` in
  `pathtrace.comp`, `shownEmission` in `formulas/shown_emission.glsl`). A liquid's
  weight is −1, which picks §4.1's liquid rule over `emissiveMask(albedo)`: that mask
  leaves the art's dark blobs unlit, and pools glowed in patches (DOOM-0302). The
  light a pool casts stays the whole `Le`, even across the pool. No new light
  type, no new buffer (INV-7). Nukage animation already triggers an emitter-set
  rebuild (the DOOM-0082 live-retex path), so a cycling nukage flat keeps emitting.
- **Colours and strength are compile-time `const`s** (`kNukageLe`, `kLavaLe` — the
  green/orange linear radiance), tuned on hardware toward the exaggerated RT-DOOM
  look (DOOM-0193). Start faint; the goo should tint a room, not floodlight it.

### 4.4 Wet highlight — DOOM-0103's lobe, on a smooth surface

Nukage and goo puddles take the same highlight as every other surface
(`formulas/specular.glsl`), at `kWetRoughness`, the smoothest that lobe
allows. Nukage takes it on the *rippled* normal (§4.5), so a lamp's glint
breaks up and moves; a puddle takes it on its floor's own normal, as far as
the goo covers it (§4.6).

- It is a highlight of actual light sources, not a mirror of the room: no
  reflection ray is cast (INV-3).
- It grows at a shallow angle, as a liquid's does. The traced lobe has that
  already; the rasterised highlight adds it for wet surfaces alone, since every
  other surface was tuned without it.
- A puddle is liquid, not metal, whatever floor it lies on.
- **Lava takes none** (INV-9).
- **It replaced a Blinn-Phong sheen lit by the flashlight and muzzle flash
  alone** (DOOM-0538). Both sit at the eye, so that sheen peaked straight
  down, where DOOM's level view never looks, and it was never visible. The old
  design is in
  [`../history/pathtrace-measurements.md`](../history/pathtrace-measurements.md).

### 4.5 Ripples — an animated procedural normal

- For **nukage only** (not lava), perturb the surface normal before lighting:
  `n' = normalize(n + rippleGrad(hitP.xy, time))`, where `rippleGrad` is a small
  **procedural wave gradient** — two or three scrolling sine/gradient-noise layers
  at different world scales and directions, summed, driving a shallow tangent-plane
  tilt. World-XY-keyed (`hitP.xy`) so the pattern is continuous across a pool and
  does not swim with the camera.
- **Time** is a float in **seconds** (frame-rate-independent, so `kRippleSpeed`
  has a fixed meaning), supplied per frame on the new `misc6.x` push-constant lane
  (§5). There is **no** existing time/animation uniform in the shader, and no free
  lane in modes 4/6 (verified 2026-07-17), so a per-frame time value must be added
  (§5, INV-6).
- Amplitude is deliberately **shallow** (`kRippleAmp`) — a wet shimmer, not a
  choppy sea; speed/scale are `kRippleSpeed`/`kRippleScale` `const`s. Because the
  rippled `n` feeds both the matte light and the highlight, the whole surface
  glimmers coherently.
- Off-liquid and on lava, `n` is **unperturbed** — byte-identical normal path
  (INV-4).

### 4.6 Puddles — the DOOM-0181 goo, made wet (light touch)

The DOOM-0181 filth system already paints **green-goo puddles** on up-facing
floors near the goo room (its `stain`/goo mask, `applyGrime`, INV-11). Give those
puddles the **highlight (§4.4) + a faint green glow**, but **no ripples** (a thin film
should not undulate like a deep pool).

- The puddle is **not** flat-flagged (it is painted onto an ordinary floor), so its
  wet trigger is the **goo-stain mask** the DOOM-0181 stain path already computes.
  Whether to *expose* that mask out of `applyGrime` or *re-derive* the goo test in
  the mode block is an implementation call (Q3) — the mask is the honest,
  targeted signal (keying off "albedo is green after grime" would also catch green
  walls).
- The faint puddle glow is a small additive green term (not a full `matEmissive`
  entry — puddles are not materials); strength `kPuddleGlow`, well below the source
  pool.
- This is the **last** build layer and the one most at risk of looking "floaty"
  on a thin stain; if it does, it drops without affecting the source-pool work
  (§7 L5, Q3).

## 5. Data & resources

- **No new images.** Ripples are procedural (§4.5); glow is a colour `const`
  (§4.3); the highlight is ALU (§4.4). (Contrast DOOM-0181, which added `dirt.png` +
  AO maps.)
- **No new GPU buffers / bindings / SSBOs.** The liquid bit rides the existing
  `MatCtrl.flags`; the glow rides the existing `g.matEmissive` + emitter set.
- **Two runtime scalars reach the shader — ripple `time` and the wet toggle — via
  a new `misc6` uvec4 push-constant lane.** No existing lane is free in modes 4/6:
  `misc`, `misc4`, `misc5` are fully assigned, and `misc2.z`/`.w` — despite the
  **stale** "z,w reserved" comment at `pathtrace.comp:254` — actually carry the
  muzzle-flash strobe (`misc2.z`, read in `muzzleFlashDelta`, `pathtrace.comp:405`)
  and the flashlight toggle (`misc2.w`, `flashlightDelta`, `:432`); `r_vulkan.cpp` `RtPushConstants`
  labels them correctly. `misc3` is verify-only (0 in display modes), and overloading
  it with display data would repeat exactly this stale-comment trap — so it is **not**
  reused. Hence a genuinely new lane:
  - `misc6.x` = **`time`** (float-bits, seconds); `misc6.y` = **wet toggle**
    (`rb_wet`, 1/0). **`.z`/`.w` were reserved 0 here but are now DOOM-0011's**:
    `.z` = fog strength `rb_fog` 0..3 (shipped), `.w` = hell-haze density (L4).
    Note `misc6.x` is a **shared** lane — DOOM-0011's fog-wisp drift reads the same
    seconds — so it must stay written **unconditionally**, never gated on `rb_wet`.
  - Appended so it respects std430 **16-byte alignment** (a `uvec4` at the current
    216-byte tail is not 16-aligned, so alignment padding is required — the exact
    resulting size, e.g. ~240 B, is pinned at implementation, not asserted here) and
    sits **after** the 184-byte `-rtverify` range (`kRtVerifyPushBytes == 184`, `r_vulkan.cpp`)
    so verify is unaffected. Update in lockstep — the C++ struct + its `static_assert`
    (currently `216`, `r_vulkan.cpp` `RtPushConstants`), the `pcr.size` range (currently `216`,
    `r_vulkan.cpp` `CreateComputeLayout`), and the GLSL `layout(push_constant)` — staying within the
    **256-byte** device limit (`kRtPushBytes` in `r_vulkan.cpp`).
  - **What the toggle gates:** `rb_wet` gates only the **shader-side, view/time**
    layers — highlight (§4.4) + ripples (§4.5) + puddle wet (§4.6). It **cannot**
    disable the glow/cast-light (§4.3): that `Le` is CPU-built into
    `g.matEmissive`, the NEE emitter set, and the GI bake, none of which a
    per-frame push constant can un-build — and the glow is *permanent* anyway
    (it delivers DOOM-0083). So `rb_wet` is a **highlight/ripple/puddle** toggle, not a
    whole-feature master switch. The rasterised views read it from
    `SceneUbo`'s `misc.z` (DOOM-0538).
- **`MatCtrl.flags` bits:** `bit3 LIQUID_NUKAGE`, `bit4 LIQUID_LAVA` (set on the
  allow-listed flats at material build).
- **`g.matEmissive` allow-list:** `NUKAGE1-3` → forced constant green `Le`
  (`kNukageLe`); `LAVA1-4` → forced constant orange `Le` (`kLavaLe`) — set directly
  in `ComputeMaterialEmissive`, bypassing `derive_material_le` (§4.3).
- **Tuning knobs (compile-time `const`s, like DOOM-0181's `k*`):** `kNukageLe`,
  `kLavaLe` (glow colour/strength), and `formulas/liquid.glsl`'s
  `kLiquidGlowShare`, `kWetRoughness`, `kRippleSpeed`, `kRippleScale`, `kRippleAmp` and
  `kPuddleGlow`.
  Per house convention (DOOM-0181 §5), *tuning* lives in `const`s, not push
  constants — only the runtime *toggle* and *time* go in a push-constant lane.
- **New runtime dial:** `rb_wet` (`int`, default 1) in `r_vulkan.cpp`, a config
  entry `rt_wet` in `m_misc.c` (mirroring `rt_detile`/`rt_filth`), and a keyboard
  toggle in `i_video.c` printing `Wet liquid ON/OFF`.

## 6. Performance budget

- **Baseline & method:** same protocol as DOOM-0181 §6 — average the `\`
  profiler (`[cpu_profile]` / `[rt_profile]`) present-total (ms, not FPS) over a
  fixed ~10-second walk of the **authoritative gate scene — the E1M1 green-goo
  room** (a lava map too, *when one is available*), RT-on, 50 % render scale,
  flashlight, with `rb_wet` **off** then **on** (the toggle gives a same-walk A/B,
  avoiding walk-to-walk variance — the DOOM-0187 lesson). Note the A/B isolates
  only the **highlight + ripple + puddle** cost; the toggle does **not** gate the
  glow/emitter cost (§5), which is measured separately (flag-present vs
  flag-absent build) or accepted as a marginal always-on cost.
- **Expected cost (to be measured, not asserted):**
  - **Glow + cast-light:** marginal — a few more entries in the NEE emitter set
    (the goo/lava surfaces), plus a per-animation-tic emitter-set rebuild for the
    cycling nukage flats. Not a per-pixel cost; the DOOM-0119 REJECT cull and
    the static-emitter cache (2026-07-14) already bound emitter cost.
  - **Wet highlight:** each **nukage** pixel in mode 6 traces the lights for its
    own highlight, as DOOM-0597 has every other surface do. Measured 2026-12-29
    with DOOM-0538: at E1M3 `-1500 -976 0`, 3840x2160 at 50 % scale, the trace
    pass went from 11.5 to 12.1 ms; the rasterised scene pass at full scale gained
    0.1 ms.
  - **De-tiled art (§4.1):** three patch reads per liquid pixel. Measured
    2026-12-29 at the same spot and sizes: 0.2 ms rasterised, 0.1 ms traced. At
    E3M6's lava, which fills most of the view, 0.1 ms and under 0.1 ms.
  - **Ripples:** procedural noise ALU per **nukage** pixel — 2–3 wave layers. No
    fetch. Scales with on-screen nukage area.
  - All three are **liquid-gated**, so a scene with no goo/lava on screen pays
    ~nothing (the branch is not taken).
- **Perf levers held ready** (measure before cutting):
  1. The **`rb_wet` toggle** — already the isolation instrument and a standing perf
     option (mirrors DOOM-0187's filth toggle). No look change on. Gates
     highlight/ripple/puddle only (§5), not the glow.
  2. Drop ripple layers 3 → 2.
  3. Distance/LOD-gate the highlight + ripples (far nukage goes flat).
- **Gate (evaluated at the perf layer, §7 L6):** the highlight + ripple + puddle layer
  must add **≤ 5 %** to present-total vs the `rb_wet`-off RT-on baseline on the
  E1M1 goo-room walk — the same ≤ 5 % bar DOOM-0181 held. L1–L5 are visual
  play-test only (no FPS gate). Lava's cast-light cost is gated on a lava map
  when one is available, else measured when one is (Q6).

## 7. Build order

Each layer is independently play-testable (renderer look is a play-test call, per
DOOM-0179/0042/0181). L1–L5 acceptance is **human play-test**; only **L6**'s ≤ 5 %
perf check is objective. **L3's sheen was later replaced by the highlight of §4.4.**

| Layer | Scope | Verify | FPS-gate? |
|-------|-------|--------|-----------|
| **L1** | Liquid bit: `MatCtrl.flags` bit3/bit4 + flat-name allow-list on CPU; shader reads it (debug-tint nukage/lava to prove detection, then remove the tint) | Only actual nukage/lava flats light up; green *walls* do not; pool vs painted-puddle distinguished | no |
| **L2** | Glow + cast-light: forced-constant green/orange `Le` for the allow-listed flats via `ComputeMaterialEmissive`; enters the emitter set (**delivers DOOM-0083**) | Nukage self-glows green + tints neighbours; lava glows orange + casts light; animation keeps emitting; dark room shows the goo. Colour/strength are const-tunable if wrong (glow is not dropped — it delivers DOOM-0083) | no |
| **L3** | Wet sheen (§4.4): direct-light specular on nukage (dominant light first) | A bright glint tracks the flashlight/lamp across the nukage; walls unaffected; no blow-out under tonemap. Drops clean (§4.4) if it can't be made to read right | no |
| **L4** | Ripples (§4.5): time lane (§5) + procedural wave normal on nukage; feeds shade + sheen | The nukage surface shimmers; the sheen breaks up and moves; lava + non-liquid normals unchanged | no |
| **L5** | Puddle wet (§4.6): DOOM-0181 goo puddles take sheen + faint glow, **no** ripples | Puddles read wet, not floaty; drop this layer if it looks like floating film (no impact on L1–L4) | no |
| **L6** | Runtime toggle (`rb_wet` + key, §5) + perf pass | Sheen + ripple + puddle adds ≤ 5 % vs `rb_wet`-off baseline (§6); the sheen/ripple/puddle toggle flips cleanly (the glow stays — it is permanent); `-rtverify` green | **yes** |

Lava is complete at **L2** (glow + cast-light); L3–L5 are nukage/puddle only.

**Interim state (expected, not a regression):** L3 ships the sheen on the
**un-rippled** normal; the ripple coupling (§4.4's "rippled normal") arrives at
L4. Between L3 and L4 the glint is static — expected, mirroring DOOM-0181's
"de-tile a subset first" interim (its INV-3).

## 8. Invariants

- **INV-1:** Liquid identity comes from **`MatCtrl.flags`** (a bit set from the
  flat *name* at material build), **not** from an albedo-colour guess. The
  DOOM-0181 saturated-green early-return stays *only* as its dirt-guard, never as
  the trigger for a DOOM-0183 effect.
  *Test:* none automated; by reading `FlagLiquidFlats`, which sets the bit from the
  names in `kLiquidFlats`.
- **INV-2:** v1 flags **only** `NUKAGE1-3` (nukage) and `LAVA1-4` (lava). Water
  (`FWATER*`/`SWATER*`), blood (`BLOOD*`), and DOOM II `SLIME*` flats are **not**
  flagged (some `SLIME*` frames are dry rock — flagging them would wet a floor).
  *Test:* `linuxdoom-1.10/tests/surface_derive_test.cpp` asserts that `kLiquidFlats`
  lists exactly these flats, each with its liquid's flag.
- **INV-3:** The wet highlight is a **direct-light specular** only: DOOM-0103's
  lobe, with no reflection ray. With `specular` 0 (DOOM-0103 INV-4) no surface
  takes a specular term.
  *Test:* `linuxdoom-1.10/tests/specular_test.cpp` holds the lobe to direct light
  behind `specOn`; `shader_guards_test.cpp` checks each view's wet roughness.
- **INV-4:** Ripples perturb the normal on **flagged nukage only**. Lava, goo
  puddles, and every non-liquid surface keep an **unperturbed** normal (identical
  normal path).
  *Test:* `linuxdoom-1.10/tests/shader_guards_test.cpp` checks that each view's
  ripple is behind the nukage bit. The other call of `rippleNormal` bends the
  Spectre's ray.
- **INV-5:** Every view of Solid and Ultra has the wet look (DOOM-0538): the
  ripple, the wet highlight and the puddle glow, all from `formulas/liquid.glsl`,
  and the liquid's own glow, shown as §4.1 says. Modes 4 and 6 get identical treatment. Classic
  stays **byte-identical**. Puddles are Ultra's filth, so Solid has none.
  *Test:* `linuxdoom-1.10/tests/shader_guards_test.cpp` checks that both
  `pathtrace.comp` and `mesh.frag` read the file, and that its glow colours are
  `r_vulkan.cpp`'s `kNukageLe` and `kLavaLe`.
- **INV-6:** The ripple `time` + wet toggle ride a **new `misc6` uvec4 lane** —
  no existing lane is free in modes 4/6 (`misc2.z`/`.w` are muzzle-flash/flashlight
  despite the stale `pathtrace.comp:254` comment; `misc3` is verify-only and not
  reused). The lane is std430-16-byte-aligned (needs alignment padding past the
  216-byte tail), sits beyond the 184-byte `-rtverify` prefix so verify is
  unaffected, and stays within the 256-byte device limit (`kRtPushBytes` in `r_vulkan.cpp`).
  The C++ struct, `static_assert`, `pcr.size`, and GLSL block update in lockstep.
  (Contrast DOOM-0181 INV-9, which needed no per-frame runtime value at all.)
  *Test:* the `static_assert`s on `RtPushConstants` compile, and
  `linuxdoom-1.10/tests/shader_mirror_test.cpp` asserts both sides end `misc6`, `misc7`.
- **INV-7:** Cast-light reuses the existing NEE emitter path
  (`ComputeMaterialEmissive` → `g.matEmissive` → `BuildStaticEmitterSet`) — **no**
  new light type, buffer, or dispatch. The nukage/lava `Le` is a **forced constant**
  (`kNukageLe`/`kLavaLe`) set by a flat-name allow-list, bypassing the conditional
  `derive_material_le`/`allowFaint` path so the glow is guaranteed and tunable,
  unlike the peak-gated lamp path.
  *Test:* none automated; by reading `ForceLiquidEmissive`.
- **INV-8:** The GI bake (`bake.comp`) never samples `ctrl[]` or the wet/ripple
  branch, so the **view- and time-dependent** wet effects never reach the
  probes. The cast-light `Le` **does** enter the shared emitter set, so the
  baked bounce and the directly-traced glow agree (one `Le` source, no
  double-count).
  *Test:* none automated; `rg -n 'ctrl\[|wetOn|rippleNormal'
  linuxdoom-1.10/shaders/bake.comp` finds nothing.
- **INV-9:** Lava gets **glow + cast-light only** (L2). No highlight, no ripples — it
  reads molten, not wet (user 2026-07-17).
  *Test:* `linuxdoom-1.10/tests/specular_test.cpp` checks that `specOn` is false on
  lava, and `shader_guards_test.cpp` that only nukage ripples in each view.
- **INV-10:** Both views show a liquid by one rule, `liquidGlowShown`, from one
  de-tiled read of its art, `liquid_art.glsl` (DOOM-0860).
  *Test:* `linuxdoom-1.10/tests/shader_guards_test.cpp` checks the rule, the
  read, the calls in each view, and that every HD nukage row carries `noDetile`.

## 9. Alternatives considered

- **Do the whole thing now — true reflections via the GGX lobe + reflection
  rays.** Rejected for v1 (user chose "cheap wins first"): it is a much heavier,
  higher-risk capability that also unlocks reflective metal/floors engine-wide.
  Kept whole as **DOOM-0104**; the direct-light highlight is the cheap stand-in.
- **Screen-space reflection (SSR).** Rejected for v1: needs SSR infra
  (a scoped-SSR pass), which is DOOM-0170/DOOM-0104 territory. A direct-light
  highlight needs none.
- **ReSTIR for the emissive liquid.** Rejected as overkill for a handful of pools
  (the research verdict, 2026-07-17): plain NEE with the guaranteed `Le` handles a
  few emitters fine. Parked far-future as **DOOM-0192** for a many-emitter scene.
- **Detect liquid by the albedo-green guess (current code).** Rejected as the
  trigger: mis-fires on green walls and cannot separate the source pool from a
  painted puddle. Replaced by the name-based `MatCtrl.flags` bit (§4.2).
- **A hand-authored wet normal-map texture for the nukage.** Considered (the
  roadmap floated it). Rejected for v1: an asset to make/store, and it would not
  animate without extra work. The procedural ripple (§4.5) needs no art and moves
  for free. Revisit if procedural reads flat (Q1).

## 10. Open questions

- **Q1 (ripple look):** exact wave construction (count of scrolling layers,
  directions, world scales) and amplitude — a play-test tune (L4). Fall back to a
  hand-authored wet normal texture (§9) only if procedural reads flat.
- **Q2 (highlight's light source):** answered by DOOM-0538: every light, through
  DOOM-0103's lobe (§4.4).
- **Q3 (puddle integration):** expose the DOOM-0181 goo-stain mask out of
  `applyGrime`, or re-derive the goo test in the mode block? And does the puddle
  highlight read wet or floaty? — decided at L5; the layer drops cleanly if it fails.
- **Q4 (toggle key):** which key drives `rb_wet` (the `]`/`[` family is taken by
  de-tile/filth) — pick a free, memorable key at implementation.
- **Q5 (lava shimmer):** user set lava as molten/no-wet for v1; revisit a subtle
  heat-shimmer (a slow, low-amplitude ripple variant) if the flat lava reads dead.
- **Q6 (perf gate):** the ≤ 5 % bar (§6) is inherited from DOOM-0181; confirm it
  holds on a *lava*-heavy scene too, not just the goo room, if one is available.
- **Q7 (tonemap headroom):** answered by DOOM-0103, whose lobe is clamped per
  channel.
- **Q8 (stale comment cleanup):** the `pathtrace.comp:254` comment calls `misc2.z`/
  `.w` "reserved", but they carry the muzzle-flash strobe / flashlight toggle
  (`:405`/`:432`). Fix that one-line comment while adding `misc6` so the next reader
  isn't misled the same way (a trivial code cleanup, done during implementation).
