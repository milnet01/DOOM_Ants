#version 450
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_buffer_reference     : require
#extension GL_EXT_scalar_block_layout  : require
#extension GL_EXT_buffer_reference_uvec2 : require   // DOOM-0867: the emission table
//
// The rasterised view's fragment shader (DOOM-0008).
//
// Each surface samples its paletted material from a bindless array of R8 images: the
// unified id (walls, then flats, then sprites) indexes materialTex[id], REPEAT tiling wraps
// the UV, and the 8-bit index is decoded through the PLAYPAL lookup texture, so DOOM's
// exact colours survive. Ultra's HD maps (DOOM-0182) and filth (applyGrime) go on top.
// Light is DOOM's sector light and distance, plus the baked GI bounce, the light grid's
// point lights and the flashlight, written to the two targets described below.
//

layout(location = 0) in vec3  vNormal;
layout(location = 1) in vec2  vUV;
layout(location = 2) in float vLight;
layout(location = 3) flat in int vTexnum;
layout(location = 4) flat in int vFlags;
// noperspective must match mesh.vert: vScreenUV is a screen-space sky-panorama
// lookup, interpolated linearly in window space so the projected DOOM-0162 sky
// dome resolves to the same per-pixel sky as the flat NDC backdrop quad.
layout(location = 5) noperspective in vec2  vScreenUV;   // [0,1] across the frame (sky only)
layout(location = 6) in float vDist;       // world distance camera->fragment
layout(location = 7) in vec3  vWorldPos;   // world position (DOOM-0044 flashlight)
// DOOM-0642 B5/B6: a Thing's or the weapon's bounce and point light (both linear light, for
// bounceShown), from mesh.vert; zero on everything else.
layout(location = 8) in vec3  vThingGi;
layout(location = 9) in vec3  vThingLit;

// DOOM-0170 L2b — two colour outputs feeding the scene pass's two targets. outAmbient (0)
// is DOOM's non-directional light (sector light × distance + baked indirect bounce) — the
// term SSAO darkens (§4.3). outDirect (1) is the directional light (the DOOM-0044 flashlight
// cone + the §4.1 point lights) plus the FULL colour of sprites/sky/psprite. The composite
// darkens AMBIENT fully by AO and DIRECT only partly (AO_DIRECT_WEIGHT in
// formulas/scene_recombine.glsl); a monster, the weapon and the sky sit at AO 1 and keep
// their brightness. Splitting HERE is the reason the scene pass grew a 2nd target.
//
// SINGLE_TARGET variant (mesh_overlay.frag.spv, built with -DSINGLE_TARGET): the RT weapon
// overlay draws the weapon into the single-attachment swapchain pass, so that build writes
// the COMBINED colour (ambient + direct) to one location — the weapon looks exactly as it did
// before the split, keeping the RT view byte-for-byte unchanged (INV-4).
#ifdef SINGLE_TARGET
layout(location = 0) out vec4 outColor;
#else
layout(location = 0) out vec4 outAmbient;
layout(location = 1) out vec4 outDirect;
#endif

// DOOM-0170 L1a — baked GI probes, read in the RASTER (RT-off) path so rooms get
// the same soft coloured indirect bounce the path tracer bakes. The buffer layout and
// giIrradianceAt are the path tracer's own, from the shared header (DOOM-0440).
#include "formulas/gi_probe.glsl"
#include "formulas/fixed_colormap.glsl"   // DOOM-0455: invulnerability + visor
// DOOM-0652 / DOOM-0642 B5: the raster light grid (LightsRO, the RG_* header, the point
// lights' dials and their per-light falloff), shared with mesh.vert.
#include "formulas/raster_lights.glsl"

#include "formulas/mesh_push.glsl"   // pc, shared with mesh.vert

layout(set = 0, binding = 0) uniform sampler2D paletteTex;   // 256x1 PLAYPAL RGB

// Bindless material array: one R8 palette-index image per material (wall/flat/
// sprite), sized to itself, REPEAT-addressed. Indexed by the unified id; the id
// is per-fragment-divergent within a draw, so every access is nonuniformEXT-
// qualified. Unsized -> runtimeDescriptorArray (core Vulkan 1.2).
layout(set = 0, binding = 2) uniform sampler2D materialTex[];

// DOOM-0170 L2c — flashlight cast-shadow map (§4.4). shadowMap is the scene depth rendered
// from the torch's viewpoint (Pass A, shadow.vert/frag); lightVP transforms a world
// fragment into that light's clip space for a 3x3 PCF compare. Only the flashlight's
// additive term is shadowed (the base sector light is untouched), and only when the torch
// is on — when it is off the shadow pass is skipped and this is never sampled. Its sampler
// compares (r_vulkan.cpp, LESS_OR_EQUAL), so a read returns 1.0 where the depth passed in
// is at or before the map's.
layout(set = 1, binding = 0) uniform sampler2DShadow shadowMap;
// DOOM-0273: flags.x = surface detail (1 on; 0 off or no maps made), flags.y = DOOM-0103's
// specular setting (1 on), flags.z = the surface-map base in materialTex[], flags.w = a 35 Hz count
// for the Spectre's fuzz (DOOM-0508). Written
// every frame; lightVP only while the torch is on. r_vulkan.cpp's SceneUboData mirrors it.
// DOOM-0182: hd.x = the grime overlay's slot in hdTex[], hd.y = the de-tile dial, hd.z = the
// dirt overlay's slot, hd.w = filth on.
// misc.x = seconds on the trace's ripple clock, for the bubbles (DOOM-0619). misc.y holds two
// bits as a float (r_vulkan.cpp's RoomLightOff and GlowOff): 1 drops the sector light
// (-sourcedlight, DOOM-0642), 2 drops every surface's own glow; -skyonly sets both. misc.z =
// 1 while the wet look is on (rb_wet, DOOM-0538).
// emis.xy = the address of the per-material emission table, for lamps (DOOM-0867).
layout(set = 1, binding = 1) uniform SceneUbo { mat4 lightVP; uvec4 flags; uvec4 hd; vec4 misc; uvec4 emis; } scene;

// Both builds light with the flashlight, whose cone is formulas.glsl's doomFlashlightCone
// (DOOM-0388). It also gives srgbToLinear and linearToSrgb.
#include "formulas/formulas.glsl"
#include "formulas/bounce_shown.glsl"   // DOOM-0474

// DOOM-0273: derived surface detail on walls and flats (one-sample parallax + the derived
// normal for the flashlight and point lights). Not in the weapon overlay build, which
// draws only the psprite.
#ifndef SINGLE_TARGET
#define SURF_LANE        scene.flags.x
#define SURF_BASE        scene.flags.z
#define SURF_SPRITE_BASE uint(pc.numWall + pc.numFlat)
#include "formulas/surface_detail.glsl"

// DOOM-0182: Ultra's HD art, de-tiling and filth, the traced view's own code. Colours there
// are linear, as the trace's are; main() encodes the result to the palette's display space.
// Only g.hdPipeline turns it on. Every other pipeline compiles it away, because merely
// carrying this code cost Solid's scene pass 3% (measured 2026-10-30).
layout(constant_id = 0) const bool kHdPipeline = false;
// DOOM-0508: on only in g.spectrePipeline, which draws just the Spectres' shape. See main().
layout(constant_id = 1) const bool kSpectreMask = false;
// DOOM-0680: on in g.noSpecPipeline and g.hdNoSpecPipeline, drawn while Specular is off.
// specLit is then false at compile time and the light loop carries no highlight.
layout(constant_id = 2) const bool kNoSpecular = false;
#include "formulas/specular.glsl"         // DOOM-0103: specExponent
#include "formulas/pcg_hash.glsl"
#define HD_SET 2
#include "formulas/hd_set.glsl"

// Explicit gradients. De-tiling jumps the UV at a cell edge, and implicit ones would see that
// jump as an extreme minification and read a tiny mip along every edge. They are also the
// only ones defined in main()'s per-pixel branches.
vec2 hdDx, hdDy;     // the surface UV's screen derivatives
vec2 hdWDx, hdWDy;   // the world coordinate's

#define HD_TEX(i, uv)           textureGrad(hdTex[nonuniformEXT(i)], (uv), hdDx, hdDy)
#define HD_TEX_W(i, w, k, off)  textureGrad(hdTex[nonuniformEXT(i)], (w) * (k) + (off), \
                                            hdWDx * (k), hdWDy * (k))
#define HD_DETILE_DIAL scene.hd.y
#define HD_GRIME_ID    scene.hd.x
#define HD_DIRT_ID     scene.hd.z
#define HD_FILTH_ON    (scene.hd.w != 0u)

// The trace's march with fewer steps. One height sample tore thin raised detail and doubled
// box edges (DOOM-0537), so baked walls need the march here too.
#define HD_POM_STEPS_FACING  12
#define HD_POM_STEPS_GRAZING 24
#include "formulas/hd_surface.glsl"
#include "formulas/bubbles.glsl"        // DOOM-0619: shared with the trace
#include "formulas/glow_lines.glsl"     // DOOM-0660: shared with the trace
#include "formulas/liquid.glsl"         // DOOM-0538: shared with the trace
#include "formulas/liquid_art.glsl"     // DOOM-0860: shared with the trace
#include "formulas/skin_glow.glsl"      // DOOM-0851: shared with the trace
#include "formulas/shown_emission.glsl" // DOOM-0867: shared with the trace, as the next is
#include "formulas/emis_weight.glsl"
#include "formulas/lamp_gain.glsl"
layout(buffer_reference, scalar) readonly buffer MatEmis { float m[]; };   // 3 a material
const uint kCtrlLamp = 8192u;           // rb_materials.h RB_FLAG_LAMP
const float kSkinGlowGain = 0.5;        // against this view's room light, which is display-encoded
#endif

#include "formulas/mesh_flags.glsl"   // FLAG_*, meshModelLight, meshAlphaTested
#include "formulas/view_depth.glsl"   // VIEWZ_*: the depth tags DIRECT's alpha carries

const float PI = 3.14159265358979;

// DOOM-0170 L1a bounce strength (§9 Q1 tuning dial). 1.0 = the physically-correct
// baked indirect, matching the RT view (which reads the same probes). The bake's
// indirect irradiance is low (mean DC ~0.013 on E1M1), so this fill is faint on top of
// bright sector light; in a dark room it shows more, as the two add in linear light
// (bounceShown). Kept here as the tunable dial.
// MIRRORED by kGiBounceStrength in r_vulkan.cpp, which scales the AMBIENT bound
// DOOM-0331 INV-4 is read against; bloom_threshold_test.cpp fails if they differ.
const float GI_BOUNCE_STRENGTH = 1.0;

// DOOM-0103 §4.3: the rasterised highlight's top level, added to DIRECT after the roll-off.
// A look call (2026-11-04): at 2, COMPTILE's metal plates washed near white and bloomed; at 1
// they keep their grey and E2M1's red gleam is faint (traced view's is stronger).
const float kRasterSpecStrength  = 1.0;

// DOOM-0170 §9 Q1 — sector-light rebalance. DOOM's flat sector light is bright, so the
// additive point lights + probe bounce have no headroom in already-bright areas. Dim the
// base a touch; the lights/bounce/flashlight lift lit areas back up while unlit areas sit
// a little darker (the "performance-mode" look). 1.0 = classic brightness; tune w/ user.
const float BASE_SECTOR_DIM      = 0.75;
#include "formulas/sector_light.glsl"   // DOOM-0630: the horror curve, shared with the trace
#include "formulas/model_fade.glsl"     // DOOM-0631: the model-to-sprite dither, shared with the trace

// DOOM-0170 L2c — 3x3 PCF against the flashlight shadow map. 1.0 = lit, 0.0 = fully
// shadowed. Fragments outside/behind the light frustum return 1.0 (the cone + facing terms
// already limit where the beam reaches, so "no shadow data" means "not occluded").
float flashlightShadow(vec3 worldPos)
{
    vec4 lc = scene.lightVP * vec4(worldPos, 1.0);
    if (lc.w <= 0.0)
        return 1.0;
    vec3 ndc = lc.xyz / lc.w;                 // Vulkan clip: z already in [0,1]
    vec2 uv = ndc.xy * 0.5 + 0.5;
    if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0))))
        return 1.0;
    float cur = ndc.z - 0.0015;              // small depth bias vs. surface acne
    const float texel = 1.0 / 2048.0;        // matches kShadowDim (shader_mirror_test)
    // The 3x3 texels round uv's own, compared in four gathers rather than nine fetches. A
    // gather compares the 2x2 texels round its point: x = (low u, high v), y = (high, high),
    // z = (high, low), w = (low, low). Each point sits on a corner of uv's texel, so the four
    // cover the 3x3 and each texel counts once. Points on exact corners pick the same texels
    // as nearest taps at uv + (-1..1) texels; points half a texel off uv round differently
    // at a few shadow-edge pixels. A gather reads level 0 with no implicit LOD, which this
    // per-pixel branch needs.
    const vec2 c  = floor(uv / texel) * texel;   // the low corner of uv's own texel
    const vec4 lo = textureGather(shadowMap, c, cur);                       // all four
    const vec4 hu = textureGather(shadowMap, c + vec2(texel, 0.0), cur);    // high u
    const vec4 hv = textureGather(shadowMap, c + vec2(0.0, texel), cur);    // high v
    const vec4 hi = textureGather(shadowMap, c + vec2(texel), cur);         // both high
    return (dot(lo, vec4(1.0)) + hu.y + hu.z + hv.x + hv.y + hi.y) / 9.0;
}

#ifndef SINGLE_TARGET
// The tangent frame per pixel, from screen derivatives (no vertex attribute carries one).
// T and B come back unnormalised; false where either is too short to normalise.
bool tangentFrame(vec3 n, vec3 dpx, vec3 dpy, vec2 dux, vec2 duy, out vec3 T, out vec3 B)
{
    const vec3 py = cross(dpy, n), px = cross(n, dpx);
    // Window y runs down the screen here, so py and px give minus the true gradients
    // on a surface facing the viewer; this sign makes them dP/du and dP/dv, as the
    // trace's frame is.
    const float hand = sign(dot(n, cross(dpx, dpy)));
    T = (py * dux.x + px * duy.x) * hand;
    B = (py * dux.y + px * duy.y) * hand;
    return dot(T, T) > 1e-20 && dot(B, B) > 1e-20;
}

// HD map slot i of mc at sUV, de-tiled where the material allows it.
vec3 hdMap(MatCtrl mc, int i, vec2 sUV, vec2 dG)
{
    return detileFor(mc) ? detile(uint(mc.maps[i]), sUV, dG) : HD_TEX(mc.maps[i], sUV).rgb;
}
float hdMapR(MatCtrl mc, int i, vec2 sUV, vec2 dG)
{
    return detileFor(mc) ? detileR(uint(mc.maps[i]), sUV, dG) : HD_TEX(mc.maps[i], sUV).r;
}

// The surface's own read before the palette: an HD material's maps (Ultra), or else the
// derived surface detail. Either may move uv01 (parallax) and bend shadeN; each output
// keeps the caller's default where no map gives it.
void readSurface(int id, vec2 sz, bool worldSurf, inout vec2 uv01, inout vec3 shadeN,
                 inout bool hd, inout vec3 hdCol, inout float hdOcc, inout vec3 hdGlow,
                 inout float specR, inout float metal)
{
    // Derivatives are taken before any branch: they are undefined in non-uniform control flow.
    vec3 dpx = dFdx(vWorldPos), dpy = dFdy(vWorldPos);
    vec2 dux = dFdx(uv01),      duy = dFdy(uv01);
    vec2 wUV = vec2(0.0);
    if (kHdPipeline)
    {
        wUV   = detileWorldUV(vWorldPos, normalize(vNormal));
        hdWDx = dFdx(wUV);
        hdWDy = dFdy(wUV);
    }
    MatCtrl mc;
    if (kHdPipeline && (worldSurf || (vFlags & FLAG_MODEL) != 0))
    {
        mc = ctrl[id];
        hd = mc.usePBR != 0u && mc.maps[0] >= 0;
    }
    if (hd)
    {
        const vec2 hdScale = vec2(mc.uvScale, mc.uvScaleV);
        hdDx = dux * hdScale;
        hdDy = duy * hdScale;
        const vec2 baseUV = uv01 * hdScale;
        const vec2 dG     = wUV / kDetileWorldCell;
        const vec3 n  = normalize(vNormal);
        vec3 T, B;
        const bool frame = tangentFrame(n, dpx, dpy, dux, duy, T, B);
        vec2 sUV = baseUV;
        if (frame)
        {
            T = normalize(T);
            B = normalize(B);
            const vec3 dir = normalize(vWorldPos - vec3(pc.eyeX, pc.eyeY, pc.eyeZ));
            sUV = detileFor(mc) ? detilePOM(mc, baseUV, T, B, n, dir, dG, sz)
                             : hdParallaxUV(mc, baseUV, T, B, n, dir, sz);
        }
        if (worldSurf && (mc.flags & (LIQUID_NUKAGE | LIQUID_LAVA)) != 0u)
            hdCol = liquidArtHd(uint(mc.maps[0]), sUV, vWorldPos.xy);   // DOOM-0860: slides sUV
        else
            hdCol = hdMap(mc, 0, sUV, dG);
        if (mc.maps[4] >= 0)
            hdOcc = hdMapR(mc, 4, sUV, dG);
        if (mc.maps[5] >= 0)
            hdGlow = hdMap(mc, 5, sUV, dG);
        // DOOM-0619: rising bubbles in a marked model's liquid, pale in colour and in glow.
        if ((mc.flags & kCtrlBubbles) != 0u)
        {
            const float b = bubbleAt(vWorldPos, scene.misc.x, hdGlow);
            hdCol  = mix(hdCol, kBubblePale, b);
            hdGlow = mix(hdGlow, kBubblePale * max(hdGlow.r, max(hdGlow.g, hdGlow.b)), b);
        }
        if (mc.maps[2] >= 0)
            specR = hdMapR(mc, 2, sUV, dG);
        if (mc.maps[3] >= 0)
            metal = hdMapR(mc, 3, sUV, dG);
        if (frame && mc.maps[1] >= 0)
        {
            const vec3 tn = detileFor(mc) ? detileNormalTS(uint(mc.maps[1]), sUV, dG)
                                       : hdUnpackNormal(HD_TEX(mc.maps[1], sUV).xyz);
            shadeN  = normalize(tn.x * T + tn.y * B + tn.z * n);
        }
    }
    else if ((vFlags & FLAG_PSPRITE) == 0 && surfHas(uint(id)))
    {
        vec3 n  = normalize(vNormal);   // geometric
        vec3 T, B;
        if (tangentFrame(n, dpx, dpy, dux, duy, T, B))
        {
            T = normalize(T);
            B = normalize(B);
            vec3 V  = normalize(vec3(pc.eyeX, pc.eyeY, pc.eyeZ) - vWorldPos);
            vec3 vT = vec3(dot(V, T), dot(V, B), dot(V, n));
            uv01 = surfOffsetUV(uint(id), uv01, vT);   // colour and relief read here (INV-4)
            vec3 tn = surfSample(uint(id), uv01).xyz;
            shadeN  = normalize(tn.x * T + tn.y * B + tn.z * n);
            specR   = surfRoughness(uint(id), uv01);
        }
    }
}
#endif

// Sky backdrop: the classic panorama (formulas/sky_panorama.glsl), keyed on pc.yaw. The sky is
// a wall texture (atlas id == texnum). Fullbright, so no shade term and the muzzle flash never
// touches it. FLAG_SKY is the full-screen NDC backdrop quad; FLAG_SKYDOME is the DOOM-0162
// world-space occluder. Both sample the panorama identically (screen yaw + vScreenUV); they
// differ only in the vertex stage (NDC vs MVP-projected).
#include "formulas/sky_panorama.glsl"
void shadeSky()
{
    int   id    = vTexnum;                  // the sky is a wall texture
    vec2  sz    = vec2(textureSize(materialTex[nonuniformEXT(id)], 0));
    float ndcX  = vScreenUV.x * 2.0 - 1.0;
    float col   = skyColumn(pc.yaw, ndcX, sz);
    vec2  uv    = vec2(col, skyRow(vScreenUV.y, ndcX, sz)) / sz;
    float idx   = texture(materialTex[nonuniformEXT(id)], uv).r * 255.0;
    vec3  skyCol = texture(paletteTex, vec2((idx + 0.5) / 256.0, 0.5)).rgb;
    float fog   = skyHorizonHaze(vScreenUV.y);
    vec3 skyOut = mix(skyCol, skyMistColor(unpackUnorm4x8(pc.skyTint).rgb), fog);
#ifdef SINGLE_TARGET
    outColor    = vec4(skyOut, 1.0);
#else
    outDirect   = vec4(skyOut, VIEWZ_SKY);   // sky: fullbright DIRECT + far depth (SSAO skips it)
    outAmbient  = vec4(0.0);                 // ...and never AO-darkened
#endif
}

// The highlight's inputs, which main() sets for the two light stages below. diffW is the
// matte share the highlight leaves; the weapon overlay build has no highlight.
float diffW = 1.0;
#ifndef SINGLE_TARGET
bool  specLit;
vec3  specCol;
float specN, specNorm;
vec3  specV;
#endif

// DOOM-0044 player flashlight (Solid tier / ray tracing OFF): an additive
// raster spotlight at the eye, aimed along the view yaw. Cast shadows come from
// the L2c shadow map (flashlightShadow). Skips the sky (main() returns first) and the
// NDC weapon psprite (vWorldPos is meaningless there). The cone cosines match
// the path tracer's so both tiers feel like the same lamp. It is a DIRECT term.
// The additive amount is capped at (1 - sect) so a fully-lit surface still tops out
// at albedo (matching the pre-L2b combined clamp(sect+flash,0,1)); the split is a no-op.
// Returns the amount added (0 where the lamp is off), before the specular share.
float addFlashlight(vec3 albedo, vec3 shadeN, float sect, inout vec3 direct)
{
    float flash = 0.0;
    if (pc.flashlight > 0.5 && (vFlags & FLAG_PSPRITE) == 0)
    {
        // DOOM-0170 L2c / DOOM-0499: the torch sits in a right chest pocket so its cast shadows
        // are visible — a light exactly at the eye casts none you can see (the shadow hides
        // behind its caster) — but inside the player's body, so a wall beside the player cannot
        // come between torch and scene. These offsets MUST match the shadow pass (kFlashOffRight/Up
        // in r_vulkan.cpp; shader_mirror_test checks) so the shadow lines up with the lit beam. View space: right + world up.
        const float FLASH_OFF_RIGHT = 8.0;
        const float FLASH_OFF_UP    = -10.0;
        vec3  fwd    = vec3(cos(pc.yaw), sin(pc.yaw), 0.0);
        vec3  right  = vec3(sin(pc.yaw), -cos(pc.yaw), 0.0);   // fwd × worldUp
        vec3  eye    = vec3(pc.eyeX, pc.eyeY, pc.eyeZ)
                     + right * FLASH_OFF_RIGHT + vec3(0.0, 0.0, FLASH_OFF_UP);
        vec3  toFrag = vWorldPos - eye;
        float fdist  = length(toFrag);
        vec3  fdir   = toFrag / max(fdist, 1e-4);             // eye -> fragment
        float spot   = doomFlashlightCone(dot(fdir, fwd));        // cone ~35->23 deg (formulas.glsl)
        float fall   = clamp(1.0 - fdist / 1200.0, 0.0, 1.0);     // near-bright beam
        float facing = max(dot(shadeN, -fdir), 0.0);              // surface faces lamp
        float flashLit = spot * fall * facing;
        // L2c cast-shadow PCF: nine taps, so only where the beam lands (DOOM-0408). It
        // only multiplies, so skipping it where flashLit is 0 changes no pixel.
        float sh       = flashLit > 0.0 ? flashlightShadow(vWorldPos) : 1.0;
        flash  = min(flashLit * sh, max(0.0, 1.0 - sect));
        direct += albedo * (flash * diffW);
#ifndef SINGLE_TARGET
        if (specLit && flashLit > 0.0)
        {
            float ndh = max(dot(shadeN, normalize(specV - fdir)), 0.0);
            direct += kRasterSpecStrength * min(pow(ndh, specN) * specNorm * flashLit * sh, 1.0) * specCol;
        }
#endif
    }
    return flash;
}

// DOOM-0170 L1a/L1b: baked indirect bounce (AMBIENT) + the light grid's point lights
// (DIRECT), on world surfaces (RT-off). Both are found by world position (DOOM-0652),
// so neither changes at a BSP split. Flag test first so sprites/psprite/sky
// short-circuit before reading probeCount; Things take the same light from mesh.vert,
// added by main(). Off when probeCount==0 (non-RT GPU or no bake) -> the plain
// sector-lit look.
void addWorldLights(vec3 albedo, vec3 shadeN, float sect, inout vec3 ambient, inout vec3 direct)
{
    if ((vFlags & (FLAG_SPRITE | FLAG_PSPRITE | FLAG_SKY | FLAG_SKYDOME)) == 0 &&
        pc.probeCount > 0u)
    {
        vec3 nrm = normalize(vNormal);
        const vec3 gi     = GI_BOUNCE_STRENGTH * giIrradianceAt(pc.probes, vWorldPos, nrm);
        const vec3 bounce = bounceShown(sect, gi);
        ambient += albedo * bounce;

        // DOOM-0652: direct light from every light whose range reaches this
        // fragment's cell of the light grid (raster_lights.glsl). Each is a point
        // stand-in for a cluster of NEE area lights (or one moving sprite's), with a
        // Lambert facing term here. A light's polar wall map stops it at the walls
        // between (B2) and its step map at the ledges (DOOM-0869); Things cast no shadow.
        vec3 plight = vec3(0.0);
        vec3 ppool  = vec3(0.0);   // DOOM-0539/0551: pickup lights, rolled off apart
#ifndef SINGLE_TARGET
        vec3 pspec  = vec3(0.0);   // DOOM-0103: every slot's highlight, beside plight
#endif
        // The same cell loop as mesh.vert's thingLight, which lights Things per vertex: keep
        // the two in step. This one adds the highlight and keeps the muzzle flash.
        LightsRO L = pc.lights;
        if (L.u[RG_ON] != 0u)
        {
            RasterCell cl = rasterCellAt(L, vWorldPos.xy);
            // Where the walls are tested from: NBIAS off the surface; a floor's offset
            // has no 2D part.
            vec2 wallP = vWorldPos.xy + nrm.xy * RASTER_POLAR_NBIAS;
            for (uint k = 0u; k < cl.ns + cl.nd; k++)
            {
                vec3  dir, pointLit;
                float reach;
                if (!rasterLightAt(L, cl, k, vWorldPos, wallP, shadeN, dir, pointLit, reach))
                    continue;
                float ndl = max(dot(shadeN, dir), 0.0);
#ifndef SINGLE_TARGET
                if (specLit && ndl > 0.0)
                {
                    float ndh = max(dot(shadeN, normalize(dir + specV)), 0.0);
                    pspec += pow(ndh, specN) * specNorm * ndl * pointLit
                           * (reach > 0.0 ? PICKUP_LIGHT_GAIN : POINT_LIGHT_GAIN);
                }
#endif
                rasterLightSort(pointLit * ndl, reach, plight, ppool);
            }
        }
        // Point lights are DIRECT. DOOM-0868: linear light too, on top of the other two.
        direct += albedo * (bounceShown(sect, gi + rasterLightMix(plight, ppool) * diffW) - bounce);
#ifndef SINGLE_TARGET
        // Each light at its own gain, the sum rolled off on its brightest channel, so one
        // panel's many slots cannot stack the highlight to white.
        pspec  /= 1.0 + max(pspec.r, max(pspec.g, pspec.b));
        direct += kRasterSpecStrength * pspec * specCol;
#endif
    }
}

#ifndef SINGLE_TARGET
// DOOM-0182: in Ultra the filth lands on every world surface, HD or paletted, as in the
// trace. It works in linear; this pass, like the palette, is display-encoded. A pickup
// model (DOOM-0539) takes its colour from its HD map here and no filth: it stays a sprite.
// gooWet comes back as how far a goo puddle covers the pixel.
vec3 hdAndFilthAlbedo(vec3 albedo, bool hd, vec3 hdCol, bool worldSurf, uint ctrlFlags,
                      inout float hdOcc, out float gooWet)
{
    gooWet = 0.0;
    vec3 lin = hd ? hdCol : vec3(srgbToLinear(albedo.r), srgbToLinear(albedo.g), srgbToLinear(albedo.b));
    if (worldSurf && filthOn())
        lin = applyGrime(lin, vWorldPos, normalize(vNormal), hdOcc, ctrlFlags, gooWet);
    // Filth can lift a texel past 1.0, harmless in the trace's HDR but not to this pass,
    // whose sector term and bloom threshold assume albedo tops out at 1.0.
    lin = min(lin, vec3(1.0));
    return vec3(linearToSrgb(lin.r), linearToSrgb(lin.g), linearToSrgb(lin.b));
}

// DOOM-0660: a teleporter's drawn lines glow here as in the trace. The lines are found
// in the original art, as the trace finds them; Ultra's HD pad is darker and would pass
// the test over its whole field. The control table is bound in Solid too
// (InitHdDefault), so this needs no HD pipeline.
void addOwnGlow(int id, vec3 artAlbedo, bool glowOff, vec3 hdGlow, vec3 ambient, inout vec3 direct)
{
    if ((vFlags & FLAG_FLAT) != 0 && id < ctrl.length() && (ctrl[id].flags & GLOW_LINES) != 0u)
        hdGlow = max(hdGlow, glowLinesMask(vec3(srgbToLinear(artAlbedo.r), srgbToLinear(artAlbedo.g),
                                                srgbToLinear(artAlbedo.b)))
                             * vec3(srgbToLinear(kGlowLinesShown.r), srgbToLinear(kGlowLinesShown.g),
                                    srgbToLinear(kGlowLinesShown.b)));
    if (glowOff)
        hdGlow = vec3(0.0);   // no surface shows its own glow (-skyonly, the light lab)
    // DOOM-0538: a lit screen or lamp shows whatever the room's light. DIRECT, so AO never dims
    // it and bloom may catch it, as DOOM-0331 INV-4 expects of an emitter.
    // A floor, not a sum: added on top of a bright albedo it passed the bloom ramp and every
    // status light smeared into a blob.
    direct += max(vec3(linearToSrgb(hdGlow.r), linearToSrgb(hdGlow.g), linearToSrgb(hdGlow.b))
                  - ambient - direct, vec3(0.0));
}

// DOOM-0867: a lamp or light wall shows its own light, w its weight on this texel, as the trace
// does (shownEmission). A floor, as addOwnGlow's is, and DIRECT for the same reason.
// Returns the light the screen cannot show, for the bloom pass (lamp_gain.glsl).
float addLampGlow(int id, float w, vec3 albedo, vec3 ambient, inout vec3 direct)
{
    MatEmis t        = MatEmis(scene.emis.xy);
    const vec3 Le    = vec3(t.m[id * 3], t.m[id * 3 + 1], t.m[id * 3 + 2]);
    const vec3 shown = shownEmission(Le, vec3(srgbToLinear(albedo.r), srgbToLinear(albedo.g),
                                              srgbToLinear(albedo.b)), w);
    const vec3 lit   = min(shown * kLampExposure, vec3(1.0));
    direct += max(vec3(linearToSrgb(lit.r), linearToSrgb(lit.g), linearToSrgb(lit.b))
                  - ambient - direct, vec3(0.0));
    return kLampExposure * max(w * max(Le.r, max(Le.g, Le.b)) - max(shown.r, max(shown.g, shown.b)), 0.0);
}

// DOOM-0538: a liquid's or a puddle's glow, linear, added in light to what the pixel shows.
// It goes into DIRECT, like any emitter's.
void addLiquidGlow(vec3 glow, vec3 ambient, inout vec3 direct)
{
    const vec3 shown = ambient + direct;
    const vec3 lin = glow + vec3(srgbToLinear(shown.r), srgbToLinear(shown.g), srgbToLinear(shown.b));
    direct = vec3(linearToSrgb(lin.r), linearToSrgb(lin.g), linearToSrgb(lin.b)) - ambient;
}
#endif

// DOOM-0718: on in g.solidPipeline, which draws the level's solid faces and nothing else.
// A shader that can discard runs slower even where it never does, so every test below that
// discards compiles away: mesh.vert drops the cut-outs and back faces, and no level face
// carries the model, fade or Spectre flags.
layout(constant_id = 3) const bool kSolidLevel = false;

void main()
{
    if (!kSolidLevel && meshModelLight(vFlags))
        discard;
    // DOOM-0631: a model fading into its sprite shares the pixels with it. The dither drops
    // single pixels, so it discards only after the last texture read: a quad neighbour
    // discarded earlier leaves the implicit derivatives undefined. fadeDrop is tested at
    // every exit below except the sky's: only a fading model and its sprite carry a fade share.
    const bool fadeDrop = !kSolidLevel && !modelFadeKeeps(vFlags, ivec2(gl_FragCoord.xy));

#ifndef SINGLE_TARGET
    // Every other sprite has already been drawn; the Spectre mask pass wants only Spectres.
    if (kSpectreMask && (vFlags & FLAG_SHADOW) == 0)
        discard;
#endif

    if ((vFlags & (FLAG_SKY | FLAG_SKYDOME)) != 0)
    {
        shadeSky();
        return;
    }

    // Unified material id: walls [0,numWall), flats [numWall,numWall+numFlat),
    // sprites after. The vertex's texnum is the per-category index.
    int id;
    if ((vFlags & FLAG_SPRITE) != 0)    id = pc.numWall + pc.numFlat + vTexnum;
    else if ((vFlags & FLAG_FLAT) != 0) id = pc.numWall + vTexnum;
    else                                id = vTexnum;

    // DOOM-0267: wall quads are ONE-SIDED, exactly like the software renderer.
    // RB_BuildLevelMesh emits a wall face once, from whichever SIDEDEF carries the
    // texture, with its normal pointing into that sidedef's own sector. This
    // pipeline runs VK_CULL_MODE_NONE (winding is not guaranteed -- DOOM-0068), so
    // without this test the same quad is drawn from behind as well. mesh.vert drops a face
    // seen from more than a unit behind before it is rasterised (DOOM-0768); this test
    // settles the rest.
    //
    // This includes MASKED mid-walls: Classic draws a two-sided midtexture per sidedef, so
    // one textured on a single sidedef is seen from that side only. A grate textured on both
    // sidedefs gets two quads, one facing each sector (docs/history/mesh-shaders.md).
    //
    // Tested against the stored normal rather than gl_FrontFacing so it remains
    // winding-agnostic. meshSidedefFace leaves out the flats, sprites, psprite, skies and
    // blob decals.
    if (!kSolidLevel && meshSidedefFace(vFlags)
        && dot(vNormal, vWorldPos - vec3(pc.eyeX, pc.eyeY, pc.eyeZ)) > 0.0)
        discard;

    // Native REPEAT tiling: divide the raw texel UV by the material's own size
    // and let the sampler wrap. (Sprite UVs are pre-inset half a texel and stay
    // in range, so REPEAT is a no-op for them — no bleed across a tile border.)
    vec2  sz      = vec2(textureSize(materialTex[nonuniformEXT(id)], 0));
    vec2  uv01    = vUV / sz;
    // The normal the flashlight and point lights see (DOOM-0273). Sector light and GI keep
    // the geometric normal, so flat light never darkens a whole bumped wall (INV-7).
    vec3  shadeN  = normalize(vNormal);
#ifndef SINGLE_TARGET
    // DOOM-0182: an HD material, read as the trace reads it (primaryHitSurface), or the
    // derived surface detail (DOOM-0273). hdOcc is the HD AO, which only the ambient term takes.
    const bool worldSurf = (vFlags & (FLAG_SPRITE | FLAG_PSPRITE)) == 0;
    bool  hd     = false;
    vec3  hdCol  = vec3(0.0);
    float hdOcc  = 1.0;
    vec3  hdGlow = vec3(0.0);   // DOOM-0538: the HD emissive map, linear
    float specR  = 1.0;         // DOOM-0103: the highlight's roughness; 1.0 where no map gives one
    float metal  = 0.0;         // DOOM-0517: the HD metallic map; 0 everywhere else
    readSurface(id, sz, worldSurf, uv01, shadeN, hd, hdCol, hdOcc, hdGlow, specR, metal);

    // DOOM-0538: nukage ripples the light's normal, as in the trace. Only a flat can be a
    // liquid.
    const bool wetOn  = scene.misc.z > 0.5;
    const uint liquid = (vFlags & FLAG_FLAT) != 0 && id < ctrl.length()
                      ? ctrl[id].flags & (LIQUID_NUKAGE | LIQUID_LAVA) : 0u;
    const bool wetNukage = liquid == LIQUID_NUKAGE && wetOn;
    if (wetNukage)
        shadeN = rippleNormal(shadeN, vWorldPos.xy, scene.misc.x);
#endif
    float index   = texture(materialTex[nonuniformEXT(id)], uv01).r * 255.0;

    // Sprites and two-sided masked mid-walls (grates/fences) store transparency
    // as palette index 0 (the gaps between posts); drop those texels so they
    // read as cut-outs, not boxes. The art's own black never reaches here as index 0:
    // the atlas stores it as another black (r_mesh.c atlas_opaque_black, DOOM-0872).
    bool hole = index < 0.5;
#ifndef SINGLE_TARGET
    if (kHdPipeline && (vFlags & FLAG_MASKED) != 0)
        hole = hdHole(uint(id), uv01, hole);     // DOOM-0855
#endif
    if (!kSolidLevel && meshAlphaTested(vFlags) && hole)
        discard;

    vec3  albedo  = texture(paletteTex, vec2((index + 0.5) / 256.0, 0.5)).rgb;
#ifndef SINGLE_TARGET
    // DOOM-0860. Ultra's HD nukage is de-tiled in readSurface.
    if (liquid != 0u && !hd)
        albedo = liquidArt(uint(id), vUV, vWorldPos.xy);
#endif
    const vec3 artAlbedo = albedo;   // the original art's texel, before HD art or filth

#ifndef SINGLE_TARGET
    // DOOM-0508: a Spectre draws no colour. The world pipeline drops it so what stands behind
    // survives; the mask pass, on the same cut-out shape, leaves its mark and the wave phase
    // in AMBIENT's alpha for composite.frag, the only stage that can read what is behind.
    if (!kSolidLevel && (vFlags & FLAG_SHADOW) != 0)
    {
        if (!kSpectreMask)
            discard;
        if (fadeDrop)
            discard;
        // The pipeline writes alpha alone, blended by MAX (r_vulkan.cpp), so the mark
        // (2 + phase) beats any alpha behind it, and the -1.0 leaves the depth tag behind
        // it in place: the sky keeps VIEWZ_SKY, so invulnerability does not invert it.
        outAmbient = vec4(0.0, 0.0, 0.0, 2.0 + float(scene.flags.w % 64u) / 64.0);
        outDirect  = vec4(0.0, 0.0, 0.0, -1.0);
        return;
    }

    // DOOM-0867: how much of its light this texel of a lamp gives, from the art before filth, as
    // in the trace. A billboard only where it is itself a light, and never the weapon.
    float lampW = 0.0;
    if ((vFlags & FLAG_PSPRITE) == 0 && (worldSurf || (vFlags & FLAG_EMISSIVE) != 0)
        && id < ctrl.length() && (ctrl[id].flags & kCtrlLamp) != 0u)
        lampW = (ctrl[id].flags & GLOW_WHOLE) != 0u ? 1.0
              : hd ? emissiveMask(hdCol) : emissiveMaskShown(albedo);

    float gooWet = 0.0;
    if (kHdPipeline && (worldSurf || hd))
        albedo = hdAndFilthAlbedo(albedo, hd, hdCol, worldSurf,
                                  id < ctrl.length() ? ctrl[id].flags : 0u, hdOcc, gooWet);
    if (!wetOn)
        gooWet = 0.0;
    // Wet is smooth to the highlight, and liquid, not metal, whatever floor a puddle lies on.
    const float wetness = wetNukage ? 1.0 : gooWet;
    specR  = mix(specR, kWetRoughness, wetness);
    metal *= 1.0 - wetness;
#endif

    // Classic DOOM shades every surface by sector light + distance ONLY -- there
    // is no normal/directional term -- so a floor and a ceiling at the same
    // sector light and distance read equally bright. A directional term would darken
    // down-facing ceilings against floors, so it stays out (DOOM-0069).
    // (Wall "fake contrast" -- a small walls-only
    // +/-1 light-level step on axis-aligned segs -- is the only orientation
    // effect DOOM has; it belongs in a per-vertex build-time pass, not here.)
    //
    // DOOM-style distance diminishing, DOOM-0630's horror curve: a dim room's light falls
    // away with distance, faster the dimmer it is; a full-bright room keeps its light at
    // any distance, as in Classic. The weapon psprite is NDC, so vDist is meaningless there.
    float distLight = 1.0;
    if ((vFlags & FLAG_PSPRITE) == 0)
        distLight = horrorDistanceFade(vLight, vDist);

    // DOOM's non-directional sector light (with distance diminishing). This is the ambient
    // term SSAO occludes; it has no directional term (see the Classic note above). Both
    // factors are at most 1, so the max is BASE_SECTOR_DIM.
    float sect = horrorSectorShade(vLight) * distLight * BASE_SECTOR_DIM;
    // DOOM-0642's test switch: no sector light, except on the weapon, which keeps it until
    // stage 3, and on a sprite that is itself a light, unless its glow is off too.
    const uint lightOff = uint(scene.misc.y + 0.5);
    const bool glowOff  = (lightOff & 2u) != 0u;
    const int  keepSect = glowOff ? FLAG_PSPRITE : (FLAG_PSPRITE | FLAG_EMISSIVE);
    if ((lightOff & 1u) != 0u && (vFlags & keepSect) == 0)
        sect = 0.0;

    // DOOM-0170 L2b — accumulate AMBIENT (sector + bounce; AO-affected) and DIRECT (flashlight
    // + point lights; partly AO'd) into separate targets. Sprites and the weapon psprite are
    // billboards/cut-outs, so their whole shade goes to DIRECT — a depth-based world-geometry
    // AO must not darken a monster or the gun.
    bool spriteLike = (vFlags & (FLAG_SPRITE | FLAG_PSPRITE)) != 0;
    vec3 ambient = spriteLike ? vec3(0.0)        : albedo * sect;
    vec3 direct  = spriteLike ? albedo * sect    : vec3(0.0);

    // DOOM-0103 §4.3: the highlight, Blinn-Phong with the surface roughness and no shadow on
    // the point lights. World surfaces only, never the weapon. It is weighted like the traced
    // lobe: by specF0 (0.04 on plaster; DOOM-0517: the albedo on a metal, whose direct light
    // then has no matte part) and by the normalised lobe's (n + 8) / 8, so a broad highlight
    // is faint and a tight one bright. With the setting off, metal is matte as before.
#ifndef SINGLE_TARGET
    // Lava takes none (specOn), nor does nukage with the wet look off, as in the trace.
    specLit  = !kNoSpecular && worldSurf && specOn(scene.flags.y, liquid)
             && (liquid != LIQUID_NUKAGE || wetOn);
    diffW    = specLit ? 1.0 - metal : 1.0;
    specCol  = specLit ? specF0(albedo, metal) : vec3(0.0);
    specN    = specExponent(specR);
    specNorm = (specN + 8.0) / 8.0;
    specV    = normalize(vec3(pc.eyeX, pc.eyeY, pc.eyeZ) - vWorldPos);
    // DOOM-0538: a liquid mirrors more at a shallow angle, which is how a pool is always seen.
    // Other surfaces keep the flat share their look was tuned at.
    if (specLit && wetness > 0.0)
    {
        const float ndv = max(dot(shadeN, specV), 0.0);
        specCol = mix(specCol, fresnelSchlickMetallic(ndv, specCol), wetness);
    }

    // Before the lights, so they add to the glow: added after them, the glow drowned the
    // highlight and the ripple.
    if (liquid != 0u && !glowOff)
        addLiquidGlow(liquidGlowShown(liquid == LIQUID_NUKAGE ? kNukageGlow : kLavaGlow,
                                      vec3(srgbToLinear(albedo.r), srgbToLinear(albedo.g),
                                           srgbToLinear(albedo.b))), ambient, direct);
    if (kHdPipeline && gooWet > 0.0 && (lightOff & 1u) == 0u)
        addLiquidGlow(kPuddleGlow * kGooColour * gooWet, ambient, direct);
#endif

    // The stages that add light, in the order their terms sum. `flash` is what the flashlight
    // added, for the visor's headroom below (DOOM-0455).
    const float flash = addFlashlight(albedo, shadeN, sect, direct);
    addWorldLights(albedo, shadeN, sect, ambient, direct);

    // DOOM-0642 B5: a monster, item or model takes the same bounce and point lights, worked
    // out at its vertices by mesh.vert (zero when it takes none), all DIRECT like the rest of
    // its shade. Per vertex, not per pixel: per pixel cost a screen-filling monster about
    // 6 % of Solid's frame against a 5 % budget (spec 6).
    // B6: the weapon too, lit at the eye.
    if ((vFlags & (FLAG_SPRITE | FLAG_PSPRITE)) != 0)
        direct += albedo * bounceShown(sect, GI_BOUNCE_STRENGTH * vThingGi + vThingLit);

#ifndef SINGLE_TARGET
    ambient *= hdOcc;   // DOOM-0182: the HD AO map; 1.0 on everything else
    addOwnGlow(id, artAlbedo, glowOff, hdGlow, ambient, direct);
    const float lampHeld = lampW > 0.0 && !glowOff ? addLampGlow(id, lampW, albedo, ambient, direct) : 0.0;
    const bool selfLit = liquid != 0u && !glowOff;   // already shows its art fully lit
    // DOOM-0851: the light behind thin skin.
    if (worldSurf && !glowOff && id < ctrl.length() && (ctrl[id].flags & kCtrlSkin) != 0u)
        direct += albedo * kSkinGlowGain
                * skinGlow(vWorldPos, vec3(srgbToLinear(albedo.r), srgbToLinear(albedo.g), srgbToLinear(albedo.b)), scene.misc.x);
#else
    const bool selfLit = false;
#endif

    // DOOM-0455: the light-amp visor is a lamp at the camera, not a filter on the final
    // colour, so a room with no light still shows its shapes. It goes into DIRECT, which
    // the composite darkens by only half the AO, and it fills only the headroom sector
    // light and the flashlight leave, so a surface those two light tops out at its albedo as
    // in Classic's row 1 (bounce and point lights still add on top), and it fades out as that light rises to full, so a lit room
    // keeps its own shading. The weapon is full bright. The sky returned above.
    if (pc.fixedMode == RB_FIXED_VISOR)
    {
        if ((vFlags & FLAG_PSPRITE) != 0)
            direct = albedo;
        else if (!selfLit)
        {
            vec3  toEye = vec3(pc.eyeX, pc.eyeY, pc.eyeZ) - vWorldPos;
            float v     = visorShade(normalize(vNormal), normalize(toEye), vDist)
                        * visorLitFade(sect + flash, BASE_SECTOR_DIM);
            float room  = max(0.0, 1.0 - sect - flash);
            direct += VISOR_TINT * albedo * min(v, room);
        }
    }

    if (fadeDrop)
        discard;
#ifdef SINGLE_TARGET
    vec3 combined = ambient + direct;           // RT weapon overlay: combined into one target
    // DOOM-0455: the traced weapon is drawn after the blit, so the traced image's invert
    // cannot reach it. This target is display-referred already, so invert it here.
    if (pc.fixedMode == RB_FIXED_INVERT)
        combined = fixedInvert(combined);
    outColor   = vec4(combined, 1.0);
#else
    // DOOM-0170 L2b — pack forward-distance linear depth into DIRECT.a for the SSAO pass. The
    // raster camera is yaw-only, so d = (worldPos - eye)·forward is exactly the projection's
    // clip.w; ssao.frag reconstructs view positions from it. The weapon psprite has no world
    // position and must take no part in AO either, so it writes a negative tag of its own
    // (DOOM-0378). It used to write +1.0, the near plane, which made the weapon the nearest
    // possible occluder for the world pixels around it. -0.5 sits apart from every world
    // sprite (they write <= -1.0), so the bloom extract can tell the weapon from a monster.
    //
    // Sprites (monsters/items) are flat billboards standing on the floor. Feeding their real
    // depth to a screen-space AO makes the floor pixels beside them read the sprite as a near
    // wall — a black halo around every monster — and darkens the sprite's own silhouette. They
    // are grounded by blob shadows (L2d) instead, so they must not take part in SSAO at all.
    // Mark them by NEGATING the packed depth: ssao.frag treats a negative sample as "skip"
    // (neither receiver nor occluder). The tags are formulas/view_depth.glsl's: sky VIEWZ_SKY,
    // world [1, VIEWZ_WORLD_MAX], world sprites [-VIEWZ_WORLD_MAX, VIEWZ_SPRITE_MAX], the weapon VIEWZ_WEAPON.
    vec3  vfwd  = vec3(cos(pc.yaw), sin(pc.yaw), 0.0);
    float viewZ;
    if ((vFlags & FLAG_PSPRITE) != 0)
        viewZ = VIEWZ_WEAPON;
    else {
        float d = clamp(dot(vWorldPos - vec3(pc.eyeX, pc.eyeY, pc.eyeZ), vfwd), 1.0, VIEWZ_WORLD_MAX);
        viewZ = ((vFlags & FLAG_SPRITE) != 0) ? -d : d;   // sprites: negative = SSAO ignores
    }
    const vec3 lit = ambient + direct;
    outAmbient = vec4(ambient, lampHeld > 0.0 ? lampGainPack(max(lit.r, max(lit.g, lit.b)), lampHeld) : 1.0);
    outDirect  = vec4(direct, viewZ);
#endif
}
