#version 450
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_buffer_reference     : require
#extension GL_EXT_scalar_block_layout  : require
//
// DOOM-0008 Stage 1 — primary-visibility fragment shader (per-texel materials).
//
// Each surface samples one paletted material from a bindless array of R8 images
// (DOOM-0009 build step 1): the surface's unified id (walls first, then flats,
// then sprites) indexes materialTex[id], native REPEAT tiling wraps the UV, an
// 8-bit palette index is read, and that index is decoded to colour through the
// PLAYPAL lookup texture. One image per material (its own size, REPEAT address
// mode) replaces the single packed atlas + manual fract() wrap, so the future
// ray/path tracer can light each surface's real material by hit id. Keeping the
// art paletted (index + LUT, not pre-decoded RGB) preserves DOOM's exact colours.
//
// This is still a *bring-up* shader: the fixed-direction Lambert term below is
// placeholder shading to make the 3D read as 3D, NOT a tuned rendering curve. It
// is replaced wholesale by the Workbench-fitted path-traced lighting (DOOM-0009),
// so its constants are exempt from the "no magic constants" rule (INV-7), which
// governs the path tracer's formulas. Likewise colour is written straight to the
// sRGB swapchain (parity with the prior bring-up look); the scene-linear
// workflow lands with the path tracer.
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

// DOOM-0170 L2b — two colour outputs feeding the scene pass's two targets. outAmbient (0)
// is DOOM's non-directional light (sector light × distance + baked indirect bounce) — the
// term SSAO darkens (§4.3). outDirect (1) is the directional light (the DOOM-0044 flashlight
// cone + the §4.1 point lights) plus the FULL colour of sprites/sky/psprite, so ambient
// occlusion never dims a monster, the weapon, the sky, or a directly-lit surface. The
// composite recombines them as DIRECT + AO×AMBIENT; before L2b-2's AO it is a plain sum,
// so the split is invisible. Splitting HERE is the reason the scene pass grew a 2nd target.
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

// DOOM-0652 — the raster light grid, built from the same NEE emitter list (torches,
// lamps, emissive walls) by r_vulkan.cpp's BuildRasterPointLights. The comment above
// RASTER_LIGHT_FLOATS there documents the layout. 32-bit words: a header (RG_* below), each cell's list of every light that
// reaches it, and the lights, RASTER_LIGHT_FLOATS words each.
layout(buffer_reference, scalar) readonly buffer LightsRO { uint u[]; };
// Header words. MUST match r_vulkan.cpp's RG_* enum.
const uint RG_ORIGIN_X = 0u, RG_ORIGIN_Y = 1u, RG_INV_CELL = 2u, RG_W = 3u, RG_H = 4u,
           RG_IDX = 5u, RG_STATIC_LIGHTS = 6u, RG_CELLS = 7u, RG_DYN_LIGHTS = 8u,
           RG_DYN_CELLS = 9u, RG_DYN_IDX = 10u, RG_STATIC_POLAR = 11u, RG_DYN_POLAR = 12u,
           RG_ON = 13u;

// Must match mesh.vert's block byte-for-byte (shared push-constant range). The
// sky path reads pc.yaw to pan the panorama; numWall/numFlat give the material-id
// offsets (walls|flats|sprites); eyeX/Y/Z are vertex-only (folded into vDist
// there); the rest are vertex-only.
layout(push_constant) uniform Push {
    mat4  mvp;
    float extralight;
    float yaw;          // view yaw, radians
    float eyeX;
    float eyeY;
    float eyeZ;
    int   numWall;      // flats start at this id; sprites at numWall + numFlat
    int   numFlat;
    float flashlight;   // DOOM-0044 headlamp on/off (1=on); Solid raster cone
    // DOOM-0170 L1a/L1b: baked SH-L1 GI probes + per-subsector point lights read in
    // raster (RT-off). 64-bit device addresses (8-byte aligned; byte offset 96/104/112,
    // probeCount at 120) keep the block under the 128 B guaranteed floor.
    ProbesRO probes;    // baked SH-L1 probe lattice (DOOM-0652 B3; 0 if no bake)
    TriSs    triSs;      // unused here since DOOM-0652 B3; the push block keeps its shape
    LightsRO lights;     // DOOM-0652: the light grid
    uint     probeCount; // probes on the lattice; 0 disables the bounce and the lights
    // DOOM-0455: RB_FIXED_* (formulas/fixed_colormap.glsl) at offset 124. The block is
    // now 128 B, the guaranteed floor, so it is full: the next field needs a buffer.
    uint     fixedMode;
} pc;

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
// is on — when it is off the shadow pass is skipped and this is never sampled.
layout(set = 1, binding = 0) uniform sampler2D shadowMap;
// DOOM-0273: flags.x = surface detail (1 on; 0 off or no maps made), flags.y = DOOM-0103's
// specular setting (1 on), flags.z = the surface-map base in materialTex[], flags.w = a 35 Hz count
// for the Spectre's fuzz (DOOM-0508). Written
// every frame; lightVP only while the torch is on. r_vulkan.cpp's ShadowUboData mirrors it.
// DOOM-0182: hd.x = the grime overlay's slot in hdTex[], hd.y = the de-tile dial, hd.z = the
// dirt overlay's slot, hd.w = filth on.
// misc.x = seconds on the trace's ripple clock, for the bubbles (DOOM-0619). misc.y holds two
// bits as a float (r_vulkan.cpp's RoomLightOff and GlowOff): 1 drops the sector light
// (-sourcedlight, DOOM-0642), 2 drops every surface's own glow; -skyonly sets both.
layout(set = 1, binding = 1) uniform ShadowUbo { mat4 lightVP; uvec4 flags; uvec4 hd; vec4 misc; } shadow;

// Both builds light with the flashlight, whose cone is formulas.glsl's doomFlashlightCone
// (DOOM-0388). Its functions are guarded, so the second include below adds nothing.
#include "formulas/formulas.glsl"

// DOOM-0273: derived surface detail on walls and flats (one-sample parallax + the derived
// normal for the flashlight and point lights). Not in the weapon overlay build, which
// draws only the psprite.
#ifndef SINGLE_TARGET
#define SURF_LANE        shadow.flags.x
#define SURF_BASE        shadow.flags.z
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
#include "formulas/formulas.glsl"         // srgbToLinear, linearToSrgb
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
#define HD_DETILE_DIAL shadow.hd.y
#define HD_GRIME_ID    shadow.hd.x
#define HD_DIRT_ID     shadow.hd.z
#define HD_FILTH_ON    (shadow.hd.w != 0u)

// The trace's march with fewer steps. One height sample tore thin raised detail and doubled
// box edges (DOOM-0537), so baked walls need the march here too.
#define HD_POM_STEPS_FACING  12
#define HD_POM_STEPS_GRAZING 24
#include "formulas/hd_surface.glsl"
#include "formulas/bubbles.glsl"        // DOOM-0619: shared with the trace
#include "formulas/glow_lines.glsl"     // DOOM-0660: shared with the trace
#endif

const int FLAG_FLAT    = 0x1;   // matches RB_MESH_FLAT in r_mesh.h
const int FLAG_MASKED  = 0x2;   // matches RB_MESH_MASKED in r_mesh.h
const int FLAG_SPRITE  = 0x4;   // matches RB_MESH_SPRITE in r_mesh.h
const int FLAG_SHADOW  = 0x200; // matches RB_MESH_SHADOW in r_mesh.h
const int FLAG_EMISSIVE = 0x20; // matches RB_MESH_EMISSIVE in r_mesh.h: a sprite that is a light
const int FLAG_MODEL   = 0x400; // matches RB_MESH_MODEL in r_mesh.h
const int FLAG_PSPRITE = 0x8;   // matches RB_MESH_PSPRITE in r_mesh.h
const int FLAG_SKY     = 0x10;  // matches RB_MESH_SKY in r_mesh.h (NDC backdrop quad)
const int FLAG_SKYDOME = 0x40;  // matches RB_MESH_SKYDOME (world-space sky occluder)
const int FLAG_BLOB    = 0x80;  // matches RB_MESH_BLOB in r_mesh.h (blob-shadow decal)

const float PI = 3.14159265358979;

// DOOM-0170 L1a bounce strength (§9 Q1 tuning dial). 1.0 = the physically-correct
// baked indirect, matching the RT view (which reads the same probes). The bake's
// indirect irradiance is low (mean DC ~0.013 on E1M1), so this fill is faint on top
// of DOOM's bright flat sector light — the visible lift comes from L1b's direct
// point lights + a later sector-light rebalance; kept here as the tunable dial.
// MIRRORED by kGiBounceStrength in r_vulkan.cpp, which scales the AMBIENT bound
// DOOM-0331 INV-4 is read against; bloom_threshold_test.cpp fails if they differ.
const float GI_BOUNCE_STRENGTH = 1.0;

// DOOM-0170 L1b point-light dials (§6 seeds; §9 Q1/Q4 tuning). RADIUS is the half-bright
// distance (world units) and MUST equal light_grid.h's RASTER_LIGHT_RADIUS, which sets
// each light's range from it (shader_mirror_test checks). A light's colour arrives
// already normalised (r_vulkan.cpp's RasterLightColour), because the raw Le is a
// radiometric NEE value (sprite lamps carry a ×12 build boost) that summed as raw
// intensity blows straight to white. STRENGTH sets the max additive level after the sum
// is rolled off.
const uint  RASTER_LIGHT_FLOATS  = 8u;    // words per light record (r_vulkan.cpp)
const float RASTER_LIGHT_RADIUS  = 256.0; // DOOM-0630: lamps light pools, not whole rooms
const float RASTER_INV_RADIUS2   = 1.0 / (RASTER_LIGHT_RADIUS * RASTER_LIGHT_RADIUS);
// DOOM-0652 B2: each light's polar wall map (light_grid.h, whose PolarCoord and PolarLit
// these copy). BINS directions round the light, each the 2D distance to the nearest wall
// that blocks it. A fragment is tested NBIAS off its surface along its geometric normal,
// and the shadow fades over SOFT units past the wall. All three MUST equal light_grid.h's.
const uint  RASTER_POLAR_BINS    = 256u;
const float RASTER_POLAR_NBIAS   = 4.0;
const float RASTER_POLAR_SOFT    = 4.0;

// The diamond angle of d in bins, [0, RASTER_POLAR_BINS): light_grid.h's PolarCoord.
float polarCoord(vec2 d)
{
    float s = abs(d.x) + abs(d.y);
    if (s <= 0.0) return 0.0;
    float p = d.y >= 0.0 ? (d.x >= 0.0 ? d.y / s : 1.0 - d.x / s)
                         : (d.x <  0.0 ? 2.0 - d.y / s : 3.0 + d.x / s);
    p *= float(RASTER_POLAR_BINS) * 0.25;
    return p >= float(RASTER_POLAR_BINS) ? p - float(RASTER_POLAR_BINS) : p;
}
// Two decoupled dials so "how obvious a single lamp is" and "the ceiling that stops a
// cluster blowing to white" tune independently: GAIN sets how fast a light climbs to
// full before the roll-off (the pop), STRENGTH is the max additive level after it.
const float POINT_LIGHT_GAIN     = 3.0;
// DOOM-0103 §4.3: the rasterised highlight's top level, added to DIRECT after the roll-off.
// A look call (2026-11-04): at 2, COMPTILE's metal plates washed near white and bloomed; at 1
// they keep their grey and E2M1's red gleam is faint (traced view's is stronger).
const float kRasterSpecStrength  = 1.0;
const float POINT_LIGHT_STRENGTH = 0.7;
// DOOM-0645: the top level of the pool close to a lamp, added on top of the room's point
// light. Without it a lamp lit its walls evenly and nothing showed the light was the lamp's.
const float LAMP_POOL_STRENGTH   = 1.5;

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
    vec4 lc = shadow.lightVP * vec4(worldPos, 1.0);
    if (lc.w <= 0.0)
        return 1.0;
    vec3 ndc = lc.xyz / lc.w;                 // Vulkan clip: z already in [0,1]
    vec2 uv = ndc.xy * 0.5 + 0.5;
    if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0))))
        return 1.0;
    float cur = ndc.z - 0.0015;              // small depth bias vs. surface acne
    const float texel = 1.0 / 2048.0;        // matches kShadowDim (shader_mirror_test)
    float sum = 0.0;
    for (int y = -1; y <= 1; ++y)
    for (int x = -1; x <= 1; ++x)
        // textureLod: the caller branches per pixel, where implicit LOD is undefined.
        // The map has one mip, so level 0 is what texture() picked anyway.
        sum += (cur <= textureLod(shadowMap, uv + vec2(x, y) * texel, 0.0).r) ? 1.0 : 0.0;
    return sum / 9.0;
}

void main()
{
    // DOOM-0539: a light inside a pickup's model feeds the emitter list and is never seen.
    if ((vFlags & (FLAG_MODEL | FLAG_SPRITE)) == FLAG_MODEL)
        discard;
    // DOOM-0631: a model fading into its sprite shares the pixels with it. The dither drops
    // single pixels, so it discards only after the last texture read: a quad neighbour
    // discarded earlier leaves the implicit derivatives undefined. fadeDrop is tested at
    // every exit below.
    const bool fadeDrop = !modelFadeKeeps(vFlags, ivec2(gl_FragCoord.xy));

#ifndef SINGLE_TARGET
    // Every other sprite has already been drawn; the Spectre mask pass wants only Spectres.
    if (kSpectreMask && (vFlags & FLAG_SHADOW) == 0)
        discard;
#endif

    // Sky backdrop: a cylindrical panorama keyed on the view yaw, exactly like
    // classic DOOM. The sky is a wall texture (atlas id == texnum). 90 deg of
    // view spans one texture width; screen x maps to a ray-yaw offset via atan
    // (perspective, 90 deg horizontal FOV -> tan(45)=1), and pc.yaw pans it as
    // the player turns. Vertically the 128px sky fills the top half of the
    // frame with the horizon at screen centre. Fullbright, so no shade term and
    // the muzzle flash never touches it.
    // FLAG_SKY is the full-screen NDC backdrop quad; FLAG_SKYDOME is the DOOM-0162
    // world-space occluder. Both sample the sky panorama identically (screen yaw +
    // vScreenUV); they differ only in the vertex stage (NDC vs MVP-projected).
    if ((vFlags & (FLAG_SKY | FLAG_SKYDOME)) != 0)
    {
        int   id    = vTexnum;                  // the sky is a wall texture
        vec2  sz    = vec2(textureSize(materialTex[nonuniformEXT(id)], 0));
        float ndcX  = vScreenUV.x * 2.0 - 1.0;
        // DOOM's sky column is viewangle + xtoviewangle[x], and xtoviewangle is
        // +left/-right; ndcX is -left/+right, so the screen term is -atan(ndcX).
        float ang   = pc.yaw - atan(ndcX);
        float col   = ang / (PI * 0.5) * sz.x;  // REPEAT wraps the column
        // Vertical: DOOM's fixed sky scale -- one 320x200 logical screen pixel per
        // texel, with the texture's skytexturemid (row 100) pinned to the horizon
        // at screen centre. Mirrors classic r_sky (dc_texturemid = skytexturemid =
        // 100<<FRACBITS, dc_iscale = FRACUNIT).
        // The sqrt makes it a true cylinder around the viewer. A perspective view
        // stretches the sky sideways towards the frame's edges; without the same
        // stretch upwards, mountains widen and squash as they cross the screen, which
        // reads as an absurdly wide field of view. It is 1 at screen centre, so the
        // scale there is still classic's.
        float row   = 100.0 + (vScreenUV.y - 0.5) * 200.0 / sqrt(1.0 + ndcX * ndcX);
        // DOOM-0143/0162: below the horizon the fixed scale runs row past the 128px
        // sky texture. The old "* 2.0 then clamp to the base row" squashed the
        // panorama and showed a black band across distant outdoor views where the
        // floor did not reach the horizon (DOOM-0076); leaving the vertical REPEAT
        // instead wraps to the bright top-of-sky rows -- a bright band. Both are
        // wrong: the pixel is undefined (classic never draws sky below the horizon).
        // Clamp to stop the bright wrap, then fade the below-horizon strip into a
        // soft haze so sky dissolves into mist at the wall line rather than either
        // seam. This matters now DOOM-0162 draws the sky occluder in the raster view
        // (it fills the window below eye level). Mirrors pathtrace.comp skyPanorama;
        // col still REPEAT-wraps for the 360deg panorama.
        row = min(row, sz.y - 0.5);
        vec2  uv    = vec2(col, row) / sz;
        float idx   = texture(materialTex[nonuniformEXT(id)], uv).r * 255.0;
        vec3  skyCol = texture(paletteTex, vec2((idx + 0.5) / 256.0, 0.5)).rgb;
        const vec3 SKY_FOG_COL = vec3(0.5);     // neutral haze tone (see DOOM-0143)
        float fog   = smoothstep(0.50, 0.63, vScreenUV.y);
        vec3 skyOut = mix(skyCol, SKY_FOG_COL, fog);
#ifdef SINGLE_TARGET
        outColor    = vec4(skyOut, 1.0);
#else
        outDirect   = vec4(skyOut, 100000.0);   // sky: fullbright DIRECT + far depth (SSAO skips it)
        outAmbient  = vec4(0.0);                 // ...and never AO-darkened
#endif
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
    // without this test the same quad is drawn from behind as well.
    //
    // This includes MASKED mid-walls, which is the case that actually bit: E1M1's
    // line 458 is the secret room's doorway, and only sidedef 628 (the outside,
    // sector 53) carries the BROWNGRN midtexture -- sidedef 629 (inside, sector 58)
    // has none. Classic draws a two-sided midtexture PER SIDEDEF, so from inside it
    // draws nothing and the doorway is open; the mesh emitted one quad over the
    // whole 104..176 opening and showed it both ways, sealing the secret. A genuine
    // grate has a midtexture on BOTH sidedefs, so the seg walk emits TWO quads --
    // one per side, each facing its own sector -- and stays visible both ways.
    //
    // Tested against the stored normal rather than gl_FrontFacing so it remains
    // winding-agnostic. Flats, sprites, the psprite, both sky kinds and blob decals
    // are excluded; none of them is a sidedef face.
    if ((vFlags & (FLAG_FLAT | FLAG_SPRITE | FLAG_PSPRITE
                 | FLAG_SKY | FLAG_SKYDOME | FLAG_BLOB)) == 0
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
    // DOOM-0182: an HD material, read as the trace reads it (primaryHitSurface). hdOcc is its
    // AO, which only the ambient term takes.
    const bool worldSurf = (vFlags & (FLAG_SPRITE | FLAG_PSPRITE)) == 0;
    bool  hd     = false;
    vec3  hdCol  = vec3(0.0);
    float hdOcc  = 1.0;
    vec3  hdGlow = vec3(0.0);   // DOOM-0538: the HD emissive map, linear
    float specR  = 1.0;         // DOOM-0103: the highlight's roughness; 1.0 where no map gives one
    float metal  = 0.0;         // DOOM-0517: the HD metallic map; 0 everywhere else
    {
        // Tangent frame per pixel from screen derivatives (no vertex attribute carries one).
        // Taken outside the branch: derivatives are undefined in non-uniform control flow.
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
            const vec3 py = cross(dpy, n), px = cross(n, dpx);
            // Window y runs down the screen here, so py and px give minus the true gradients
            // on a surface facing the viewer; this sign makes them dP/du and dP/dv, as the
            // trace's frame is.
            const float hand = sign(dot(n, cross(dpx, dpy)));
            vec3 T = (py * dux.x + px * duy.x) * hand;
            vec3 B = (py * dux.y + px * duy.y) * hand;
            const bool frame = dot(T, T) > 1e-20 && dot(B, B) > 1e-20;
            vec2 sUV = baseUV;
            if (frame)
            {
                T = normalize(T);
                B = normalize(B);
                const vec3 dir = normalize(vWorldPos - vec3(pc.eyeX, pc.eyeY, pc.eyeZ));
                sUV = detileFor(mc) ? detilePOM(mc, baseUV, T, B, n, dir, dG, sz)
                                 : hdParallaxUV(mc, baseUV, T, B, n, dir, sz);
            }
            hdCol = detileFor(mc) ? detile(uint(mc.maps[0]), sUV, dG) : HD_TEX(mc.maps[0], sUV).rgb;
            if (mc.maps[4] >= 0)
                hdOcc = detileFor(mc) ? detileR(uint(mc.maps[4]), sUV, dG) : HD_TEX(mc.maps[4], sUV).r;
            if (mc.maps[5] >= 0)
                hdGlow = detileFor(mc) ? detile(uint(mc.maps[5]), sUV, dG) : HD_TEX(mc.maps[5], sUV).rgb;
            // DOOM-0619: rising bubbles in a marked model's liquid, pale in colour and in glow.
            if ((mc.flags & kCtrlBubbles) != 0u)
            {
                const float b = bubbleAt(vWorldPos, shadow.misc.x, hdGlow);
                hdCol  = mix(hdCol, kBubblePale, b);
                hdGlow = mix(hdGlow, kBubblePale * max(hdGlow.r, max(hdGlow.g, hdGlow.b)), b);
            }
            if (mc.maps[2] >= 0)
                specR = detileFor(mc) ? detileR(uint(mc.maps[2]), sUV, dG) : HD_TEX(mc.maps[2], sUV).r;
            if (mc.maps[3] >= 0)
                metal = detileFor(mc) ? detileR(uint(mc.maps[3]), sUV, dG) : HD_TEX(mc.maps[3], sUV).r;
            if (frame && mc.maps[1] >= 0)
            {
                const vec3 tn = detileFor(mc) ? detileNormalTS(uint(mc.maps[1]), sUV, dG)
                                           : HD_TEX(mc.maps[1], sUV).xyz * 2.0 - 1.0;
                shadeN  = normalize(tn.x * T + tn.y * B + tn.z * n);
            }
        }
        else if ((vFlags & FLAG_PSPRITE) == 0 && surfHas(uint(id)))
        {
            vec3 n  = normalize(vNormal);   // geometric
            vec3 py = cross(dpy, n), px = cross(n, dpx);
            const float hand = sign(dot(n, cross(dpx, dpy)));   // as the HD branch above
            vec3 T  = (py * dux.x + px * duy.x) * hand;
            vec3 B  = (py * dux.y + px * duy.y) * hand;
            if (dot(T, T) > 1e-20 && dot(B, B) > 1e-20)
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
    float index   = texture(materialTex[nonuniformEXT(id)], uv01).r * 255.0;

    // Sprites and two-sided masked mid-walls (grates/fences) store transparency
    // as palette index 0 (the gaps between posts); drop those texels so they
    // read as cut-outs, not boxes. A genuine index-0 (black) texel inside such
    // art is dropped too — DOOM art avoids it.
    // A model's UVs run across its HD atlas, not this art, so index means nothing there.
    if ((vFlags & (FLAG_SPRITE | FLAG_MASKED)) != 0 && (vFlags & FLAG_MODEL) == 0 && index < 0.5)
        discard;

    vec3  albedo  = texture(paletteTex, vec2((index + 0.5) / 256.0, 0.5)).rgb;
    const vec3 artAlbedo = albedo;   // the original art's texel, before HD art or filth

#ifndef SINGLE_TARGET
    // DOOM-0508: a Spectre draws no colour. The world pipeline drops it so what stands behind
    // survives; the mask pass, on the same cut-out shape, leaves its mark and the wave phase
    // in AMBIENT's alpha for composite.frag, the only stage that can read what is behind.
    if ((vFlags & FLAG_SHADOW) != 0)
    {
        if (!kSpectreMask)
            discard;
        if (fadeDrop)
            discard;
        // The pipeline writes alpha alone, blended by MAX (r_vulkan.cpp), so the mark
        // (2 + phase) beats any alpha behind it, and the -1.0 leaves the depth tag behind
        // it in place: the sky keeps 100000, so invulnerability does not invert it.
        outAmbient = vec4(0.0, 0.0, 0.0, 2.0 + float(shadow.flags.w % 64u) / 64.0);
        outDirect  = vec4(0.0, 0.0, 0.0, -1.0);
        return;
    }

    // DOOM-0182: in Ultra the filth lands on every world surface, HD or paletted, as in the
    // trace. It works in linear; this pass, like the palette, is display-encoded. A pickup
    // model (DOOM-0539) takes its colour from its HD map here and no filth: it stays a sprite.
    if (kHdPipeline && (worldSurf || hd))
    {
        vec3 lin = hd ? hdCol : vec3(srgbToLinear(albedo.r), srgbToLinear(albedo.g), srgbToLinear(albedo.b));
        if (worldSurf && filthOn())
        {
            float gooWet;
            lin = applyGrime(lin, vWorldPos, normalize(vNormal), hdOcc, gooWet);
        }
        // Filth can lift a texel past 1.0, harmless in the trace's HDR but not to this pass,
        // whose sector term and bloom threshold assume albedo tops out at 1.0.
        lin = min(lin, vec3(1.0));
        albedo = vec3(linearToSrgb(lin.r), linearToSrgb(lin.g), linearToSrgb(lin.b));
    }
#endif

    // Classic DOOM shades every surface by sector light + distance ONLY -- there
    // is no normal/directional term -- so a floor and a ceiling at the same
    // sector light and distance read equally bright. An earlier Lambert key
    // light here (0.55 + 0.45*dot(N,L)) dropped down-facing ceilings to ~0.55x
    // and pushed dim ones to black, while floors sat near 0.93x (DOOM-0069);
    // faithful lighting omits it. (Wall "fake contrast" -- a small walls-only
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
    // term SSAO occludes; an earlier Lambert key light here was dropped as unfaithful (see
    // the DOOM-0069 note above). Both factors are at most 1, so the max is BASE_SECTOR_DIM.
    float sect = horrorSectorShade(vLight) * distLight * BASE_SECTOR_DIM;
    // DOOM-0642's test switch: no sector light, except on the weapon, which nothing else
    // lights, and on a sprite that is itself a light, unless its glow is off too.
    const uint lightOff = uint(shadow.misc.y + 0.5);
    const bool glowOff  = (lightOff & 2u) != 0u;
    const int  keepSect = glowOff ? FLAG_PSPRITE : (FLAG_PSPRITE | FLAG_EMISSIVE);
    if ((lightOff & 1u) != 0u && (vFlags & keepSect) == 0)
        sect = 0.0;

    // DOOM-0170 L2b — accumulate AMBIENT (sector + bounce; AO-affected) and DIRECT (flashlight
    // + point lights; never AO'd) into separate targets. Sprites and the weapon psprite are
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
    const bool  specLit  = !kNoSpecular && shadow.flags.y != 0u && worldSurf;
    const float diffW    = specLit ? 1.0 - metal : 1.0;
    const vec3  specCol  = specLit ? specF0(albedo, metal) : vec3(0.0);
    const float specN    = specExponent(specR);
    const float specNorm = (specN + 8.0) / 8.0;
    const vec3  specV    = normalize(vec3(pc.eyeX, pc.eyeY, pc.eyeZ) - vWorldPos);
#else
    const float diffW    = 1.0;
#endif

    // DOOM-0044 player flashlight (Solid tier / ray tracing OFF): an additive
    // raster spotlight at the eye, aimed along the view yaw. Cast shadows come from
    // the L2c shadow map (flashlightShadow). Skips the sky (returned above) and the
    // NDC weapon psprite (vWorldPos is meaningless there). The cone cosines match
    // the path tracer's so both tiers feel like the same lamp. It is a DIRECT term.
    // The additive amount is capped at (1 - sect) so a fully-lit surface still tops out
    // at albedo (matching the pre-L2b combined clamp(sect+flash,0,1)); the split is a no-op.
    // `flash` is hoisted for the visor's headroom below (DOOM-0455): 0 where the lamp is off.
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
        float lit    = spot * fall * facing;
        // L2c cast-shadow PCF: nine taps, so only where the beam lands (DOOM-0408). It
        // only multiplies, so skipping it where lit is 0 changes no pixel.
        float sh     = lit > 0.0 ? flashlightShadow(vWorldPos) : 1.0;
        flash  = min(lit * sh, max(0.0, 1.0 - sect));
        direct += albedo * (flash * diffW);
#ifndef SINGLE_TARGET
        if (specLit && lit > 0.0)
        {
            float ndh = max(dot(shadeN, normalize(specV - fdir)), 0.0);
            direct += kRasterSpecStrength * min(pow(ndh, specN) * specNorm * lit * sh, 1.0) * specCol;
        }
#endif
    }

    // DOOM-0170 L1a/L1b: baked indirect bounce (AMBIENT) + the light grid's point lights
    // (DIRECT), on world surfaces (RT-off). Both are found by world position (DOOM-0652),
    // so neither changes at a BSP split. Flag test first so sprites/psprite/sky
    // short-circuit before reading probeCount. Off when probeCount==0 (non-RT GPU or no
    // bake) -> the plain sector-lit look.
    if ((vFlags & (FLAG_SPRITE | FLAG_PSPRITE | FLAG_SKY | FLAG_SKYDOME)) == 0 &&
        pc.probeCount > 0u)
    {
        {
            vec3 nrm = normalize(vNormal);
            ambient += GI_BOUNCE_STRENGTH * albedo * giIrradianceAt(pc.probes, vWorldPos, nrm);

            // DOOM-0652: direct light from every light whose range reaches this
            // fragment's cell of the light grid. Each is a point stand-in for a cluster of
            // NEE area lights (or one moving sprite's): its colour, a smooth inverse-square
            // falloff (half-bright at RADIUS) windowed to exactly zero at its range, and a
            // Lambert facing term. No cast shadows (that is the RT-on / key-light job,
            // §4.4); a light's polar wall map stops it at the walls between (B2).
            vec3 plight = vec3(0.0);
            vec3 ppool  = vec3(0.0);   // DOOM-0539/0551: pickup lights, see below
            vec3 plamp  = vec3(0.0);   // DOOM-0645: the pool close to a lamp, see below
#ifndef SINGLE_TARGET
            vec3 pspec  = vec3(0.0);   // DOOM-0103: every slot's highlight, beside plight
#endif
            LightsRO L = pc.lights;
            if (L.u[RG_ON] != 0u)
            {
                uint  gw  = L.u[RG_W], gh = L.u[RG_H];
                vec2  gp  = (vWorldPos.xy - vec2(uintBitsToFloat(L.u[RG_ORIGIN_X]),
                                                 uintBitsToFloat(L.u[RG_ORIGIN_Y])))
                          * uintBitsToFloat(L.u[RG_INV_CELL]) + 0.5;
                uvec2 gc  = uvec2(clamp(ivec2(floor(gp)), ivec2(0), ivec2(gw, gh) - 1));
                uint  cell = gc.y * gw + gc.x;
                uint  sc   = L.u[RG_CELLS] + 2u * cell;
                uint  sFirst = L.u[sc], ns = L.u[sc + 1u];
                uint  dc   = L.u[RG_DYN_CELLS] + 2u * cell;
                uint  dFirst = L.u[dc], nd = L.u[dc + 1u];
                // The header words the loop needs, read once.
                uint  sLights = L.u[RG_STATIC_LIGHTS], sIdx = L.u[RG_IDX] + sFirst;
                uint  dLights = L.u[RG_DYN_LIGHTS],    dIdx = L.u[RG_DYN_IDX] + dFirst;
                uint  sPolar  = L.u[RG_STATIC_POLAR],  dPolar = L.u[RG_DYN_POLAR];
                // Where the walls are tested from: NBIAS off the surface, so a wall facing
                // the light does not shadow itself; a floor's offset has no 2D part.
                vec2  wallP = vWorldPos.xy + nrm.xy * RASTER_POLAR_NBIAS;
                for (uint k = 0u; k < ns + nd; k++)
                {
                    uint li = k < ns ? L.u[sIdx + k] : L.u[dIdx + (k - ns)];
                    uint o  = (k < ns ? sLights : dLights) + li * RASTER_LIGHT_FLOATS;
                    // Position and range first: a light whose range ends short of this
                    // fragment adds nothing, so its other words are not read.
                    vec3  c     = vec3(uintBitsToFloat(L.u[o]), uintBitsToFloat(L.u[o + 1u]),
                                       uintBitsToFloat(L.u[o + 2u]));
                    float range = uintBitsToFloat(L.u[o + 3u]);
                    vec3  dd  = c - vWorldPos;
                    float d2  = dot(dd, dd);
                    if (d2 >= range * range)
                        continue;
                    // DOOM-0652 B2 (spec 4.4): the wall distance in this direction, linearly
                    // interpolated between the two nearest bins (light_grid.h's PolarLit),
                    // and a step SOFT wide past it.
                    vec2  wq  = wallP - c.xy;
                    float pb  = polarCoord(wq) - 0.5;
                    float pf  = floor(pb);
                    uint  pm  = (k < ns ? sPolar : dPolar) + li * RASTER_POLAR_BINS;
                    uint  i0  = uint(int(pf) + int(RASTER_POLAR_BINS)) % RASTER_POLAR_BINS;
                    float w0  = uintBitsToFloat(L.u[pm + i0]);
                    float w1  = uintBitsToFloat(L.u[pm + (i0 + 1u) % RASTER_POLAR_BINS]);
                    float vis = clamp((mix(w0, w1, pb - pf) - length(wq)) / RASTER_POLAR_SOFT + 1.0,
                                      0.0, 1.0);
                    if (vis <= 0.0)
                        continue;                  // a wall stands between
                    vec3  col   = vec3(uintBitsToFloat(L.u[o + 4u]), uintBitsToFloat(L.u[o + 5u]),
                                       uintBitsToFloat(L.u[o + 6u]));
                    // DOOM-0482: a pickup carries a reach and fades to nothing there, so it
                    // lights the floor around it, not the walls nearby. 0 = no own reach.
                    // DOOM-0645: below zero is a lamp. It lights the room like a 0 and also
                    // pools within -reach, or its even wash cannot be seen to come from it.
                    float reach = uintBitsToFloat(L.u[o + 7u]);
                    float d   = sqrt(d2);
                    float att = vis / (1.0 + d2 * RASTER_INV_RADIUS2);
                    float pool = 0.0;
                    if (reach != 0.0)
                    {
                        float w = clamp(1.0 - d / abs(reach), 0.0, 1.0);
                        pool = w * w;
                    }
                    if (reach > 0.0)
                        att *= pool;       // a pickup's range is its reach: already zero there
                    else
                    {
                        // DOOM-0652 INV-2: (1 - (d/R)^4)^2, value and slope zero at the range.
                        float q2 = d2 / (range * range);
                        float t  = clamp(1.0 - q2 * q2, 0.0, 1.0);
                        att *= t * t;
                    }
                    float ndl = max(dot(shadeN, dd * inversesqrt(max(d2, 1e-8))), 0.0);
#ifndef SINGLE_TARGET
                    if (specLit && ndl > 0.0)
                    {
                        float ndh = max(dot(shadeN, normalize(dd * inversesqrt(max(d2, 1e-8)) + specV)), 0.0);
                        pspec += pow(ndh, specN) * specNorm * ndl * col * att;
                    }
#endif
                    // DOOM-0551: a light with a reach (a pickup's) rolls off in ppool, in every tier.
                    vec3 lit = col * att * ndl;
                    if (reach > 0.0)      ppool  += lit;
                    else                  plight += lit;
                    if (reach < 0.0)      plamp  += lit * pool;
                }
            }
            // A big emissive surface enters as several clustered lights, so summing a
            // cell's list over-counts one physical light. GAIN drives a single light up to
            // visible fast, then a Reinhard roll-off caps the accumulated point light at
            // < 1 per channel so a cluster saturates gracefully to its colour instead of
            // stacking to white; STRENGTH is the max additive level after that.
            plight *= POINT_LIGHT_GAIN;
            plight = plight / (1.0 + plight);
            // The room's lights usually fill that roll-off, which left a pickup's pool too faint to
            // see: a potion moved its floor by under 1 level in 255. So a short-reach light rolls off
            // on its own, in Solid and Ultra alike.
            ppool *= POINT_LIGHT_GAIN;
            ppool = ppool / (1.0 + ppool);
            // DOOM-0645: a lamp's pool rolls off on its brightest channel, so it keeps the
            // lamp's colour where plight's per-channel roll-off has washed it to white.
            plamp *= POINT_LIGHT_GAIN;
            plamp /= 1.0 + max(plamp.r, max(plamp.g, plamp.b));
            direct += albedo * ((POINT_LIGHT_STRENGTH * (plight + ppool) + LAMP_POOL_STRENGTH * plamp) * diffW);   // point lights are DIRECT
#ifndef SINGLE_TARGET
            // The same gain and roll-off as plight, so one panel's many slots cannot stack
            // the highlight to white.
            pspec  *= POINT_LIGHT_GAIN;
            pspec   = pspec / (1.0 + pspec);
            direct += kRasterSpecStrength * pspec * specCol;
#endif
        }
    }

#ifndef SINGLE_TARGET
    ambient *= hdOcc;   // DOOM-0182: the HD AO map; 1.0 on everything else
    // DOOM-0660: a teleporter's drawn lines glow here as in the trace. The lines are found
    // in the original art, as the trace finds them; Ultra's HD pad is darker and would pass
    // the test over its whole field. The control table is bound in Solid too
    // (InitHdDefault), so this needs no HD pipeline.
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
#endif

    // DOOM-0455: the light-amp visor is a lamp at the camera, not a filter on the final
    // colour, so a room with no light still shows its shapes. It goes into DIRECT, which
    // the composite darkens by only half the AO, and it fills only the headroom sector
    // light and the flashlight leave, so a lit surface tops out at its albedo as in
    // Classic's row 1, and it fades out as that light rises to full, so a lit room
    // keeps its own shading. The weapon is full bright. The sky returned above.
    if (pc.fixedMode == RB_FIXED_VISOR)
    {
        if ((vFlags & FLAG_PSPRITE) != 0)
            direct = albedo;
        else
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
    vec3 lit = ambient + direct;                // RT weapon overlay: combined into one target
    // DOOM-0455: the traced weapon is drawn after the blit, so the traced image's invert
    // cannot reach it. This target is display-referred already, so invert it here.
    if (pc.fixedMode == RB_FIXED_INVERT)
        lit = fixedInvert(lit);
    outColor   = vec4(lit, 1.0);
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
    // (neither receiver nor occluder). Sky stays +100000 (> its far guard); world stays [1, ∞);
    // world sprites are (-∞, -1]; the weapon is -0.5.
    vec3  vfwd  = vec3(cos(pc.yaw), sin(pc.yaw), 0.0);
    float viewZ;
    if ((vFlags & FLAG_PSPRITE) != 0)
        viewZ = -0.5;
    else {
        float d = max(dot(vWorldPos - vec3(pc.eyeX, pc.eyeY, pc.eyeZ), vfwd), 1.0);
        viewZ = ((vFlags & FLAG_SPRITE) != 0) ? -d : d;   // sprites: negative = SSAO ignores
    }
    outAmbient = vec4(ambient, 1.0);
    outDirect  = vec4(direct, viewZ);
#endif
}
