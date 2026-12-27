#version 450
#extension GL_EXT_nonuniform_qualifier : require
//
// DOOM-0170 L2c — flashlight cast-shadow map, fragment stage (Pass A, §4.4).
//
// Depth is written automatically by the rasteriser; this stage exists only to punch
// alpha-tested cut-outs so monster/item billboards and masked mid-walls (grates/fences)
// cast their real silhouette instead of a solid rectangle. Opaque walls/flats never hit
// the discard. Reuses the bindless material array (set 0 = the shared g.ds set), with
// mesh.frag's id math for walls and sprites; flats never reach the alpha test.
//
layout(location = 0) in vec2 vUV;
layout(location = 1) flat in int vTexnum;
layout(location = 2) flat in int vFlags;

layout(push_constant) uniform Push {
    mat4 lightVP;
    int  numWall;
    int  numFlat;
} pc;

layout(set = 0, binding = 2) uniform sampler2D materialTex[];

#define HD_SET 1
#include "formulas/hd_set.glsl"       // hdHole; the default, all-paletted set outside Ultra
#include "formulas/mesh_flags.glsl"   // FLAG_*, meshModelLight, meshAlphaTested
#include "formulas/model_fade.glsl"   // FLAG_FADE_INV

void main()
{
    // DOOM-0508: the torch casts no shadow from a Spectre.
    if ((vFlags & FLAG_SHADOW) != 0)
        discard;

    if (meshModelLight(vFlags))
        discard;

    // DOOM-0631: while a model fades into its sprite both are drawn; only the model casts.
    if ((vFlags & FLAG_FADE_INV) != 0)
        discard;

    // Only cut-out surfaces need the test; opaque walls/flats and models cast solid.
    if (!meshAlphaTested(vFlags))
        return;

    // Unified bindless id, same mapping as mesh.frag (sprites last; a masked mid-wall
    // is a wall, so it uses the raw texnum).
    int id;
    if ((vFlags & FLAG_SPRITE) != 0) id = pc.numWall + pc.numFlat + vTexnum;
    else                             id = vTexnum;

    vec2  sz    = vec2(textureSize(materialTex[nonuniformEXT(id)], 0));
    float index = texture(materialTex[nonuniformEXT(id)], vUV / sz).r * 255.0;
    bool hole = index < 0.5;   // palette index 0 = transparent gap -> no occluder here
    if ((vFlags & FLAG_MASKED) != 0)
        hole = hdHole(uint(id), vUV / sz, hole);
    if (hole)
        discard;
}
