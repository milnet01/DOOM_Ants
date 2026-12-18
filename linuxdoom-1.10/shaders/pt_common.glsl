// DOOM-0009 path tracer — shared surface shading (build step 4b-ii).
//
// One implementation of the linear-albedo decode + NEE direct lighting, included
// by BOTH the camera megakernel (pathtrace.comp) and the level-load GI bake
// (bake.comp). Sharing it is the point: the baked indirect irradiance and the
// directly-traced frame must agree on what a surface reflects, or the bounce
// solution wouldn't match the first hit. Mirrors the "one shared impl" posture of
// nee_sampling.h (the CPU/emitter-builder side of the same NEE math).
//
// The includer MUST, before #include-ing this, enable GL_EXT_ray_query /
// GL_EXT_buffer_reference / GL_EXT_scalar_block_layout / GL_EXT_nonuniform_qualifier
// and declare these globals with exactly these names + bindings:
//   layout(set = 0, binding = 0) uniform accelerationStructureEXT topAS;
//   layout(set = 1, binding = 0) uniform sampler2D paletteTex;     // PLAYPAL LUT
//   layout(set = 1, binding = 2) uniform sampler2D materialTex[];  // bindless mats
// The mesh/emitter/Le buffers are passed in by device-address handle (below) so
// each shader keeps its own push-constant layout.

// The Vestige formula library (srgbToLinear for decodeAlbedo, and everything the
// megakernel uses). The generated file guards its prelude and every function
// (VESTIGE_FORMULA_*), so a second include -- pathtrace.comp's, through
// formulas/tonemap_encode.glsl -- is harmless.
#include "formulas/formulas.glsl"
#include "formulas/shown_emission.glsl"   // DOOM-0511: shadeSurface's visible glow
#include "formulas/specular.glsl"         // DOOM-0103: specBrdf, specOn

const float PI            = 3.14159265358979323846;
const int   FLAG_FLAT     = 0x1;     // matches RB_MESH_FLAT in r_mesh.h (flats vs walls)
const int   FLAG_MASKED   = 0x2;     // matches RB_MESH_MASKED — two-sided grate/fence mid-wall
const int   FLAG_SHADOW   = 0x200;   // matches RB_MESH_SHADOW — a partly invisible Thing (DOOM-0508)
const int   FLAG_EMISSIVE = 0x20;    // matches RB_MESH_EMISSIVE — a fullbright light Thing
const int   FLAG_SPRITE   = 0x4;     // matches RB_MESH_SPRITE
const int   FLAG_MODEL    = 0x400;   // matches RB_MESH_MODEL — a triangle of a pickup's model (DOOM-0539)

// INV-7 backfill: provisional inline scene-light constants (user-approved
// 2026-06-27) pending the Vestige Formula Workbench export.
const float FIREFLY_MAX = 4.0;                       // clamp one NEE sample's
                                                     // reflected radiance (post-BRDF)
// (DOOM-0090's OMNI_CULL_VALUE dim-sprite cull was removed by DOOM-0120: RIS keeps
// every surviving sprite as a weighted candidate — a dim one simply almost never wins
// the reservoir draw — so the cliff is gone without the cull's one-sided bias.)
const vec3  SKY_COLOR    = vec3(0.20, 0.26, 0.40);   // bounded sky-light on a miss
                                                     // (linear radiance; the camera
                                                     // tonemaps it, the bake folds it
                                                     // into the probe as fill)

// DOOM-0011: volumetric fog (single-scatter view-ray march). All tune-on-hardware.
const int   kFogSteps        = 24;               // fixed sample count (coherent, cheap)
                                 // A step costs density and in-scatter math, no ray query
                                 // (DOOM-0289 removed L2's per-sample sun ray). 40 steps showed
                                 // no difference above run-to-run noise (DOOM-0011 L1c): the
                                 // quadratic march in marchFog (Q26) already resolves the
                                 // near-camera layer at 24.
const float kFogMaxDist      = 2048.0;           // clamp tHit so a long corridor can't blow budget
const float kFogSkyDist      = 2048.0;           // DOOM-0011 Q24a: the fog layer's finite
                                 // HORIZONTAL extent, used by skyFogOpticalDepth. Since
                                 // 2026-07-27 the sky's haze is geometric -- H/rd.z, the exact
                                 // path through an exponential layer -- so this is no longer
                                 // "the sky's distance"; it is what a perfectly horizontal ray
                                 // gets instead of an infinite path. Applied as a SOFT
                                 // saturation (reciprocals added), never a min(): a hard clamp
                                 // gave every pixel within ~3 degrees of the horizon the same
                                 // value, i.e. a flat band with a visible top edge. Set to
                                 // kFogMaxDist so the skyline is never charged more air than the
                                 // furthest wall the march covers (Q24a's point). Lower it to
                                 // pull the horizon back out of the white.
const float kFogBaseDensity  = 0.0033;           // extinction AT FLOOR LEVEL at "High". tune-on-hw.
                                 // Doubling it (DOOM-0011 L1c) saturated E1M1's start room to
                                 // flat white, and saturated fog cannot show billows: the wisps
                                 // swing density 0x..2x (kWispAmp), which is visible only where
                                 // optical depth is roughly 0.5..2. The user chose billows over
                                 // bulk (2026-07-30); for more bulk, raise kFogPoolHeight first.
const float kFogPoolHeight   = 112.0;            // OUTDOOR e-fold height (DOOM units) above the
                                 // level's fog-layer altitude. At 112 the bank reaches well up
                                 // a courtyard wall, so you stand inside it (user, 2026-07-27);
                                 // at 18 it sat below every sight line. Raise for a deeper bank.
const float kFogIndoorPool   = 18.0;             // INDOOR e-fold height. Roofed air keeps the
                                 // shallow knee-height bank the user asked to keep for
                                 // interiors. marchFog blends to it by the L1d seep grade, and
                                 // kIndoorFogScale is the density floor deep inside.
const float kEyeAboveFloor   = 41.0;             // DOOM's VIEWHEIGHT: how far the eye rides above
                                 // its own floor. marchFog takes the floor under the camera
                                 // (ro.z - kEyeAboveFloor) as the indoor fog bank's base.
const float kFogAnisotropy   = 0.40;             // Henyey-Greenstein g (mild forward bias); 0 = isotropic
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
const vec3  kSunDir          = normalize(vec3(0.30, 0.30, 1.0)); // world; +z is up (floor = hitP.z). L2.
                                 // MIRRORED C-SIDE as RB_SUN_DIR_X/Y/Z in r_mesh.h, for
                                 // DOOM-0289's load-time clearance field -- change both
                                 // together, or the beam and its shadows point in different
                                 // directions. Nothing fails to build if they drift; the
                                 // symptom is shafts landing in the wrong place. This
                                 // declaration is the authoritative one.
// DOOM-0330: currently UNREFERENCED, and deliberately kept rather than deleted. L4 applied
// it to every pixel whose primary hit was nukage, which tinted the whole march green and hid
// the pool's fade (see marchFog's comment for the measurements). It comes back the moment
// goo-ness is a per-cell property of the AIR -- same constant, sampled per march sample --
// so deleting it now would only mean re-deriving the same three numbers later.
const vec3  kGooTint         = vec3(0.35, 0.85, 0.30); // sickly green (L4)
const vec3  kHellTint        = vec3(0.90, 0.35, 0.30); // faint red   (L4)
const float kAreaDensity     = 0.0020;           // L4: the GOO profile's extinction, added to
                                 // sigma OUTSIDE the skyExposure gate (DOOM-0310 §4.1/§4.4) --
                                 // goo rooms are roofed, so gating it would crush the pool to
                                 // kIndoorFogScale (5%) and the feature would barely show.
                                 // Deliberately below kFogBaseDensity (0.0033): sigma is clamped
                                 // NOWHERE, so an OPEN-SKY nukage pool stacks this straight on
                                 // top of a full-density aerial layer, and §4.2 recorded that a
                                 // ~2x density raise alone washed the view out. If E1M1's
                                 // courtyard nukage blows out, this is the lever -- not a clamp
                                 // on sigma, which would silently cap hell-on-goo rooms too.
                                 // Hell's equivalent is per-LEVEL and so runtime, on misc6.w.
const float kSkyShaftStrength   = 0.55;          // sky in-scatter gain (L1/L2). Brightness of the
                                 // fog ONLY -- extinction is kFogBaseDensity's job -- so this is
                                 // the "the fog is a bit bright outside" dial (user, 2026-07-26)
                                 // and it does not change how much the fog hides. 1.0 -> 0.85,
                                 // then 0.55 (user 2026-11-02, "insanely bright"; DOOM-0536).
                                 // It must be applied by every in-scatter site, the closed-form
                                 // sky branches included, or the seam where sky meets wall shows
                                 // two different fog brightnesses.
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
const float kTorchShaftStrength = 0.047;
// DOOM-0011 L3: local lights in the fog. The three constants below are the SHAPE of a
// torch's glow; the LIST of torches reaching a given cell of air is baked at level load
// (RB_FogLightGrid in r_vulkan.cpp) onto the seep grid, so the march spends no ray on
// visibility and no scan over the emitter set -- one buffer read per sample.
//
// There is deliberately NO indoor multiplier here, and that is the whole design rather
// than an omission. The user asked for a light to read "a little bit outside but a lot
// more inside"; light ADDS, so once DOOM-0292 gated the sky's ambient share on sky
// exposure that ratio falls out of plain addition -- outdoors this term is a few percent
// on top of a large sky term, indoors the sky term is at its floor and the same torch
// dominates. Scaling the torch by the inverse of DOOM-0292's curve would count the same
// contrast twice.
const int   kFogLightsPerCell = 2;     // torches kept per grid cell, best bake score first. MUST
                                 // match RB_FOG_LIGHTS_PER_CELL (r_vulkan.cpp) -- the
                                 // buffer's stride is a function of it on both sides.
// The softening radius, SQUARED. Brightness/distance^2 blows up when a fog sample sits
// inside the light, and a march that steps through a torch would return a single white
// pixel-worth of energy on one sample. Adding r0^2 to the denominator caps the peak at
// Le/r0^2 without touching the far field, which is the standard windowed-inverse-square
// (Karis 2013 / Frostbite) rather than an invented curve. 32 units = half a DOOM flat,
// i.e. about the size of the wall panel actually doing the emitting.
const float kTorchSoftR2      = 32.0 * 32.0;
// The reach window is a SQUARED quadratic -- (1 - (d^2/R^2)^2)^2 -- written out inline in
// torchInscatter rather than carried as an exponent constant here. A light's reach R is
// derived per-light from its own brightness (RB_FOG_LIGHT_CUTOFF, host side) and stored
// with it; the window smoothly takes its contribution to EXACTLY zero there. A hard cut
// would show as a ring in the fog at each torch's reach, which is the same defect
// kFogSkyDist's soft saturation exists to avoid at the horizon.
const float kIndoorFogScale = 0.05;   // DOOM-0011 §4.3a: fog density multiplier under a solid
                                       // roof (open sky = 1.0). 0.0 = interiors totally clear;
                                       // ~0.05 keeps a faint indoor haze. Tune on hardware (Q12).

// DOOM-0011 L1c (spec §4.3b): the Silent Hill 2 look. Two halves -- a near-white,
// colourless base tone in place of the blue-grey sky fill, and billows of visibly
// varying thickness drifting slowly past. The billows are a multiplier on density
// (mean 1), never an addend: at kWispAmp = 0 the whole feature is the identity and
// must render byte-identical to L1b (INV-11).
const vec3  kFogColor    = vec3(0.55, 0.56, 0.56); // near-white, LINEAR radiance (Q9). Replaces
                                 // SKY_COLOR at every fog in-scatter site -- foreground march and
                                 // both sky closed forms -- or the sky/wall seam shows two tones.
const float kWispAmp     = 1.0;    // density swings 0x..2x -- billows, not grain
const float kWispWeight2 = 0.7;    // octave-2 weight: CHOSEN, not SH2-derived
// Feature size is the whole game. The spec's 512 was tried first and read as NO structure
// at all: a value-noise blob is about one lattice cell across, DOOM's rooms run 256..1024
// units, so one cell spanned the entire view and the march integrated it to a flat wash.
// 192 puts several blobs across a room and a dozen along a sight line, which is what reads
// as billows. Lower still and it becomes grain along the ray -- which the step count, not
// the eye, would have to pay for.
const float kWispFreq1   = 1.0/192.0;          // one texel spans 192 world units
const float kWispFreq2   = 2.5 * kWispFreq1;   // finer octave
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
const vec3  kWispVel1    = 15.0 * vec3(8.0, 3.0, 1.0); // world units/sec, INSIDE the freq scale
const vec3  kWispVel2    = -kWispVel1;                 // opposed EXACTLY -- zero net wind
const vec3  kWispOffset2 = vec3(17.3, 5.1, 23.7); // decorrelates the octaves at t=0 and p=0
// Vertical squash. A ray integrates the noise along its whole length, which averages
// isotropic blobs back toward their mean -- the reason the first two tunings read as a
// flat wash. Squashing the lattice in z makes the billows wide and SHALLOW, like real
// banks of mist, so a sight line crosses few of them horizontally but the eye still sees
// the layering stacked up a wall. It is also the cheapest place to buy contrast: no extra
// tap, no extra step.
const float kWispSquashZ = 2.5;
const float kWispTexels  = 64.0;               // the noise volume's edge, in texels

// DOOM-0011 L1d §4.3a: the outdoor-proximity SEEP. kIndoorFogScale above is a flat
// floor for every roofed sample, which cuts the fog off hard at a roofline: step
// through a doorway and the mist stops dead at the threshold. The seep replaces that
// with a grade -- strong just inside an opening, falling away as you walk deeper --
// keyed on a load-time field holding the distance to outdoor air THROUGH OPEN SPACE
// (r_mesh.c's RB_BuildSeepField; a straight line cannot tell a room with a window
// from a sealed room sharing that wall). kIndoorFogScale stays the floor it decays
// to, and must stay > 0: L3's torch shafts need a medium in roofed air to light.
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
const float kSeepMax     = 0.9;               // density multiplier right at an opening
const float kSeepFalloff = 384.0;             // world units; e-fold inward from it
const float kSunSpill    = 0.8;               // DOOM-0536: share of the sun's light that
                                              // roofed air gets right at an opening
const float dMax         = 8.0 * kSeepFalloff;// the field's finite unreachable/void
                                 // sentinel, mirrored by RB_SEEP_DMAX in r_mesh.h.
                                 // FINITE deliberately: an infinity meeting a zero
                                 // bilinear weight at the grid edge yields a NaN,
                                 // and that propagates through the whole march.

// DOOM-0292: the seep field's SECOND consumer -- the sky's AMBIENT share, graded by the
// same distance for the same reason. L2 gates only the DIRECTIONAL share on visibility,
// so until this constant existed kSkyAmbientFrac was applied at full strength everywhere
// and a sealed room's air in-scattered exactly as much sky as a shadowed courtyard's.
// That is the user's 2026-07-31 play-test note ("fog is generally very white when outside
// as the sky / sun are lighting it up but under roof that won't be the case"), and it is
// a gap in the model rather than a taste dial: there is no sky above a roofed sample, so
// there is nothing to supply that light.
//
// This is deliberately NOT kIndoorFogScale, and not skyExposure reused. That factor
// already multiplies DENSITY and bottoms out at 0.05; multiplying brightness by it as
// well would square the interior's cut and take a deep room to black, which is neither
// what was asked for nor what a real interior does -- a room with a doorway is dim, not
// unlit. Two effects, two floors, one shared curve.
//
// The open-sky branch stays exactly 1.0, so the outdoor look -- the half the user signed
// off on 2026-07-31 -- is unchanged by construction, not by tuning.
const float kIndoorSkyLight = 0.45;   // ambient-sky in-scatter multiplier for air the seep
                                 // field says is far from any opening (open sky = 1.0,
                                 // and a doorway grades between). Lower = gloomier
                                 // interiors. It is a FLOOR on light, not on density, so
                                 // 0.0 is legal and means "only torches light this air"
                                 // once L3 lands -- Task L3's torch gain is this same
                                 // curve inverted (user: a light should read "a little
                                 // bit outside but a lot more inside").

// DOOM-0011 L1e / DOOM-0272 §4.3c: the SECOND fog layer. The aerial layer above is a real
// participating medium, so its opacity only ever GROWS with distance -- which means the density
// that makes the air at your feet misty is the same density that turns the far end of a courtyard
// into a white sheet. The two wants fight inside one term, and no amount of tuning separates them
// (every re-balance on 2026-07-27 traded one for the other). This layer breaks the conflict by
// NOT being a medium: it also falls off with distance FROM THE CAMERA, so it can be thick
// underfoot and gone by the far wall. Deliberately non-physical; it is the standard game trick
// that makes ground mist readable. Free to evaluate -- marchFog already has `t`.
const float kFloorFogDensity = 0.010;  // extinction AT THE FLOOR (3x kFogBaseDensity there)
const float kFloorFogPool    = 24.0;   // e-fold HEIGHT: knee-deep, so you wade through it. At
                                       // eye height (41) it is already down to 18%.
const float kFloorFogRange   = 256.0;  // e-fold DISTANCE FROM THE CAMERA -- the whole trick.
                                       // A horizontal eye-level ray therefore collects at most
                                       // 0.010*exp(-41/24)*256 = 0.46 optical depth (~37% haze),
                                       // against the aerial layer's 61% at 512 units
                                       // (DOOM-0310 section 4.2).
                                       // Also Q26's middle column: the warped march resolves a
                                       // 256-unit range to 0.09%, so it cannot band.

// Henyey-Greenstein phase (forward/back scatter weight); cosTheta = dot(viewDir, lightDir).
//
// DOOM-0295: written as an inverse square root CUBED rather than the textbook
// pow(denom, 1.5) and a divide. Identical mathematics -- denom^-1.5 is exactly
// (denom^-0.5)^3 -- so the phase curve is unchanged and no re-tune follows; it is
// purely which instructions the driver emits. glslc -O does NOT fold a 1.5 exponent
// (MEASURED: 33 Pow ops survive in pathtrace.comp), so the old line cost three
// quarter-rate transcendentals per evaluation -- log2 and exp2 to build the pow, then
// a reciprocal for the divide -- against one rsq here. It runs once per march sample for
// the sun and kFogLightsPerCell times per pair of samples for the torches (DOOM-0295),
// which is why a phase function is worth this much comment. The 1/4PI is a multiply so the term never reintroduces a divide even if a
// caller ever passes a non-constant g.
//
// inversesqrt is also the more accurate of the two: Vulkan requires it within 2 ULP,
// against pow's 16 ULP over this range.
float fogPhaseHG(float cosTheta, float g) {
    float g2 = g * g;
    float denom = 1.0 + g2 - 2.0 * g * cosTheta;
    float s = inversesqrt(max(denom, 1e-4));      // denom^-0.5
    return (1.0 - g2) * (s * s * s) * (1.0 / (4.0 * 3.14159265));
}

// L1: base density only (height pooling + profiles arrive at L3/L4).
// DOOM-0011 L3 (pulled forward 2026-07-27 on user feedback): density falls off with
// height above the floor, so the fog reads as a CLOUD LYING ON THE GROUND rather than a
// uniform tint painted over everything by distance. Until now this returned a constant,
// which is why the user described it as "a fog look applied to geometry instead of an
// actual cloud near the ground" -- with uniform density every surface just gets greyed in
// proportion to how far away it is, and nothing ever looks like it is standing IN
// something. kFogPoolHeight is the e-fold height: at floorZ + kFogPoolHeight the air is
// 1/e as thick, so the cloud has a soft top edge instead of a hard line.
// `baseZ` is the altitude the cloud lies on and `poolH` its e-fold height. BOTH must
// depend only on where `p` is -- never on what the ray that produced `p` went on to hit.
// Breaking that is what produced the 2026-07-27 defect the user described as "we are
// simulating the look of a cloud but only on some surfaces": the floor pixel and the wall
// pixel beside it were shading the SAME air against two different ground heights, so the
// wall hazed and the floor in front of it did not.
float fogDensity(vec3 p, float baseZ, float poolH) {
    return kFogBaseDensity * exp(-max(0.0, p.z - baseZ) / poolH);
}

// DOOM-0011 L1e: the floor layer (§4.3c). Unlike fogDensity() this takes `t`, the distance
// along the view ray -- and that is the one deliberate relaxation of the contract above. The
// height factor still depends on `p` alone (so the invariant that matters, "the air at a point
// cannot depend on what the ray eventually hits", holds); the range factor depends on the ray's
// own parameter, which is a property of the VIEW, not of the world. That is what buys mist at
// your feet without a white wall at distance, and it is why this cannot be folded into
// fogDensity(): the two layers must keep separate e-fold heights.
float floorFogDensity(vec3 p, float baseZ, float t) {
    // One exp of the summed exponents: the march calls this every sample (DOOM-0678).
    return kFloorFogDensity * exp(-(max(0.0, p.z - baseZ) / kFloorFogPool + t / kFloorFogRange));
}

// rb_fog strength level (pc.misc6.z: 1=Low 2=Med 3=High; 0 is gated out by the caller)
// -> density multiplier, so the `;` dial genuinely thins/thickens the air. tune-on-hardware.
float fogStrengthScale(uint level) {
    return (level <= 1u) ? 0.35 : (level == 2u) ? 0.65 : 1.0;
}

// DOOM-0084: self-emission is LOCALISED to a surface's bright texels — a lamp glows
// from its lit top, a computer from its screen, not the whole sprite/face evenly.
// The per-material Le (a tile-averaged value) is scaled by how bright THIS hit texel
// is, so dark texels (a lamp's metal stand) stop glowing while bright ones keep the
// tuned Le. The weight rides galbedo.a, so the raw and denoised views agree.
// DOOM-0407: the thresholds are ENCODED (palette-space) values, so the mask does not
// move when the decode curve does. They are the encoded points the old pow(2.2)
// thresholds 0.30/0.60 sat at. Hand-picked, pending a labelled set to fit against.
const float EMIS_MASK_LO = 0.5785; // encoded VALUE below this: no self-glow
const float EMIS_MASK_HI = 0.7928; // at/above this: the full material Le
// Brightness as VALUE (max channel), not luminance — so a saturated red/blue light
// glows by its intensity instead of being suppressed by luma weighting (matches
// ComputeMaterialEmissive's emis::value on the C++ side). Max commutes with the
// monotone per-channel encode, so encoding the max equals the max of the encoded.
float emissiveMask(vec3 albedoLinear) {
    float v = max(albedoLinear.r, max(albedoLinear.g, albedoLinear.b));
    return smoothstep(EMIS_MASK_LO, EMIS_MASK_HI, linearToSrgb(v));
}

// The level mesh vertex buffer (rb_vertex_t: 18 floats/vertex — pos[0..2]
// normal[3..5] u/v[6..7] texnum[8] flags[9] sectorLight[10]) and the step-3b
// emitter list (14 floats/record: v0[3] v1[3] v2[3] Le[3] cdf pdf) and the
// per-material Le table (3 floats/material), all read by GPU address.
layout(buffer_reference, scalar) readonly buffer Verts    { float v[]; };
// Verts holds rb_vertex_t (r_mesh.h), VERT_FLOATS floats a vertex. The mesh is non-indexed,
// so triangle p's vertex 0 starts at p * 3u * VERT_FLOATS. Field offsets in a vertex:
const uint VERT_FLOATS = 18u;
const uint VERT_NORMAL = 3u;    // nx, ny, nz
const uint VERT_UV     = 6u;    // u, v in texels
const uint VERT_TEX    = 8u;    // texnum (int bits)
const uint VERT_FLAGS  = 9u;    // RB_MESH_* bits (int bits)
const uint VERT_LIGHT  = 10u;   // sector light, 0..1
const uint VERT_SECTOR = 11u;   // a sprite or model's Thing subsector (int bits)

// Vertex k (0..2) of the triangle starting at i0: its texel UV, its normal (unnormalised).
vec2 vertUV(Verts vb, uint i0, uint k)
{
    uint o = i0 + k * VERT_FLOATS + VERT_UV;
    return vec2(vb.v[o], vb.v[o + 1u]);
}

// The texel UV at barycentrics bc of the triangle starting at i0.
vec2 hitTexUV(Verts vb, uint i0, vec2 bc)
{
    return (1.0 - bc.x - bc.y) * vertUV(vb, i0, 0u)
         +          bc.x        * vertUV(vb, i0, 1u)
         +          bc.y        * vertUV(vb, i0, 2u);
}
layout(buffer_reference, scalar) readonly buffer Emitters { float e[]; };
layout(buffer_reference, scalar) readonly buffer MatEmis  { float m[]; };

// GI probe cache (build step 4c), read side: ProbesRO, TriSs and giIrradianceAt live in
// formulas/gi_probe.glsl, shared with the raster tier (DOOM-0440). Both the camera frame
// and the multi-bounce bake read these.
#include "formulas/gi_probe.glsl"

// DOOM-0119 REJECT-lump light cull (read side). SubSec maps a subsector index to its
// owning sector; EmitSec maps an emitter index to its sector (0xFFFFFFFF = no cull);
// Reject is the packed sector x sector visibility bitmatrix as uint words (byte b =
// (w[b>>2] >> (8*(b&3))) & 0xFF; bit (s1*numSec+s2) set => s2 not visible from s1).
layout(buffer_reference, scalar) readonly buffer SubSec  { uint s[]; };
layout(buffer_reference, scalar) readonly buffer EmitSec { uint s[]; };
layout(buffer_reference, scalar) readonly buffer Reject  { uint w[]; };

#include "formulas/pcg_hash.glsl"
// The top 24 bits, which a float holds exactly, so the result is in [0, 1) and never 1.0
// (DOOM-0663: all 32 bits rounded up to 1.0 for a state near 2^32).
float rnd(inout uint s) { s = pcgHash(s); return float(s >> 8u) * (1.0 / 16777216.0); }

// How far a ray starts off a surface at p, and stops short of its target: 1e-3 near the
// origin, and about eight float steps where p's coordinates are large, so the lift never
// rounds away on a big map (DOOM-0663; past ~8192 units one float step is ~1e-3).
float rayLift(vec3 p)
{
    vec3 a = abs(p);
    return max(1e-3, 1e-6 * max(a.x, max(a.y, a.z)));
}

// DOOM-0653: the traced view's per-cell light lists, written by light_grid.h's
// BuildNeeCellLists in the layout nee_sampling.h describes (uint words, floats bit-cast).
// Every name below MUST equal nee_sampling.h's (shader_mirror_test.cpp).
layout(buffer_reference, scalar) readonly buffer NeeLists { uint w[]; };

// DOOM-0722: the sprite lights' cell lists, after the emitCount sector words in EmitSec.
// Layout and reasoning: nee_sampling.h (each name MUST equal its, shader_mirror_test.cpp).
const uint  NEE_SPR_HDR_CELLS  = 0u;
const uint  NEE_SPR_HDR_LIGHTS = 1u;
const uint  NEE_SPR_HDR_WORDS  = 2u;
const float NEE_GLOBAL_FRAC    = 0.1;
const uint  NEE_HDR_CELLS      = 0u;
const uint  NEE_HDR_EMITTERS   = 1u;
const uint  NEE_HDR_CELL_AT    = 2u;
const uint  NEE_HDR_ENTRY_AT   = 3u;
const uint  NEE_HDR_CLUSTER_AT = 4u;
const uint  NEE_HDR_TRI_AT     = 5u;
const uint  NEE_HDR_EMIT_AT    = 6u;
const uint  NEE_ENTRY_WORDS    = 3u;
const uint  NEE_NO_CLUSTER     = 0xFFFFFFFFu;

// The hit cell's list: its first entry and its count (nee_sampling.h's nee_cell_list).
// No lists (a null nee), neeCell < 0 (the bake), or lists built for another static set,
// give count 0. Read once per hit, not per sample: each read is a trip to memory.
uint neeCellList(NeeLists nee, int neeCell, uint omniStart, out uint first)
{
    first = 0u;
    if (neeCell < 0 || all(equal(uvec2(nee), uvec2(0u))) || nee.w[NEE_HDR_EMITTERS] != omniStart
        || uint(neeCell) >= nee.w[NEE_HDR_CELLS])
        return 0u;
    uint c = nee.w[NEE_HDR_CELL_AT] + 2u * uint(neeCell);
    first = nee.w[c];
    return nee.w[c + 1u];
}

// The mixture pick of one static emitter (nee_sampling.h's nee_pick_mixture is the copy
// the tests read). With probability NEE_GLOBAL_FRAC, the global draw over [0, omniStart);
// otherwise a cluster from the hit's cell list (first, count; neeCellList), then a triangle
// in it. `pdf` is the mixture's, so the sample is unbiased whichever draw made it (spec
// INV-1). An empty list gives the global draw alone, exactly as before DOOM-0653 (INV-4).
// cdfMax is the static prefix's top cdf.
// Its three searches and directNEEVerify's are one lower-bound binary search (first index
// whose key is not below the target), each over its own array and stride.
uint neePickStatic(Emitters emit, uint omniStart, float cdfMax, NeeLists nee, uint first,
                   uint count, inout uint seed, out float pdf)
{
    float a  = count > 0u ? NEE_GLOBAL_FRAC : 1.0;
    float u0 = rnd(seed);
    uint  k;
    uint  entry = NEE_NO_CLUSTER;       // the list entry the cluster draw took, if it ran
    // An empty list must take the global draw, which reads no NeeLists; u0 < a alone
    // would leave that to rnd never returning 1.0.
    if (count == 0u || u0 < a)
    {
        float u  = (u0 / a) * cdfMax;
        uint  lo = 0u, hi = omniStart - 1u;
        while (lo < hi)                         // lower bound: global cdf
        {
            uint mid = (lo + hi) >> 1u;
            if (emit.e[mid * 14u + 12u] < u) lo = mid + 1u;
            else                             hi = mid;
        }
        k = lo;
    }
    else
    {
        float u  = (u0 - a) / (1.0 - a);
        uint  en = nee.w[NEE_HDR_ENTRY_AT];
        uint  lo = first, hi = first + count - 1u;
        while (lo < hi)                         // lower bound: the cell's cluster cdf
        {
            uint mid = (lo + hi) >> 1u;
            if (uintBitsToFloat(nee.w[en + mid * NEE_ENTRY_WORDS + 1u]) < u) lo = mid + 1u;
            else                                                             hi = mid;
        }
        entry = lo;
        uint cl = nee.w[NEE_HDR_CLUSTER_AT] + 2u * nee.w[en + lo * NEE_ENTRY_WORDS];
        uint tr = nee.w[NEE_HDR_TRI_AT];
        float u1 = rnd(seed);
        uint tlo = nee.w[cl], thi = nee.w[cl] + nee.w[cl + 1u] - 1u;
        while (tlo < thi)                       // lower bound: the cluster's triangle cdf
        {
            uint mid = (tlo + thi) >> 1u;
            if (uintBitsToFloat(nee.w[tr + 2u * mid + 1u]) < u1) tlo = mid + 1u;
            else                                                  thi = mid;
        }
        k = nee.w[tr + 2u * tlo];
    }
    float pg = emit.e[k * 14u + 13u] / max(cdfMax, 1e-8);
    pdf = pg;
    if (count > 0u)
    {
        // The cell's share of k's cluster. The cluster draw knows its entry; after the
        // global draw, a binary search on cluster id finds it (ids are unique in a list).
        uint  em = nee.w[NEE_HDR_EMIT_AT] + 2u * k;
        uint  ck = nee.w[em];
        float pc = 0.0;
        if (entry != NEE_NO_CLUSTER)
            pc = uintBitsToFloat(nee.w[nee.w[NEE_HDR_ENTRY_AT] + entry * NEE_ENTRY_WORDS + 2u])
               * uintBitsToFloat(nee.w[em + 1u]);
        else if (ck != NEE_NO_CLUSTER)
        {
            uint en = nee.w[NEE_HDR_ENTRY_AT];
            uint lo = first, hi = first + count;
            while (lo < hi)                     // lower bound: cluster id in the list
            {
                uint mid = (lo + hi) >> 1u;
                if (nee.w[en + mid * NEE_ENTRY_WORDS] < ck) lo = mid + 1u;
                else                                        hi = mid;
            }
            if (lo < first + count && nee.w[en + lo * NEE_ENTRY_WORDS] == ck)
                pc = uintBitsToFloat(nee.w[en + lo * NEE_ENTRY_WORDS + 2u])
                   * uintBitsToFloat(nee.w[em + 1u]);
        }
        pdf = NEE_GLOBAL_FRAC * pg + (1.0 - NEE_GLOBAL_FRAC) * pc;
    }
    return k;
}

// The unified bindless material id: walls (masked mid-walls too) by texnum, flats after the
// walls (flatBase = numWall), sprites after the flats (spriteBase = numWall + numFlat). A
// macro, not a function, so a base is read only on the branch that uses it.
#define MATERIAL_ID(texnum, flags, isSprite, spriteBase, flatBase)                        \
    ((isSprite) ? ((spriteBase) + uint(texnum))                                           \
                : ((((flags) & FLAG_FLAT) != 0) ? ((flatBase) + uint(texnum)) : uint(texnum)))

// Linear surface albedo: fetch the paletted DOOM texel exactly as the raster
// mesh.frag does (R8 index -> PLAYPAL RGB), then de-gamma to linear. `id` is the
// unified bindless material id (walls direct, flats offset by numWall); `uv` is
// the raw texel coordinate (divided here by the material size).
// DOOM-0407: the de-gamma is the exact IEC sRGB curve, the one the sky, the HD
// materials (hardware sRGB) and the C++ emissive derivation (emis::srgb2lin) use.
// pow(2.2) was 59% dark at palette value 0.1, in the palette's darkest ramps.
vec3 decodeAlbedo(uint id, vec2 uv)
{
    vec2  sz  = vec2(textureSize(materialTex[nonuniformEXT(id)], 0));
    float idx = texture(materialTex[nonuniformEXT(id)], uv / sz).r * 255.0;
    vec3  a   = texture(paletteTex, vec2((idx + 0.5) / 256.0, 0.5)).rgb;
    return vec3(srgbToLinear(a.r), srgbToLinear(a.g), srgbToLinear(a.b));
}

// One area-sampled direct-lighting estimate from emitter triangle k, WITHOUT the
// shadow ray. Returns the incident contribution (Le * geometry / pdf), WITHOUT the
// surface BRDF (the caller folds in albedo/pi), and outputs the sampled direction +
// distance so a later occlusion test can reuse the exact point. The caller picks k by
// power (build step 3c-2) with selection probability pdfSel, and samples a uniform
// point on the triangle, so p(Q) = pdfSel * (1/area) and 1/p = area / pdfSel.
// `omniStart`: emitters with index >= omniStart are OMNIDIRECTIONAL (DOOM-0084
// sprite lights — lamps/torches/barrels). A camera-facing billboard quad has a
// normal pointing at the viewer, so as an oriented area light its cosL would be ~0
// for a floor point right below it (it would light nothing). Sprite lights are
// glowing objects that emit in all directions, so they skip the emitter-orientation
// cosine (cosL = 1). Static wall/flat emitters (index < omniStart) stay oriented.
// DOOM-0120: split out of sampleEmitter so RIS can resample candidates by their
// unshadowed weight BEFORE spending one shadow ray on the survivor. vec3(0) on a
// degenerate/back-facing emitter (wiOut/distOut then left zeroed — don't shadow them).
vec3 emitterContribUnshadowed(uint k, vec3 hitP, vec3 n, float pdfSel, uint omniStart,
                              Emitters emit, out vec3 wiOut, out float distOut, inout uint seed)
{
    wiOut = vec3(0.0); distOut = 0.0;
    // A zero-weight record can still be picked (the lower bound lands on k = 0 at u = 0);
    // it gives no light, where area / pdfSel would be inf or NaN and blank the pixel.
    if (!(pdfSel > 0.0)) return vec3(0.0);

    uint b = k * 14u;
    vec3 v0 = vec3(emit.e[b+0u],  emit.e[b+1u],  emit.e[b+2u]);
    vec3 v1 = vec3(emit.e[b+3u],  emit.e[b+4u],  emit.e[b+5u]);
    vec3 v2 = vec3(emit.e[b+6u],  emit.e[b+7u],  emit.e[b+8u]);
    vec3 Le = vec3(emit.e[b+9u],  emit.e[b+10u], emit.e[b+11u]);

    vec3 e1 = v1 - v0, e2 = v2 - v0;
    vec3 ng = cross(e1, e2);
    float area2 = length(ng);                  // = 2 * triangle area
    if (area2 < 1e-8) return vec3(0.0);
    vec3  nL   = ng / area2;
    float area = 0.5 * area2;

    // Uniform point on the triangle (reflected barycentric).
    float r1 = rnd(seed), r2 = rnd(seed);
    if (r1 + r2 > 1.0) { r1 = 1.0 - r1; r2 = 1.0 - r2; }
    vec3 Q = v0 + e1 * r1 + e2 * r2;

    vec3  d     = Q - hitP;
    float dist2 = dot(d, d);
    if (dist2 < 1e-6) return vec3(0.0);
    float dist = sqrt(dist2);
    vec3  wi   = d / dist;

    float cosSurf = dot(n, wi);
    if (cosSurf <= 0.0) return vec3(0.0);      // emitter is behind the surface
    // Oriented wall/flat emitter: two-sided cosine (DOOM faces emit both ways).
    // Omnidirectional sprite light (k >= omniStart): emits in all directions.
    float cosL = (k >= omniStart) ? 1.0 : abs(dot(nL, wi));
    if (cosL <= 0.0) return vec3(0.0);

    float G   = cosSurf * cosL / dist2;
    float inv = area / pdfSel;                  // 1 / p(Q), p = pdfSel * (1/area)
    wiOut = wi; distOut = dist;
    return Le * G * inv;                        // unshadowed estimate (pre-BRDF)
}

// DOOM-0722: the tail's draw from the sprite lights' table at s[tab, tab + 2n): a sprite light
// (counted from omniStart) by power, pdfSel its chance. nee_spr_pick mirrors it for the tests.
uint neePickOmni(EmitSec emitSec, uint tab, uint n, float u01, out float pdfSel)
{
    uint a = 0u, b = n - 1u;
    while (a < b)
    {
        uint mid = (a + b) >> 1;
        if (uintBitsToFloat(emitSec.s[tab + 2u * mid]) < u01) a = mid + 1u;
        else                                                  b = mid;
    }
    pdfSel = uintBitsToFloat(emitSec.s[tab + 2u * a + 1u]);
    return a;
}

// DOOM-0722: whether a cell's ascending sprite list s[at, at + count) holds light i.
bool sprListHas(EmitSec emitSec, uint at, uint count, uint i)
{
    uint a = 0u, b = count;
    while (a < b)
    {
        uint m = (a + b) >> 1;
        if (emitSec.s[at + m] < i) a = m + 1u;
        else                       b = m;
    }
    return a < count && emitSec.s[at + a] == i;
}

// Shadow ray toward a sampled emitter point: true if a world-BLAS surface blocks it.
// Opaque any-hit, terminate on first hit. tMax just short of the light so the emitter
// face itself doesn't self-occlude. Cull mask 0x01 | 0x04 = the world BLAS and the sky
// backdrop (DOOM-0751): a sky seal wall stands where Classic shows a courtyard wall rising
// to the sky, so light must not pass over it. Both endpoints sit at or below the sky lid,
// so the lid itself never blocks one. Sprite billboards (mask 0x02) are alpha-cut-outs and
// do not occlude light in this increment, so shadow rays skip them entirely. (DOOM-0120: split out so the RIS omni
// path and the direct sampleEmitter path cast the byte-identical occlusion ray.)
bool occluded(vec3 hitP, vec3 n, vec3 wi, float dist)
{
    float lift = rayLift(hitP);
    rayQueryEXT sq;
    rayQueryInitializeEXT(sq, topAS,
        gl_RayFlagsTerminateOnFirstHitEXT | gl_RayFlagsOpaqueEXT, 0x01u | 0x04u,
        // tMax never below tMin (DOOM-0093): a sample point within three lifts of the
        // surface gave tMax < tMin, which a ray query may not be initialised with. A zero-length
        // ray hits nothing, which is the right answer for a light that close.
        hitP + n * lift, lift, wi, max(dist - 2.0 * lift, lift));
    while (rayQueryProceedEXT(sq)) {}
    return rayQueryGetIntersectionTypeEXT(sq, true)
           != gl_RayQueryCommittedIntersectionNoneEXT;
}

// Full single-emitter direct estimate: unshadowed contribution gated by one shadow
// ray (the static-NEE and INV-6 verify paths' workhorse), composing the two helpers
// above. DOOM-0103: wiOut is the sampled light direction, for the specular lobe;
// vec3(0) where the emitter is degenerate or back-facing.
vec3 sampleEmitter(uint k, vec3 hitP, vec3 n, float pdfSel, uint omniStart, Emitters emit,
                   out vec3 wiOut, inout uint seed)
{
    vec3  wi; float dist;
    vec3  contrib = emitterContribUnshadowed(k, hitP, n, pdfSel, omniStart, emit, wi, dist, seed);
    wiOut = wi;
    if (contrib == vec3(0.0)) return vec3(0.0); // degenerate / back-facing

    if (occluded(hitP, n, wi, dist)) return vec3(0.0); // shadowed
    return contrib;
}

// Reflected radiance leaving a hit surface toward the viewer/probe: optionally the
// surface's own emission, plus NEE direct light (power-importance emitter pick,
// hard ray-traced shadows, firefly-clamped per sample). Excludes any tonemapping
// (the integrator stays in linear radiance). `albedo` is decoded once by the
// caller and passed in; `nSamples` shadow rays are averaged. `addEmission` is true
// for the camera frame (a lamp you look at glows) and false for the GI bake (so the
// probes store INDIRECT-only radiance — the directly-visible emitter term is the
// frame's NEE job, double-counted if folded into the cache too).
// DOOM-0119: hitSec is the owning sector of the shading point (0xFFFFFFFF = unknown
// -> no cull); numSectors is the REJECT matrix dimension (0 = cull off). emitSec +
// reject are the cull buffers. They gate ONLY the omnidirectional sprite loop below;
// the GI bake passes numSectors 0 (its omni loop is empty, omniStart == emitCount).
// DOOM-0722: emitSec also carries the sprite lights' cell lists, read at neeCell.
// DOOM-0653: nee and neeCell are the traced view's cell lists and the hit's cell, which
// the static pick mixes in (neePickStatic); the bake passes neeCell -1, the global pick.
// DOOM-0103: `spec` receives the specular sum, kept apart from the returned matte light
// and never multiplied by albedo. v is the unit direction to the eye, rough the
// surface's roughness, f0 its specF0 (DOOM-0517); specSet and ctrlFlags go to specOn.
// The bake passes v = 0 and specSet 0, so it adds none (INV-2). A metal's caller passes
// albedo times (1 - metal), so a metal casts no matte light.
// DOOM-0120 RIS: sprite light k as one candidate of the reservoir (sel*, wsum), its estimate
// scaled by `scale`: 1 for a light weighed outright, 1 / its chance for DOOM-0722's tail draw.
// Unbiased for any scale, since a candidate's target is scaled with its estimate.
void risSprite(uint k, float scale, vec3 hitP, vec3 n, vec3 albedo, uint omniStart,
               Emitters emit, uint hitSec, uint numSectors, EmitSec emitSec, Reject reject,
               vec3 f0, uint specSet, uint ctrlFlags, inout vec3 selRefl, inout vec3 selC,
               inout vec3 selWi, inout float selDist, inout float selTgt, inout float selScale,
               inout float wsum, inout uint seed)
{
    // DOOM-0119 REJECT-lump cull: drop a sprite whose sector is provably
    // invisible from this hit's sector before it ever enters the candidate pool
    // — exact + free. Bypassed when either sector is unknown (a static centroid
    // on a linedef, or a sprite hit) or the level carries no REJECT data.
    if (numSectors > 0u && hitSec < numSectors)
    {
        uint es = emitSec.s[k];
        if (es < numSectors)
        {
            uint pnum    = hitSec * numSectors + es;
            uint bytenum = pnum >> 3u;
            uint byteval = (reject.w[bytenum >> 2u] >> ((bytenum & 3u) * 8u)) & 0xFFu;
            if ((byteval & (1u << (pnum & 7u))) != 0u)
                return;                           // not visible -> not a candidate
        }
    }
    vec3  wi; float dist;
    vec3  c = emitterContribUnshadowed(k, hitP, n, 1.0, omniStart, emit, wi, dist, seed);
    // Per-light firefly clamp BEFORE resampling — mirrors the old per-sprite
    // min(rad, FIREFLY_MAX). The RIS sum of pre-clamped lights then needs no
    // second clamp, so a torch-lit room stays as bright as the old loop while a
    // degenerate near-light can't blow up the reservoir weight.
    vec3  refl   = min(albedo * (1.0 / PI) * c, vec3(FIREFLY_MAX));
    // DOOM-0103 §4.2: a cheap stand-in for the highlight, lit like a matte surface
    // of colour f0. Without it a fully metal surface (no matte part) picks no light
    // at all. The real lobe is evaluated for the survivor only: one GGX per pixel
    // per light costs too much (+1 ms megakernel, 1920x1200 traced, 2026-11-05).
    vec3  sguess = specOn(specSet, ctrlFlags)
                 ? min(f0 * (1.0 / PI) * c, vec3(FIREFLY_MAX)) : vec3(0.0);
    // VALUE target (max channel, matching the brightness convention), so a
    // saturated light can't over-weight.
    float tgt    = risTarget(refl, sguess) * scale;
    if (tgt <= 0.0) return;
    wsum += tgt;
    if (rnd(seed) * wsum < tgt)                   // weighted reservoir: keep w.p. tgt/wsum
    {
        selRefl = refl; selC = c; selWi = wi; selDist = dist; selTgt = tgt; selScale = scale;
    }
}

vec3 shadeSurface(vec3 hitP, vec3 n, vec3 albedo, uint id, uint emitCount,
                  uint omniStart, Emitters emit, MatEmis matEmis, uint nSamples,
                  bool addEmission, float emisMask, uint hitSec, uint numSectors,
                  EmitSec emitSec, Reject reject, NeeLists nee, int neeCell, vec3 v,
                  float rough, vec3 f0, uint specSet, uint ctrlFlags, out vec3 spec,
                  inout uint seed)
{
    spec = vec3(0.0);
    // Self-emission (linear) from the per-material Le table, scaled by `emisMask`.
    // DOOM-0302: the mask is now decided BY THE CALLER rather than computed here from
    // the albedo, because the right answer depends on the material's flags (a liquid
    // emits over its whole surface; everything else localises to its bright texels per
    // DOOM-0084) and this function cannot see the material control table. Callers use
    // emisWeight() in pathtrace.comp. The GI bake passes addEmission=false (the emitter
    // term is the frame's NEE job), so this only shapes the directly-visible glow.
    // DOOM-0511: emisMask is emisWeight's SIGNED weight, and shownEmission decides how
    // bright the emitter looks; the Le it casts below is unchanged.
    vec3 L = addEmission ? shownEmission(vec3(matEmis.m[id * 3u + 0u],
                                              matEmis.m[id * 3u + 1u],
                                              matEmis.m[id * 3u + 2u]), albedo, emisMask)
                         : vec3(0.0);

    // Direct lighting splits by emitter kind (DOOM-0084). The MANY static wall/flat
    // emitters [0, omniStart) are power-importance-sampled through the CDF. The FEW
    // omnidirectional sprite lights (lamps/torches/pickups, [omniStart, emitCount))
    // carry tiny area-weight and would almost never win the CDF draw, so they are
    // sampled DIRECTLY below — one guaranteed shadow ray each, every frame. Without
    // the split a lamp self-glows but never casts: its CDF slice rounds to zero next
    // to the big walls, and the one-in-a-thousand hit is then eaten by the firefly
    // clamp. Splitting also keeps the static sampler unbiased (sprites are out of its
    // draw, so no double-count with the explicit loop).
    if (nSamples > 0u)
    {
        if (omniStart > 0u)              // power-importance-sample the static set
        {
            vec3 direct = vec3(0.0), sdirect = vec3(0.0);
            // DOOM-0377: the table covers the merged set, so the static prefix tops out at
            // cdfMax = 1 - P(sprite lights), not 1; the pick renormalises to it. DOOM-0653:
            // the pick mixes the global draw with the hit cell's list (neePickStatic).
            float cdfMax = emit.e[(omniStart - 1u) * 14u + 12u];
            uint  neeFirst;
            uint  neeCount = neeCellList(nee, neeCell, omniStart, neeFirst);
            for (uint si = 0u; si < nSamples; si++)
            {
                if (cdfMax <= 0.0) break;     // no static emitter has any power
                float pdf;
                uint  lo = neePickStatic(emit, omniStart, cdfMax, nee, neeFirst, neeCount,
                                         seed, pdf);
                vec3  wi;
                vec3  c   = sampleEmitter(lo, hitP, n, pdf, omniStart, emit, wi, seed);
                vec3  rad = albedo * (1.0 / PI) * c; // reflected radiance (Lambert)
                direct += min(rad, vec3(FIREFLY_MAX)); // firefly clamp, PER CHANNEL: a saturated light desaturates rather than dims
                // DOOM-0103: the same sample and shadow ray, clamped on its own.
                if (specOn(specSet, ctrlFlags))
                    sdirect += min(specBrdf(n, v, wi, rough, f0) * c, vec3(FIREFLY_MAX));
            }
            L    += direct  / float(nSamples);
            spec += sdirect / float(nSamples);
        }

        // DOOM-0120 RIS: resample the omnidirectional sprite lights down to ONE shadow
        // ray. The old path cast a shadow ray for EVERY surviving sprite (O(sprites)
        // /pixel — the megakernel's dominant cost in a prop-lit room); RIS draws each
        // candidate's UNSHADOWED reflected radiance, keeps one by weighted-reservoir,
        // and spends a single occlusion ray on the survivor — O(1) rays + O(M) cheap
        // weight evals (cheap-ladder step 2, DOOM-0092 §1.4). No reservoir is kept
        // across frames or neighbours (the part that hurts RDNA2 registers); TAAU +
        // SVGF absorb the single ray's per-pixel visibility noise over time.
        vec3  selRefl = vec3(0.0);     // survivor's clamped UNSHADOWED reflected radiance
        vec3  selC    = vec3(0.0);     // survivor's unshadowed incident estimate (DOOM-0103)
        vec3  selWi   = vec3(0.0);
        float selDist = 0.0, selTgt = 0.0, selScale = 1.0, wsum = 0.0;
        // DOOM-0722: with a list for the hit's cell, weigh the cell's sprite lights and one
        // tail draw over all of them (nee_sampling.h); without one, every sprite light.
        uint sprN = emitCount - omniStart, sprTab = emitCount + NEE_SPR_HDR_WORDS;
        uint sprAt = 0u, sprCount = sprN;
        bool listed = false;
        if (neeCell >= 0 && sprN > 0u && any(notEqual(uvec2(emitSec), uvec2(0u))))
        {
            uint cells = emitSec.s[emitCount + NEE_SPR_HDR_CELLS];
            if (uint(neeCell) < cells && emitSec.s[emitCount + NEE_SPR_HDR_LIGHTS] == sprN)
            {
                uint cellAt = sprTab + 2u * sprN;
                uint c      = cellAt + 2u * uint(neeCell);
                sprAt    = cellAt + 2u * cells + emitSec.s[c];
                sprCount = emitSec.s[c + 1u];
                listed   = true;
            }
        }
        for (uint i = 0u; i < sprCount; i++)
        {
            uint k = omniStart + (listed ? emitSec.s[sprAt + i] : i);
            risSprite(k, 1.0, hitP, n, albedo, omniStart, emit, hitSec, numSectors, emitSec,
                      reject, f0, specSet, ctrlFlags, selRefl, selC, selWi, selDist, selTgt,
                      selScale, wsum, seed);
        }
        if (listed && sprCount < sprN)
        {
            float pj;
            uint  i = neePickOmni(emitSec, sprTab, sprN, rnd(seed), pj);
            if (pj > 0.0 && !sprListHas(emitSec, sprAt, sprCount, i))
                risSprite(omniStart + i, 1.0 / pj, hitP, n, albedo, omniStart, emit, hitSec, numSectors,
                          emitSec, reject, f0, specSet, ctrlFlags, selRefl, selC, selWi,
                          selDist, selTgt, selScale, wsum, seed);
        }
        // One shadow ray to the survivor; reweight by wsum/selTgt so E[estimate] equals
        // the per-light-clamped sum  Σ_k (refl_k + spec_k)·V_k  exactly. That holds for
        // any target that is above 0 wherever a light adds matte or highlight; f0 is never
        // 0, so sguess is above 0 wherever the lobe is on and the light reaches the surface.
        // selScale is the survivor's own (1, or the tail's 1 / chance), as its target has it.
        if (selTgt > 0.0 && !occluded(hitP, n, selWi, selDist)) {
            float wgt = selScale * wsum / selTgt;
            L += selRefl * wgt;
            if (specOn(specSet, ctrlFlags))
                spec += min(specBrdf(n, v, selWi, rough, f0) * selC, vec3(FIREFLY_MAX)) * wgt;
        }
    }
    return L;
}

// A unit tangent to n, crossed with whichever axis n is not near, so it never degenerates.
vec3 stableTangent(vec3 n)
{
    return normalize(cross(abs(n.z) < 0.999 ? vec3(0,0,1) : vec3(1,0,0), n));
}

// Cosine-weighted hemisphere direction around normal n (build step 4d). The
// returned direction's pdf is cos(theta)/PI, so a Lambert brdf*cos/pdf collapses to
// the surface albedo — used by both the brute-force estimator and the white-furnace
// math check below.
vec3 cosineHemisphere(vec3 n, inout uint seed)
{
    float u1 = rnd(seed), u2 = rnd(seed);
    vec3  t  = stableTangent(n);
    vec3  b  = cross(n, t);
    float r  = sqrt(u1), phi = 2.0 * PI * u2;
    return t * (r * cos(phi)) + b * (r * sin(phi)) + n * sqrt(max(0.0, 1.0 - u1));
}

// --- INV-6 verify estimators (build step 4d) -------------------------------------
// Two independent UNCLAMPED estimators of the same direct-light integral, compared
// for convergence. They must be unclamped because INV-6 proves the integrator
// unbiased "up to the firefly clamp" — the clamp is a separate, acknowledged bias,
// so folding it into either estimator would make a matched image fail for a reason
// the invariant explicitly excludes. The display/bake path (shadeSurface) keeps its
// clamp; only this verify path drops it.

// One power-importance NEE sample over the FULL emitter set [0, emitCount), unclamped,
// weighted by 1/pdf. DOOM-0653 (spec 4.4): with probability cdfMax, the static share of
// the merged table, it makes shadeSurface's own static pick (neePickStatic), weighted by
// cdfMax times its pdf; otherwise it picks a sprite light by the merged cdf. So -rtverify
// checks the shipped static pick, not a stand-in. The sprites' production path is the RIS
// loop (DOOM-0120), which this does not mirror. omniStart only sets how sampleEmitter
// interprets a picked emitter (oriented < omniStart, omni >=); directAllLights passes the
// same omniStart, so the importance identity holds (INV-6).
// DOOM-0103: both estimators add the same specular term, so -rtverify covers the lobe;
// v, rough, f0, specSet and ctrlFlags are shadeSurface's.
vec3 directNEEVerify(vec3 hitP, vec3 n, vec3 albedo, uint emitCount,
                     uint omniStart, Emitters emit, NeeLists nee, int neeCell, vec3 v,
                     float rough, vec3 f0, uint specSet, uint ctrlFlags, inout uint seed)
{
    if (emitCount == 0u) return vec3(0.0);
    float cdfMax = omniStart > 0u ? emit.e[(omniStart - 1u) * 14u + 12u] : 0.0;
    float u      = rnd(seed);
    uint  lo;
    float pdf;
    // With no sprite lights the static share is the whole table, so u past a cdfMax that
    // rounded below 1 must not reach the sprite search: it would read record emitCount.
    if (u < cdfMax || omniStart >= emitCount)
    {
        uint neeFirst;
        uint neeCount = neeCellList(nee, neeCell, omniStart, neeFirst);
        lo  = neePickStatic(emit, omniStart, cdfMax, nee, neeFirst, neeCount, seed, pdf);
        pdf *= cdfMax;
    }
    else
    {
        uint hi = emitCount - 1u;
        lo = omniStart;
        while (lo < hi)                         // lower bound, as in neePickStatic: sprite cdf
        {
            uint mid = (lo + hi) >> 1u;
            if (emit.e[mid * 14u + 12u] < u) lo = mid + 1u;
            else                             hi = mid;
        }
        pdf = emit.e[lo * 14u + 13u];
    }
    vec3  wi;
    vec3  c = sampleEmitter(lo, hitP, n, pdf, omniStart, emit, wi, seed);
    vec3  r = albedo * (1.0 / PI) * c;
    if (specOn(specSet, ctrlFlags)) r += specBrdf(n, v, wi, rough, f0) * c;
    return r;
}

// Brute-force reference: evaluate EVERY emitter each sample (no importance
// selection, pdfSel = 1 so sampleEmitter returns each light's full Le·G·area
// estimate), unclamped. This shares NO selection machinery with the NEE estimator,
// so a converged image matching power-NEE proves the power-importance weighting is
// unbiased (INV-6). Low variance (the selection noise is gone — only the per-light
// area sample remains), so it converges in far fewer samples than a unidirectional
// estimator would on DOOM's sparse emitters.
vec3 directAllLights(vec3 hitP, vec3 n, vec3 albedo, uint emitCount,
                     uint omniStart, Emitters emit, vec3 v, float rough, vec3 f0, uint specSet,
                     uint ctrlFlags, inout uint seed)
{
    vec3 sum = vec3(0.0), ssum = vec3(0.0);
    for (uint k = 0u; k < emitCount; k++) {
        vec3 wi;
        vec3 c = sampleEmitter(k, hitP, n, 1.0, omniStart, emit, wi, seed);   // pdfSel = 1 -> full light
        sum += c;
        if (specOn(specSet, ctrlFlags)) ssum += specBrdf(n, v, wi, rough, f0) * c;
    }
    return albedo * (1.0 / PI) * sum + ssum;
}

