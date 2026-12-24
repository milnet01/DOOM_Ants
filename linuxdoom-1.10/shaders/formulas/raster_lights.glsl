// DOOM-0642 B5 — the raster light grid's read side, in ONE place. mesh.frag lights world
// surfaces with it per pixel; mesh.vert lights Things (sprites and models) with it per
// vertex, which keeps a screen-filling monster inside Solid's frame budget (spec 6).
//
// The includer must enable GL_EXT_buffer_reference and GL_EXT_scalar_block_layout first.
//
#ifndef RASTER_LIGHTS_GLSL
#define RASTER_LIGHTS_GLSL

// DOOM-0652 — the raster light grid, built from the same NEE emitter list (torches,
// lamps, emissive walls) by r_vulkan.cpp's BuildRasterPointLights. The comment above
// RASTER_LIGHT_FLOATS there documents the layout: 32-bit words holding a header (RG_*
// below), each cell's list of every light that reaches it, and the lights,
// RASTER_LIGHT_FLOATS words each.
// tests/light_glsl_test.cpp compiles this file as C++: it declares LightsRO itself and
// makes RL_OUT a reference.
#ifndef GLSL_AS_CPP
#define RL_OUT(T) out T
layout(buffer_reference, scalar) readonly buffer LightsRO { uint u[]; };
#endif
// Header words. MUST match r_vulkan.cpp's RG_* enum.
const uint RG_ORIGIN_X = 0u, RG_ORIGIN_Y = 1u, RG_INV_CELL = 2u, RG_W = 3u, RG_H = 4u,
           RG_IDX = 5u, RG_STATIC_LIGHTS = 6u, RG_CELLS = 7u, RG_DYN_LIGHTS = 8u,
           RG_DYN_CELLS = 9u, RG_DYN_IDX = 10u, RG_STATIC_POLAR = 11u, RG_DYN_POLAR = 12u,
           RG_ON = 13u, RG_FLASH = 14u;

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
const float POINT_LIGHT_STRENGTH = 0.7;
// DOOM-0645: the top level of the pool close to a lamp, added on top of the room's point
// light. Without it a lamp lit its walls evenly and nothing showed the light was the lamp's.
const float LAMP_POOL_STRENGTH   = 1.5;

// The two light lists of the grid cell holding p: static lights first, then dynamic.
struct RasterCell { uint ns, nd, sIdx, dIdx; };

RasterCell rasterCellAt(LightsRO L, vec2 p)
{
    uint  gw = L.u[RG_W], gh = L.u[RG_H];
    vec2  gp = (p - vec2(uintBitsToFloat(L.u[RG_ORIGIN_X]), uintBitsToFloat(L.u[RG_ORIGIN_Y])))
             * uintBitsToFloat(L.u[RG_INV_CELL]) + 0.5;
    uvec2 gc   = uvec2(clamp(ivec2(floor(gp)), ivec2(0), ivec2(gw, gh) - 1));
    uint  cell = gc.y * gw + gc.x;
    uint  sc   = L.u[RG_CELLS] + 2u * cell;
    uint  dc   = L.u[RG_DYN_CELLS] + 2u * cell;
    RasterCell c;
    c.ns   = L.u[sc + 1u];
    c.nd   = L.u[dc + 1u];
    c.sIdx = L.u[RG_IDX] + L.u[sc];
    c.dIdx = L.u[RG_DYN_IDX] + L.u[dc];
    return c;
}

// The k-th light of cell c, seen from pos, with walls tested from wallP (pos moved NBIAS off
// its surface, so a wall facing the light does not shadow itself). False when the light's
// range ends short of pos or a wall stands between. Otherwise dir is the unit direction to
// the light, lit its colour times its falloff (no facing term), and reach and pool what the
// caller sorts it by: reach > 0 a pickup's own pool, < 0 a lamp, 0 neither.
bool rasterLightAt(LightsRO L, RasterCell c, uint k, vec3 pos, vec2 wallP,
                   RL_OUT(vec3) dir, RL_OUT(vec3) lit, RL_OUT(float) reach, RL_OUT(float) pool)
{
    dir = vec3(0.0); lit = vec3(0.0); reach = 0.0; pool = 0.0;
    bool  st = k < c.ns;
    uint  li = st ? L.u[c.sIdx + k] : L.u[c.dIdx + (k - c.ns)];
    uint  o  = L.u[st ? RG_STATIC_LIGHTS : RG_DYN_LIGHTS] + li * RASTER_LIGHT_FLOATS;
    // Position and range first: a light whose range ends short of this point adds
    // nothing, so its other words are not read.
    vec3  lc    = vec3(uintBitsToFloat(L.u[o]), uintBitsToFloat(L.u[o + 1u]),
                       uintBitsToFloat(L.u[o + 2u]));
    float range = uintBitsToFloat(L.u[o + 3u]);
    vec3  dd = lc - pos;
    float d2 = dot(dd, dd);
    if (d2 >= range * range)
        return false;
    // DOOM-0652 B2 (spec 4.4): the wall distance in this direction, linearly
    // interpolated between the two nearest bins (light_grid.h's PolarLit), and a step SOFT
    // wide past it.
    vec2  wq = wallP - lc.xy;
    float pb = polarCoord(wq) - 0.5;
    float pf = floor(pb);
    uint  pm = L.u[st ? RG_STATIC_POLAR : RG_DYN_POLAR] + li * RASTER_POLAR_BINS;
    uint  i0 = uint(int(pf) + int(RASTER_POLAR_BINS)) % RASTER_POLAR_BINS;
    float w0 = uintBitsToFloat(L.u[pm + i0]);
    float w1 = uintBitsToFloat(L.u[pm + (i0 + 1u) % RASTER_POLAR_BINS]);
    float vis = clamp((mix(w0, w1, pb - pf) - length(wq)) / RASTER_POLAR_SOFT + 1.0, 0.0, 1.0);
    if (vis <= 0.0)
        return false;                  // a wall stands between
    vec3  col = vec3(uintBitsToFloat(L.u[o + 4u]), uintBitsToFloat(L.u[o + 5u]),
                     uintBitsToFloat(L.u[o + 6u]));
    // DOOM-0482: a pickup carries a reach and fades to nothing there, so it lights the
    // floor around it, not the walls nearby. 0 = no own reach. DOOM-0645: below zero is a
    // lamp. It lights the room like a 0 and also pools within -reach, or its even wash
    // cannot be seen to come from it.
    reach = uintBitsToFloat(L.u[o + 7u]);
    float d   = sqrt(d2);
    float att = vis / (1.0 + d2 * RASTER_INV_RADIUS2);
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
    dir = dd * inversesqrt(max(d2, 1e-8));
    lit = col * att;
    return true;
}

// Adds one light's lit (already times its facing term) to the sum its kind rolls off in.
// DOOM-0551: a light with a reach (a pickup's) rolls off in ppool, in every tier; a lamp
// also pools close by (DOOM-0645).
void rasterLightSort(vec3 lit, float reach, float pool,
                     inout vec3 plight, inout vec3 ppool, inout vec3 plamp)
{
    if (reach > 0.0)      ppool  += lit;
    else                  plight += lit;
    if (reach < 0.0)      plamp  += lit * pool;
}

// The point light a surface takes from its three sums (each already times its facing
// term): multiply by albedo. A big emissive surface enters as several clustered lights, so
// summing a cell's list over-counts one physical light. GAIN drives a single light up to
// visible fast, then a Reinhard roll-off caps the sum at < 1 per channel so a cluster
// saturates gracefully to its colour instead of stacking to white; STRENGTH is the max
// additive level after that.
vec3 rasterLightMix(vec3 plight, vec3 ppool, vec3 plamp)
{
    plight *= POINT_LIGHT_GAIN;
    plight = plight / (1.0 + plight);
    // The room's lights usually fill that roll-off, which left a pickup's pool too faint to
    // see: a potion moved its floor by under 1 level in 255. So a short-reach light rolls
    // off on its own, in Solid and Ultra alike.
    ppool *= POINT_LIGHT_GAIN;
    ppool = ppool / (1.0 + ppool);
    // DOOM-0645: a lamp's pool rolls off on its brightest channel, so it keeps the lamp's
    // colour where plight's per-channel roll-off has washed it to white.
    plamp *= POINT_LIGHT_GAIN;
    plamp /= 1.0 + max(plamp.r, max(plamp.g, plamp.b));
    return POINT_LIGHT_STRENGTH * (plight + ppool) + LAMP_POOL_STRENGTH * plamp;
}

#endif // RASTER_LIGHTS_GLSL
