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
           RG_ON = 13u, RG_FLASH = 14u, RG_STATIC_STEPS = 15u, RG_DYN_STEPS = 16u;

// DOOM-0868: a light's colour arrives as its true output (r_vulkan.cpp's RasterLightColour:
// brightness times area), so a big bright panel outshines a small lamp as it does in the
// traced view. RADIUS softens the falloff close up, in world units, where a light is not a
// point; a wall or flat light bigger than that softens over its own size. It MUST equal light_grid.h's RASTER_LIGHT_RADIUS, which scales that colour and sets
// each light's range from it (shader_mirror_test checks).
const uint  RASTER_LIGHT_FLOATS  = 8u;    // words per light record (r_vulkan.cpp)
const float RASTER_LIGHT_RADIUS  = 16.0;
const float RASTER_LIGHT_PLANE   = 3.0;    // a flat light gives nothing this close to its own plane
// DOOM-0652 B2: each light's polar wall map (light_grid.h, whose PolarCoord and PolarLit
// these copy). BINS directions round the light, each the 2D distance to the nearest wall
// that blocks it. A fragment is tested NBIAS off its surface along its geometric normal,
// and the shadow fades over SOFT units past the wall. All three MUST equal light_grid.h's.
const uint  RASTER_POLAR_BINS    = 256u;
const float RASTER_POLAR_NBIAS   = 4.0;
const float RASTER_POLAR_SOFT    = 4.0;

// DOOM-0869: each light's step map, the ledges, sills and lintels that hide the most in each
// direction. Both MUST equal light_grid.h's.
const uint  RASTER_STEP_SLOTS    = 2u;
const float RASTER_STEP_SOFT     = 4.0;

// light_grid.h's StepLit: how lit a point is past one edge.
float stepLit(uint edge, float t, float d, float lz, float z, float size)
{
    if (edge == 0u || d <= t) return 1.0;
    float u    = t / d;
    float lip  = float(int(edge << 16u) >> 16);
    float over = lz + (z - lz) * u - lip;
    float soft = max(size * (1.0 - u), RASTER_STEP_SOFT);
    return clamp(0.5 + ((edge >> 31u) != 0u ? RASTER_STEP_SOFT - over : over + RASTER_STEP_SOFT)
                       / (2.0 * soft), 0.0, 1.0);
}

// light_grid.h's StepsLit, for the step map at word m, between bins i0 and i1 at f: how lit the
// point at 2D distance d and height z is, past every edge that direction keeps.
float stepsLit(LightsRO L, uint m, uint i0, uint i1, float f, float d, float lz, float z, float size)
{
    float lit0 = 1.0, lit1 = 1.0;
    for (uint s = 0u; s < RASTER_STEP_SLOTS; s++)
    {
        uint e0 = L.u[m + i0 * RASTER_STEP_SLOTS + s], e1 = L.u[m + i1 * RASTER_STEP_SLOTS + s];
        if ((e0 | e1) == 0u) continue;
        float t0 = float((e0 >> 16u) & 0x7fffu) / 64.0, t1 = float((e1 >> 16u) & 0x7fffu) / 64.0;
        bool  one = ((e0 ^ e1) & 0x8000ffffu) == 0u && e0 != 0u && e1 != 0u;
        float l0 = stepLit(e0, one ? mix(t0, t1, f) : t0, d, lz, z, size);
        float l1 = one ? l0 : stepLit(e1, t1, d, lz, z, size);
        lit0 = min(lit0, l0);
        lit1 = min(lit1, l1);
    }
    return mix(lit0, lit1, f);
}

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
// DOOM-0868: how a surface takes the light, in linear light. GAIN is fitted, not derived, to
// pictures of the traced view at nine places: at that view's own exposure (1.4) every place
// came out too dark. CEIL is the level the sum rolls off towards.
const float POINT_LIGHT_GAIN = 8.0;
const float POINT_LIGHT_CEIL = 8.0;
// A pickup's pool: the same pair, on its own normalised colour (DOOM-0551).
const float PICKUP_LIGHT_GAIN     = 3.0;
const float PICKUP_LIGHT_STRENGTH = 0.7;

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
// range ends short of pos, it stands behind a surface facing n, or a wall or ledge stands
// between; n zero asks for no facing test. Otherwise dir is the unit direction to
// the light, lit its colour times its falloff (without the surface's facing term), and reach
// what the caller sorts it by: above zero a pickup's own pool, 0 any other light.
bool rasterLightAt(LightsRO L, RasterCell c, uint k, vec3 pos, vec2 wallP, vec3 n,
                   RL_OUT(vec3) dir, RL_OUT(vec3) lit, RL_OUT(float) reach)
{
    dir = vec3(0.0); lit = vec3(0.0); reach = 0.0;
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
    if (d2 >= range * range || dot(n, dd) < 0.0)
        return false;
    // DOOM-0652 B2 (spec 4.4): the wall distance in this direction, linearly
    // interpolated between the two nearest bins (light_grid.h's PolarLit), and a step SOFT
    // wide past it.
    vec2  wq = wallP - lc.xy;
    float pb = polarCoord(wq) - 0.5;
    float pf = floor(pb);
    uint  pm = L.u[st ? RG_STATIC_POLAR : RG_DYN_POLAR] + li * RASTER_POLAR_BINS;
    uint  i0 = uint(int(pf) + int(RASTER_POLAR_BINS)) % RASTER_POLAR_BINS;
    uint  i1 = (i0 + 1u) % RASTER_POLAR_BINS;
    float w0 = uintBitsToFloat(L.u[pm + i0]);
    float w1 = uintBitsToFloat(L.u[pm + i1]);
    float wd = length(wq);
    // A bin's sign says whether its direction keeps an edge in the step map.
    bool  edges = min(w0, w1) < 0.0;
    float vis = clamp((mix(abs(w0), abs(w1), pb - pf) - wd) / RASTER_POLAR_SOFT + 1.0, 0.0, 1.0);
    if (vis <= 0.0)
        return false;                  // a wall stands between
    // DOOM-0869: the ledges between. A flat light shows an edge its width only as far as the
    // sight line is steep.
    if (edges)
    {
        vec4  face = st ? unpackSnorm4x8(L.u[o + 7u]) : vec4(0.0);
        float seen = mix(1.0, min(abs(dd.z) / max(wd, 1.0), 1.0), abs(face.z));
        vis *= stepsLit(L, L.u[st ? RG_STATIC_STEPS : RG_DYN_STEPS] + li * RASTER_POLAR_BINS * RASTER_STEP_SLOTS,
                        i0, i1, pb - pf, wd, lc.z, pos.z, face.w * 127.0 * seen);
        if (vis <= 0.0)
            return false;              // a ledge stands between
    }
    vec3  col = vec3(uintBitsToFloat(L.u[o + 4u]), uintBitsToFloat(L.u[o + 5u]),
                     uintBitsToFloat(L.u[o + 6u]));
    dir = dd * inversesqrt(max(d2, 1e-8));
    // A moving light's last word is its reach. DOOM-0482: a pickup's is above zero and it
    // fades to nothing there, so it lights the floor around it, not the walls nearby.
    reach = st ? 0.0 : uintBitsToFloat(L.u[o + 7u]);
    float att = vis;
    if (reach > 0.0)
    {
        float w = clamp(1.0 - sqrt(d2) / reach, 0.0, 1.0);
        att *= w * w;               // its range is its reach: already zero there
    }
    else
    {
        // DOOM-0652 INV-2: (1 - (d/R)^4)^2, value and slope zero at the range.
        float q2 = d2 / (range * range);
        float w  = clamp(1.0 - q2 * q2, 0.0, 1.0);
        float soft2 = RASTER_LIGHT_RADIUS * RASTER_LIGHT_RADIUS;
        att *= w * w * soft2;
        // DOOM-0868: a lit wall or flat shines the way it faces, out of both sides, as the
        // traced view's does. Its own face takes none, or this stand-in just off
        // it would blotch its glow. The normal is short where they look different
        // ways; that share shines evenly.
        if (st)
        {
            vec4  face = unpackSnorm4x8(L.u[o + 7u]);   // its mean normal and size (PackLightFacing)
            float size = face.w * 127.0;
            float off  = max(abs(dot(face.xyz, dd)) - RASTER_LIGHT_PLANE, 0.0);
            att  *= off * inversesqrt(max(d2, 1e-8)) + 0.5 * max(1.0 - length(face.xyz), 0.0);
            soft2 = max(soft2, size * size);
        }
        att /= soft2 + d2;
    }
    lit = col * att;
    return true;
}

// Adds one light's lit (already times its facing term) to the sum its kind rolls off in.
// DOOM-0551: a pickup's rolls off in ppool, in every tier.
void rasterLightSort(vec3 lit, float reach, inout vec3 plight, inout vec3 ppool)
{
    if (reach > 0.0)      ppool  += lit;
    else                  plight += lit;
}

// The point light a surface takes from its two sums (each already times its facing term), in
// linear light. Each rolls off on its brightest channel, so a cluster of lights keeps its
// colour instead of washing to white.
vec3 rasterLightMix(vec3 plight, vec3 ppool)
{
    plight *= POINT_LIGHT_GAIN;
    plight /= 1.0 + max(plight.r, max(plight.g, plight.b)) / POINT_LIGHT_CEIL;
    // The room's lights can drown a pickup's pool: a potion once moved its floor by under 1
    // level in 255. So a pickup rolls off on its own.
    ppool *= PICKUP_LIGHT_GAIN;
    ppool /= 1.0 + max(ppool.r, max(ppool.g, ppool.b));
    return plight + PICKUP_LIGHT_STRENGTH * ppool;
}

#endif // RASTER_LIGHTS_GLSL
