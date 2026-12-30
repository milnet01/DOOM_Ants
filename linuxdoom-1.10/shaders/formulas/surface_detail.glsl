// surface_detail.glsl — DOOM-0273 §4.3: read a wall's or flat's derived surface map
// (surface_derive.h) and offset its UV by the height. One copy, included by the
// traced view (pathtrace.comp) and the rasterised one (mesh.frag).
//
// The map of material `id` is materialTex[SURF_BASE + id], RGBA8:
//   r, g = tangent-space normal x, y as 0.5 + 0.5 * n (+y down the picture, with V, unlike the HD maps); z is rebuilt
//   b    = height, 1.0 = the surface itself, lower = recessed
//   a    = roughness
// Every UV here is in 0..1 tile space (uv01 = hit UV / paletted texture size), and
// every helper returns one; the paletted colour wants texels, so the caller scales.
//
// The includer declares materialTex[] and defines, before the #include:
//   SURF_LANE        the setting's lane value (pc.misc7.x, or SceneUbo flags.x)
//   SURF_BASE        the first surface map's index in materialTex[] (misc7.z / flags.z)
//   SURF_SPRITE_BASE the first sprite id (numWall + numFlat); sprites have no map
#ifndef SURFACE_DETAIL_GLSL
#define SURFACE_DETAIL_GLSL

// The lane value meaning "on". r_vulkan.cpp's kSurfaceDetailOn is its twin
// (tests/shader_mirror_test.cpp holds them equal).
const uint SURF_DETAIL_ON = 1u;

// How deep the relief reads, as a fraction of a kSurfDepthRefTexels tile. The user halved
// it 2026-11-02 (DOOM-0535): the 2026-10-26 pick of 0.12 was made while the relief ran
// backwards, and read as wavy once it ran the right way. Derived heights come from luma,
// so it is tuned on its own.
const float kSurfHeightScale = 0.06;

// Below this tangent-space view z, the traced march takes its most steps.
const float kSurfMinViewZ = 0.05;

// The paletted texture's size in texels: uv01 = hit UV / this.
vec2 surfTexSize(uint id)
{
    return vec2(textureSize(materialTex[nonuniformEXT(id)], 0));
}

// The relief is equally deep in map units on every texture: kSurfHeightScale of a tile
// this many texels across. As a fraction of each texture's own size, a 256-texel wall
// got four times a 64-texel flat's depth and its dark parts slid as the player walked
// (DOOM-0527).
const float kSurfDepthRefTexels = 64.0;

// The relief's full depth in uv01 units, per axis, for material `id`.
vec2 surfDepthUV(uint id)
{
    return kSurfHeightScale * kSurfDepthRefTexels / surfTexSize(id);
}

bool surfHas(uint id)
{
    return SURF_LANE == SURF_DETAIL_ON && id < SURF_SPRITE_BASE;
}

// x, y, z = tangent-space normal; w = height 0..1.
vec4 surfSample(uint id, vec2 uv01)
{
    vec4 t = textureLod(materialTex[nonuniformEXT(SURF_BASE + id)], uv01, 0.0);
    vec2 xy = t.rg * 2.0 - 1.0;
    return vec4(xy, sqrt(max(1.0 - dot(xy, xy), 0.0)), t.b);
}

float surfRoughness(uint id, vec2 uv01)
{
    return textureLod(materialTex[nonuniformEXT(SURF_BASE + id)], uv01, 0.0).a;
}

float surfHeight(uint id, vec2 uv01)
{
    return textureLod(materialTex[nonuniformEXT(SURF_BASE + id)], uv01, 0.0).b;
}

// The march's last step: bisect between the step above the height field (prev) and the one
// below it (cur). heights are white = raised; depths run 0..1 into the surface. Shared by
// surfParallaxUV and hd_surface.glsl's hdParallaxUV, whose marches differ only in the map
// they read.
vec2 pomRefine(vec2 prevUV, vec2 curUV, float prevH, float curH, float prevD, float curD)
{
    float h0 = (1.0 - prevH) - prevD;              // gap above the surface, previous step
    float h1 = (1.0 - curH)  - curD;               // gap below it, this step
    float t  = h0 / max(h0 - h1, 1e-5);
    return mix(prevUV, curUV, clamp(t, 0.0, 1.0));
}

// The march surfParallaxUV and hd_surface.glsl's hdParallaxUV end with: step from uv0 into
// the surface until the ray dips below the height field, then refine. HEIGHT_AT(uv) is a
// macro reading the caller's height map, white = raised. Returns from the enclosing function.
// Seeding prev and cur from the true height at uv0 lets a first-step break (a sharp peak)
// bisect against the real surface.
#define POM_MARCH_RETURN(HEIGHT_AT, uv0, maxOff, steps)                               \
    float layer = 1.0 / float(steps);                                                 \
    float curH = HEIGHT_AT(uv0), prevH = curH;                                        \
    vec2  curUV = uv0, prevUV = uv0;                                                  \
    float curD = 0.0, prevD = 0.0;                                                    \
    for (int i = 0; i < steps; i++) {                                                 \
        prevUV = curUV; prevH = curH; prevD = curD;                                   \
        curD += layer;                               /* marched depth 0..1 */         \
        curUV = uv0 - maxOff * curD;                                                  \
        curH = HEIGHT_AT(curUV);                                                      \
        if (curD >= (1.0 - curH)) break;             /* dipped below the field */     \
    }                                                                                 \
    return pomRefine(prevUV, curUV, prevH, curH, prevD, curD)

// Traced view: hdParallaxUV's march over the derived height — steps into the surface
// until the ray dips below the height field, then one bisection. Primary hit only, no
// self-shadowing. viewTS is the unit direction toward the eye in the tangent frame.
// A flat map (height 1.0 everywhere) stops at once and returns uv01 unchanged.
vec2 surfParallaxUV(uint id, vec2 uv01, vec3 viewTS)
{
    float nv     = clamp(viewTS.z, kSurfMinViewZ, 1.0);
    int   steps  = int(mix(32.0, 16.0, nv));       // more steps at grazing angles
    // Offset limiting, as in surfOffsetUV: dividing by nv slid the march by whole
    // tiles at grazing views, wrapping onto another part of the texture (DOOM-0527).
    vec2  maxOff = viewTS.xy * surfDepthUV(id);
#define SURF_HEIGHT_AT(uv) surfHeight(id, uv)
    POM_MARCH_RETURN(SURF_HEIGHT_AT, uv01, maxOff, steps);
#undef SURF_HEIGHT_AT
}

// Rasterised view: parallax offset mapping with offset limiting, one height read. Height
// 1.0 is the surface, so it does not move there. No divide by viewTS.z: at grazing views
// that grew the shift to whole tiles and the texture slid as the player walked
// (DOOM-0527); without it the shift never exceeds surfDepthUV.
vec2 surfOffsetUV(uint id, vec2 uv01, vec3 viewTS)
{
    float h = surfHeight(id, uv01);
    return uv01 + surfDepthUV(id) * (h - 1.0) * viewTS.xy;
}

#endif // SURFACE_DETAIL_GLSL
