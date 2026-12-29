// liquid_art.glsl — DOOM-0860: a nukage or lava flat's art, read so that its repeat does not
// show as a grid across a pool. One copy for pathtrace.comp and mesh.frag.
//
// The includer has pcgHash and HD_TEX, and declares materialTex[] and paletteTex, before the
// #include.
#ifndef LIQUID_ART_GLSL
#define LIQUID_ART_GLSL

// The world is a net of triangles. Each corner slides the art by its own random amount, and a
// point blends its three corners' art, so no two patches of a pool line up. Not
// hd_surface.glsl's detile(): its square cells are blended evenly, which smears art this
// contrasty. So Ultra's HD nukage carries noDetile and comes here (shader_guards_test checks).
const float kLiquidPatch = 48.0;   // map units between corners. At 64, a flat's own period,
                                   // a tenth of the repeat was still there (2026-12-29).
// How much a dark texel weighs beside a bright one. Bright ridges win where patches meet, so
// the art keeps its contrast there.
const float kLiquidDark  = 0.5;

// The three corners round world position wp, and how near each is: 1 at the corner, 0 on the
// side facing it.
void liquidCorners(vec2 wp, out ivec2 corner[3], out vec3 near)
{
    // Skewed axes make the triangles' sides equal: 0.577 is 1/sqrt(3), 1.155 is 2/sqrt(3).
    const vec2  g  = vec2(wp.x - 0.57735027 * wp.y, 1.15470054 * wp.y) / kLiquidPatch;
    const ivec2 c  = ivec2(floor(g));
    const vec2  f  = g - floor(g);
    const int   up = f.x + f.y > 1.0 ? 1 : 0;           // which half of the skewed square
    corner[0] = c + ivec2(1, 0);
    corner[1] = c + ivec2(0, 1);
    corner[2] = c + ivec2(up);
    near.xy   = up == 1 ? 1.0 - f.yx : f;
    near.z    = 1.0 - near.x - near.y;
}

// A corner's slide, in tiles. In 64ths, so a 64-texel flat keeps its own pixel grid.
vec2 liquidShift(ivec2 corner)
{
    const uint h = pcgHash(uint(corner.x) * 0x9E3779B1u ^ uint(corner.y) * 0x85EBCA77u);
    return vec2(float(h & 63u), float((h >> 8u) & 63u)) / 64.0;
}

// A corner's weight where its art is this bright (display-encoded). To the 8th: narrow seams.
float liquidWeight(float near, float bright)
{
    float w = max(near, 0.0) * (kLiquidDark + bright);
    w *= w; w *= w;
    return w * w;
}

// The art of liquid flat id, display-encoded, at texel coordinate uv and world position wp.
vec3 liquidArt(uint id, vec2 uv, vec2 wp)
{
    ivec2 corner[3];
    vec3  near;
    liquidCorners(wp, corner, near);
    const vec2 uv01 = uv / vec2(textureSize(materialTex[nonuniformEXT(id)], 0));
    vec4 sum = vec4(0.0);
    for (int i = 0; i < 3; i++)
    {
        const float idx = textureLod(materialTex[nonuniformEXT(id)], uv01 + liquidShift(corner[i]), 0.0).r * 255.0;
        const vec3  c   = textureLod(paletteTex, vec2((idx + 0.5) / 256.0, 0.5), 0.0).rgb;
        sum += vec4(c, 1.0) * liquidWeight(near[i], max(c.r, max(c.g, c.b)));
    }
    return sum.rgb / sum.a;   // never 0: the nearest corner's near is at least a third
}

// The same for an HD albedo map, linear, at surface UV sUV. sUV comes back slid to the corner
// that weighs most, for the material's other maps, so relief sits where the colour does.
vec3 liquidArtHd(uint mapIdx, inout vec2 sUV, vec2 wp)
{
    ivec2 corner[3];
    vec3  near;
    liquidCorners(wp, corner, near);
    const vec2 base = sUV;
    vec4  sum  = vec4(0.0);
    float most = -1.0;
    for (int i = 0; i < 3; i++)
    {
        const vec2  at = base + liquidShift(corner[i]);
        const vec3  c  = HD_TEX(mapIdx, at).rgb;
        const float w  = liquidWeight(near[i], sqrt(max(c.r, max(c.g, c.b))));   // sqrt: roughly encoded
        sum += vec4(c, 1.0) * w;
        if (w > most)
        {
            most = w;
            sUV  = at;
        }
    }
    return sum.rgb / sum.a;
}

#endif // LIQUID_ART_GLSL
