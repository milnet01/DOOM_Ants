# DOOM-0011 — Volumetric lighting: Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL — use `superpowers:subagent-driven-development`
> (recommended) or `superpowers:executing-plans` to implement this plan task-by-task.
> Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Add single-scattering participating media (god-ray shafts + coloured, low-pooling
fog) to the ray-traced view — a view-ray march in `pathtrace.comp` modes 4 & 6, composited
after the SVGF albedo re-multiply, gated on a new `rb_fog` dial.

**Architecture:** A new `marchFog()` samples density + in-scattered light along the primary
view ray `t ∈ [0, tHit]`, from **sky + static emitters only**, with a new directional "sun"
const for slanted sky shafts. It writes `inscatter.rgb` + scalar `transmittance` to one new
half-res `RGBA16F` target; the composite folds `surface·transmittance + inscatter` in **linear
radiance** before the tonemap, on both the surface path and the sky-passthrough branch. Two
free push-constant lanes (`misc6.z` strength, `misc6.w` hell-haze) carry the only runtime
values; everything else is a compile-time `const`.

**Tech Stack:** GLSL compute (`shaders/pathtrace.comp`, `pt_common.glsl`, `svgf_composite.comp`),
Vulkan C++ back-end (`r_vulkan.cpp`), DOOM C menu/config (`m_menu.c`, `m_misc.c`, `i_video.c`),
the cross-thread view struct (`r_mesh.h`, `r_backend.c`). Build: `make` in `linuxdoom-1.10/`.

**Spec:** `docs/specs/DOOM-0011-volumetric-lighting.md`. Read it in full before starting —
this plan implements it; every `§`/`INV`/`Q` reference points there.

> ## ⚠ STATUS — READ BEFORE EXECUTING ANY TASK
>
> - **L1 to L4 have all shipped, L2b and L3b included; only L5 and L6 are left to build.** Where a
>   bullet below calls one of the shipped layers the next work, it is a record of that day.
> - **L1 and L1b are SHIPPED and user-play-tested** (`84e8b35..e7753b3`, `1345c92`). Their
>   unchecked `- [ ]` boxes below are historical, not work outstanding. **Do not
>   re-implement them.**
> - **`L1c` and `L1d` were written on 2026-07-26** from the spec's §4.3a/§4.3b amendments and
>   §7 acceptance rows, and have since been cold-reviewed through loops 7–13 and compiled.
> - **`L1e` (the floor fog, §4.3c / DOOM-0272) is SHIPPED and SIGNED OFF** (`6e3234b`, outdoor
>   half) — it went *before* L1c and L1d, because its outdoor half stands alone while its indoor
>   half waits on L1d's seep. The letters are identifiers, not a sequence.
> - **`L1d` (the seep) is SHIPPED and its Step 7 is SIGNED OFF** (user, 2026-07-27, after
>   DOOM-0276: *"I went through doorways and it all looks just fine and yes the fog does dissipate
>   the further away from an opening to the outside"*) — the fill, the upload and the graded indoor
>   branch are in the tree; E1M1 builds a 75×47 field in 0.6 ms. All three acceptance clauses are
>   now met: the seep **drifts in and thins with depth** (this sign-off), the **sealed room stays
>   clear** (2026-07-27 play-test, INV-12), and the **outdoor look is unchanged** (signed off
>   twice). **Step 6's runtime ≤ 1 % clause was never measured in isolation and is now moot** — the
>   whole fog, tap included, measures **+4.2 %** against a ≤ 15 % gate, so the ≥ 6 % this clause
>   existed to protect for L2–L5 is not in doubt (~11 % is free). **Four deviations from this
>   task's text are recorded in the fix ledger** — read them before writing L1c, since two concern
>   the set-0 plumbing L1c shares.
> - **`L1c`'s 2026-07-27 blocker is CLEARED — that queue has run.** It read "L1c is not the
>   next work, a perf pass is": Δ measured **+34.7 % present-total** against a ≤ 15 % gate,
>   so DOOM-0276 was to ship first, then DOOM-0197, then a re-measure. All three happened.
>   The re-measure is spec §6's ✅ notice — **+0.98 ms = +4.2 %**, with ~11 points of gate
>   free — and **L1c is unblocked**. (L1d's Step 2 is still superseded by DOOM-0276's
>   channel, which is the one part of that bullet that outlives it.) L1c is nonetheless
>   **not** the next work, for the different reason in the bullet below.
> - ⛔ **`L2` is SHIPPED (`544ae84`) and SHIPPED A REGRESSION — `L2b` is the next work,
>   and it is not optional.** The per-sample sun ray measures **13.6 ms** against the
>   whole rest of the fog's 0.7 ms, costing **−15 fps at `rt_fog = 1` (Low)**, which is
>   the shipped default — so `master` is live with it for anyone playing Ultra RT. It also
>   blocks **L3**, which adds its own per-sample work and cannot be measured honestly on
>   top. `L2b` (DOOM-0289) deletes the ray in favour of two channels on the seep field;
>   spec §4.4's 2026-07-30 amendment is the design. **Do not start L3 or L1c before it.**
> - **The spec is the authority on every number.** Where this plan and the spec disagree,
>   the spec wins — though no known disagreement remains.
> - **Cold-eyes status: CONVERGED (2026-07-26).** The original design converged in 4 loops; the
>   2026-07-25 amendment took **13**, ending with a pass that returned zero findings. This plan
>   was reviewed as a first-class document from loop 8 on, and **every code block in it has been
>   compiled with `glslangValidator`**. The loop log and the standing regression greps live in
>   `docs/specs/DOOM-0011-fix-ledger.md`; **re-run those greps after any edit** rather than
>   commissioning another loop.
> - **Δ history, for context rather than as a live blocker.** The 2026-07-27 fog-off vs
>   fog-on A/B read Δ(L1b + L1d + L1e) = **+8.38 ms / +34.7 %**, which made L1c's
>   `8 % − Δ(L1b)` gate negative. DOOM-0276 then took it to **+4.2 %** (spec §6's ✅
>   notice), and L2 put it back over with a different ray (the ⛔ bullet above). Spec §6
>   holds both measurements and the per-pass splits; this block holds no numbers of its own,
>   so that there is only one place for them to go stale.

## Global Constraints

- **Scope = RT engaged only** (`rb_rtdebug ∈ {4, 6}`). Classic and the raster path (RT off) stay
  **byte-identical by construction** — fog lives only in the modes-4/6 megakernel. No raster or
  Classic file is touched (INV-7).
- **Fog is `rb_fog`-gated**: `rb_fog == 0` skips the whole march (branch not taken) → RT-off-fog
  is byte-identical to today (INV-8). Never compute fog behind a `rb_fog==0` gate.
- **Light sources = sky + static emitters `[0, omniStart)` only** (`omniStart = pc.misc4.y`).
  Dynamic sprite lights `[omniStart, emitCount)`, muzzle (`misc2.z`), flashlight (`misc2.w`)
  **never** scatter (INV-2).
- **Fog is a SEPARATE channel** composited **after** the SVGF albedo re-multiply
  (`svgf_composite.comp:123`) — it never rides `illum`/`gillum`. `inscatter`/`transmittance` are
  **linear radiance**, folded before the tonemap on **both** the surface path **and** the
  sky-passthrough branch (`:93-107`) in the **same** colour space (INV-4).
- **L1 deviation (verified safe, now load-bearing):** `svgf_composite.comp` has a **separate,
  smaller push struct (`SvgfPC`, 120 B) with no `misc6`**, so L1 routed the composite-side fog gate
  through `SvgfPC`'s previously-unused **`misc3.y`**, written C++-side at `r_vulkan.cpp`
  `spc.misc3[1] = pc.misc6[2];` just before the composite dispatch. **Later work touching the fog
  gate inside `svgf_composite.comp` (L5 upsample) uses `misc3.y`, NOT `misc6.z`.** The megakernel
  (`pathtrace.comp`) still uses `misc6.z`/`misc6.w` as specced.
- **No push-struct growth.** Use exactly `misc6.z` + `misc6.w` (the last two free lanes). Do
  **not** append `misc7`; keep `RtPushConstants` at 240 B (`static_assert` in `r_vulkan.cpp` `RecordRtTrace`,
  `pcr.size` in `CreateComputeLayout`) (INV-5).
- **Bake untouched** — `bake.comp` never calls fog; fog is a view-ray term (INV-6).
- **Tuning consts start subtle.** All `kFog*`/tint/strength values below are **starting points**
  labelled *tune-on-hardware*; the look is dialed in with the user on the RX 6600.
- **Modes 4 and 6 stay in lockstep** (as DOOM-0181/0183). A behaviour added to one is added to
  the other in the same task, differing only where §4.6 pins (mode-4 full-res in-megakernel apply;
  mode-6 half-res + composite apply).
- **Always rebuild + smoke after any engine edit** (house rule): `make` then the headless boot
  smoke; report the result. Never leave building to the user.

---

## File structure (what each touched file owns)

| File | Responsibility in this feature | Tasks |
|------|-------------------------------|-------|
| `shaders/pathtrace.comp` | `marchFog()` definition + call site; mode-4 in-megakernel apply; mode-6 half-res write; `wisp()` + the noise tap (**never** in `pt_common.glsl` — INV-6); the seep/clearance tap | L1–L5, incl. L1b–L1d, L2b |
| `shaders/pt_common.glsl` | Fog `const`s (steps, density, tints, `kSunDir`, the 2026-07-25 wisp/seep set), phase/density helpers | L1–L5, incl. L1b–L1d, L2b (comment only) |
| `shaders/svgf_composite.comp` | Mode-6 apply: fold fog after albedo re-multiply + on sky-passthrough; **plain bilinear** upsample (L1) → position-guided bilateral (L5) | L1, L5 |
| `r_vulkan.cpp` | New half-res fog image + bindings; the 3-D noise volume + seep field + transform UBO on **set 0** (pool sizes + `PARTIALLY_BOUND`); the field's format/pack/upload and DOOM-0281's re-flood; `rb_fog` extern; `misc6.z/.w` writes; profiler slot | L1, L1c, L1d, L2b, L4, L6 |
| `r_mesh.c` | The seep flood fill (portal graph + Dijkstra + per-cell resolve) and the sun-clearance march that rides the same grid — both live here because they need the DOOM map globals; (L1b fallback only) the `RB_MESH_OUTDOOR` bit | L1d, L2b, (L1b) |
| `r_mesh.h` | New `rb_view_t.hazeDensity` field; the seep field buffer handle (+ its `zLo`/`zHi` arrays, the retained `geom` cache, `RB_RefreshSunClearance` and the `kSunDir` mirror); (L1b fallback only) the `RB_MESH_OUTDOOR` `#define` | L4, L1d, L2b, (L1b) |
| `r_backend.c` | Compute hell-haze from `gameepisode`/`gamemap`/sky into `view.hazeDensity` | L4 |
| `m_misc.c` | `rt_fog` config default row | L6 |
| `m_menu.c` | Two menu rows (Effects + Video), `M_ChangeFog`, `fogNames[]` | L6 |
| `i_video.c` | `;` hotkey cycling `rb_fog` | L6 |

## Verification model (read once — applies to every task)

Renderer **look** is a play-test call (per DOOM-0181/0183 and spec §7): L1–L5 acceptance is
**human play-test**, not a unit assertion. The **objective, per-task** cycle is:

1. **Build green** — `make -C linuxdoom-1.10 -j"$(nproc)"` (headers tracked; no `make clean` needed).
2. **Unit tests green** — `make -C linuxdoom-1.10 test`.
3. **Headless boot smoke (no NaN / no crash)** — the DOOM-0203 `-bootsmoke` flag:
   ```bash
   SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
     ./linuxdoom-1.10/linux/linuxxdoom -iwad wads/doom.wad -warp 1 1 -bootsmoke 105
   # expect: "bootsmoke: 105 tics simulated OK, exiting." (exit 0)
   ```
   (Boot smoke runs the **software** renderer, so it proves the build links + boots; it does
   **not** exercise the RT path. RT look is the screenshot step.)
4. **Play-test screenshot (the look gate)** — launch on the RX 6600, RT engaged, and capture the
   named scene per the harness memory (`SDL_VIDEODRIVER=x11` + the launch/screenshot recipe). The
   per-task "Verify" column in spec §7 is the acceptance description. **This is a user/hardware
   call** — the implementing session captures the screenshot and reports; the user signs off the
   look. Do not mark a layer "done" on build-green alone.

**L6** carries the formal pass/fail gates: `-rtverify` green, `-shotcompare` golden, and the
**≤ 15 % present-total** perf bar (raised from ≤ 5 % by the spec's 2026-07-25 amendment;
§6). Those are real commands, given in Task 6. **L1b, L1c and L1d also carry objective
checks** — L1b a measured ≤ 4 % up-ray Δ, L1c a ≤ 8 % cumulative Δ, L1d a ≤ 20 ms level-load
budget plus a ≤ 1 % runtime tap (spec §7).

**A note on line numbers:** the **symbol name or quoted code is authoritative; the line number
is only a hint.** Locate each insert by the **quoted surrounding code**, never at a raw line
number — earlier tasks shift later lines, and unrelated work shifts them all (DOOM-0254/0263
moved `r_vulkan.cpp` by +4..+6 and `pathtrace.comp` by +2, invalidating every citation in both
these documents at once). **All line numbers here were verified against commit `d925a29`
(2026-07-26).** If HEAD has moved, treat them as advisory and log any drift you fix in
`DOOM-0011-fix-ledger.md`.

---

## Task L1 — March skeleton: sky-ambient glow, half-res target, per-mode apply

**Goal:** A working `marchFog()` that produces a faint uniform air-glow from flat sky ambient
(no direction, no colour, no profiles), composited correctly in both modes. This is the plumbing
spine; every later task fills it in.

**Files:**
- Create: (none — new code lands in existing shaders/back-end)
- Modify: `shaders/pt_common.glsl` (fog consts + helpers)
- Modify: `shaders/pathtrace.comp` (`marchFog()` def; mode-4 apply; mode-6 half-res write)
- Modify: `shaders/svgf_composite.comp` (mode-6 apply after albedo re-multiply + sky-passthrough)
- Modify: `r_vulkan.cpp` (new half-res fog image + its megakernel-write and composite-read bindings)

**Interfaces:**
- Produces: `vec4 marchFog(vec3 ro, vec3 rd, float tHit, FogHit h)` returning
  `(inscatter.rgb, transmittance)` packed `RGBA16F`; the fog image binding indices (chosen here,
  reused by L4/L5/L6). `FogHit` struct = `{ vec3 hitP; vec3 gnormal; uint matFlags; }` — L1 only
  reads none of them yet (sky-ambient is position-independent) but the struct + call signature are
  fixed now so L2–L4 fill fields without re-plumbing.
- Consumes: existing sky sample (`skyPanorama()` `pathtrace.comp:731`, `SKY_COLOR`
  `pt_common.glsl:31`); the mode-6 even/even half-res gate (`pathtrace.comp:1141`).

**Existing code to read first (reuse, do not reinvent):**
- `pt_common.glsl:31` — `SKY_COLOR` const and the block of tuning consts near it (place fog consts
  in the same style).
- `pathtrace.comp:731-733` — `skyPanorama()` + the `misc4.w == 0xFFFFFFFF` no-sky sentinel.
- `pathtrace.comp:915-916` (mode 4) / `:1093-1094` (mode 6) — where `tHit`/`hitP` are resolved
  (the call site is right after this, before the colour write).
- `pathtrace.comp:1023-1024` — the mode-4 `L = 0 on NaN; colour = toneEncode(L);` apply point.
- `pathtrace.comp:1141` — the mode-6 even/even 2×2 half-res gate to mirror.
- `svgf_composite.comp:93-107` — sky-passthrough branch (`if (gp.w < 0.0)`).
- `svgf_composite.comp:123` — `L = albedo * illum + emis * emisMask * ga.a;` and `:133`
  `imageStore(outColor, p, vec4(toneEncode(L), 1.0));`.
- `r_vulkan.cpp` — how an existing storage image (e.g. a denoiser target near `:7330`) is created,
  bound in the descriptor set, and reset; copy that pattern for the fog image.

- [ ] **Step 1: Add the fog consts + helpers to `pt_common.glsl`**

Place near `SKY_COLOR` (`:31`), matching the existing const style. **Values below track the live
`pt_common.glsl`; three were re-tuned on 2026-07-27** (spec §4.3) and the L1 originals are noted
inline. `kFogSkyDist` and `kEyeAboveFloor` arrived later (Q24a) and are not in this listing.

```glsl
// DOOM-0011: volumetric fog (single-scatter view-ray march). All tune-on-hardware.
const int   kFogSteps        = 24;               // fixed sample count (coherent, cheap)
const float kFogMaxDist      = 2048.0;           // clamp tHit so a long corridor can't blow budget
const float kFogBaseDensity  = 0.0033;           // extinction at the layer's base (L1 shipped 0.0008)
const float kFogPoolHeight   = 112.0;            // OUTDOOR e-fold height (L1 48, then 18, then 112)
const float kFogIndoorPool   = 18.0;             // INDOOR e-fold height (added 2026-07-27)
const float kFogAnisotropy   = 0.40;             // Henyey-Greenstein g (mild forward bias); 0 = isotropic
const vec3  kSunDir          = normalize(vec3(0.30, 0.30, 1.0)); // world; +z is up (floor = hitP.z). L2.
const vec3  kGooTint         = vec3(0.35, 0.85, 0.30); // sickly green (L4)
const vec3  kHellTint        = vec3(0.90, 0.35, 0.30); // faint red   (L4)
const float kSkyShaftStrength   = 0.85;          // sky in-scatter gain (L1/L2); L1 shipped 1.0
const float kTorchShaftStrength = 0.047;         // static-emitter in-scatter gain (L3). STALE
                                                 // IN THIS PLAN AS 1.0 until 2026-08-03; 0.047
                                                 // is what shipped. Spec §4.4(b) is authority.

// Henyey-Greenstein phase (forward/back scatter weight); cosTheta = dot(viewDir, lightDir).
float fogPhaseHG(float cosTheta, float g) {
    float g2 = g * g;
    float denom = 1.0 + g2 - 2.0 * g * cosTheta;
    return (1.0 - g2) / (4.0 * 3.14159265 * pow(max(denom, 1e-4), 1.5));
}

// L1 shipped this as `fogDensity(vec3 p) { return kFogBaseDensity; }` — a constant. L3's height
// pooling was pulled forward on 2026-07-27, so it now takes the layer's base altitude AND its
// e-fold height, both chosen from the SAMPLE's open-sky test — never from the primary hit
// (see L3 Step 1 for why that distinction is the whole ballgame).
float fogDensity(vec3 p, float baseZ, float poolH) {
    return kFogBaseDensity * exp(-max(0.0, p.z - baseZ) / poolH);
}
```

- [ ] **Step 2: Add the `FogHit` struct + `marchFog()` to `pathtrace.comp`**

Place `marchFog()` above `main()` (near the other traversal helpers). L1 body: fixed-step march,
flat sky ambient in-scatter, dithered start, early-out:

```glsl
struct FogHit { vec3 hitP; vec3 gnormal; uint matFlags; }; // L2-L4 read these

// Returns (inscatter.rgb, transmittance). Linear radiance. rb_fog>0 checked by the caller.
vec4 marchFog(vec3 ro, vec3 rd, float tHit, FogHit h) {
    float tMax = min(tHit, kFogMaxDist);
    float dt   = tMax / float(kFogSteps);
    // Dither the start offset so a fixed step count doesn't band (denoise cleans it, §4.6).
    float jitter = fract(52.9829189 * fract(dot(gl_GlobalInvocationID.xy, vec2(0.06711056, 0.00583715))));
    float t = dt * jitter;

    vec3  inscatter = vec3(0.0);
    float trans     = 1.0;
    vec3  skyAmbient = SKY_COLOR * kSkyShaftStrength;   // L1: flat, non-directional
    float strength   = fogStrengthScale(pc.misc6.z);    // the `;` dial: Low/Med/High thins the air

    for (int i = 0; i < kFogSteps; ++i, t += dt) {
        vec3  p     = ro + rd * t;
        float sigma = fogDensity(p) * strength;
        vec3  Ls    = skyAmbient;                        // L2 adds directional sky + torches
        inscatter += trans * sigma * Ls * dt;
        trans     *= exp(-sigma * dt);
        if (trans < 0.003) break;                        // thick fog occludes the rest cheaply
    }
    return vec4(inscatter, trans);
}
```

**This block is the L1 listing, not the shipped body** — two later steps changed it and are
authoritative over it: **L3 Step 1** replaced the one-argument `fogDensity(p)` with the
per-sample outdoor/indoor base-and-height selection (§4.3 of the spec), and **Q26** replaced the
uniform `t += dt` with the warped march `t = tMax·s²`, `dt = 2·tMax·s/N` (spec §4.3c). Read
`pathtrace.comp:marchFog` before quoting anything here as current.

- [ ] **Step 3: Create the half-res fog image + bindings in `r_vulkan.cpp`**

Mirror an existing storage-image target (copy the creation/binding/reset of a denoiser image in
`CreateSvgfTargets`). Add: one `RGBA16F` image at **half render resolution** (`renderExtent/2` rounded up),
a **write** binding for the megakernel descriptor set, and a **read** binding for the
`svgf_composite` descriptor set. Reset/transition it with the other RT targets each frame. Record
the chosen `binding =` indices in a comment (L4/L5/L6 reuse them). Keep it in the RT-only path so
raster is untouched.

- [ ] **Step 4: Call `marchFog()` + apply, mode 4 (in-megakernel, full-res)**

At the mode-4 apply (`pathtrace.comp:1023-1024`), before `colour = toneEncode(L)`:

```glsl
            if (any(isnan(L)) || any(isinf(L))) L = vec3(0.0);
            if (pc.misc6[2] != 0u) {                 // rb_fog strength; 0 = skip entirely (INV-8)
                FogHit fh = FogHit(hitP, gnormal, matFlags);   // gnormal/matFlags: fill per your L1 hit vars (0 ok at L1)
                vec4 fog = marchFog(pc.camPos.xyz, rd, tHit, fh);
                L = L * fog.a + fog.rgb;             // linear radiance, before tonemap (§4.6)
            }
            colour = toneEncode(L);
```

(Use the mode-4 primary-ray dir/`tHit`/`hitP` variables already in scope at `:915-916`.)

- [ ] **Step 5: Write fog to the half-res target, mode 6 (half-res)**

In mode 6, inside the even/even half-res gate (`pathtrace.comp:1141`), after the primary hit
(`:1093-1094`) compute `marchFog()` and `imageStore` the `vec4` into the fog image at the half-res
coord. Guard the whole block with `if (pc.misc6[2] != 0u)`; when `rb_fog==0`, `imageStore` a
neutral `vec4(0,0,0,1)` (zero inscatter, full transmittance) so the composite is a no-op.

- [ ] **Step 6: Apply fog in `svgf_composite.comp`, mode 6 (both branches)**

Fold fog **after** the albedo re-multiply and **in** the sky-passthrough, in linear space. First a
half-res **bilinear** fetch of the fog target (position-guided upsample arrives at L5; L1 uses plain
bilinear).

**Gate on `pc.misc3.y` here, never `misc6.z`.** This shader has its own 120-byte `SvgfPC` push
struct with no `misc6` at all (Global Constraints), so `rb_fog` is mirrored into its free
`misc3.y`; the shipped code reads `pc.misc3.y`. L5 edits this exact block — copying a `misc6`
gate out of here would not compile.

Surface branch — replace `:88-91`:

```glsl
        L = albedo * illum + emis * emisMask * ga.a;   // existing, still linear
    }
    if (pc.misc3.y != 0u) {                             // rb_fog MIRROR; 0 = no fetch, no change (INV-8)
        vec4 fog = fetchFogBilinear(p);                 // half-res -> full-res, plain bilinear (L1)
        L = L * fog.a + fog.rgb;                        // linear, before tonemap (§4.6)
    }
    if (any(isnan(L)) || any(isinf(L))) L = vec3(0.0);
    imageStore(outColor, p, vec4(toneEncode(L), 1.0));
```

Sky-passthrough branch (`:93-107`) — fold fog treating the display-encoded sky as linear, then
re-clamp (§4.6 / Q9 — confirm the round-trip is a no-op when `rb_fog==0`):

```glsl
    if (gp.w < 0.0) {
        vec3 sky = illum;
        if (any(isnan(sky)) || any(isinf(sky))) sky = vec3(0.0);
        if (pc.misc3.y != 0u) {                         // SvgfPC lane, NOT misc6.z
            vec4 fog = fetchFogBilinear(p);
            sky = sky * fog.a + fog.rgb;                // fog in front of visible sky
        }
        imageStore(outColor, p, vec4(clamp(sky, 0.0, 1.0), 1.0));
        imageStore(motion, p, vec4(0.0));
        return;
    }
```

- [ ] **Step 7: Build + smoke + tests**

```bash
make -C linuxdoom-1.10 -j"$(nproc)" && make -C linuxdoom-1.10 test
SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
  ./linuxdoom-1.10/linux/linuxxdoom -iwad wads/doom.wad -warp 1 1 -bootsmoke 105
```
Expected: build green (the SPIR-V compile is what catches GLSL errors), tests green,
`bootsmoke: 105 tics simulated OK, exiting.` **Every later task's "Build + smoke + tests"
step means exactly these three commands** — they are not repeated again.

- [ ] **Step 8: Play-test the look (RX 6600, RT engaged)**

Launch RT-engaged (`rb_rtdebug` 4 and 6), any lit room. **Accept (spec §7 L1):** air picks up a
faint uniform glow; surfaces behind thick fog fade; sky still visible through fog; **no NaNs**
(no black/white blowouts); **modes 4 & 6 match**. Capture a screenshot in each mode; report to the
user for look sign-off. (Interim state is expected: **no shafts, no colour** yet — that is L2/L4.)

- [ ] **Step 9: Commit**

```bash
git add linuxdoom-1.10/shaders/pt_common.glsl linuxdoom-1.10/shaders/pathtrace.comp \
        linuxdoom-1.10/shaders/svgf_composite.comp linuxdoom-1.10/r_vulkan.cpp
git commit -m "DOOM-0011: L1 fog march skeleton — sky-ambient glow, half-res target, per-mode apply"
```

---

## Task L1b — Fog-placement standard (open-sky gate) + sky-backdrop aerial fog

**Goal:** Make the L1 haze obey the **open-sky standard** (spec §4.3a): full haze under open
sky, near-clear under a solid roof, measured **per march sample** by a straight-up shadow ray;
and give the distant **sky backdrop** aerial-perspective fog (spec §4.6a) so the mountains fade
into haze instead of reading crisp. Addresses the user's 2026-07-24 L1 play-test feedback. Ultra/
RT-only and `rb_fog`-gated, like every fog task — see Global Constraints (INV-7/8).

**Files:**
- Modify: `shaders/pt_common.glsl` — add `kIndoorFogScale` const; (fallback only) `RB_MESH_OUTDOOR`.
- Modify: `shaders/pathtrace.comp` — per-sample up-ray in `marchFog`; `skyExposure` into `sigma`;
  sky-backdrop closed-form fog in the mode-4 + mode-6 sky branches.
- Modify (fallback path only, if the perf spot-check demands it): `r_mesh.c` / `r_mesh.h` —
  `RB_MESH_OUTDOOR` bit set at mesh-build.

**Interfaces:**
- Consumes: the shipped `vec4 marchFog(vec3 ro, vec3 rd, float tHit, FogHit h)` (`pathtrace.comp:774-796`),
  its `sigma = fogDensity(p) * strength` line (`:789`), the half-res `fogImg` target (binding 9),
  and the `committed`/`isSky` split (`:849-856`).
- Produces: nothing new for later tasks — L2's sun ray (Task L2) reuses the same shadow-ray
  helper this task first exercises for the up-ray.

**Existing code to read first (reuse, do not reinvent):**
- `pt_common.glsl` fog block (`kFogBaseDensity` etc. near `:36-64`) — add `kIndoorFogScale`
  in the same style; `FLAG_FLAT/FLAG_MASKED/FLAG_EMISSIVE` at `:20-22` (all `const int`).
- The existing **shadow/occlusion ray** helper `occluded()` (`pt_common.glsl:189-195`) and the
  NEE shadow rays in `pathtrace.comp` — the up-ray is the SAME kind of ray-query (cull mask
  `0x01`, `gl_RayFlagsTerminateOnFirstHit`). Mirror its `rayQueryEXT` init; do NOT invent a new one.
- `marchFog` (`pathtrace.comp:774-796`), especially the `sigma` line `:789`.
- Sky handling: `skyPanorama()` (`:735`), the `SKY_FOG_COL` screen-space band (`:761-763`),
  the mode-4 sky write `colour = skyPanorama(...)` (`:1295`), the mode-6 sky branch that sets
  `gpos.w=-1` + stores the sky into `gillum` and `return`s (`~:1283-1292`), and the whole sky
  `else` block (`:1274-1297`).
- Sky-instance mask: the TLAS sky backdrop is instance mask `0x04` (`r_vulkan.cpp` `BuildAccelerationStructures`), which
  a `0x01` shadow ray **cannot** hit (`:1918`) — so "open sky" is detected by the up-ray **missing**.
- `fogDensity`/`fogStrengthScale` in `pt_common.glsl`; the mode-4 fog fold + `toneEncode(L)`
  (`pathtrace.comp:1063-1065`); the mode-6 `marchFog` call + `imageStore(fogImg,…)` (`:1189-1195`).

- [ ] **Step 1: Add `kIndoorFogScale` to `pt_common.glsl`**

Next to the other fog consts:

```glsl
const float kIndoorFogScale = 0.05;   // MUST stay > 0 (spec Q12: the `= 0` option is STRUCK --
                                      // L3's torch shafts need a medium in roofed air to light).
                                      // DOOM-0011 §4.3a: fog density multiplier under a solid
                                       // roof (open sky = 1.0). 0.0 = interiors totally clear;
                                       // ~0.05 keeps a faint indoor haze. Tune on hardware (Q12).
```

- [ ] **Step 2: Per-sample open-sky up-ray inside `marchFog` (`pathtrace.comp`)**

> **SHIPPED, THEN REPLACED — 2026-07-27, DOOM-0276.** This step is kept as the record of
> what L1b built and why the *granularity* is per-sample. The up-ray itself is gone: it
> measured as the pole of a +34.7 % fog cost (spec §6), and `openSky` now reads the seep
> field's open-sky mask channel — `texture(uSeepField, worldToSeepUV(p.xy)).g > 0.5` —
> instead of tracing. Spec §4.3a's 2026-07-27 amendment owns the mechanism. **Do not build
> the snippet below into a new tree**; the two branch *values* it sets are still current.

The up-ray is a straight-up (`+Z`) shadow ray with cull mask `0x01`. It cannot hit the mask-`0x04`
sky backdrop, so **MISS = open sky, hit = indoor** (spec §4.3a). Mirror the existing `occluded()`
ray-query init (`pt_common.glsl:189-195`). Because `marchFog` runs in the megakernel it already has
the TLAS in scope. If `occluded()` is directly callable, note its signature is
`occluded(vec3 hitP, vec3 n, vec3 wi, float dist)` — **four** arguments. A fog sample has no
surface, so there is no normal to pass: give the up-vector for both `n` and `wi` (`n` only offsets
the ray origin off a surface to avoid self-intersection, and at a volume sample there is nothing
to self-intersect).
Change the `sigma` line (`:789`) from `float sigma = fogDensity(p) * strength;` to:

```glsl
        // §4.3a open-sky exposure: up-ray misses all solid geometry => under open sky.
        const vec3 up = vec3(0.0, 0.0, 1.0);
        bool  openSky = !occluded(p, up, up, kFogMaxDist);   // 4 args; 0x01 mask, sky is 0x04
        float skyExposure = openSky ? 1.0 : kIndoorFogScale;
        // NOTE (2026-07-26): `skyExposure` gates the SKY-SOURCED term ONLY, never the
        // area profiles -- see spec INV-9 / §4.3b, which owns the single authoritative
        // `sigma_final`. The single-multiplier form below is correct ONLY while L1/L1b
        // have no area profiles; L4 MUST replace it with the split form, or every roofed
        // goo/hell room loses its fog by construction.
        float sigma = fogDensity(p) * strength * skyExposure;   // L1/L1b only -- see note
```

If `occluded()`'s signature differs, mirror it exactly (same cull mask + `TerminateOnFirstHit`);
do not add a new ray-query variant. Keep the up-ray inside the `rb_fog>0` path (the caller already
gates `marchFog`).

- [ ] **Step 3: Sky-backdrop aerial fog — mode 6 (`pathtrace.comp` sky branch)**

The sky backdrop is open-sky by definition, so give it full fog. A **closed form** is exact (no
second march loop). **Shipped shape as of 2026-07-27 — read `skyFogOpticalDepth()` in
`pathtrace.comp`, not this paragraph's history:** `trans = exp(-skyFogOpticalDepth(origin, dir,
strength))`, `inscatter = SKY_COLOR * kSkyShaftStrength * (1 - trans)`. The optical depth is the
exact slant path through the exponential layer, `density-where-you-are × kFogPoolHeight / rd.z`,
clamped at `kFogSkyDist`, so haze varies with the sky pixel's **elevation** — mountains rise out
of the mist. The earlier flat `kFogBaseDensity × strength × kFogSkyDist` form gave every sky pixel
the same haze (spec §4.6a, Q24a).
In the **mode-6 sky branch** (`~:1283-1292`), which currently writes `gpos.w=-1` + the sky into
`gillum` and returns without touching `fogImg`, add — under `if (pc.misc6[2] != 0u)` and the same
even/even half-res gate the surface path uses — an `imageStore(fogImg, ivec2(px)/2, vec4(inscatter, trans))`
so the composite's **existing** fog fold on the sky-passthrough branch
(`svgf_composite.comp:100-103`, unchanged) picks it up. (svgf_composite.comp has no `pt_common`
consts, so the value MUST be computed here — spec §4.6a.)

- [ ] **Step 4: Sky-backdrop aerial fog — mode 4 (`pathtrace.comp` sky branch)**

In the mode-4 sky branch, after `colour = skyPanorama(...)` (`:1328`) and under `if (pc.misc6[2] != 0u)`,
fold the same closed-form fog before the write, in the same linear space as §4.6a:

```glsl
            colour = skyPanorama(px, w, h);
            if (pc.misc6[2] != 0u) {
                float strength = fogStrengthScale(pc.misc6.z);
                float trans    = exp(-skyFogOpticalDepth(origin, dir, strength));
                // skyPanorama returns DISPLAY-encoded colour; in-scatter is LINEAR. Decode,
                // fold in linear like the world path, re-encode (spec Q24b) — folding them
                // directly rendered the same fog ~2.5x darker on the sky than on a wall.
                vec3 skyLin = vec3(srgbToLinear(colour.r), srgbToLinear(colour.g),
                                   srgbToLinear(colour.b));
                colour = toneEncode(skyLin * trans
                                    + SKY_COLOR * kSkyShaftStrength * (1.0 - trans));
            }
```

**DONE 2026-07-27:** the old screen-space `SKY_FOG_COL` band is now switched **off** whenever fog
is on (`if (pc.misc6[2] != 0u) fog = 0.0;` in `skyPanorama`). It is a screen-space wash pinned to
the frame's vertical midpoint, so it can never agree with world fog; L1b's halving only halved the
mismatch, and it was one of the two causes of the reported "hard cut off line". Fog OFF keeps it,
so DOOM-0143's seam protection is intact there. Spec Q14 is CLOSED.

- [ ] **Step 5: Build + smoke + tests** (L1 Step 7 commands).

- [ ] **Step 6: Hardware perf spot-check (RX 6600) — which exposure method ships**

> **SETTLED 2026-07-27, and NOT in the up-ray's favour.** The A/B was finally taken (spec §6's
> boxed notice): fog costs **+8.38 ms / +34.7 %** present-total, 95 % of it inside `marchFog`.
> The Δ this step exists to record is now recorded. The fallback below was **not** the answer
> either — see spec §4.3a's 2026-07-27 amendment (DOOM-0276) for the third path that shipped,
> and §6's lever list for why `RB_MESH_OUTDOOR` must **not** now be applied on top of it.

Per spec §6: with the profiler (`` \ `` **backslash** key — `` ` ``/`~` is the RT view cycle), A/B the **added** present-total (fog-off vs fog-on,
same walk) in the goo room (its ~40 FPS baseline is pre-existing) fits **≤ 4 %** — L1b's slice
of L1c's ≤ 8 % allocation, not the whole-feature gate — AND confirm a **typical non-goo
corridor** scene holds the same ≤ 4 % added share with the up-ray on. (This check originally
read "still holds 60 FPS"; the spec's 2026-07-25 amendment relaxed that floor for RT-engaged
scenes, so the share is the only currency now.) **If it holds** →
the per-sample up-ray ships — and **before closing this step, write the measured Δ into spec §6
and the fix ledger.** L1c's own allowance is `8 % − Δ(L1b)`; leaving the number unrecorded makes
L1c Step 6 unexecutable, which is exactly what has happened so far. **If it misses** → build the cheap fallback instead:
- `r_mesh.h`: `#define RB_MESH_OUTDOOR 0x100` beside the other `RB_MESH_*` bits (`:82-101`).
- `r_mesh.c`: OR the bit into the `flags` word from `seg->frontsector->ceilingpic == skyflatnum`
  (walls — `emit_wall` has `seg`, near `:275`, or at the 4 call sites `529/554/568/582`) and
  `sec->ceilingpic == skyflatnum` (flats — `emit_subsector_caps`, near `:452`).
- `pt_common.glsl:20-22`: `const int RB_MESH_OUTDOOR = 0x100;` — **the same name as the C-side
  `#define`**, matching the neighbouring `FLAG_*` mirrors' one-bit-one-name rule (spec §4.3a:
  "one name, not two").
- In `marchFog`, replace the per-sample up-ray with `float skyExposure = (h.matFlags & uint(RB_MESH_OUTDOOR)) != 0u ? 1.0 : kIndoorFogScale;`
  (whole-view granularity, no doorway cutoff — spec §4.3a fallback).

- [ ] **Step 7: Play-test the look (RX 6600, RT engaged) — user sign-off**

Launch RT-engaged, an open-air map (E1M1 start / the goo courtyard). **Accept (spec §7 L1b):**
open/sky-exposed areas stay hazy; stepping under a roof **clears the air (mist wall at the
threshold** with the up-ray path); distant **mountains fade into haze**, not crisp; sky still
recognizable; `;`-key fog-off is byte-identical. Capture screenshots; report to the user for look
sign-off. (Interim: still **no shafts, no colour** — those are L2/L4.)

- [ ] **Step 8: Commit**

```bash
git add linuxdoom-1.10/shaders/pt_common.glsl linuxdoom-1.10/shaders/pathtrace.comp
# (+ r_mesh.c r_mesh.h only if the Step-6 fallback was built)
git commit -m "DOOM-0011: L1b fog-placement standard (open-sky gate) + sky-backdrop aerial fog"
```

---

## Task L1e — The floor fog: a second, short-range density layer (outdoor half)

**Goal:** Mist that pools around the player's feet without turning the far end of the courtyard
white (spec §4.3c, DOOM-0272). One extra density term whose strength falls off with **distance
from the camera** — deliberately not a physical medium, which is exactly why it can be thick at
your feet and absent at 800 units. **Outdoor half only:** the indoor half needs L1d's seep to tell
"room with a window" from "room three doors deep", so it arrives with that task, not this one.
Letters are identifiers, not an order — this ships **before** L1c and L1d.

**Files:**
- Modify: `shaders/pt_common.glsl` — three `const`s + the `floorFogDensity()` helper.
- Modify: `shaders/pathtrace.comp` — one addend in `marchFog`'s `sigma`; one addend in
  `skyFogOpticalDepth`.

**Interfaces:**
- Consumes: `marchFog`'s existing loop variable `t` (the warped sample distance — Q26 shipped,
  `t = tMax·s²`), its per-sample `baseZ`/`skyExposure`, and `skyFogOpticalDepth`'s `h₀`.
- Produces: nothing new — **no descriptor, no push-constant lane, no ray.** INV-5 is untouched, so
  `-rtverify`'s 184-byte prefix cannot move.

**Existing code to read first (reuse, do not reinvent):**
- `fogDensity()` in `pt_common.glsl` — the floor helper is its sibling and must obey the same
  contract: *density at a point is a function of that point alone* (plus, here, `t`, which is a
  property of the ray, not of the world — that asymmetry is the design, §4.3c, and it is the one
  place in this spec where the invariant is knowingly relaxed).
- `marchFog`'s `sigma` line — today `fogDensity(p, baseZ, poolH) * strength * skyExposure`.
- `skyFogOpticalDepth`'s two branches and its `(exp(x) − 1)/x` expansion — the floor addend has the
  same shape and the same near-zero trap, at a *different* threshold.

- [ ] **Step 1: The three `const`s + the helper (`pt_common.glsl`)**

Beside the existing fog block. All three are first guesses; §4.3c carries the arithmetic and Q25
owns them on hardware.

```glsl
const float kFloorFogDensity = 0.010;   // floor-layer extinction AT THE FLOOR (3x the aerial
                                        // layer's kFogBaseDensity there)
const float kFloorFogPool    = 24.0;    // e-fold HEIGHT: knee-deep, so you wade through it
const float kFloorFogRange   = 256.0;   // e-fold DISTANCE FROM THE CAMERA -- the whole trick

// The floor layer. Unlike fogDensity() this takes `t`, the distance along the view ray: the
// term fades with range so mist can be thick underfoot without integrating into a white wall
// at distance. Not physical, and that is the point (spec 4.3c).
float floorFogDensity(vec3 p, float baseZ, float t) {
    return kFloorFogDensity * exp(-max(0.0, p.z - baseZ) / kFloorFogPool)
                            * exp(-t / kFloorFogRange);
}
```

- [ ] **Step 2: The third addend in `marchFog` (`pathtrace.comp`)**

The sum is gated as a whole — INV-9's amended split, `(skySigma + floorSigma) · skyExposure`.
Outdoors `skyExposure` is 1; indoors it is `kIndoorFogScale`, which is what keeps the indoor half
waiting for L1d rather than shipping half-done here.

```glsl
float sigma = (fogDensity(p, baseZ, poolH) + floorFogDensity(p, baseZ, t))
              * strength * skyExposure;
```

- [ ] **Step 3: The second addend in `skyFogOpticalDepth` (`pathtrace.comp`)**

Not optional and not a refinement: leave it out and the skyline gains a ~37 % step against the
walls beneath it (spec §4.3c, INV-10). Both branches, meeting exactly at `rd.z = 0`.

```glsl
    float eH     = exp(-h0 / kFloorFogPool);          // density where the eye is, / D
    float sigmaF = kFloorFogDensity * eH;
    float tauF;
    if (rd.z > 0.0) {
        // Ascending: the exact integral to infinity of the two exponentials' product.
        tauF = sigmaF / (rd.z / kFloorFogPool + 1.0 / kFloorFogRange);
    } else {
        // Descending: falls to the layer base over t1, then a constant floor density below it.
        float dzF = max(-rd.z, 1e-5);
        float t1F = h0 / dzF;
        float aF  = dzF / kFloorFogPool - 1.0 / kFloorFogRange;
        float eT  = exp(-t1F / kFloorFogRange);
        // aF passes through zero at |rd.z| = kFloorFogPool/kFloorFogRange (0.094) -- well
        // inside the visible range, not a corner case -- and the quotient loses all its
        // precision to cancellation there, which is exactly where the two branches must agree.
        float head = (abs(aF) > 1e-6) ? kFloorFogDensity * (eT - eH) / aF
                                      : sigmaF * t1F * (1.0 + 0.5 * aF * t1F);
        tauF = head + kFloorFogDensity * kFloorFogRange * eT;   // + the constant-density tail
    }
```

Then `return strength * (<the existing aerial expression> + tauF);` — one `strength`, applied
once to the sum, in **both** branches of the existing function.

- [ ] **Step 4: Build, verify, play-test, commit**

`make` (the shader compile **is** the identifier check — every symbol above must resolve against
the real tree), then `make test`, then `-rtverify` (must stay green; nothing here touches the push
block). Look acceptance, in the E1M1 courtyard:

- mist pools at your feet and thins as you look away — the far wall is **no whiter than before**;
- **no line along the skyline** where sky meets a distant wall (Step 3's whole purpose);
- indoors is unchanged from L1b — a roofed room shows the same faint haze, not a bank.

```bash
git add linuxdoom-1.10/shaders/pt_common.glsl linuxdoom-1.10/shaders/pathtrace.comp
git commit -m "DOOM-0011/0272: add the outdoor floor fog (L1e)"
```

---

## Task L1c — The Silent Hill 2 look: near-white fog + two-octave drifting wisps

> ✅ **SHIPPED 2026-07-30 (`b3ca70d`); Step 7 play-test SIGNED OFF 2026-07-31** — taken in the
> same session as L2b's, on the accept criteria below: "damn, I do love the fog." The blocked
> banner this replaces was stale: §6 recorded Δ = **+4 %** on 2026-07-27, after DOOM-0276. The
> L1c A/B is now also taken — fog off 42 fps / 19.07 ms GPU, fog on 39–40 fps / 20.72 ms on the
> RX 6600 at E1M1 in Ultra RT with HD art, i.e. **+8.6 % GPU / ≈ +6 % frame time** for the whole
> feature, inside the 8 % ceiling. Half-res ships; full-res was not needed.
>
> **Three of the starting values below did not survive a captured frame**, and the reasons are
> worth more than the numbers. (a) The ×2 on `kFogBaseDensity` was **reverted**: a saturated
> medium cannot show billows at all, because in-scatter stops depending on density once
> transmittance collapses — thickness and structure pull against each other, and the user's call
> was billows over bulk. (b) `kWispFreq1` 1/512 → **1/192**: at 512 a single noise cell spanned
> the whole view and the march integrated it to a flat wash. (c) The two octaves alone reach the
> pixel as a **6 % swing** (measured: MAE 4.0 against the same build with `kWispAmp = 0`), because
> a ray averages ~10 samples back toward the mean — fixed with an odd, mean-preserving S-curve on
> the noise plus a 2.5× vertical squash, giving MAE 13.0. **That A/B-as-MAE is the reusable part:**
> it answers "is the effect visible?" with a number, which neither a still frame nor an argument
> could do.
>
> One defect this task exposed, fixed here: the shot modes inherited DOOM-0183's **wall-clock**
> ripple time, which the wisps ride — so every `-shotcompare` capture was a different image and the
> golden gate was quietly meaningless. Pinned under `rb_shotverify`.
>
> **Still owed:** `kFogSteps` 24 → 40 was kept on the banding hypothesis and has NOT been
> falsified; the plan's own instruction is to revert it and bank the budget if 24 reads clean with
> wisps on, and that needs a moving picture. L1c and L1d have still had no cold read.

**Goal:** Turn L1b's flat blue-grey haze into the user's 2026-07-25 reference (spec §4.3b): fog
that reads **near-white and colourless**, roughly twice as thick, and full of **billows of
visibly varying thickness drifting slowly past** — with real depth, so a wisp passes in front of
*and* behind a pillar as the camera turns. RT-only and `rb_fog`-gated, like every fog task —
see Global Constraints (INV-7/8).

**Files:**
- Modify: `shaders/pt_common.glsl` — the 2026-07-25 `const`s; `kFogSteps` 24 → ~40;
  `kFogBaseDensity` 0.0033 → ~0.0066 (a ×2 on the shipped value — see the caution in Interfaces).
- Modify: `shaders/pathtrace.comp` — the noise sampler declaration, `wisp()`, the `sigma`
  multiply, and the `SKY_COLOR` → `kFogColor` swaps (foreground **and** both sky closed forms).
- Modify: `r_vulkan.cpp` — generate + upload the 3-D noise volume at startup; **the set-0
  descriptor plumbing** (new binding, pool sizes, `PARTIALLY_BOUND`).

**Interfaces:**
- Consumes: L1b's `skyExposure` line, `misc6.x` (DOOM-0183 ripple time, `r_vulkan.cpp` `RecordRtTrace`)
  as the drift clock, and `g.rtDsLayout` (set 0, `r_vulkan.cpp` `CreateRtComputePipeline`).
- Produces: **the set-0 plumbing L1d also needs.** Whichever of L1c/L1d lands first pays for the
  pool sizes + `PARTIALLY_BOUND` once; the second only adds its own bindings. Do not build it twice.

**Existing code to read first (reuse, do not reinvent):**
- The fog `const` block in `pt_common.glsl` (`:37-47`) — add the new ones in the same style.
- `marchFog` in `pathtrace.comp`, especially the `sigma` line L1b left as
  `fogDensity(p) * strength * skyExposure`.
- The two sky closed forms that in-scatter `SKY_COLOR` (`pathtrace.comp:1320` and `:1335`) and the
  `SKY_FOG_COL` screen-space band (`:763-764`, mixed at `:771`) that L1b halved.
- `g.rtDsLayout`'s three fixed bindings, its pool, the set
  alloc and the four-set layout array (all in `r_vulkan.cpp` `CreateRtComputePipeline`). Also the mode-5 `-rtverify` bind
  site (`RB_RtVerify`) — it binds **this same set**.
- An existing startup image upload (`UploadAtlas`, called from `RB_Vulkan_BuildLevel`) for the
  create/upload/transition idiom — but note the noise volume is **level-independent**, so it is
  built **once after device creation**, not per level.
- `kGrimeWorldScale` (`pathtrace.comp:111`) — the house precedent for a world-scaled noise lookup.

- [ ] **Step 1: Add the 2026-07-25 `const`s to `pt_common.glsl`**

Beside the existing fog block. Every value is a **starting point**, tuned on hardware (Q21).

```glsl
const vec3  kFogColor    = vec3(0.55, 0.56, 0.56); // near-white, LINEAR radiance (spec Q9)
const float kWispAmp     = 0.6;    // density swings 0.4x..1.6x -- billows, not grain
const float kWispWeight2 = 0.7;    // octave-2 weight: CHOSEN, not SH2-derived (spec §4.3b)
const float kWispFreq1   = 1.0/512.0;          // one texel spans 512 world units
const float kWispFreq2   = 2.5 * kWispFreq1;   // finer octave
const vec3  kWispVel1    = vec3( 8.0, 3.0, 1.0);  // world units/sec, INSIDE the freq scale
const vec3  kWispVel2    = vec3(-3.0, 4.0, 0.3);  // deliberately SLOWER than kWispVel1
const vec3  kWispOffset2 = vec3(17.3, 5.1, 23.7); // decorrelates the octaves at t=0 and p=0
```

And **change** two shipped values in the same block:
- `kFogSteps` **24 → 40**. Structured density is a high-frequency signal along the ray and bands
  at 24 (§4.3b). This is a **hypothesis to confirm by looking** — if 24 reads clean with wisps
  on, revert it and bank the budget.
- **Darkening is already applied — check before repeating it.** The user's play-test of the
  shipped fog (spec §4.3b, 2026-07-26) was "I really like the fog, it can be slightly darker
  though. It is quite bright when outside", and `kSkyShaftStrength` went `1.0` → **`0.85`** on
  2026-07-27 in answer. The two changes below both push brightness back *up*, so if it reads
  bright again, take it out of `kSkyShaftStrength` again or out of `kFogColor`; **not** out of
  `kFogBaseDensity`, which the wisps and the ≈2× raise depend on.
- `kFogBaseDensity` **0.0033 → 0.0066** (the shipped value moved; ×2 is the intent, not the
  literal 0.0016 an earlier draft named). Two cautions:
  **(a)** it is the density at the fog layer's **base altitude**, paired with `kFogPoolHeight`
  = 112 outdoors and `kFogIndoorPool` = 18 in roofed air. Doubling it thickens everything at once
  — the ground bank, distant walls and the sky. To move one without the others, change the e-fold
  height instead: a taller layer thickens sight lines and the horizon, a shorter one concentrates
  the bank at your feet and clears the sky faster with elevation.
  **(b)** Re-tune **with wisps on**, never from the un-wisped value: transmittance is non-linear
  in `σ`, so by Jensen wisped fog reads *thinner* on average at the same base density (§4.3b).

- [ ] **Step 2: Generate + upload the 3-D noise volume, and do the set-0 plumbing**

In `r_vulkan.cpp`, once after the device exists (not per level — the volume is level-independent):

- Fill a `64°` `R8_UNORM` staging buffer with uniform `[0,1]` value noise from a **fixed
  compile-time seed**. **Determinism is load-bearing, not incidental:** `-shotcompare`'s golden
  gate (§6) is only a valid pass/fail if the volume is byte-identical run to run, so a
  time-seeded or address-seeded generator silently turns that gate into noise. Use an explicit
  constant seed and a self-contained PRNG; do **not** call `rand()`.
- Create the image `VK_IMAGE_TYPE_3D`, sampler **trilinear** with `REPEAT` on all three axes,
  upload, transition to `SHADER_READ_ONLY_OPTIMAL`. ~256 KB. **No file enters the tree** — it is
  synthesised, so `docs/standards/assets.md` does not apply.
- **Add it to `g.rtDsLayout` (set 0) as binding 3.** `CreateRtComputePipeline` declares
  `VkDescriptorSetLayoutBinding binds[3]` covering bindings 0–2 (TLAS, output storage image,
  mode-5 verify accumulator), so **3 is the next free slot** — widen the array to `binds[4]` and
  bump `dlci.bindingCount` to match. Type `COMBINED_IMAGE_SAMPLER`. Sets 1 and 3 are
  **not** available: both end in a `VARIABLE_DESCRIPTOR_COUNT` bindless array, which Vulkan
  requires to be the highest binding in its set (§5).
- **Two consequences that must ship in this same step, or it fails at runtime:**
  1. `g.rtDsPool` (`:2346`) is sized only for `ACCELERATION_STRUCTURE` + `STORAGE_IMAGE`. Add a
     `COMBINED_IMAGE_SAMPLER` pool size (and, for L1d, `UNIFORM_BUFFER`) or the set allocation
     fails outright.
  2. Set 0 is **the same set the mode-5 `-rtverify` path binds** (`:6925`). The new binding needs
     `VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT` (or a dummy descriptor bound on that path) —
     **mirror the working `VkDescriptorSetLayoutBindingFlagsCreateInfo bfci` block in the set-1
     bindless material layout** (`r_vulkan.cpp:~3868`), which already does exactly this — or
     "`-rtverify` is unaffected" (INV-6/INV-7) stops being true the moment the binding is declared.
     **Run `-rtverify` in this step, not at L6** — it is the only cheap proof the plumbing is sound.

- [ ] **Step 3: `wisp()` in `pathtrace.comp` — NOT in `pt_common.glsl`**

`bake.comp` `#include`s `pt_common.glsl` verbatim, so a sampler declared there would force the
bake to declare and bind the noise volume — breaking INV-6. Declare the sampler and the helper in
`pathtrace.comp` only. The `const`s from Step 1 may stay in `pt_common.glsl` (unused consts cost
the bake nothing); the **tap** may not.

```glsl
layout(set = 0, binding = 3) uniform sampler3D uNoiseVol;   // Step 2's volume -- pathtrace.comp ONLY

// DOOM-0011 §4.3b: two octaves of drifting 3-D value noise, mean 1.
// noise(u) fetches at texture coord u/N (N = 64 texels), REPEAT-wrapped, so `u` is in
// LATTICE units: one texel spans 1/kWispFreq1 world units. The velocity sits INSIDE the
// frequency scale -- writing noise(p*f + v*t) instead would drift 512x too fast.
float wisp(vec3 p, float t)
{
    float A = 2.0 * texture(uNoiseVol, kWispFreq1 * (p + kWispVel1 * t) / 64.0).r - 1.0;
    float B = 2.0 * texture(uNoiseVol, (kWispFreq2 * (p + kWispVel2 * t) + kWispOffset2) / 64.0).r - 1.0;
    return 1.0 + kWispAmp * (A + kWispWeight2 * B) / (1.0 + kWispWeight2);
}
```

**Mind the `/ 64.0`.** It is the `u → u/N` step of the sampling convention, and **both** taps
above get it. On octave 2 the **whole** argument goes inside the division — the frequency term
*and* `kWispOffset2` — because §4.3b defines the offset as part of `u`. Divide only the frequency
term and the octave-2 lattice shifts by 64× its intended offset. Get it wrong and you see 512-unit
tiling with 8-unit features: exactly the two failure modes §4.3b exists to avoid.

The one alternative is to fold `1/N` into the frequency consts and drop the divide from both taps.
What must never happen is one tap scaled and the other not.

Then multiply it into the density, reusing `misc6.x` as the clock — **no new push lane** (INV-5):

```glsl
        float t_s   = uintBitsToFloat(pc.misc6[0]);   // DOOM-0183 ripple time, seconds
        float sigma = fogDensity(p) * strength * skyExposure * wisp(p, t_s);
```

- [ ] **Step 4: Move the in-scatter tone to `kFogColor` — all three sites**

Miss any one and you get the sky/wall seam this task's own acceptance criterion exists to catch.

1. The **foreground** in-scatter (L1's `skyAmbient = SKY_COLOR * kSkyShaftStrength`).
2. The **mode-6** sky closed form (`pathtrace.comp:1320`).
3. The **mode-4** sky closed form (`:1335`).

**If the mountains read washed-out at High strength**, add a separate sky-only density constant
**lower `kFogSkyDist`** (shipped 2026-07-27 at 4096) rather than adding a second sky constant —
**this no longer works as a cancellation.** Since 2026-07-27 the sky's path is geometric
(`kFogPoolHeight / rd.z`, spec §4.6a) and `kFogSkyDist` is only the layer's horizontal extent, softly
saturated — it bites within
a couple of degrees of the horizon and nowhere else. So doubling the density **will** move the
mountains and there is no one-constant fix. The honest levers are `kFogPoolHeight` (a shallower
layer clears the sky faster with elevation) or a sky-only density. Do **not** lower
`kFogBaseDensity` again to rescue the sky: that undoes the foreground tuning this task just did,
which is why the fork exists. Logged as **Q24/Q24a**. **Judge it from the screenshot.**

The sky closed forms stay **wisp-free** (INV-10): they remain `skyFogOpticalDepth()` and nothing
else. A closed form requires uniform density along the ray, and billow structure on the mountains
would be sub-pixel anyway.

Also **re-judge the `SKY_FOG_COL` screen-space band** (`:763-764`, mixed at `:771`) against the
new near-white base — it overlaps the real distance fog and L1b only halved it (Q14). If the
horizon now reads double-hazed, cut it further or drop it.

- [ ] **Step 5: Build + smoke + tests** (same three commands as L1 Step 7), then **`-rtverify`**.

- [ ] **Step 6: Measure — the half-res vs full-res decision (spec §7 spot-check)**

This is a **go/no-go on which variant ships**, not the formal gate (that is L6's). Per §6's method:

- Measure **half-res first**. Budget: **cumulative** fog-off → fog-on Δ ≤ **8 %** present-total —
  L1c's own increment is `8 % − Δ(L1b)`, so **read L1b's recorded Δ before starting**. If L1b
  already exceeds 8 %, the split gets re-cut; L1c does not simply fail.
- Promote mode-6 fog to **full-res only if** wisps read soft at half-res AND the promotion still
  fits the 8 %. Note the levers multiply: ×1.67 on steps and ×4 on pixels both multiply the
  per-sample up-ray, which §4.3a calls the march's dominant cost.
- **Record the measured Δ.** L2–L5 share what is left of the 15 % after L1c and L1d's ≤ 1 %.
- If full-res ships, note it — **L5 may then largely dissolve** (no upsample left to harden, §6).

- [ ] **Step 7: Play-test the look (RX 6600, RT engaged) — user sign-off**

**Accept (spec §7 L1c):** fog reads **near-white and colourless**, not blue; **billows of visibly
differing thickness drift slowly past**, sitting correctly **in depth** — passing in front of *and*
behind pillars and monsters as the camera turns; no banding at wisp boundaries; no crawl or strobe
in a slow pan; **distant sky still readable at High strength**; **no visible discontinuity at the
sky/wall seam** (INV-10); and **the mountains haze the same near-white as the foreground**, proving
the Step-4 swap landed on all three sites.

**Plus one by-construction check that does not need eyes (INV-11):** with `kFogColor`,
`kFogBaseDensity` and `kFogSteps` **temporarily held at their L1b values**, `kWispAmp = 0` must
render **byte-identical to L1b**. It follows from the multiplicative form (`1 + 0·x ≡ 1`); if it
does not hold, `wisp()` is being added somewhere rather than multiplied.

- [ ] **Step 8: Commit**

```bash
git add linuxdoom-1.10/shaders/pt_common.glsl linuxdoom-1.10/shaders/pathtrace.comp \
        linuxdoom-1.10/r_vulkan.cpp
git commit -m "DOOM-0011: L1c Silent Hill 2 fog look -- near-white base + two-octave drifting wisps"
```

---

## Task L1d — Outdoor-proximity seep: the load-time distance field

**Goal:** Stop indoor fog being a flat floor everywhere. Fog should **drift in through a doorway
and thin as you walk deeper** (spec §4.3a amendment), graded by a load-time flood-filled distance
to outdoor air — while a **sealed** room that merely shares a wall with outdoors stays exactly as
it was (INV-12). RT-only and `rb_fog`-gated, like every fog task — see Global Constraints.

**Files:**
- Modify: `linuxdoom-1.10/r_mesh.c` / `r_mesh.h` — the flood fill + the field buffer it produces.
  **This is the right home:** the fill needs DOOM map globals (`segs`, `sectors`, `skyflatnum`,
  `P_LineOpening`, `R_PointInSubsector`) and `r_mesh.c` already walks the BSP and already calls
  `R_PointInSubsector` (`RB_SectorAtPoint`, `:692`); `skyflatnum` is already in scope (`:36`).
  It does **not** currently include `p_local.h` — add it for `P_LineOpening`.
- Modify: `r_vulkan.cpp` — upload the field as an `RG16F` 2-D image (`R16F` until DOOM-0276
  added the mask channel) + a small transform UBO, both
  on set 0; rebuild per level in `RB_Vulkan_BuildLevel` beside `g.levelMesh = RB_BuildLevelMesh()`
  (`:7169`).
- Modify: `shaders/pt_common.glsl` — `kSeepMax`, `kSeepFalloff`, `dMax`.
- Modify: `shaders/pathtrace.comp` — the graded indoor branch of `skyExposure`.

**Interfaces:**
- Consumes: L1b's `skyExposure` line; **L1c's set-0 plumbing** (pool sizes + `PARTIALLY_BOUND`).
  If L1d lands first, build that plumbing here instead — see L1c Step 2, and add the
  `UNIFORM_BUFFER` pool size either way.
- Produces: nothing later tasks consume.

**Existing code to read first:** `RB_SectorAtPoint` (`r_mesh.c:692`); `P_LineOpening`
(`p_maputl.c:300-331`); `RB_Vulkan_BuildLevel` (`r_vulkan.cpp`).

- [ ] **Step 1: Build the portal graph and run Dijkstra (`r_mesh.c`)**

Read spec §4.3a's numbered steps first — the node choice is the part that is easy to get wrong.

- **Nodes are PORTALS, not sectors and not subsectors.** One node per surviving `seg_t`, sited at
  its midpoint. A sector-indexed search settles **one** distance per sector, which is exactly the
  flat-per-room result Step 2 forbids. A subsector graph fails differently: vanilla DOOM has **no
  minisegs** (`P_LoadSegs` gives every seg a linedef, `p_setup.c:196-198`), so two BSP leaves of
  the same room share no seg and every multi-leaf hall would come out disconnected.
- A seg **survives** iff it has a `backsector`, its `linedef` is two-sided, **and**
  `P_LineOpening(seg->linedef)` leaves `openrange > 0`. `P_LineOpening` returns **`void`** and
  writes the file-scope globals `opentop`/`openbottom`/`openrange`/`lowfloor` — call it and read
  the global; do not re-derive it. Those globals are **not re-entrant**, so keep the fill
  **single-threaded**. A closed DOOM door is still a two-sided linedef, which is why the opening
  test (not a one-sidedness test) is what stops fog leaking through every shut door.
- **Also require `linedef->frontsector != linedef->backsector`.** A self-referencing sector (the
  vanilla deep-water / fake-wall trick) is two-sided with a full-height opening but is *drawn*
  solid — without this test the flood walks straight through it. This is INV-12's leak in another
  costume, and INV-12 is false without it.
- **Edges join two portals that share a sector**, weighted by the distance between their midpoints.
  **Seed** every portal at `d = 0` if *either* of its sectors has `ceilingpic == skyflatnum`, then
  run Dijkstra from the whole seed set at once. Weights are non-negative and the graph is finite,
  so it terminates.

- [ ] **Step 2: Resolve `d` per GRID CELL and rasterise the field (`r_mesh.c`)**

64-unit cells over the map's XY extent, **padded by one cell of void beyond the bounding box**.

```
d(cell) = min over the portals of the cell's OWN sector of ( d(portal) + |cell centre - portal| )
```

clamped to `dMax`; an outdoor cell is `0`. `R_PointInSubsector` maps a cell centre to its leaf and
thence to `->sector`. **Resolving per node instead would defeat the feature** — `d` would be
constant across a room, so the seep would step at the room boundary and hold flat inside, which is
precisely what the user asked to soften.

**The three degenerate cases, pinned so you do not have to guess:**
- **No open sky anywhere on the level** (most hell maps): the seed set is empty → **every cell gets
  `dMax`** and the seep collapses to exactly `kIndoorFogScale`, i.e. the shipped L1b look. Correct
  behaviour, not a failure.
- **Unreachable cells** (a sealed room; any cell in void space): the **finite** sentinel
  `dMax = 8 · kSeepFalloff`. It must be finite — a half-float `+inf` under a zero bilinear weight
  yields `NaN`, which propagates into `σ` and blows the whole march.
- **XY extent exceeds the budget** (sized for ≤ `256×256` cells): **double the cell size and
  rebuild**, repeating until it fits. Coarser cells only blur the seep's edge; they cannot break
  INV-12, because connectivity was decided on the seg graph before rasterisation.

- [ ] **Step 3: Upload the field + its transform UBO (`r_vulkan.cpp`)**

- **`RG16F`, two channels since DOOM-0276** (`.r` = `d`, `.g` = the open-sky mask; it was
  single-channel `R16F` as originally written) — **not `R8`**: normalising `d` against `kSeepFalloff` would cap
  representable distance at 192 units, flooring `exp(-d/kSeepFalloff)` at `e⁻¹ = 0.368` and so
  `skyExposure` at ≈`0.22`, four times the intended indoor floor, everywhere.
- **Sampler state is part of the contract: `CLAMP_TO_EDGE` on both axes.** Under `REPEAT` an
  outdoor `d = 0` at one edge would wrap onto indoor air at the opposite edge. The Step-2 padding
  ring is what makes `CLAMP_TO_EDGE` extend `dMax` outward rather than an outdoor `0`.
  **Corrected 2026-07-27 (DOOM-0276):** this bullet used to justify itself with "a march sample
  can legitimately land outside the map's XY box (the `tHit` clamp lets `p` run toward the sky
  backdrop)", and **that is not true**. `marchFog` is called only on the surface-hit branch
  (`pathtrace.comp:1255`, `:1384`); a sky pixel takes §4.6a's closed form and never marches. Every
  sample therefore lies on the segment between the camera and a real geometry hit, both of which
  are inside the box. Keep `CLAMP_TO_EDGE` — it is still the right sampler and costs nothing — but
  do not reason from the false premise: it is what made a reviewer conclude the padding ring was
  load-bearing at runtime, when the real edge defect was the grid's truncating extent (fixed with
  `ceilf` in the same change).
- **A small UBO carries the world→texel transform** (map XY origin, inverse cell size, texel
  dimensions). This is **per-level runtime data**, so it can be neither a compile-time `const` nor
  a push lane (INV-5 is full). Without it the shader cannot turn `p.xy` into a texture coordinate.
  INV-5 is about the `RtPushConstants` block and is unaffected by a UBO in a descriptor set.
- Rebuild both per level in `RB_Vulkan_BuildLevel`, beside `g.levelMesh = RB_BuildLevelMesh()`.

**Fix the shader-side declarations here, so both sides agree.** Set 0, bindings **4** (field) and
**5** (UBO), continuing from L1c's binding 3 — widen `binds[]` and `dlci.bindingCount` again, and
add a `UNIFORM_BUFFER` pool size beside L1c's `COMBINED_IMAGE_SAMPLER` one:

```glsl
layout(set = 0, binding = 4) uniform sampler2D uSeepField;   // RG16F, CLAMP_TO_EDGE both axes
                                                            // .r = seep distance (L1d)
                                                            // .g = open-sky mask  (DOOM-0276)
layout(set = 0, binding = 5) uniform SeepXform {
    vec2 origin;    // world XY of texel (0,0)'s CENTRE -- inside the padding ring, see below
    vec2 invCell;   // 1.0 / cell size per axis (world units -> cells)
    vec2 dims;      // texel dimensions as float, for the UV divide
} seep;

vec2 worldToSeepUV(vec2 worldXY)
{
    return ((worldXY - seep.origin) * seep.invCell + 0.5) / seep.dims;
}
```

C++ side: the same three `vec2`s in the same order (`float origin[2]; float invCell[2];
float dims[2];` — `std140`-safe, 24 B, no padding surprises at this size).

**`origin` is the PADDED grid's texel-0 centre, not the map's minimum corner.** Step 2 padded the
grid by one cell of void beyond the XY bounding box, so texel (0,0) sits one full cell *outside*
the map. Feed it the un-padded corner and every lookup is off by one cell, which quietly breaks the
padding ring INV-12 depends on — the failure looks like fog leaking at map edges, not like a bad
transform.

- [ ] **Step 4: Grade the indoor branch (`pt_common.glsl` + `pathtrace.comp`)**

```glsl
const float kSeepMax     = 0.5;    // density multiplier right at an open doorway
const float kSeepFalloff = 192.0;  // world units; e-folding distance inward
const float dMax         = 8.0 * kSeepFalloff;  // finite unreachable/void sentinel
```

Then replace L1b's flat indoor floor — **one bilinear tap, no rays** (INV-12):

```glsl
        // §4.3a amendment: the open-sky branch is still exactly 1.0; only indoor changes.
        // DOOM-0276 folded the open-sky TEST into this same tap -- `.g` is the mask.
        vec2  seep    = texture(uSeepField, worldToSeepUV(p.xy)).rg;
        bool  openSky = seep.g > 0.5;
        float skyExposure = openSky ? 1.0
                                    : mix(kIndoorFogScale, kSeepMax, exp(-seep.r / kSeepFalloff));
```

**`kIndoorFogScale` must stay > 0** (Q12's `= 0` is struck): L3's torch shafts need a medium in
roofed air to light. And this gates the **sky-sourced** term only — never `areaMult` (INV-9); L4's
`σ` split is what keeps that true.

- [ ] **Step 5: Build + smoke + tests** (L1 Step 7 commands), then **`-rtverify`**.

- [ ] **Step 6: Measure — both budgets (spec §7 L1d)**

Two separate numbers; neither substitutes for the other.
- **Level load ≤ 20 ms on E1M1.** Time the flood fill directly — it runs once, beside the mesh
  build. If it misses, coarsen the cell size before optimising the search.
- **Runtime ≤ 1 % present-total** on the §6 walk. INV-12's "single bilinear tap" is **per march
  sample**, inside the loop §6 calls the dominant cost — it is *not* free merely because the fill
  is load-time. This 1 % comes out of the ≥ 7 % left after L1c, leaving ≥ 6 % for L2–L5.

- [ ] **Step 7: Play-test the look (RX 6600, RT engaged) — user sign-off**

**Accept (spec §7 L1d):** standing in a doorway onto a courtyard, **a little fog drifts in and
thins as you walk deeper**; a **sealed** room that merely shares a wall with outdoors is
**visually indistinguishable from the same room before L1d** — it shows the plain
`kIndoorFogScale` floor and no seep, which is what proves the fill is through-open-space and not
straight-line (INV-12); and the **outdoor look is unchanged from L1c**, since the seep touches
only the indoor branch.

**Pick the sealed-room test scene deliberately** — it is the only acceptance item that can falsify
INV-12, so it needs a room you have confirmed *is* sealed and *does* share a wall with outdoor air,
not whichever closet is nearest.

- [ ] **Step 8: Commit**

```bash
git add linuxdoom-1.10/r_mesh.c linuxdoom-1.10/r_mesh.h linuxdoom-1.10/r_vulkan.cpp \
        linuxdoom-1.10/shaders/pt_common.glsl linuxdoom-1.10/shaders/pathtrace.comp
git commit -m "DOOM-0011: L1d outdoor-proximity fog seep via a load-time distance field"
```

---

## Task L2 — Sky shafts: directional sun + per-sample sky-visibility ray + HG phase

> ⚠ **SHIPPED (`544ae84`) — this task's unchecked boxes are historical, like L1's and
> L1b's. Do not re-implement it, and do NOT build from the code sketch below**, which is
> the pre-implementation draft and has since diverged in two ways that matter: the shipped
> `sunRayMissesGeometry` takes **one** argument (`vec3 p`), and the shipped sky term
> splits ambient against directional via `kSkyAmbientFrac` rather than replacing the flat
> ambient outright. `pt_common.glsl`'s own comments carry why. **Task L2b then deletes the
> ray this task added** — read L2b, not this, for what the code should look like now.

**Goal:** Turn the flat glow into **slanted beams**. Add the sun direction, cast one shadow ray
toward it per sample, and weight the in-scatter by the HG phase so shafts read as beams.

**Files:**
- Modify: `shaders/pathtrace.comp` (`marchFog()` inner loop: sun-visibility ray + phase)
- Modify: `shaders/pt_common.glsl` (only if a phase/helper tweak is needed — consts already exist)

**Interfaces:**
- Consumes: `kSunDir`, `fogPhaseHG`, `kFogAnisotropy` (L1); the existing sky-visibility test
  (`pathtrace.comp:870-871`, the `isSky` test — but see the note in the code sketch: L2's own
  sky detection is the ray MISS, not a custom-index hit) + whatever shadow/any-hit ray-query helper the
  primary trace uses.
- Produces: directional `Ls` in `marchFog()` (torch sources add to it at L3).

**Existing code to read first:**
- `pathtrace.comp:870-871` — the primary-ray `isSky` test (custom-index 2). Read it for context,
  but do **not** reuse it as L2's predicate
  to decide "did the sun ray reach sky?".
- The primary trace's ray-query setup in `pathtrace.comp` — reuse its `rayQueryEXT` /
  `traceRayEXT` pattern for the one sun ray; **confirm the helper signature there**, do not invent.
- `pathtrace.comp:731-733` — the `misc4.w == 0xFFFFFFFF` no-sky sentinel (skip the sun ray, no sky).

- [ ] **Step 1: Replace L1's flat `skyAmbient` with a per-sample directional sky term**

In `marchFog()`'s loop, cast one ray from `p` toward `kSunDir`; if it reaches a sky instance, add
the sky radiance weighted by the phase; else the sample is dark (the bright/dark boundary *is* the
shaft). Guard the whole sky term on "level has sky" so enclosed levels skip it (§4.4(a)):

```glsl
        bool skyExists = (pc.misc4[3] != 0xFFFFFFFFu);    // the no-sky sentinel; declare it, it is new
        vec3 Ls = vec3(0.0);
        if (skyExists) {
            // Sky is detected by the ray MISSING all solid geometry, NOT by a
            // custom-index-2 hit: the shadow cull mask 0x01 cannot hit the sky-backdrop
            // instance (mask 0x04, r_vulkan.cpp BuildAccelerationStructures), so a committed sky hit is
            // impossible on this ray. Spec §4.4(a) / cold-eyes loop 2.
            if (sunRayMissesGeometry(p, kSunDir)) {      // one ray; mirrors the L1b up-ray
                float ph = fogPhaseHG(dot(rd, kSunDir), kFogAnisotropy);
                Ls += kFogColor * kSkyShaftStrength * ph;   // spec §4.3b: kFogColor, NOT SKY_COLOR
                // and this REPLACES L1's flat `skyAmbient` term -- it does not add to it,
                // or open air in-scatters sky light twice (spec §4.4(a)).
            }
        }
        // L3 adds torch contributions to Ls here.
```
**Delete L1's now-dead pre-loop line.** L1 computes `vec3 skyAmbient = SKY_COLOR *
kSkyShaftStrength;` once *above* the loop and seeds `Ls` from it. The block above replaces that
seed, so `skyAmbient` has no reader left — remove the declaration in this same edit rather than
leaving a dead local.

> **Dependency — `kFogColor` is declared by Task L1c Step 1**, which the spec's build order (§7)
> puts before L2. Run L1c first and the constant exists. If L2 is attempted out of order, fall
> back to `SKY_COLOR` here and swap it when L1c lands — do not leave the symbol undefined.

Define `sunRayMissesGeometry()` — the same name the snippet above calls — next to `marchFog()`
using the confirmed ray-query helper; it traces from `p + kSunDir*eps` along `kSunDir` and returns
true iff the ray **misses all solid geometry**. It never tests for a sky *hit*: cull mask `0x01`
cannot reach the mask-`0x04` sky instance, so "reaches sky" *is* "missed everything"
(spec §4.4(a)).

- **Also fix the stale comment L1 shipped.** `pathtrace.comp:808` reads
  `// L2 adds directional sky + torches`, but L2 **replaces** the flat `skyAmbient` — only L3
  adds. Leaving it invites exactly the double-count §4.4(a) forbids.

- [ ] **Step 2: Build + smoke + tests** (same three commands as L1 Step 7).

- [ ] **Step 3: Play-test (spec §7 L2)**

**Accept:** a doorway/sky-hole open to sky throws a **visible slanted beam**; closed rooms stay
clear; the beam **moves correctly** as the camera orbits (parallax against the geometry).
E1M1's opening (sky over the zigzag) is a good scene. Watch Q8 — the beam must read strong without
clipping to a flat white slab under the PBR-Neutral tonemap. Screenshot modes 4 & 6; user sign-off.

- [ ] **Step 4: Commit**

```bash
git add linuxdoom-1.10/shaders/pathtrace.comp linuxdoom-1.10/shaders/pt_common.glsl
git commit -m "DOOM-0011: L2 sky shafts — kSunDir + per-sample sky-visibility ray + HG phase"
```

---

## Task L2b — The sun-clearance field: delete L2's per-sample ray (DOOM-0289)

> ✅ **SHIPPED 2026-07-31 (`d5f1ce7`), Step 9 play-test SIGNED OFF the same day.** Gate:
> fog High **+3.2 %** against a 15 % bar (was +44.4 %), fog Low +4.7 %, **28 → 42 fps**.
> The measurement, the fog-off control anomaly it exposed, and the two corrections this
> task forced on the plan below (the void nudge is **1 unit**, not a quarter-cell; and
> `rb_cellgeom_t` needs `isvoid` separate from `solid`) are all recorded in spec §6.
>
> The play-test opened three look items, none of them defects in this task:
> **DOOM-0292** (roofed air receives the sky's ambient in-scatter at full strength — the
> gap is in L2's model, not L2b's field), **DOOM-0293** (liquid pools want their own fog,
> which needs a second image since this task filled the grid's fourth channel), and the
> user's weighting for **Task L3** — a light should touch the fog "a little bit outside
> but a lot more inside". Build DOOM-0292 before L3 — but **not** to invert its curve for the
> torches, which was this banner's first claim and is wrong. Light ADDS: once the sky's share
> is honest under a roof, a torch is a few percent of a large number outdoors and most of a
> small one indoors, with no weighting anywhere. See DOOM-0011's 2026-08-01 correction, which
> also records the real risk in L3 — a torch with no occlusion test lights fog **through a
> wall**, and after DOOM-0292 that leak is the brightest thing in a dark room.

**Goal:** L2 shipped correct and far over budget — its one shadow ray per march sample
measures **13.6 ms** against the whole rest of the fog's 0.7 ms, for **−15 fps at the
shipped default strength**, and `master` carries that regression today. Answer the same
question from a **load-time field** instead, exactly as DOOM-0276 did for the march's
other ray. **This is a perf task with a look-identity requirement: the shafts must land
where they already do.** Spec §4.4's 2026-07-30 amendment is the design; INV-13 is the
contract; §6's 2026-07-30 notice is the measurement that forces it.

**Read the spec's amendment before Step 1.** Three things in it are counter-intuitive and
each is a bug an implementer will otherwise write: sun visibility is an **interval**, not
a minimum height; the march must **not stop at the first sky cell**; and a cell centre in
the **void** must block even though `R_PointInSubsector` cheerfully returns a room for it.

**Files:**
- Modify: `linuxdoom-1.10/r_mesh.c` / `r_mesh.h` — the per-cell geometry cache, the void
  test, the clearance march, the two new `rb_seep_t` arrays, the `kSunDir` mirror.
- Modify: `linuxdoom-1.10/r_vulkan.cpp` — `RG16F → RGBA16F`; the widened texel pack and
  staging size; DOOM-0281's re-flood, its widened trigger and its upload gate.
- Modify: `linuxdoom-1.10/shaders/pathtrace.comp` — the tap replaces the ray;
  `sunRayMissesGeometry()` is **deleted**.
- Modify: `linuxdoom-1.10/shaders/pt_common.glsl` — **comment only**, no value changes:
  `kSunDir` gains the note naming it authoritative over `r_mesh.h`'s mirror (Step 1's
  C-side comment is only half of that contract).

**Interfaces:**
- Consumes: `RB_BuildSeepField` (L1d) and its grid/transform/upload path; DOOM-0281's
  `RecordSeepRefresh`; `kSunDir` and `sunGain` (L2).
- Produces: a march with **zero rays per sample** again — which is the basis L3 must be
  designed on (spec §6's cost-shape bullet, and Q2 is affected by it).

**Existing code to read first:** `RB_BuildSeepField` (`r_mesh.c`, the `--- 4. Rasterise`
loop in particular); `RB_SectorAtPoint` (`r_mesh.c`); `PackSeepTexels` + `UploadSeepField`
+ `RecordSeepRefresh` (`r_vulkan.cpp`); `P_PointOnLineSide` (`p_maputl.c:66`, returns
**0 = front, 1 = back**); `marchFog`'s `sunLit` line and `sunRayMissesGeometry`
(`pathtrace.comp`).

- [ ] **Step 1: Mirror `kSunDir` C-side and add the constants (`r_mesh.h`)**

```c
// DOOM-0289. MIRROR of pt_common.glsl's kSunDir -- THE SHADER IS AUTHORITATIVE.
// Same relationship dMax/RB_SEEP_DMAX already has, but a drift here is worse than that
// one: the beam and its shadows would point in different directions, and nothing fails
// to build. The triple need NOT be normalised -- both values derived from it (the
// horizontal heading and the slope) are invariant under a uniform scale.
#define RB_SUN_DIR_X       0.30f
#define RB_SUN_DIR_Y       0.30f
#define RB_SUN_DIR_Z       1.00f
#define RB_SUN_NEVER       128.0f   // sentinel offset past a cell's own air column (Q28)
#define RB_SUN_MARCH_MAX   32       // cells; a backstop -- geometry terminates far sooner
```

and **three** members on `rb_seep_t` beside `d` and `sky` — the third is what makes the
clearance-only rebuild of Step 5 possible at all:

```c
    float* zLo;     // DOOM-0289: lowest world z in this cell that still reaches the sun
    float* zHi;     // ...and the highest, before a solid ceiling stops it
    void*  geom;    // DOOM-0289: the rb_cellgeom_t grid, RETAINED for the life of the
                    // field. Not a build temporary like `portals`/`secList`: a plane that
                    // moves without flipping an opening needs the march re-run, and
                    // re-deriving this grid means re-descending the BSP 3.5k times.
```

`RB_FreeSeepField` frees **all three**; the `I_Error` on each allocation follows the
existing pattern. (`portals`, `secFirst` and `secList` stay build temporaries and are
still freed at the end of the build — only `geom` is retained.)

**Declare the clearance-only entry point in the same header**, because `r_vulkan.cpp` has
no other way to reach any of this:

```c
// DOOM-0289. Re-run ONLY the sun-clearance march over an existing field: refresh the
// retained geometry cache from the live sector heights, then re-derive zLo/zHi. Skips the
// portal graph and the Dijkstra entirely -- a plane that moved without flipping an opening
// provably cannot have changed a single seep distance. Returns 1 if any cell's interval
// moved, so the caller knows whether an upload is owed.
int RB_RefreshSunClearance(rb_seep_t* field);
```

**The mirror has two ends — write both in this step.** Add the matching note beside
`kSunDir` in `pt_common.glsl` (comment only, value untouched): *"mirrored C-side as
`RB_SUN_DIR_*` in `r_mesh.h` for DOOM-0289's clearance field — change both together, or
the beam and its shadows point in different directions."* A one-sided comment saying "the
shader is authoritative" is invisible to the person editing the shader, which is the only
person who can cause the drift.

- [ ] **Step 2: Cache the per-cell geometry in the pass that already exists (`r_mesh.c`)**

The rasterise loop already calls `RB_SectorAtPoint(cx, cy)` per cell, which descends the
BSP. **The march must not re-descend it** — the whole 3.5 k-cell pass costs 0.6 ms on
E1M1, so a march re-querying per step would cost tens of milliseconds and land on
DOOM-0281's door-open frame as a visible hitch. Cache instead:

```c
typedef struct {
    float         fz, cz;      // this cell's floor / ceiling, world units
    int           sec;         // owning sector index, or -1 for the void ring
    unsigned char sky, solid;  // sky ceiling? / no air here?
} rb_cellgeom_t;
```

⚠ **`sec` is what makes Step 5's clearance-only rebuild possible, and it is easy to leave
out because the march itself never reads it.** Without it, "refresh the cache from the
live sector heights" has no way to find the sector, and the refresh would have to
re-descend the BSP 3.5 k times — the exact cost the retained cache exists to avoid.
With it, the refresh is `fz = sectors[sec].floorheight/FRACUNIT`, `cz` likewise,
`sky = (ceilingpic == skyflatnum)`, and `solid`'s **height** clause re-derived; the void
verdict is geometry, not height, so it is computed once and kept.

Add a companion to `RB_SectorAtPoint` rather than changing it (`r_vulkan.cpp` has its own
caller). The companion shares the **one** `R_PointInSubsector` call, so the BSP is
descended once per cell, not twice:

⚠ **One lookup, TWO independent verdicts — do not let them contaminate each other.** The
sector index is what the seep has always used and it must come out **unchanged**; the
`solid` flag is new and is the clearance march's alone. Returning `-1` for a void cell
would be the natural-looking shortcut and it is a **look regression**: the rasterise loop
gates on `sec >= 0`, so a wall-interior cell would flip from a real seep distance to
`RB_SEEP_DMAX` and from its BSP leaf's sky mask to `0`, silently changing a shipped,
user-signed-off feature and failing L2b's own look-identity gate (Step 9).

```c
// Returns EXACTLY the sector index RB_SectorAtPoint would, and additionally fills the
// geometry the DOOM-0289 march needs -- from the same single subsector lookup, so the
// BSP is descended once per cell rather than twice.
static int RB_CellGeomAtPoint(float x, float y, rb_cellgeom_t* out)
{
    fixed_t      fx = (fixed_t)(x * FRACUNIT), fy = (fixed_t)(y * FRACUNIT);
    subsector_t* ss = R_PointInSubsector(fx, fy);
    sector_t*    sc;
    int          i;

    out->fz = 0.0f; out->cz = 0.0f; out->sec = -1; out->sky = 0; out->solid = 1;
    if (!ss || ss->numlines <= 0)
        return -1;                         // same answer RB_SectorAtPoint gives

    sc = segs[ss->firstline].frontsector;   // same derivation RB_SectorAtPoint uses
    out->sec = (int)(sc - sectors);
    out->fz    = sc->floorheight   / (float)FRACUNIT;
    out->cz    = sc->ceilingheight / (float)FRACUNIT;
    out->sky   = (sc->ceilingpic == skyflatnum);
    out->solid = (out->cz <= out->fz);      // a shut door, a solid pillar sector

    // VOID TEST (INV-13) -- sets `solid`, and NOTHING ELSE. DOOM's BSP partitions the
    // whole plane, so a point inside a wall or out past the map still lands in SOME leaf
    // and R_PointInSubsector hands back a NEIGHBOURING room's sector. The seep can live
    // with that -- it decided connectivity on the portal graph before rasterising -- but
    // the clearance march reads these heights directly, and without this test a solid
    // building in a courtyard casts no shadow, which is exactly the shaft the feature
    // exists to draw.
    //
    // The descent already guarantees the point is on the correct side of every node
    // split, so the segs are the only remaining half of the leaf's boundary, and a convex
    // leaf's segs face inward: behind any one of them means outside the leaf.
    for (i = 0; i < ss->numlines; i++)
    {
        seg_t* sg = &segs[ss->firstline + i];
        int    side;
        // A self-referencing sector (deep water / fake wall) names the SAME sector on
        // both sides, so `side` below cannot distinguish them and would come out 0 for
        // every seg -- misjudging about half of them as walls and stamping a spurious
        // shadow across the room. The point is in that sector's air either way, so the
        // seg simply carries no information here. RB_BuildSeepField excludes the same
        // case from the portal graph, for a different reason.
        // The flood loop guards `!ld` before touching a linedef and so must this: "vanilla
        // has no minisegs" is a statement about WAD content, not an engine guarantee, and
        // a PWAD built by a modern node builder can carry them.
        if (!sg->linedef)
            continue;
        if (sg->linedef->frontsector == sg->linedef->backsector)
            continue;
        side = (sg->linedef->frontsector == sg->frontsector) ? 0 : 1;
        // ON-THE-LINE IS NOT A RARE CASE HERE, and P_PointOnLineSide resolves it to 1
        // (back) -- `if (right < left) return 0; return 1;`. DOOM geometry is 64-unit
        // aligned and the seep cell is 64 units, so cell centres landing exactly on a
        // linedef is systematic rather than incidental, and a doorway-threshold cell
        // resolving to "back" would be marked solid -- deleting the very shaft this
        // feature exists to draw. Nudge the sample a QUARTER-cell along +u before testing
        // (nudgeX = 0.25f*cell*ux, nudgeY = 0.25f*cell*uy, hoisted out of the loop): well
        // inside the cell either way, and biased toward the air the ray is about to enter.
        if (P_PointOnLineSide(fx + nudgeX, fy + nudgeY, sg->linedef) != side)
        {
            out->solid = 1;                 // in the void -- but `sc` is still returned
            break;
        }
    }
    return (int)(sc - sectors);
}
```

Allocate a `gw*gh` `rb_cellgeom_t` grid and fill it in the existing rasterise loop,
**using the returned `sec` exactly where `RB_SectorAtPoint`'s was used** — the seep half
of that loop does not change by one line.

**The void ring's explicit write** (`ix == 0 || iy == 0 || ...`) now has to set **six**
things, and the ring plays **opposite roles** in the two halves of the field — which is
the whole reason to spell it out rather than reuse a default:

| | value | why |
|---|---|---|
| `field->d` | `RB_SEEP_DMAX` | unchanged — for the *seep* the ring is a blocker (INV-12) |
| `field->sky` | `0` | unchanged — roofed, so no outdoor bank wraps under `CLAMP_TO_EDGE` |
| `field->zLo` | `−RB_SUN_NEVER` | for the *clearance* the ring is **open sky**: it admits everything |
| `field->zHi` | `+RB_SUN_NEVER` | …so the stored interval is maximally **wide**, not empty |
| `geom[].sky` | `1` | a march that reaches the ring **escapes** |
| `geom[].solid` | `0` | ← the trap: see below |

The `zLo`/`zHi` writes are not optional bookkeeping — that branch `continue`s before
anything else runs, so they would otherwise reach `FloatToHalf` as uninitialised `malloc`
bytes, and a ring cell decoding as a wide interval by accident is the same artefact as one
decoding as a narrow one, just luckier.

⚠ **Do NOT give the ring `fz = cz`, and do not mark it `solid`.** `RB_CellGeomAtPoint`
derives `solid = (cz <= fz)`, so *any* form with equal heights — including the natural
`fz = cz = 0` — comes out **solid**, and `RB_SunClearance`'s first act is
`if (g->solid) break;`. Every march leaving the map along `+u` would then terminate
blocked, and since the shipped `kSunDir` points at `+X/+Y`, that carves a systematically
unlit band two or three cells deep along exactly those edges of every outdoor area — the
class of edge artefact §4.3a's `ceilf` fix was written for, in the feature L2b must leave
look-identical. Write the ring's geom as `fz = 0, cz = 1e30f, sec = -1, sky = 1,
solid = 0`: a sky ceiling above anything, so the march escapes at whatever height the ray
arrives.

- [ ] **Step 3: March each cell for its clearance interval (`r_mesh.c`)**

A second pass over the cached grid — no BSP, no allocation. Amanatides–Woo DDA in cell
units from the cell **centre**, so `sIn`/`sOut` per crossed cell are exact given the
cell-quantised heights.

```c
// DOOM-0289 (spec §4.4's 2026-07-30 amendment). A ray leaving height z is at
// h(s) = z + m*s. Inside a crossed cell it is LOWEST at the entry and HIGHEST at the
// exit, so each cell contributes exactly one bound at exactly one end:
//   floor          -> z >  floor - m*sIn    (lower bound; lo is a running MAX)
//   ceiling, solid -> z <  ceil  - m*sOut   (upper bound; hi is a running MIN)
//   ceiling, sky   -> z >= ceil  - m*sOut   ESCAPES
// The march must NOT stop at the first sky cell: an open courtyard's first cell escapes
// only above head height, and it is the second and third that bring the answer down to
// the floor. Store the convex hull of the NON-EMPTY escape windows -- the `wLo <= hi`
// guard below is load-bearing, because a later sky sector with a higher ceiling raises
// zEsc, so the first sky cell reached is not necessarily the first that escapes, and
// taking its `hi` would report air as lit that a ceiling in between blocks. The hull's
// remaining error is one-sided (over-lights a gap between two separated openings, never
// leaves a hole), which is the right direction for a beam.
static void RB_SunClearance(const rb_cellgeom_t* geom, int gw, int gh,
                            int ix, int iy, float cell,
                            float ux, float uy, float m,
                            float* outLo, float* outHi)
{
    const rb_cellgeom_t* own = &geom[iy * gw + ix];
    float lo = -1e30f, hi = 1e30f;        // running bounds
    float zLo = 1e30f, zHi = -1e30f;      // the hull, empty
    float s = 0.0f;                       // entry distance of the current cell, world units
    float tMaxX, tMaxY, tDeltaX, tDeltaY;
    int   cx = ix, cy = iy, stepX, stepY, k;

    // Distances are carried in CELLS and scaled by `cell` on use; u is a unit vector, so
    // one unit of t is one cell of world travel. An axis-aligned sun (a component of 0)
    // never crosses that axis' boundaries -- 1e30 is the "never" that expresses it.
    //
    // A cell is entered every cell/(|ux|+|uy|) world units on average -- 45.3 at the
    // shipped 45-degree heading, NOT 64 -- so the rise per cell entered is m*45.3 = 107.
    // At exactly 45 degrees tMaxX and tMaxY tie at every corner and the `else` branch
    // takes it, so the walk staircases one axis at a time and sOut repeats in pairs
    // (45.3, 45.3, 135.8, 135.8, ...). That is correct, not a degeneracy: both cells of
    // each pair are genuinely crossed and both must contribute their bounds.
    stepX   = (ux > 0.0f) ? 1 : -1;
    stepY   = (uy > 0.0f) ? 1 : -1;
    tDeltaX = (ux != 0.0f) ? (1.0f / fabsf(ux)) : 1e30f;
    tDeltaY = (uy != 0.0f) ? (1.0f / fabsf(uy)) : 1e30f;
    tMaxX   = 0.5f * tDeltaX;             // centre -> first boundary is half a cell
    tMaxY   = 0.5f * tDeltaY;

    for (k = 0; k < RB_SUN_MARCH_MAX; k++)
    {
        const rb_cellgeom_t* g = &geom[cy * gw + cx];
        float sOut;

        if (g->solid)
            break;                        // wall, void or a shut door: blocked here

        if (g->fz - m * s > lo)
            lo = g->fz - m * s;
        if (lo > hi)
            break;

        if (tMaxX < tMaxY) { sOut = tMaxX * cell; tMaxX += tDeltaX; cx += stepX; }
        else               { sOut = tMaxY * cell; tMaxY += tDeltaY; cy += stepY; }

        if (g->sky)
        {
            float zEsc = g->cz - m * sOut;
            float wLo  = (zEsc > lo) ? zEsc : lo;
            if (wLo <= hi)                // a non-empty escape window
            {
                if (wLo < zLo) zLo = wLo; // hull: the lowest escape wins
                if (hi  > zHi) zHi = hi;  // hull: the first (and highest) hi wins
            }
        }
        else
        {
            if (g->cz - m * sOut < hi)
                hi = g->cz - m * sOut;
            if (lo > hi)
                break;
        }

        // SATURATION EXIT, and it is not an optimisation. Once the march leaves roofed
        // air, `hi` stops falling (a sky cell contributes no ceiling bound) and `lo`
        // stops rising, so the `lo > hi` exits above can never fire -- without this test
        // every cell whose sun line reaches sky marches to RB_SUN_MARCH_MAX, the doorway
        // case included.
        //
        // The condition is "a window was captured AND zLo has bottomed out", NOT
        // "zHi >= own->cz": zHi is pinned below the cell's own ceiling for any ROOFED
        // cell, so that form can never fire where it is needed most. This form is exact
        // -- `hi` is non-increasing, so zHi (the FIRST non-empty window's hi) is already
        // final once one window exists, and zLo is at the clamp floor.
        if (zHi > -1e29f && zLo <= own->fz)
            break;

        if (cx < 0 || cy < 0 || cx >= gw || cy >= gh)
            break;                        // walked off the padded grid
        s = sOut;
    }

    // Clamp to the cell's OWN air column. A march sample always lies between the camera
    // and a real geometry hit, so the interval is never consulted outside it -- and the
    // clamp is what bounds the dynamic range RB_SUN_NEVER is sized against (INV-13).
    if (zLo <= zHi)
    {
        float a = (zLo > own->fz) ? zLo : own->fz;
        float b = (zHi < own->cz) ? zHi : own->cz;
        if (a <= b) { *outLo = a; *outHi = b; return; }
    }
    // Never: an interval that is empty by construction, expressed relative to this cell's
    // own column so it blends the same way in a corridor and in a hall. FINITE, for the
    // reason dMax is (§4.3a): a half-float inf under a zero bilinear weight is a NaN, and
    // a NaN in sigma blows the whole march.
    *outLo = own->cz + RB_SUN_NEVER;
    *outHi = own->fz - RB_SUN_NEVER;
}
```

⚠ **Drive it from a SECOND `iy`/`ix` double loop, run after the rasterise loop has
finished — not from inside it.** This is not a style preference: the shipped `kSunDir` is
`(+0.30, +0.30, …)`, so the DDA always walks toward **increasing** `ix`/`iy`, which under
a single fused loop is exactly the set of cells not yet written. The march would read
uninitialised `malloc` bytes **every time**, not intermittently, and the resulting field
would look plausible rather than obviously broken.

Derive `u` and `m` **once**, outside both loops:

```c
    float ulen = sqrtf(RB_SUN_DIR_X * RB_SUN_DIR_X + RB_SUN_DIR_Y * RB_SUN_DIR_Y);
    float ux, uy, m;
    // A sun with no horizontal component (a hypothetical "straight overhead" tune) has no
    // heading to march along and would divide by zero here. It is not a state the shipped
    // constant can reach, but the guard is one line and a NaN would propagate through the
    // whole field and then through sigma.
    // A degenerate heading has no march to run: every OPEN-SKY cell escapes at its own
    // ceiling and every roofed cell falls to the never-sentinel (m = 1e30 drives any
    // ceiling bound to -inf, so `lo > hi` fires at k = 0). Not a state the shipped
    // constant can reach; the guard exists so a future tune cannot NaN the whole field.
    if (ulen < 1e-6f) { ux = 1.0f; uy = 0.0f; m = 1e30f; }
    else              { ux = RB_SUN_DIR_X / ulen; uy = RB_SUN_DIR_Y / ulen;
                        m  = RB_SUN_DIR_Z / ulen; }          // 2.357 at the shipped kSunDir
```

**Factor the second loop into `RB_RefreshSunClearance` (Step 1) and have the build call
it**, rather than writing the loop inline and duplicating it later — Step 5's
clearance-only path needs exactly this and nothing else.

**Print the cost and one falsifiable count** beside the existing seep line — the number of
cells with no sun. DOOM-0281's re-flood line proves itself by making its sealed-cell count
*move*; this one must do the same, or a detector is firing on nothing.

- [ ] **Step 4: Widen the upload to `RGBA16F` (`r_vulkan.cpp`)**

Mechanical, but **four sites move together** and missing one gives a garbled field rather
than a validation error:

1. `g.seepZLo` / `g.seepZHi` `std::vector<float>` beside `g.seepSky`, filled in
   `UploadSeepField` from `f->zLo` / `f->zHi`. **Extend the `haveField` predicate** —
   today it reads `f && f->d && f->sky && f->w > 0 && f->h > 0`, and it must gain
   `f->zLo && f->zHi` or a partially-built field takes the has-a-field branch and reads
   two null pointers. The 1×1 placeholder case (no level yet) writes the never-sentinel
   against its zero column, i.e. `zLo = +RB_SUN_NEVER`, `zHi = −RB_SUN_NEVER` — nothing
   has sun before a level exists, which is what the placeholder has always meant.
2. `PackSeepTexels` writes **4** halves per texel, not 2, in the order the shader reads:
   `.r` = `seepCur`, `.g` = `seepSky`, **`.b` = `zLo`, `.a` = `zHi`** (spec §4.4's channel
   table — swap `.b`/`.a` and every cell reads as never-sunlit, since the test becomes
   `p.z >= zHi && p.z <= zLo`). **Its header comment goes with it** — it currently says
   "R16G16" and "Two facts on one grid", and a stale comment on the one function that
   defines the channel layout is worse than none.
3. `texels` sizing, the staging-buffer `bytes`, and `CreateSampledImage`'s size argument
   all go `w*h*2` → `w*h*4` `uint16_t`.
4. `VK_FORMAT_R16G16_SFLOAT` → **`VK_FORMAT_R16G16B16A16_SFLOAT`**. Vulkan mandates
   `SAMPLED_IMAGE_FILTER_LINEAR` for this format too, so the argument in the existing
   comment (why not `R32`) still holds — extend it, do not delete it.
5. Nothing else: same binding 4, same `g.compositeSampler`, same `CLAMP_TO_EDGE`, same
   descriptor write, same `SeepXform` UBO.

- [ ] **Step 5: Extend DOOM-0281's re-flood — and fix its upload gate (`r_vulkan.cpp`)**

The re-flood already rebuilds the whole field, so `zLo`/`zHi` arrive with it. **One new
trigger**, two decisions, and one **pre-existing defect**:

- ⚠ **Widen the dirty condition — DOOM-0281's detector alone cannot deliver this task's
  own acceptance clause.** The site today reads

  ```cpp
  if ((upd & RB_UPD_MOVED) && g.rtEnabled && RB_SeepOpeningsChanged())
      g.seepDirty = true;
  ```

  `RB_SeepOpeningsChanged` is an `openrange` **flip** detector — by its own comment,
  "sector movement that does NOT cross zero (a lift running between two open heights, a
  crusher not yet at the floor) flips nothing". Correct for the seep, whose distances are
  pure connectivity; **wrong for the clearance**, which is baked from `floorheight` and
  `ceilingheight`. Add a **second, weaker latch** beside it:

  ```cpp
  if ((upd & RB_UPD_MOVED) && g.rtEnabled)
  {
      // A plane moved. The clearance is height-keyed, so it is always suspect...
      g.clearanceDirty = true;
      // ...while the seep is connectivity-keyed and only cares about a flip.
      if (RB_SeepOpeningsChanged())
          g.seepDirty = true;
  }
  ```

  Spec §7's L2b row gates acceptance on "**a lift moving between two open heights updates
  it too**", and without this latch there is nothing that could make that true.

- **Snap the clearance, do not ease it.** `g.seepCur` eases toward `g.seepTarget` over
  `kSeepEaseTau` because mist genuinely rolls in; light does not. A door opening admits
  its beam in the same frame — correct, and simpler. So `g.seepZLo`/`g.seepZHi` are
  assigned outright from the new field, like `g.seepSky` already is.
- ⚠ **The early-out is wrong for a snapped channel, and this task must fix it.**
  `RecordSeepRefresh` sets `g.seepEasing = (g.seepTarget != g.seepCur)` and then
  `if (!g.seepEasing) return;` — so the pack-and-copy is reached **only when a seep
  distance changed**. A door whose opening changes what the sun can reach without changing
  any distance-to-outdoor-air (a second route of the same length — entirely plausible)
  would recompute the clearance and **never upload it**, leaving a stale shaft.

  Three things make the shape below load-bearing rather than stylistic: `needUpload` is
  declared **outside** the dirty block (an ease in progress must keep copying on frames
  where nothing is newly dirty — declare it inside and DOOM-0281's multi-frame roll-in
  stops after one frame); the clearance is **compared before it is assigned** (assign
  first and the comparison is trivially false, re-creating the exact defect this step
  exists to fix); and the comparison is against the freshly-built field, not a phantom.

```cpp
    // Declared OUTSIDE the dirty block: a multi-frame ease still needs its copy on
    // frames where nothing newly changed.
    bool needUpload = g.seepEasing;
    // Latch BEFORE the block clears it -- the clearance guard below tests "did a full
    // re-flood just run?", and `g.seepDirty` is false by then either way.
    const bool didReflood = g.seepDirty;

    if (g.seepDirty)
    {
        g.seepDirty = false;
        rb_seep_t* sf = RB_BuildSeepField(g.seepField);
        if (sf && sf->w == (int)g.seepW && sf->h == (int)g.seepH)
        {
            g.seepTarget.assign(sf->d, sf->d + g.seepTarget.size());
            g.seepSky.assign(sf->sky, sf->sky + g.seepSky.size());

            // COMPARE BEFORE ASSIGNING -- the other order makes this always false.
            const bool clearanceMoved =
                !std::equal(sf->zLo, sf->zLo + g.seepZLo.size(), g.seepZLo.begin()) ||
                !std::equal(sf->zHi, sf->zHi + g.seepZHi.size(), g.seepZHi.begin());
            g.seepZLo.assign(sf->zLo, sf->zLo + g.seepZLo.size());   // snapped, not eased
            g.seepZHi.assign(sf->zHi, sf->zHi + g.seepZHi.size());

            g.seepEasing = (g.seepTarget != g.seepCur);
            // EITHER half moving is enough. The eased half needs a copy every frame until
            // it settles; the snapped half needs exactly one, and it is not the eased
            // half's job to notice it (DOOM-0289).
            needUpload = needUpload || g.seepEasing || clearanceMoved;

            // SWAP the retained field -- do not free the new one and keep the old.
            // `g.seepField` owns the retained `geom` cache that the clearance-only path
            // below marches over; leave it pointing at the level-load build and it
            // describes the pre-flood map forever, while its stale zLo/zHi then overwrite
            // the correct ones this block just computed.
            RB_FreeSeepField(g.seepField);
            g.seepField = sf;                       // ownership transfers; do NOT free sf
        }
        else
        {
            RB_FreeSeepField(sf);                   // dimension mismatch: keep the old field
        }
    }
```

⚠ **The clearance-only block below must sit BEFORE `if (!needUpload) return;`, not after
it.** Read in document order the placement looks free, and it is not: a lift moving
between two open heights sets `clearanceDirty` but neither `seepDirty` nor `seepEasing`,
so `needUpload` is false on exactly the frames the block exists for and the function
returns before reaching it. The failure is silent and it deletes §7's L2b acceptance
clause outright.

  with the existing ease block still guarded on `g.seepEasing` alone, and `PackSeepTexels`
  + the barrier/copy reached whenever `needUpload`. **Extend the existing re-flood
  `printf` with the count of no-sun cells** — DOOM-0281's sealed-cell count proves itself
  by moving when a door opens, and the clearance needs the same cheap proof.
- **The clearance-only path**, driven by `g.clearanceDirty` from the widened trigger above
  and calling Step 1's `RB_RefreshSunClearance` on the retained field. It leaves
  `g.seepCur` / `g.seepTarget` / `g.seepSky` untouched — no portal graph, no Dijkstra —
  and sets `needUpload` when the entry point reports the clearance moved:

```cpp
    if (g.clearanceDirty && !didReflood && g.seepField)   // a re-flood already covered it
    {
        g.clearanceDirty = false;
        if (RB_RefreshSunClearance(g.seepField))
        {
            // Pull the refreshed interval into the CPU-side mirrors PackSeepTexels reads.
            g.seepZLo.assign(g.seepField->zLo, g.seepField->zLo + g.seepZLo.size());
            g.seepZHi.assign(g.seepField->zHi, g.seepField->zHi + g.seepZHi.size());
            needUpload = true;
        }
    }
```

  **This needs the field kept, and the ownership change has three sites — name all three
  or it is a leak or a double-free depending on which the implementer guesses.**
  Today `UploadSeepField` copies `f->d`/`f->sky` into vectors and the **caller** frees the
  `rb_seep_t` (`RB_Vulkan_BuildLevel`: `rb_seep_t* sf = RB_BuildSeepField(nullptr); …
  UploadSeepField(sf); … RB_FreeSeepField(sf);`). So:
  1. **`UploadSeepField` takes ownership** — it stores the pointer as `g.seepField`
     (freeing any previous one first) instead of the caller freeing it. The
     `f == nullptr` placeholder path sets `g.seepField = nullptr`, which is why the
     clearance block above tests it.
  2. **`RB_Vulkan_BuildLevel` stops calling `RB_FreeSeepField`** on the field it just
     passed. This is the line that turns a working change into a use-after-free if missed.
  3. **Level teardown frees `g.seepField`**, beside the existing image/staging/UBO
     destruction. The retained `geom` cache of Step 1 lives inside it, so the two go
     together and neither needs its own lifetime.

  **Rate-limiting is Q30's** and comes off Step 8's number, not off a guess.

- [ ] **Step 6: Swap the shader test and DELETE the ray (`pathtrace.comp`)**

```glsl
        // was:  vec2 seep = texture(uSeepField, worldToSeepUV(p.xy)).rg;
        vec4  fld     = texture(uSeepField, worldToSeepUV(p.xy));
        bool  openSky = fld.g > 0.5;
```

with `fld.r` wherever `seep.r` was read, and the `sunLit` line becoming

```glsl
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
        bool  sunSeen = (p.z >= fld.b) && (p.z <= fld.a || openSky);
        float sunLit  = (skyExists && kSkyAmbientFrac < 1.0 && sunSeen) ? sunGain : 0.0;
```

**Delete `sunRayMissesGeometry()` and its `rayQueryEXT` outright** — INV-13's diff clause
is that it is *gone*, not merely unreferenced, because a live definition invites the ray
back. Leave `kSunDir`, `sunGain`, the HG phase, `kSkyAmbientFrac` and the `skyExists`
guard untouched: this task changes the cost, not the look.

- [ ] **Step 7: Build + smoke + tests** (L1 Step 7 commands), then **`-rtverify`**
  (`-warp 1 1` or it never reaches a level).

- [ ] **Step 8: Measure — the gate this task exists for**

Use §6's tightened method, not the walk: **stand at the E1M1 spawn**, explicit `-iwad`,
`-noinput` on every automated run, three runs per configuration, the `` \ `` profiler.
The pre-change build goes in a **git worktree at `544ae84`** so both halves are the same
scene, second and machine.

- **fog OFF is the control.** This task touches only code inside the `rb_fog != 0` march
  plus a load-time fill, so fog-off megakernel **must** be unchanged between builds. A
  control that cannot move is the cheapest validity check there is.
- **The number:** the sun ray's 13.6 ms is gone and the fog is back inside **≤ 15 %**
  present-total at `rb_fog = 3` (High), with the Low figure recorded too since Low is what
  ships (Q10). **Write it into spec §6** — L2 is not done until it is there.
- **Level-load cost:** the fill's own line, against L1d's ≤ 20 ms budget (the seep half
  measures 0.6 ms today; the march adds a second pass over the same grid with no BSP).
- **Re-flood cost, and the clearance-only rebuild separately** — they are different paths
  now and only the second one fires on every frame of a moving lift. Time both on a live
  frame, not a load. **This is the number Q30's cadence is set from**, and Q22 is the
  standing warning against setting it from a budget instead.

- [ ] **Step 9: Play-test (spec §7 L2b) — user sign-off**

**Accept:** the shafts are **where they were before** — this is a look-*identity* test, so
capture the same scene on both builds and compare, rather than judging the new one alone.
`-shotcompare`'s mean-abs-error is the instrument, with the **same-build pair as the noise
floor** (DOOM-0276 measured 1.09/255 between two runs of one build against 2.93/255 for a
real change). **Pass bar: under the project's `-shotcompare` fail line of 3.0/255.** Expect
a small real difference — the shaft edge moves onto the 64-unit grid, exactly as the
roofline did — and **not** a shaft that has moved, split, or vanished. A score down at the
same-build floor is the *worrying* result, not the reassuring one: it would mean the field
is not driving the shaft at all.

Then the three things a screenshot cannot settle:
- the **doorway beam** still reads, and its edge is soft rather than stepped (Q28's
  `RB_SUN_NEVER` is the dial if it is stripey or if it bleeds through geometry);
- a **building in the open** still shadows the air beside it (that is Step 2's void test
  earning its place — if outdoor shadows vanished, that is where to look);
- **light where there should be shadow** points at Q29 — an escaped `z` is never
  re-shadowed — the one approximation not bounded by the sun's steepness;
- and **a lift or a slow door that leaves its shaft frozen** points at Step 5's widened
  trigger, not at the field's arithmetic.

- [ ] **Step 10: Commit**

```bash
git add linuxdoom-1.10/r_mesh.c linuxdoom-1.10/r_mesh.h linuxdoom-1.10/r_vulkan.cpp \
        linuxdoom-1.10/shaders/pathtrace.comp linuxdoom-1.10/shaders/pt_common.glsl
git commit -m "DOOM-0289: bake the sun into a load-time clearance field and delete L2's ray"
```

---

## Task L3 — Height pooling + torch shafts (static emitters, nearest-few, no occlusion)

> ⚠ **EXECUTED, AND THE TORCH HALF SHIPPED DIFFERENTLY (DOOM-0304, 2026-08-03).** This task
> is done; the record below is kept as written, not rewritten. But do not build from its
> torch sketch: the shipped `torchInscatter` does **no** runtime emitter scan and is **not**
> unoccluded. Selection moved to a level-load bake — a per-cell, brightest-first list of at
> most `kFogLightsPerCell` (= 2) lights on the seep grid, each sight-tested with
> `P_CheckSightTrace`. The heading's "nearest-few, no occlusion" and Step 2's code sketch
> both describe the superseded form. **Spec §4.4(b) is the authority.**

**Goal:** Fog **settles low** into a floor layer, and **torches glow their surrounding air** in
dark rooms — using only the existing static emitter slice.

**Files:**
- Modify: `shaders/pt_common.glsl` (`fogDensity()` gains height pooling)
- Modify: `shaders/pathtrace.comp` (`marchFog()`: torch loop over `[0, omniStart)`)

**Interfaces:**
- Consumes: `FogHit.hitP`/`FogHit.gnormal` (now read), `kFogPoolHeight`; the `Emitters` buffer
  (14 floats/record, `pt_common.glsl:52-56`) and `omniStart = pc.misc4.y` (`r_vulkan.cpp` `RecordRtTrace`);
  `kTorchShaftStrength`.
- Produces: final density shape + torch `Ls`; L4 multiplies these by the profile tint.

**Existing code to read first:**
- `pt_common.glsl:52-56` — emitter record layout (`v0 v1 v2 Le cdf pdf`); how the centroid + `Le`
  are read elsewhere (find an existing emitter read to copy the field offsets).
- `r_vulkan.cpp` `RecordRtTrace` — `omniStart = pc.misc4[1]` write + the DOOM-0084 static/dynamic
  boundary comment (confirms `[0, omniStart)` is static).

- [x] **Step 1: Height pooling in `fogDensity()`** — **SHIPPED EARLY 2026-07-27**, ahead of L2,
  and then corrected twice the same day. Read the shipped `marchFog()`; the draft below is history.
  **What it took three passes to learn, spelled out in spec §4.3:** the drafted design derived the
  cloud's ground height from the PRIMARY HIT (`hitP.z` when it faced up, else the camera's floor).
  That is wrong, and wrong in a way review cannot see. Standing above a courtyard it puts two
  clouds at two heights in one frame — walls hazed, the ground in front of them clear.
  **The invariant: density at a point must be a function of that point alone, never of what the
  ray carrying it eventually hits.** Shipped instead, chosen per SAMPLE from its open-sky test:
  open sky → `pc.fogFloorZ` (per-level, `rb_mesh_t::fogFloorZ` = lowest open-sky floor) with
  `kFogPoolHeight` = 112; roofed → `ro.z - kEyeAboveFloor` with `kFogIndoorPool` = 18. Both are
  per-frame constants, so the invariant holds. `kFogFloorFallback` was never added.
  **`fogHeightPool()` was NOT split out** — the shipped `fogDensity()` inlines the `exp()`. L4
  shipped without it, so do not extract it for Step 3 there.

The superseded draft that stood here — one per-pixel floor reference derived from the primary
hit, plus a `kFogFloorFallback` const — has been **deleted rather than kept as history**, because
it is code an implementer could copy and it is the exact defect described above. The ledger's
batch 15 holds the record. What shipped:

```glsl
// pt_common.glsl
float fogDensity(vec3 p, float baseZ, float poolH) {
    return kFogBaseDensity * exp(-max(0.0, p.z - baseZ) / poolH);
}

// pathtrace.comp, inside marchFog()'s per-sample loop -- chosen from THIS SAMPLE's open-sky test
float baseZ = openSky ? uintBitsToFloat(pc.fogFloorZ) : (ro.z - kEyeAboveFloor);
float poolH = openSky ? kFogPoolHeight                : kFogIndoorPool;
float sigma = fogDensity(p, baseZ, poolH) * strength * skyExposure;
```

**Why the pool factor should still be its own function.** L4 stops calling `fogDensity()` and builds `sigma`
from two separate terms, but it still needs the height pooling — and a local inside
`fogDensity()`'s body is not visible to any caller. Splitting it out now is what makes L4's
edit a one-liner; do not inline it back.

- [ ] **Step 2: Torch shafts — nearest-few static emitters, no occlusion (Q2 start cheap)**

In `marchFog()`'s loop, after the sky term, add contributions from the **static** slice only. Do
**not** shadow-test every emitter every sample. Pick the nearest few (by distance to the emitter
centroid) and add each as `Le · falloff(dist) · phase · kTorchShaftStrength`:

```glsl
        // Torch shafts: static emitters [0, omniStart) only (INV-2). Nearest-few, no occlusion (Q2).
        uint omniStart = pc.misc4[1];
        const int kTorchTaps = 4;                         // spec §4.4(b): "the nearest few"
        uint  best[kTorchTaps];  float bestD2[kTorchTaps];
        for (int j = 0; j < kTorchTaps; ++j) { best[j] = 0xFFFFFFFFu; bestD2[j] = 1e30; }

        // Pass 1 -- cheap: one dot product per emitter, keep the nearest few.
        for (uint k = 0u; k < omniStart; ++k) {           // consider only static emitters
            vec3  toL = emitterCentroid(k) - p;           // from the Emitters buffer (:52-56)
            float d2  = dot(toL, toL);
            int worst = 0;
            for (int j = 1; j < kTorchTaps; ++j) if (bestD2[j] > bestD2[worst]) worst = j;
            if (d2 < bestD2[worst]) { bestD2[worst] = d2; best[worst] = k; }
        }

        // Pass 2 -- the expensive part (the phase function), only for the few that survived.
        for (int j = 0; j < kTorchTaps; ++j) {
            if (best[j] == 0xFFFFFFFFu) continue;
            vec3  toL     = emitterCentroid(best[j]) - p;
            float falloff = 1.0 / (1.0 + bestD2[j] * kTorchFalloff);
            float ph      = fogPhaseHG(dot(rd, normalize(toL)), kFogAnisotropy);
            Ls += emitterLe(best[j]) * falloff * ph * kTorchShaftStrength;   // NO occlusion ray in v1
        }
```
Add `const float kTorchFalloff` to `pt_common.glsl`. `emitterCentroid`/`emitterLe` = small helpers
reading the record fields (copy the offsets from the existing emitter read you found).

> **Perf risk — read this before building, it may change the shape of the step (Q23).** The two
> passes above cut the *phase* evaluations from `steps × omniStart` down to `steps × 4`, which is
> the saving the spec's "nearest few" is for. But **pass 1 is still `steps × omniStart` distance
> tests** — at ~40 steps and E1M1's static-emitter count that is thousands of iterations per pixel,
> and it may not fit L3's share of the budget on its own. The named fallback is to run the
> selection **once per ray** (before the march loop, from the ray's midpoint) instead of per
> sample, trading a little accuracy on long rays for an `omniStart`-sized scan per pixel rather
> than per sample. **Measure pass 1 alone first**; if it does not fit, take the per-ray form and
> record the deviation in the spec. Do not silently drop back to evaluating every emitter — that
> is strictly worse and contradicts §4.4(b).

- [ ] **Step 3: Build + smoke + tests** (L1 Step 7 commands).

- [ ] **Step 4: Play-test (spec §7 L3)**

**Accept:** fog **settles low** into a floor layer (not a uniform room-fill); a **torch in a dark
room glows** its surrounding air; **dynamic/muzzle/flashlight do NOT scatter** (fire a fireball,
toggle the flashlight — the air must not strobe). Screenshot modes 4 & 6; user sign-off.

- [ ] **Step 5: Commit**

```bash
git add linuxdoom-1.10/shaders/pt_common.glsl linuxdoom-1.10/shaders/pathtrace.comp
git commit -m "DOOM-0011: L3 height pooling + torch shafts (static emitters, no occlusion)"
```

---

## Task L3b — Re-bake the fog-light grid when the map moves (DOOM-0296)

**Goal:** a door that opens mid-play admits its torch's **fog** as well as its light. The
grid `BuildFogLightGrid` bakes at level load currently answers from spawn-state door
heights and is never revisited (spec §4.4's 2026-08-02 amendment; INV-14).

**Files:**
- Modify: `linuxdoom-1.10/r_vulkan.cpp` — three fields on `g`, the arm beside
  `g.clearanceDirty` in `BuildFrameReheight`, the fire block inside `RecordSeepRefresh`,
  two `static const float` constants beside `kSeepEaseTau`.

**Interfaces:**
- Consumes: `RB_UPD_MOVED` from `RB_UpdateMeshHeights` (already the gate
  `g.clearanceDirty` sits behind); `RecordSeepRefresh`'s existing `dt` clock;
  `BuildFogLightGrid()` **unchanged**.
- Produces: nothing new. No shader change, no push-constant lane, no resource (spec §5
  is untouched).

**Existing code to read first:**
- `RecordSeepRefresh` (`r_vulkan.cpp`) — the `dt` clock at the top, the `g.seepDirty`
  re-flood block that **swaps `g.seepField`**, the `g.clearanceDirty` block after it that
  calls `RB_RefreshSunClearance`, and — decisively — the
  `needUpload = needUpload || g.seepEasing || clearanceMoved; if (!needUpload) return;`
  early-out that follows both. **The fire block goes after the clearance block and BEFORE
  that early-out.** See Step 3.
- `BuildFrameReheight` (`r_vulkan.cpp`) — the `if ((upd & RB_UPD_MOVED) && g.rtEnabled)`
  block that already raises `g.clearanceDirty`.
- `RB_RefreshSunClearance` (`r_mesh.c`) — confirm for yourself that it rewrites each
  cell's `fz`/`cz`/`sky`/`solid` from the live sectors. That is what makes a no-flip
  plane move visible to `RB_SeepCellAir`, and it is why the fire block must sit after the
  clearance block and not merely after the re-flood.
- `BuildFogLightGrid` / `UploadFogLightGrid` (`r_vulkan.cpp`) — confirm the upload is safe
  here: it is reached **after** `vkWaitForFences` and **before** the descriptor set is
  bound for the dispatch, and `cells` cannot change within a level, so the buffer is never
  re-created mid-play — **with one exception worth knowing**: if the level-load bake ran
  with no seep field, `UploadFogLightGrid` sized the buffer for zero cells, and the first
  mid-play bake would grow and re-create it. That is safe here (post-fence), but it is the
  one path where the "never re-created" shorthand is untrue.

- [x] **Step 1: State + constants.** Three fields on `g` (`fogLightArmed`,
  `fogLightStill`, `fogLightWait`) and two constants beside `kSeepEaseTau`:
  `kFogLightSettle = 0.15f` seconds of stillness before the bake, and
  `kFogLightMaxWait = 4.0f` seconds after which a never-settling map bakes anyway.
  ⚠ Clear the three fields **only at the level-load site** — `UploadSeepField`, where
  `g.seepDirty` is reset for a new map. **Do NOT clear them at the other
  `g.seepDirty = false;`**, which is the mid-play re-flood at the top of
  `RecordSeepRefresh`: that one fires on every door flip, and clearing there disarms the
  bake on exactly the event that should arm it.

  *Verify:* builds; loading a level prints the L3 line once and no second line follows on
  a still map.

- [x] **Step 2: Arm on plane movement.** In `BuildFrameReheight`, inside the existing
  `RB_UPD_MOVED && g.rtEnabled` block, set `g.fogLightArmed = true; g.fogLightStill = 0;`.
  **Not** behind `RB_SeepOpeningsChanged()` — spec §4.4 D1 gives the reason (a lift that
  changes visibility without flipping an opening is the leak case).
  `g.fogLightWait` is deliberately **not** reset here: it measures how long the bake has
  been owed, and re-arming on every moving frame would make the cap unreachable, which is
  the whole point of the cap.

  *Verify:* a temporary print in the block fires on a door and on a lift; never on a
  still map.

- [x] **Step 3: Fire — placement is the whole task.** Inside `RecordSeepRefresh`, **after
  the clearance block and before `needUpload = needUpload || ...; if (!needUpload) return;`**.
  Both halves of that placement are load-bearing and both were caught by cold-eyes rather
  than by reading:
  - *Before the early-out*, because a settle frame is by definition one where nothing is
    dirty and nothing is easing — so `needUpload` is false and any block after the return
    **never runs at all**. The clearance block's own comment already makes this argument
    for itself; this is the same trap one block later.
  - *After the clearance block*, because that is what refreshes the cell cache on the
    no-flip path (`RB_RefreshSunClearance`). A flip is covered by the re-flood's swap; a
    lift is not.

```c
    if (g.fogLightArmed)
    {
        g.fogLightStill += dt;
        g.fogLightWait  += dt;
        if (g.fogLightStill >= kFogLightSettle)      // planes stopped: the real bake
        {
            BuildFogLightGrid();
            g.fogLightArmed = false;
            g.fogLightStill = g.fogLightWait = 0.0f;
        }
        else if (g.fogLightWait >= kFogLightMaxWait) // never settles: bake, stay armed
        {
            BuildFogLightGrid();
            g.fogLightWait = 0.0f;                   // NOT fogLightArmed -- see below
        }
    }
```

  ⚠ **The cap path must NOT clear the arm.** If it does, a travel longer than
  `kFogLightMaxWait` bakes the half-open state and then stops, making D2's "records dark
  permanently" failure arrive through the escape hatch instead. Leaving the arm set means
  the settle path bakes again once the plane finishes; the cost is one wasted 3.6 ms bake.

  *Verify:* the existing `RB_Vulkan: DOOM-0011 L3 fog lights` line prints **once** per
  door, about a beat after the door stops — not on the frame it cracks.

- [x] **Step 4: Falsify INV-14 — and one clause the printed line cannot carry.** Drive the
  map with throwaway hooks in `P_UpdateSpecials` (xdotool cannot inject into a Wayland
  client; the memory of that trap is why this is written down). The level-load bake always
  prints one L3 line, so **the signal is always a second line**.
  1. **Door open/shut** (`EV_VerticalDoor`) — a second line, `lit` **risen**, and the count
     returning when it shuts. Proves the bake fires.
  2. **Lift between two already-open heights** (`EV_DoPlat`) — a second line must print.
     ⚠ **Check its existence, not the direction of any count.** A flip-keyed build never
     arms, so it prints nothing; and `lit` can legitimately move either way, because the
     bake samples at `fz + RB_FOG_LIGHT_TESTZ`, clamped to mid-column by
     `if (tz > cz - 4.0f) tz = fz + 0.5f * (cz - fz);`, and a rising floor lifts the sample
     as well as the occluder. This is the only fixture that catches the wrong trigger.
  3. **Crusher** (`EV_DoCeiling`, `crushAndRaise`) — a second line every
     `kFogLightMaxWait`, indefinitely. Proves the cap path exists; also the fixture that
     shows the user whether the repeating snap is acceptable (spec §7 L3b).
  4. **Perpetual platform** (`EV_DoPlat`, `perpetualRaise`) — the commoner recurring case,
     and it does **not** use the cap: it waits 3 s at each end, so it settles and bakes
     **twice per cycle**, indefinitely. Same question as the crusher, on a mover far more
     likely to appear in a real map. Count the lines per cycle and judge the snap.
  5. ⚠ **Cache freshness is NOT observable from that line** — `P_CheckSightTrace` reads
     live geometry whatever the cache holds, so a stale-cache bake still moves `lit`, and
     `air` only moves if a 64-unit cell centre happens to fall inside the door sector.
     Check it once, here, with a temporary print inside `BuildFogLightGrid`: for one cell
     known to sit on the lift, print `fz` from `RB_SeepCellAir` beside
     `sectors[n].floorheight / FRACUNIT`. They must agree at bake time. Delete the print
     afterwards; it is a build-time proof of the placement, not a runtime gate.

- [x] **Step 5: Measure the event cost — bake AND upload.** The spec's 3.6 ms is the bake
  alone; its timer stops before `UploadFogLightGrid`'s `memset` + ~225 KB `memcpy` into
  host-coherent (write-combined) memory and its `vkUpdateDescriptorSets`. At level load
  that never mattered; per settled door it does. Move the timer to close after the upload
  (or add a second one), quote bake+upload, and **fold the figure back into spec §4.4's
  command box and §7's L3b row** — `/write-spec` Step 8, not an optional tidy.
  **A verdict, not just a figure: ≤ 6 ms passes** (spec §4.4). Past that the answer is a
  different shape — slice the bake across frames, or scope it — not a faster bake.

- [x] **Step 6: Build + tests + `-rtverify`** (L1 Step 7 commands). `-rtverify` on
  **doom.wad** only: `DOOM-0297` established that doom2's failure is estimator variance,
  not a defect, and until the gate samples a convergence slope it is a doom.wad-only gate.

- [x] **Step 7: Prove the still map is untouched.** `-shotcompare` must pass — it is an
  **MAE gate, not a bit-identity one** (`kGoldenMAE = 3.0` over a 640-px longest edge,
  `r_vulkan.cpp`), so the claim is "unchanged within the golden bar", and the same-build
  pair is the noise floor to read it against. Nothing arms without `RB_UPD_MOVED`, so the
  mechanism is inert on a map where nothing moves. (Same proof DOOM-0281 shipped with.)

- [ ] **Step 8: Visual A/B.** *(NOT RUN 2026-08-02 — it needs the throwaway plane-driving
  hook, which was removed after Step 4, and a door that actually reveals a torch. The
  numeric proof of effect is Step 4's `449 → 454 lit` on the door and `449 → 353` on the
  lift; the look itself goes to the user's play-test.)* Two `-devshot` captures through an opened door — one on
  this build, one with the fire block disabled — and report the changed-pixel count.
  **Not `-shotverify`**, which pins a canonical config and would photograph the same
  frame for both halves.

- [ ] **Step 9: Play-test (spec §7 L3b), then commit.**

---

## Task L4 — Area profiles + colour: goo tint, hell haze, medium tint

> **SHIPPED 2026-08-03 (`a63f16e`), built from DOOM-0310 §4.1 and not from the snippets below.**
> `fogHeightPool()` does not exist, so nothing below that calls it is to be built.
>
> ⚠ **THREE STEPS BELOW ARE STALE — checked against HEAD 2026-08-03. The contract is now
> [`DOOM-0310-fog-density-fields.md`](DOOM-0310-fog-density-fields.md); where the two
> disagree, DOOM-0310 wins.** This task was written before L1e and before the 2026-08-03 tint
> decision, and following it verbatim produces a defect or a broken build:
>
> 1. **Step 4's `sigma` line predates L1e** — no floor addend, and `pool` as a separate
>    factor. **Use DOOM-0310 §4.1's L4 line**, which distributes `strength` onto the new term
>    so an empty profile sum stays bit-identical.
> 2. **Step 4 says to tint the torch term as well.** Superseded: **a torch shaft is NOT tinted
>    by the medium** (user, 2026-08-03). Sky term only — DOOM-0310 §4.6 sites the multiply.
> 3. **Step 4 says `fogDensity()` "loses its last caller here — delete it".** False against
>    shipped code, which still calls `fogDensity(p, baseZ, poolH)`. L3 shipped differently from
>    what this plan anticipated. Do **not** delete it, and do **not** extract
>    `fogHeightPool()` — that extraction never happened and is not needed.
>
> **Steps 1, 2, 3 and the `FogHit` widening are good and already reviewed** (loop 9 of the
> parent's campaign caught two CRITICALs in them, both folded in — see the two bold warnings
> in Step 4). One correction to the widening: this plan says `mc` is "already in scope at
> both" call sites. **It is not** — `MatCtrl mc = ctrl[id];` appears at neither
> `FogHit(hitP, n, uint(flags))` site, so the `MatCtrl` has to be fetched or the flags
> threaded there. Budget for it.

**Goal:** Colour the fog by area — **green in goo rooms** (primary-hit liquid flag), **faint red
haze on hell levels** (a new per-level flag crossing the thread seam), with shaft colour =
light × medium tint.

**Files:**
- Modify: `r_mesh.h` (add `rb_view_t.hazeDensity`)
- Modify: `r_backend.c` (compute the hell flag → `view.hazeDensity`)
- Modify: `r_vulkan.cpp` (write `g.lastView.hazeDensity` bit-cast into `misc6.w`)
- Modify: `shaders/pathtrace.comp` (`marchFog()`: pick profile, apply `mediumTint`, add haze)

**Interfaces:**
- Consumes: `MatCtrl.flags` via a **new `FogHit.ctrlFlags` field this task adds** (Step 4 — the
  liquid bit is *not* in `FogHit.matFlags`, which carries per-vertex flags); `LIQUID_NUKAGE = 8u`
  (`pathtrace.comp:472`, mirroring `RB_FLAG_LIQUID_NUKAGE` in `rb_materials.h:17`);
  `kGooTint`, `kHellTint`; `misc6.w` (haze density, bit-cast float).
- Produces: final coloured `inscatter`, plus the widened `FogHit` struct. Nothing later consumes
  new interfaces.

**Existing code to read first:**
- `r_mesh.h:265-273` — `rb_view_t` (`x,y,z,angle,extralight,skytexnum`); add the field here.
- `r_backend.c:181` — `view.skytexnum = skytexture;` — compute the hell flag beside it (this brings
  `gameepisode`/`gamemap` into scope; they are C globals in the doom source).
- `r_vulkan.cpp` `RecordRtTrace` — the `misc6` write block (`misc6[1]=rb_wet; misc6[2]=0; misc6[3]=0;`).
  Mirror the `misc6[0]` ripple bit-cast (`std::memcpy(&pc.misc6[0], &rippleSec, sizeof(float))`)
  for `misc6[3]`.
- `rb_materials.h:17` — `RB_FLAG_LIQUID_NUKAGE`; `r_vulkan.cpp` `FlagLiquidFlats` (how the
  flag is set on a flat) — confirms the flag reaches the primary-hit material.

- [x] **Step 1: Add the `rb_view_t` field**

In `r_mesh.h` (`:265-273`), add after `skytexnum`:
```c
    float hazeDensity;   /* DOOM-0011: hell-level global haze; 0 on non-hell levels */
```

- [x] **Step 2: Compute the hell flag in `r_backend.c`**

Beside `view.skytexnum = skytexture;` (`:181`), apply the spec's concrete v1 rule (§4.5):
```c
    /* DOOM-0011: hell haze — Inferno (E>=3), DOOM-II hell run (map>=20), or a fire/hell sky. */
    boolean hell = ((gamemode == registered || gamemode == retail) && gameepisode >= 3)
                || (gamemode == commercial && gamemap  >= 20);
    /* Name the two DOOM-1 modes, do NOT write `gamemode != commercial`. GameMode_t is
       { shareware, registered, commercial, retail, indetermined } (doomdef.h), so `!= commercial`
       also admits shareware and the no-IWAD `indetermined` state. It is inert today — shareware
       ships Episode 1 only — but it is not the rule spec §4.5 states, and a wider IWAD would
       diverge silently. */
    /* (Optional: OR in a fire-sky texture test if skytexture names a hell sky.) */
    view.hazeDensity = hell ? kHazeDensityDefault : 0.0f;
```
Add `kHazeDensityDefault` as a small file-scope const in `r_backend.c` (tune-on-hardware; start
subtle). Confirm `gamemode`/`gameepisode`/`gamemap` are declared (they are DOOM globals — include
the header that already declares them if `r_backend.c` doesn't see them).

- [x] **Step 3: Write `hazeDensity` into `misc6.w`**

In `r_vulkan.cpp`, at the `misc6` block in `RecordRtTrace`, replace `pc.misc6[3] = 0u;` with the bit-cast
(mirroring the `misc6[0]` ripple pattern):
```cpp
    float haze = g.lastView.hazeDensity;           // DOOM-0011: hell haze -> misc6.w (bit-cast float)
    //   `g.lastView`, NOT a bare `view` -- RecordRtTrace() takes no rb_view_t parameter. Every
    //   other per-frame field in this function reads off g.lastView (g.lastView.angle, .x,
    //   .extralight, a few lines above). A bare `view` does not compile here.
    std::memcpy(&pc.misc6[3], &haze, sizeof(float));
```

- [x] **Step 4: Apply profiles + tint in `marchFog()`**

**First, widen `FogHit` — the liquid bit is not in `matFlags`.** `FogHit.matFlags` is filled at both
call sites from the per-**vertex** flags word (`FogHit fh = FogHit(hitP, n, uint(flags));`), whose
live bits are `FLAG_FLAT`/`FLAG_MASKED`/`FLAG_EMISSIVE` and friends (`pt_common.glsl:20-22`). The
liquid bit lives somewhere else entirely: `LIQUID_NUKAGE = 8u` is a **`MatCtrl.flags`** bit
(`pathtrace.comp:472`, read via `isNukage(mc)`). Testing `h.matFlags` for it would be testing an
unrelated vertex bit — the goo branch would never run, and L4's own acceptance criterion ("a goo
room fills green") would fail with no compile error to warn you. So:

1. Add a field: `struct FogHit { vec3 hitP; vec3 gnormal; uint matFlags; uint ctrlFlags; };`
2. Fill it at **both** call sites — `FogHit fh = FogHit(hitP, n, uint(flags), mc.flags);`. `mc`
   (`MatCtrl mc = ctrl[id];`) is already in scope at both; grep to confirm before editing.

Then read the profile from the primary hit + haze, set `mediumTint` and a density multiplier, add
the global haze to base density, and multiply every `Ls` contribution by `mediumTint`:

```glsl
    // Profile select (§4.5): default clear; goo if primary hit is liquid nukage; hell haze global.
    vec3  mediumTint = vec3(1.0);
    float areaMult   = 0.0;                                   // spec §4.5: clear = 0, goo = 1.0
    float haze       = uintBitsToFloat(pc.misc6[3]);          // hell haze (0 on non-hell)
    if ((h.ctrlFlags & LIQUID_NUKAGE) != 0u) {                // MatCtrl bit, NOT h.matFlags
        mediumTint = kGooTint;
        areaMult   = 1.0;
    }
    if (haze > 0.0) {
        mediumTint *= kHellTint;                              // tints MULTIPLY (spec §4.5)
    }
```
- **Split the `sigma` line — this is the step that discharges L1b's standing note and spec
  INV-9, and it is easy to miss because the obvious edit (folding into `fogDensity`'s return)
  does NOT do it.** The L1/L1b call site is
  `float sigma = fogDensity(p) * strength * skyExposure;` — everything it returns gets
  multiplied by `skyExposure`. Since goo and hell rooms are **roofed**,
  `skyExposure = kIndoorFogScale ≈ 0.05` there, so folding the profile density into
  `fogDensity` would crush it to ~5 % of intent and every goo/hell interior would lose the
  fog L4 exists to tint. The play-test could still pass *weakly* (a thin green tint), which
  is why this needs a code-level check, not an eyeball. Write the split form instead:

```glsl
        // spec §4.3b sigma_final: skyExposure gates the SKY-SOURCED term ONLY (INV-9).
        // Loop body -- `p` and `skyExposure` are per-sample, so this goes INSIDE marchFog's for
        // loop, replacing the old sigma line. (8-space fencing = loop body, as elsewhere here.)
        float pool      = fogHeightPool(p, baseZ, poolH); // extract it from fogDensity() first --
                                                         // L3 shipped it inlined (see L3 Step 1).
                                                         // baseZ/poolH are marchFog's per-sample
                                                         // open-sky choice, NOT a per-pixel floorZ
        float skySigma  = kFogBaseDensity * skyExposure;  // outdoor haze, gated
        float areaSigma = (kAreaDensity * areaMult) + haze; // profiles, NOT gated
        float sigma     = (skySigma + areaSigma) * pool * wisp(p, t_s) * strength;
    //   `areaMult` comes from the profile-select block above (spec §4.5's per-profile weight).
    //   `baseZ`/`poolH` and `t_s` are all already local to `marchFog()`'s loop -- the first two
    //              from L3 Step 1's per-sample open-sky choice, `t_s` from L1c Step 3. Nothing
    //              new to plumb. There is no per-pixel `floorZ`; do not reintroduce one.
    //   `wisp`     is a FUNCTION (L1c Step 3), so it must be called: `wisp(p, t_s)`. The bare
    //              identifier is not a value and will not compile. If L4 is somehow reached
    //              without L1c, substitute the literal `1.0` -- keeping the factor in place is
    //              what makes L1c a one-line edit later.
```
- **`fogDensity()` loses its last caller here.** Once `sigma` is built from the split terms,
  grep for `fogDensity(` — if nothing else calls it, delete it in this same commit rather than
  leaving a dead helper. `fogHeightPool()` is what the line above calls — extract it out of the
  shipped `fogDensity()`, which currently inlines the same `exp()`.
- **Verify by construction, not by eye:** with `rb_fog` on, a goo room under a solid roof
  must show green fog at a density independent of `kIndoorFogScale` — temporarily setting
  `kIndoorFogScale = 0` must NOT remove the goo pool. If it does, the split did not land.
- Multiply the sky term **and** each torch term by `mediumTint` (colour = light × medium): so
  L2's `Ls += kFogColor * kSkyShaftStrength * ph;` becomes
  `Ls += kFogColor * kSkyShaftStrength * ph * mediumTint;`, and likewise for each torch term.
- Add `const float kAreaDensity` (start `0.0020`) to `pt_common.glsl`. The spec's §5 inventory
  names **`kAreaDensity`** — there is no `kGooDensityMul`.

- [x] **Step 5: Build + smoke + tests** (L1 Step 7 commands).

- [ ] **Step 6: Play-test (spec §7 L4 — needs two levels)**

**Accept:** a **goo room fills green and pools low**; a **hell level (E3M1) gains a faint red
haze** while **E1M1 does not** (the concrete rule is checkable); a **torch shaft reads
warm-through-green** in goo; clear levels stay neutral. Warp to E1M1 (goo room, no haze) and E3M1
(haze). Screenshot; user sign-off.

- [x] **Step 7: Commit**

```bash
git add linuxdoom-1.10/r_mesh.h linuxdoom-1.10/r_backend.c linuxdoom-1.10/r_vulkan.cpp \
        linuxdoom-1.10/shaders/pathtrace.comp linuxdoom-1.10/shaders/pt_common.glsl
git commit -m "DOOM-0011: L4 area profiles + colour — goo tint, hell haze, medium tint"
```

---

## Task L5 — Denoise / quality pass: position-guided upsample, dither + phase tune

**Goal:** Make the fog **smooth, not grainy or crawling** in a slow pan, holding shaft shape. Swap
L1's plain-bilinear upsample for a **position-guided bilateral** one, with the sky-seam bilinear
fallback; tune dither, phase, anisotropy.

**Files:**
- Modify: `shaders/svgf_composite.comp` (plain bilinear → the position-guided `fetchFog`; SHIPPED)
- Modify: `shaders/pathtrace.comp` / `pt_common.glsl` (dither + `kFogAnisotropy` tuning only)

**Interfaces:**
- Consumes: the fog image (L1), the gbuffer **world position** (`gpos`, already read in
  `svgf_composite.comp`), the sky sentinel `gp.w < 0.0` (`:66`).
- Produces: the final upsampled fog fetch used by both composite branches. No new interfaces.

**Existing code to read first:**
- `svgf_composite.comp:93` — the `gp.w < 0.0` sky sentinel; `:53-66` — `fetchFogBilinearPlain`'s
  four-texel load (the bilateral guide + the
  fallback trigger).
- `r_vulkan.cpp` `RecordRtTrace` — the a-trous passes (the **escalation** path, Q6, only if bilateral crawls).

- [x] **Step 1: Position-guided bilateral upsample** — **SHIPPED 2026-07-27**, pulled forward because the artifact it fixes was reported from hardware: a fringe about one fog texel wide hugging every silhouette, measured at ~13-16 display pixels on a 50 %-render-scale frame. The shipped `fetchFog()` follows the sketch below, plus the one detail the sketch left as `...`: taps whose own gbuffer texel is sky are skipped, and if all four are skipped it falls back rather than dividing by zero.

**There is no depth buffer to guide this with — use the world position that is already there.**
`gpos` holds the primary hit's **world position** in `gp.xyz`; `gp.w` is the **material id**
(`uint id = uint(gp.w + 0.5);` on the surface branch), with `gp.w < 0.0` as the sky sentinel. A
weight built from `gp.w` would be comparing material ids, which is meaningless. Guiding on
`gp.xyz` needs no new image and no new push-constant lane.

Replace the plain bilinear with a bilateral fetch: for each of the four half-res fog texels around
`p`, read the gbuffer at **that texel's own full-res pixel** (`imageLoad(gpos[pc.misc.x], q * 2)`) and
weight it by how far its hit point sits from the centre pixel's, so a shaft against a near wall
doesn't bleed onto far geometry. **At sky pixels** (`gp.w < 0.0`, §4.6) there is no hit point to
compare → **fall back to plain bilinear** there, keeping the shaft-against-sky reconstruction
smooth:

```glsl
// First rename the shipped `fetchFogBilinear` to `fetchFogBilinearPlain`, body unchanged --
// it becomes the fallback. `fetchFog` below is the new entry point both branches call.
//
// kFogDepthSigma is declared HERE, in svgf_composite.comp -- NOT in pt_common.glsl, which this
// shader does not include (only formulas.glsl + pbr_neutral_tonemap.glsl). Spec 4.6a leans on
// that same limitation to justify computing the sky fog in the megakernel; putting this const
// in pt_common.glsl walks straight into it.
const float kFogDepthSigma = 256.0;   // world (DOOM) units; tune -- see the note below

vec4 fetchFog(ivec2 p, vec4 gpFull) {
    if (gpFull.w < 0.0) return fetchFogBilinearPlain(p);   // sky seam: no guide (§4.6)
    // else: 4-tap bilateral over the half-res fog target,
    //   weight_i = bilinear_i * exp(-length(hit_i - gpFull.xyz) / kFogDepthSigma)
    //   where hit_i = imageLoad(gpos[pc.misc.x], q_i * 2).xyz
    //   `pc.misc.x` -- NOT `cur`. `cur` is a local inside main(); this function sits above main()
    //   like fetchFogBilinear does, so it cannot see it. Do NOT "fix" a compile error here by
    //   hardcoding gpos[0] -- that reads the wrong half of the double-buffered gbuffer.
    // Skip any neighbour that is itself sky (its own gp.w < 0.0). If all four are skipped,
    // return fetchFogBilinearPlain(p) so the fetch always yields something.
    ...
}
```
`kFogDepthSigma` is a **distance in world (DOOM) units**, not a depth ratio: start near a room
width and tune down until fog stops bleeding across a near/far edge. Wire both composite branches
to `fetchFog(p, gp)` — pass the whole `gp`, not `gp.w`.

**DONE:** the shipped comment above the (now renamed) `fetchFogBilinearPlain` said "Depth-guided
(bilateral) upsample arrives at L5 (Q6)", written before the guide moved to world position. It now
reads "Position-guided", changed in the same edit as the rename.

> **Verified by compiler, 2026-07-26.** This step was reconstructed into the real
> `svgf_composite.comp` — rename, the new const, `fetchFog()` written out in full, and **both**
> call sites wired — and compiled with `glslangValidator -V`: clean. The two defects this check
> caught (`gpos[cur]`, and the const in `pt_common.glsl`) are fixed above.

- [x] **Step 2: Tune dither + phase (look only)** — **no change made, and that is the result.**
  This step is conditional ("*if* shafts read busy or band"), and the condition did not fire. The
  2026-08-05 look call put fog-off / Low / High captures at three E1M1 fixtures in front of the
  user; no banding, dither crawl or busy-shaft complaint came back, and the density was signed off
  as-is ("I like 2 a lot" — the leave-it-alone option). `kFogAnisotropy`, `kFogSteps` and the L1
  hash therefore all stand unchanged. The one defect the call DID surface is about liquids, not
  dither, and is filed as **DOOM-0330**.

- [x] **Step 3: Build + smoke + tests** (L1 Step 7 commands) — green 2026-08-05: clean `make`,
  `make test` all suites passed, `-rtverify` PASS.

- [x] **Step 4: Play-test (spec §7 L5)** — done 2026-08-05 as a captured look call rather than a
  live play-test (stills at three fixtures, fog off / Low / High, monsters frozen and the player
  invulnerable so each pair shows the identical scene). Density signed off; smoothness raised no
  finding; DOOM-0330 filed. No escalation to the a-trous route (Q6) was needed.

**Accept:** fog is **smooth**, not grainy or crawling, in a **slow pan**; shafts **hold their
shape** (no swimming edges). Do a slow orbit in the goo room and at a sky shaft. If it **crawls**,
escalate to routing the fog channel through the a-trous passes (`r_vulkan.cpp` `RecordRtTrace`, Q6) — note
that decision in the commit. Screenshot; user sign-off.

- [ ] **Step 5: Commit**

```bash
git add linuxdoom-1.10/shaders/svgf_composite.comp linuxdoom-1.10/shaders/pathtrace.comp \
        linuxdoom-1.10/shaders/pt_common.glsl
git commit -m "DOOM-0011: L5 denoise pass — position-guided fog upsample + dither/phase tune"
```

---

## Task L6 — Runtime dial + menu + hotkey + profiler + perf gate (the objective gate)

**Goal:** Wire the user-facing controls, add a GPU-timer slot for the fog pass, and **pass the
objective gates**: `-rtverify` green, `-shotcompare` golden re-blessed (if on-by-default), and
**≤ 15 % present-total** vs fog-off (spec §6, 2026-07-25). This task carries the *formal*
gate; the earlier layers carry their own measured spot-checks.

**Files:**
- Modify: `r_vulkan.cpp` (`rb_fog` extern; `misc6.z` write; profiler `queryCount`+resets+readback;
  DOOM-0208 canonical-config pin)
- Modify: `m_misc.c` (`rt_fog` config default)
- Modify: `m_menu.c` (two menu rows, `M_ChangeFog`, `fogNames[]`, draw/label/value sites)
- Modify: `i_video.c` (`;` hotkey)

**Interfaces:**
- Consumes: `misc6.z` (already read by the shaders since L1 as `pc.misc6[2]`); the DOOM-0208 arm
  block (`r_vulkan.cpp` `RB_Vulkan_Present`).
- Produces: the shipped `rb_fog` dial (0..3) driving all fog cost.

**Existing code to read first:**
- `r_vulkan.cpp` `rb_wet` — `extern "C" { int rb_wet = 1; }` (place `rb_fog` beside it).
- `r_vulkan.cpp` `RecordRtTrace` — `pc.misc6[1] = rb_wet ? 1u : 0u;` (place the `rb_fog` write beside it).
- `r_vulkan.cpp` `RB_Vulkan_Present` — DOOM-0208 canonical-config arm block (`rb_fog` pinned there since 2026-07-26).
- `r_vulkan.cpp` `queryCount = 8` in `CreateCommandsAndSync` (profiler pool, full — fog takes slot 8, so it becomes
  `9`); the two resets in `RecordRtTrace` and `RB_Vulkan_Present` (both hardcode `0, 8`); the readbacks in `RB_Vulkan_Present` — the four sites to widen for the fog timer slot.
- `m_misc.c:274` — `{"rt_wet", &rb_wet, 1}` config row; `rt_fog` already added at `:275`.
- `m_menu.c` — the `rb_detile` multi-value pattern to clone: `effects_e`/`videoitem_e` enums
  (`:501-510`/`:543-565`), `EffectsMenu[]`/`VideoMenu[]` (`:512-520`/`:567-588`),
  `M_DrawEffectsMenu` `"De-tile:"`+`detileNames[]` row (`:1474-1476`), `videoLabels[]` (`:1500`),
  `M_VideoCrispValue` `case vid_detile:` (`:1567`), `M_ChangeDetile`.
- `i_video.c:412-487` — the toggle-key block (`]`/`[`/`'`/`~`/`` ` ``/`` \ ``); `;` (`SDLK_SEMICOLON`)
  was free and now carries the fog dial. **The GPU profiler is `` \ `` (backslash)** — `` ` ``/`~`
  is the RT view cycle, a different key (spec §6).

- [x] **Step 1: `rb_fog` extern + config + push write** — DONE EARLY in commit `f8c6b1f`
  (pulled forward so L1–L5 are viewable). Remaining here: **only the DOOM-0208 canonical-config
  pin** (`r_vulkan.cpp` arm block in `RB_Vulkan_Present`) — add `rb_fog` beside `rb_detile=2, rb_filth=1,
  rb_wet=1`.
  *(original step, done except the pin:)*

- `r_vulkan.cpp` beside `rb_wet`: `extern "C" { int rb_fog = 1; }`
  (subtle "Low" on by default — matches `rb_wet=1`/`rb_filth=1`/`rb_detile=2`; **Q10** — flip to
  `0` if review prefers off-by-default; if `0`, skip the golden re-bless in Step 6).
- `m_misc.c` beside `rt_wet` (`:270`): `{"rt_fog", &rb_fog, 1}` (match the `rb_fog` default).
- `r_vulkan.cpp` beside `misc6[1]` in `RecordRtTrace`: `pc.misc6[2] = (uint)rb_fog;` (replaces the `= 0u`).
- `r_vulkan.cpp` DOOM-0208 arm block (`RB_Vulkan_Present`): **DONE** (2026-07-26 debt sweep added
  `rb_fog = 1;` to the pin). What remains owed is the golden **re-bless** with fog on.
  Historical intent: pin `rb_fog` to its shipped default alongside
  `rb_detile=2, rb_filth=1, rb_wet=1`.

- [x] **Step 2: Menu rows (seven edits + name table — clone `rb_detile`, place like `rb_wet`)**

> **This step may land early as DOOM-0266.** That item splits the fog row out of this task,
> because the `;`-key dial is user-facing *today* and defaults to **on**, while `EffectsMenu[]`
> carries six rows and no fog row — the invisible-toggle problem DOOM-0205 exists to prevent.
> If DOOM-0266 ships first, **tick this step rather than adding the row twice**, and check its
> work against the seven-edit list below: leaving one edit short is the failure this step's own
> history records.

**DONE 2026-07-27 (DOOM-0266)** — all seven landed together; the list is kept as the record of
what "add a menu row" actually costs in this codebase. Per spec §5, adding only the menuitem
arrays ships a blank row:
1. `ef_fog` in `effects_e`, `vid_fog` in `videoitem_e`.
2. Row in `EffectsMenu[]` and `VideoMenu[]`, both bound to `M_ChangeFog`.
3. `M_DrawEffectsMenu`: a `"Volumetric fog:"` label + `fogNames[rb_fog]` value keyed on `ef_fog`
   (mirror the `"De-tile:"` row, **not** the boolean `"Wet liquid:"`).
4. `videoLabels[]` entry for `vid_fog`.
5. `M_VideoCrispValue`: `case vid_fog: return fogNames[rb_fog];` (mirror `case vid_detile:`).
6. `M_ChangeFog` mirroring `M_ChangeDetile` (`rb_fog = (rb_fog + 1) % 4;`), plus the name table
   `char fogNames[4][6] = {"Off","Low","Med","High"};` — spec §5 pins the **fixed 2-D form**
   matching `detileNames` (`char detileNames[3][7]`, `m_menu.c:1229`), **not** a `const char*[]`.
7. **Forward declaration** `void M_ChangeFog(int choice);` beside `void M_ChangeWet(int choice);`
   (`m_menu.c:224`). Without it the menuitem arrays reference an undeclared function and the file
   does not compile.

- [x] **Step 3: `;` hotkey** — DONE EARLY in commit `f8c6b1f` (`SDLK_SEMICOLON` cycles
  Off/Low/Med/High in `i_video.c`, mirroring the `]`/`[`/`'` toggles). Nothing left here.

- [x] **Step 4: Profiler slot for the fog pass** — **NOT APPLICABLE, closed 2026-08-05.**
  There is no fog pass to time. Every `vkCmdWriteTimestamp` in the file brackets a whole GPU
  **dispatch or render pass** (in `r_vulkan.cpp` `RecordRtTrace` and
  `RB_Vulkan_Present`), and fog is not one: it is `marchFog()` running **inside** the megakernel
  (`pathtrace.comp:1078`, called at `:1604`/`:1739`), with its upsample **inside**
  `svgf_composite.comp`. A timestamp cannot bracket a function call inside a compute shader, so a
  9th query slot would measure nothing. Making one would mean splitting fog into its own dispatch
  — re-marching rays the megakernel has already traced — which is a large architectural change
  in service of a measurement, and the plan never asked for that.

  **The substitute is the honest measurement, and it is what Step 7 uses:** A/B the existing
  `megakernel` slot with the `;` dial. It isolates fog exactly, because `rb_fog == 0` skips the
  whole march (INV-8). Measured this way on E1M1's open-sky pool: megakernel 13.02 ms fog-off vs
  14.69 ms at Low = **fog costs 1.67 ms of GPU**, against a run-to-run spread of 0.06 ms across
  the three fog-on levels. No code change, and no seven-site edit to get wrong.

  *(The original step is kept below as the record of what it would have cost, and because the
  seven-site count is still correct should the profiler ever gain a genuinely separate pass.)*

The number **8 is hardcoded in seven places**, not three. Every one moves together, or the readback
writes past the end of a stack array — a stack overflow that will not announce itself as one:

| Site | Now | Becomes |
|---|---|---|
| `queryCount` (`r_vulkan.cpp` `CreateCommandsAndSync`) | `8` | `9` — fog takes slot 8 |
| both `vkCmdResetQueryPool` calls (`RecordRtTrace`, `RB_Vulkan_Present`) | `0, 8` | `0, 9` |
| `uint64_t ts[8]` (`RB_Vulkan_Present`) | fixed array | `ts[9]` — **`vkGetQueryPoolResults` writes `nq * 8` bytes into it** |
| `uint32_t nq = g.profRasterFrame ? 6u : 8u;` (`RB_Vulkan_Present`) | `8u` | `9u` on the **non-raster** branch only |
| `double profMs[8]` (`VulkanState`) | all 8 slots already assigned | `profMs[9]`, fog in slot 8 |
| the reset loop `for (int pi = 0; pi < 8; ...)` (`RB_Vulkan_Present`) | `8` | `9` |
| the printf format + accumulation lines | 8 fields | add the `fog` field |

Then wrap the fog compute with begin/end timestamps and label it `fog` in the `` \ `` overlay.
Grep `\b8\b` around the profiler block before declaring this done — the array sizes are the ones
that bite, because they compile silently. (Contained change, done **with** the perf pass — never
silently skipped, §6.)

- [ ] **Step 5: Build + smoke + tests + toggle test**

```bash
make -C linuxdoom-1.10 -j"$(nproc)" && make -C linuxdoom-1.10 test
SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
  ./linuxdoom-1.10/linux/linuxxdoom -iwad wads/doom.wad -warp 1 1 -bootsmoke 105
```
Then on hardware: the `;` key and both menu rows flip **Off→Low→Med→High** cleanly; `rb_fog==0`
visibly removes all fog (proves the gate). Expected: green + `bootsmoke: ... OK`.

- [~] **Step 6: `-rtverify` (must be green) + `-shotcompare` golden** — rtverify **PASS**
  2026-08-05; the golden re-bless is **deliberately HELD**.

  `-rtverify` (release build, `-warp 1 1`): INV-6 direct-light rel-MSE **0.2059 %** against a
  0.50 % bar, white-furnace max deviation **0.000000**. Both PASS, unchanged by fog — as expected,
  the fog lanes sit beyond the 184-byte prefix.

  `-shotcompare` currently **FAILs at mae 27.022** (bar 3.0, 640×360) — *by construction*, not by
  regression: the committed golden was blessed 2026-07-23 (`61677aa`) and predates fog entirely.
  `r_vulkan.cpp` `kGoldenMAE` (in the `-shotcompare` block) says so in the source. Re-blessing is the documented fix (delete the
  golden, re-run `-shotcompare`, which bootstraps a fresh downscaled one).

  **It is held on DOOM-0330.** Re-blessing now would bake the flat-green distant pool the user
  photographed on 2026-08-05 into the very reference image every future change is gated against —
  the gate would then defend the defect. Re-bless once DOOM-0330 lands, in the same commit.

*(original step text follows)*

```bash
# INV-6 RT self-test — fog lanes sit beyond the 184-byte -rtverify prefix, so this must PASS unchanged:
./linuxdoom-1.10/linux/linuxxdoom -iwad wads/doom.wad -rtverify        # expect: PASS
```
`-shotcompare` (DOOM-0208, config-independent): if fog ships **on-by-default** (`rb_fog=1`),
**re-bless** the golden **with** subtle fog (the canonical pin from Step 1 now includes `rb_fog`),
exactly as DOOM-0183 re-blessed for wet — the gate then guards the fog *look*. If fog ships
**off-by-default**, leave the golden untouched (fog-off is byte-identical, INV-8). Run
`-shotcompare` and confirm it matches the (re-blessed) golden.

- [x] **Step 7: Perf gate — ≤ 15 % present-total (the pass/fail)** — **PASS, measured 2026-08-05.**

| `rt_fog` | present-total | megakernel | fps | vs off |
|---|---|---|---|---|
| 0 (off) | 23.28 ms | 13.02 ms | 42.1 | — |
| 1 Low (**shipped default**) | 25.23 ms | 14.69 ms | 39.0 | **+8.4 %** |
| 2 Med | 25.19 ms | 14.71 ms | 39.0 | +8.2 % |
| 3 High | 25.17 ms | 14.67 ms | 39.1 | +8.1 % |

  RX 6600, Ultra RT, 50 % render scale, HD art loaded (`HD load done - 18 material(s)`), E1M1
  open-sky nukage pool via `-warpto 1831 -3254 90` — goo, sky and shaft path all in one frame.
  16 s per run, first 3 profiler samples dropped for GI bake / HD upload / TAAU settle.
  **+8.4 % against a ≤ 15 % bar.** The 60 FPS floor does not bind (§6's 2026-07-25 relaxation).

  **Finding worth carrying: the dial costs the same at every level** (0.06 ms spread across
  Low/Med/High, far under the 1.95 ms fog delta). `fogStrengthScale` scales *density*
  (0.35/0.65/1.0, `pt_common.glsl:386`), while `kFogSteps` stays 24 — so the march does identical
  work whatever the setting. Consequences: any fog-on level is the worst case for perf, so there
  is no cheap-mode lever here; and if §6 ever needs a saving, `kFogSteps` is the knob, not the dial.

  **Harness note (cost a wasted measurement set):** `-bootsmoke` **pins `RB_CLASSIC`**
  (`d_main.c:411-412`) so CI can boot on a GPU-less runner. A `-bootsmoke` "profiling" run
  therefore measures the 1993 software renderer and reports **zero** profiler samples. Use a
  timed run (`timeout -s TERM 16`) instead. Pair it with `-inspect -freeze` (a `DEV=1` build):
  the fixture is a nukage floor, so without god mode the player takes damage and dies mid-run,
  and frozen monsters keep both halves of the A/B looking at the same scene.

*(original step text follows)*

Per spec §6: average the `` \ `` **backslash** profiler **present-total (ms, not FPS)** over a fixed ~10 s walk
of the **E1M1 green-goo room** (with a sky-hole/doorway in view for shafts), **RT-on, 50 % render
scale**, `rb_fog` **off then on** (same-walk A/B, tee the run log —
`/tmp/doom-ants-run.log`). **Pass:** fog adds **≤ 15 % to present-total** vs the fog-off baseline (spec §6, 2026-07-25);
the goo room is not materially worse than its existing ~40 FPS. **The 60 FPS floor does NOT
bind here:** the spec's 2026-07-25 amendment relaxed it for RT-engaged scenes (the user was
shown the `~45 → ~39 FPS` trade and accepted it), and `docs/standards/performance.md` names
DOOM-0011 §6 as the worked example of that relaxation. The floor still binds Classic and the
raster path, which this feature does not touch (INV-7).

**If it fails**, pull levers in order (§6), re-measure after each: reduce `kFogSteps`; add the
nearest-~4 emitter pruning (L3 note) / drop the emitter loop cost; tighten `kFogMaxDist`; make
mode 4 half-res too (Q4). Do **not** ship over the gate.

- [ ] **Step 8: Commit + flip roadmap + changelog**

```bash
git add linuxdoom-1.10/r_vulkan.cpp linuxdoom-1.10/m_misc.c linuxdoom-1.10/m_menu.c \
        linuxdoom-1.10/i_video.c
git commit -m "DOOM-0011: L6 rb_fog dial + menu + ; key + profiler slot + perf gate"
```
Then flip `DOOM-0011` 🚧→✅ in `ROADMAP.md`, add a `CHANGELOG.md` entry, and (public repo) push.
Update the memory file `doom-0011-volumetrics-design.md` to "shipped".

---

## Self-review (checked against the spec)

**Spec coverage** — COMPLETE as of 2026-07-26, when L1c and L1d were written. §4.3b (the Silent
Hill 2 look) → **L1c**; §4.3a's 2026-07-25 seep amendment → **L1d**; §5's two new sampled images
+ the transform UBO + the set-0 plumbing → **L1c** (noise volume, plumbing) + **L1d** (field, UBO).
The rest:
- §4.1 hook / `FogHit` → L1 (struct + call sites, both modes). §4.2 march (steps, dither,
  early-out, HG) → L1 (march) + L2 (phase) + L5 (dither tune). §4.3 density/pooling/colour → L3
  (pooling) + L4 (tint). §4.4 sky shafts (`kSunDir`, one ray, no-sky case) → L2; torch shafts
  (static slice, nearest-few, no occlusion) → L3. §4.5 profiles (clear/goo/hell, the concrete hell
  rule) → L4. §4.6 half-res + per-mode composite + sky-seam bilinear fallback → L1 (skeleton +
  fallback) + L5 (position-guided bilateral). §5 data (fog image + bindings, `misc6.z/.w`, `rb_view_t` field,
  `rb_fog`, seven menu edits, `;` key) → L1 (image) + L4 (`rb_view_t`/`misc6.w`) + L6 (dial/menu/key).
  §6 perf (profiler slot + ≤ 15 % gate) → L6. §8 **INV-1..12** → Global Constraints (INV-1..8) +
  the per-task guards listed in the next bullet (INV-9..12).
- **Invariant coverage — all twelve are now pinned.** INV-1..8 in Global Constraints, re-stated
  at their tasks (INV-2 in L3, INV-4 in L1, INV-5/7 in L6, INV-6 global, INV-8 in L6 gate).
  The four added by the amendments land in the new tasks: **INV-9** (`skyExposure` gates the
  sky-sourced term only) in L1b's `sigma` note, L1d Step 4 and L4's split step — and, since
  2026-07-27, its *measurement* clause is pinned by DOOM-0276's mask channel rather than by
  L1b Step 2's up-ray; **INV-10** (the
  sky closed form stays wisp-free, and applies the height pool at a single constant height so it
  is still a closed form — re-amended 2026-07-27) in L1c Step 4; **INV-11** (`kWispAmp = 0` is an
  exact no-op) as L1c Step 7's by-construction check; **INV-12** (the seep never leaks into a
  sealed room) in L1d Steps 1–2 and its Step 7 acceptance.

**Placeholder scan** — the `kFog*`/tint/`kHaze*` values are concrete starting numbers explicitly
labelled *tune-on-hardware* (a spec requirement, not a TODO). **Seven shader helpers are new
functions this plan authors**, not existing interfaces: `wisp` (L1c Step 3), `worldToSeepUV`
(L1d Step 3), `sunRayMissesGeometry` (L2 Step 1), `fogHeightPool` (specified at L3 Step 1 but
never shipped; L4 was built without it), `emitterCentroid`
and `emitterLe` (L3 Step 2), and `fetchFog` (L5 Step 1, alongside renaming the shipped
the shipped `fetchFogBilinear` to `fetchFogBilinearPlain` — **both shipped 2026-07-27**). What
already exists is the *pattern* each is built
from — the ray-query call shape, the emitter-record read, the bilinear fetch — and the plan makes
reading that pattern its own step rather than restating it from memory. So nothing is invented out
of thin air, but seven genuinely new helpers get written: a real cost, not a placeholder-free
claim.

**Type consistency** — `marchFog(vec3,vec3,float,FogHit) → vec4 (inscatter.rgb, transmittance)` is
fixed in L1 and unchanged throughout. `FogHit` starts at L1 as
`{vec3 hitP; vec3 gnormal; uint matFlags;}` and is consumed unchanged through L3; **L4 Step 4
widens it with `uint ctrlFlags`** — the `MatCtrl.flags` word, because `matFlags` carries only
per-vertex flags and the liquid bit is not in it — updating both call sites in that same task.
`rb_fog` (int 0..3) ↔ `pc.misc6[2]` (uint) ↔ `fogNames[]` (4 entries) ↔ `M_ChangeFog`
(`% 4`) are consistent across L1/L6. `misc6.w` = `rb_view_t.hazeDensity` bit-cast float — written
from `g.lastView.hazeDensity` in `RecordRtTrace` (there is no bare `view` there), read back as
`uintBitsToFloat(pc.misc6[3])` — consistent L4.

**Known open items surfaced to the user.** One is a blocker; the rest are not.

- ⛔ **Δ has failed the gate twice, for the same reason both times — a per-sample ray.**
  *(1)* 2026-07-27: **+8.38 ms / +34.7 %** present-total, 95 % inside `marchFog`, the pole being
  §4.3a's open-sky up-ray. **Resolved** — DOOM-0276 moved that test onto a channel of L1d's field
  and the fog came back to **+4.2 %** (spec §6's ✅ notice), which also unblocked L1c.
  *(2)* 2026-07-30: L2's sun ray, **13.6 ms** against the fog's other 0.7 ms, **−15 fps at the
  shipped default strength**. **Open — this is the live blocker**, and `master` carries it. The
  fix is **Task L2b** (DOOM-0289), which does to this ray what DOOM-0276 did to the last one.
  **Nothing after L2b should be started until its Step 8 number is in spec §6**, L3 least of all:
  it adds per-sample work of its own and cannot be measured honestly on top of this.
- **Q10** — fog on/off by default. The plan ships `rb_fog=1`; a one-line flip if review prefers 0.
- **Q23** — torch-emitter selection, per sample or per ray. L3's two-pass loop still scans every
  static emitter once per sample; the per-ray fallback is named but needs a measurement to decide.
- **Q25 / Q26** — the **two-layer fog** (spec §4.3c, DOOM-0272), added 2026-07-27 after the user
  signed off the single-layer version and asked for a short-range floor fog on top of it. **Q25**:
  does the floor layer need its own open-sky test, or does sharing `skyExposure` suffice? **Q26**:
  `kFloorFogRange` against `kFogSteps` — 24 steps over 2048 units is 85 units apart, so a short
  range is resolved by two or three samples and will band. **Q26 is CLOSED and SHIPPED
  (2026-07-27), ahead of the floor fog:** the march warps its samples toward the camera,
  `t = tMax·s²` with the Jacobian — measured 8-37 % error → 0.1-0.5 % at the *same* 24 steps,
  where 64 uniform steps still band. It went first because it changes the already-accepted look
  by itself. Q25 remains a hardware judgement — the three constants (`kFloorFogDensity` = 0.010,
  `kFloorFogPool` = 24, `kFloorFogRange` = 256) are first guesses with the arithmetic in spec
  §4.3c. **Task L1e** now carries the outdoor half (four steps, no new resource and no new ray);
  the indoor half rides on L1d.
- **Q24 / Q24a** — the sky's haze. **Q24a shipped 2026-07-27**: the backdrop now has its own
  distance, `kFogSkyDist`, because sharing `kFogMaxDist` left the mountains reading as *nearer*
  than a wall — since superseded by the geometric slant path, which makes the inversion impossible
  by construction and demotes `kFogSkyDist` (now 2048) to the layer's horizontal extent. **Q24 is the same lever from the density side and is still open**: when
  L1c doubles `kFogBaseDensity` the mountains **will** move and there is no one-constant fix:
  since 2026-07-27 the sky's path is geometric, so `kFogSkyDist` only sets the horizon's soft cap.
  Levers are `kFogPoolHeight` or a sky-only density; never `kFogBaseDensity`, which would undo
  L1c's foreground tuning.
- **One stale comment in shipped source** — `svgf_composite.comp`'s comment above
  the fog fetch called the L5 upsample "depth-guided". **FIXED 2026-07-27** when L5 Step 1
  shipped: it now reads "Position-guided", changed in the same edit as the rename.
