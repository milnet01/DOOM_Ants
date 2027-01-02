#version 450
#extension GL_EXT_buffer_reference     : require
#extension GL_EXT_scalar_block_layout  : require
//
// DOOM-0008 Stage 1 — primary-visibility vertex shader. Transforms the level
// mesh (r_mesh.c, world units: x east, y north, z up) by the camera's
// view-projection matrix pushed each frame from RB_Vulkan_RenderView.
//
// The texel coords (vUV) interpolate; the texture id (vTexnum) and mesh flags (vFlags)
// are flat. mesh.frag picks the surface's material image from them. vLight carries the
// sector light for mesh.frag's sector shade term.
//

// DOOM-0170 L1a/L1b: the baked GI probes and the raster light grid. The fragment stage
// lights world surfaces with them; this stage lights Things (DOOM-0642 B5).
#include "formulas/gi_probe.glsl"
#include "formulas/raster_lights.glsl"

#include "formulas/mesh_push.glsl"   // pc, shared with mesh.frag

#include "formulas/mesh_vertex.glsl"   // inPos .. inFlags, shared with shadow.vert

layout(location = 0) out vec3  vNormal;
layout(location = 1) out vec2  vUV;
layout(location = 2) out float vLight;
layout(location = 3) flat out int vTexnum;
layout(location = 4) flat out int vFlags;
// noperspective: this is a screen-space quantity (sky panorama lookup), so it must
// interpolate linearly in window space, not perspective-correctly. That recovers
// each fragment's true screen pixel for the projected DOOM-0162 sky dome as well as
// the flat NDC backdrop quad (see the vScreenUV assignment below).
layout(location = 5) noperspective out vec2 vScreenUV;   // [0,1] across the frame; sky uses it
layout(location = 6) out float vDist;      // world distance camera->vertex (falloff)
layout(location = 7) out vec3  vWorldPos;  // world position; DOOM-0044 flashlight cone
// DOOM-0642 B5: a Thing's bounce and point light, worked out here at its vertices; zero
// on everything else. mesh.frag puts their sum through bounceShown and multiplies it by the
// albedo.
layout(location = 8) out vec3  vThingGi;
layout(location = 9) out vec3  vThingLit;

#include "formulas/mesh_flags.glsl"

// DOOM-0718: on in g.solidPipeline. See main().
layout(constant_id = 3) const bool kSolidLevel = false;

// DOOM-0642 B5/B6: a Thing's bounce and point light at pos, into vThingGi and vThingLit.
// A billboard has no side to it, so it is lit as an upright round body: half of what comes
// from the side, none from straight above or below. Anything else takes the Lambert term. noFlash leaves out the
// muzzle flash (the grid's RG_FLASH light).
// The same cell loop as mesh.frag's addWorldLights, which lights world surfaces per pixel:
// keep the two in step.
void thingLight(vec3 pos, vec3 nrm, bool billboard, bool noFlash)
{
    vThingGi = giIrradianceAt(pc.probes, pos, nrm);
    LightsRO L = pc.lights;
    if (L.u[RG_ON] == 0u)
        return;
    const uint flash = noFlash ? L.u[RG_FLASH] : 0u;   // its dynamic index + 1; 0 none
    RasterCell cl    = rasterCellAt(L, pos.xy);
    // Where the walls are tested from: NBIAS off the surface.
    vec2       wallP = pos.xy + nrm.xy * RASTER_POLAR_NBIAS;
    vec3 facing = billboard ? vec3(0.0) : nrm;
    vec3 plight = vec3(0.0), ppool = vec3(0.0);
    for (uint k = 0u; k < cl.ns + cl.nd; k++)
    {
        if (k >= cl.ns && L.u[cl.dIdx + (k - cl.ns)] + 1u == flash)
            continue;
        vec3  dir, lit;
        float reach;
        if (!rasterLightAt(L, cl, k, pos, wallP, facing, dir, lit, reach))
            continue;
        float ndl = billboard ? 0.5 * length(dir.xy) : max(dot(nrm, dir), 0.0);
        rasterLightSort(lit * ndl, reach, plight, ppool);
    }
    vThingLit = rasterLightMix(plight, ppool);
}

void main()
{
    // The weapon overlay (FLAG_PSPRITE) and the full-screen sky backdrop
    // (FLAG_SKY) arrive already in clip space (NDC, z=0), so they skip the
    // view-projection. Everything else -- ordinary world geometry AND the
    // DOOM-0162 world-space sky dome (FLAG_SKYDOME) -- is a world-space vertex
    // and runs through the MVP so it lands at the right depth and can occlude.
    vec4 clip = ((inFlags & (FLAG_PSPRITE | FLAG_SKY)) != 0)
              ? vec4(inPos, 1.0)
              : pc.mvp * vec4(inPos, 1.0);
    gl_Position = clip;
    // DOOM-0768: a sidedef face seen from behind is dropped here, before it is rasterised,
    // not pixel by pixel in mesh.frag's one-sided test. Each sidedef triangle lies in one
    // plane with one normal (a relief wall's too: wall_relief.h builds every quad that way),
    // so its three vertices agree and the whole triangle collapses to a point outside the
    // view. The one-unit margin covers rounding near edge-on: should a triangle's vertices
    // still disagree, all of them are behind it, so mesh.frag's one-sided test discards every
    // pixel it draws; kSolidLevel, which compiles that test out, settles it below instead.
    const float behind = meshSidedefFace(inFlags)
                       ? dot(inNormal, inPos - vec3(pc.eyeX, pc.eyeY, pc.eyeZ)) : -1.0;
    if (behind > 1.0 || (kSolidLevel && meshAlphaTested(inFlags)))
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
    // DOOM-0718: the solid pipeline has no one-sided test, so the last unit goes here too.
    // Moved past the far plane and not to a point: should the vertices disagree, the triangle
    // is cut within its own edge-on sliver instead of being stretched across the screen.
    else if (kSolidLevel && behind > 0.0)
        gl_Position.z = gl_Position.w + 1.0;
    vNormal = inNormal;
    vUV     = inUV;
    // Muzzle flash brightens the whole view; fullbright surfaces stay clamped at 1.
    vLight  = clamp(inLight + pc.extralight, 0.0, 1.0);
    vTexnum = inTexnum;
    vFlags  = inFlags;
    // Screen position in [0,1] for the sky panorama lookup. Taken from the clip xy
    // so it is correct for BOTH the NDC backdrop quad (w=1 -> inPos.xy*0.5+0.5, the
    // old formula) and the perspective-projected sky dome. Combined with the
    // noperspective qualifier, this gives every fragment its true screen pixel, so
    // the dome samples exactly the same sky the backdrop would at that pixel.
    // (Vulkan y points down, so .y=0 is the top.)
    vScreenUV = clip.xy / clip.w * 0.5 + 0.5;
    // World distance from the camera for the fragment's distance light falloff.
    // Meaningless for NDC psprite/sky verts; the fragment shader ignores it there.
    vDist = length(inPos - vec3(pc.eyeX, pc.eyeY, pc.eyeZ));
    // World position for the fragment's flashlight cone (DOOM-0044). Meaningless
    // for NDC psprite/sky verts; the fragment shader excludes those from the cone.
    vWorldPos = inPos;

    // DOOM-0642 B5 (spec 4.2): a monster, item or model takes the bounce and the point
    // lights a wall takes, here at its vertices so a screen-filling monster costs a few
    // vertices, not every pixel. Not a sprite that is itself a light: its own light would
    // light it. A billboard's normal faces the eye (r_mesh.c sprite_quad) and it has no
    // real one, so it is lit as an upright round body; a model's vertex has its own normal and
    // takes the Lambert term.
    vThingGi  = vec3(0.0);
    vThingLit = vec3(0.0);
    // As in mesh.frag, probeCount 0 (non-RT GPU or no bake) turns the point lights off with
    // the bounce: the plain sector-lit look.
    if (pc.probeCount > 0u)
    {
        if ((inFlags & (FLAG_SPRITE | FLAG_PSPRITE | FLAG_EMISSIVE)) == FLAG_SPRITE)
            thingLight(inPos, normalize(inNormal), (inFlags & FLAG_MODEL) == 0, false);
        // DOOM-0642 B6: the weapon is lit as a sprite standing where the player stands, at
        // the eye. Its normal for the bounce points back at the camera, the side of the gun
        // the player sees. Not by the muzzle flash, which would flood the gun it comes
        // from; the torch's cone skips the weapon in mesh.frag.
        else if ((inFlags & FLAG_PSPRITE) != 0)
            thingLight(vec3(pc.eyeX, pc.eyeY, pc.eyeZ), -vec3(cos(pc.yaw), sin(pc.yaw), 0.0),
                       true, true);
    }
}
