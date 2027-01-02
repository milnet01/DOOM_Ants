// hd_set.glsl — DOOM-0042: the HD material set, one copy for the traced view
// (pathtrace.comp, set 3) and the rasterised one (mesh.frag, set 2; shadow.frag, set 1).
// binding 0 = the per-material control table (usePBR flag, map-slot indices, uvScale);
// binding 1 = the bindless RGBA8 PBR map array. Built per level by EnsureHdMaterials
// (r_vulkan.cpp); InitHdDefault seeds an all-paletted set so the set is always valid.
//
// The includer defines HD_SET, the set number, before the #include.
struct MatCtrl {
    int   maps[7];    // [0]alb [1]nrm [2]rgh [3]met [4]ao [5]emis [6]hgt; -1 = none
    float uvScale;    // across the tile
    float uvScaleV;   // up the tile
    float pomDepth;   // relief's full height in map units; 0 = kPomHeightScale of a tile
    uint  flags;      // rb_materials.h's RB_FLAG_* bits, the one list; the shaders' names are below
    uint  usePBR;     // 0 = paletted fallback
};
layout(set = HD_SET, binding = 0, std430) readonly buffer MatCtrlBuf { MatCtrl ctrl[]; };
layout(set = HD_SET, binding = 1) uniform sampler2D hdTex[];   // bindless RGBA8 PBR maps

// A normal map's texel as a tangent-space normal, for a frame whose B is dP/dV. The art is
// OpenGL's way up, +y towards the top of the picture, and V runs down it (DOOM-0833).
vec3 hdUnpackNormal(vec3 rgb) { return (rgb * 2.0 - 1.0) * vec3(1.0, -1.0, 1.0); }

// POM march depth (Task 14): the parallax offset spans at most this fraction of one UV tile.
const float kPomHeightScale = 0.06;

// MatCtrl.flags bits hd_surface.glsl and hdHole test, rb_materials.h's RB_FLAG_*. The others are named
// beside their readers: kCtrlBubbles (bubbles.glsl), GLOW_LINES (glow_lines.glsl), kCtrlSkin
// (skin_glow.glsl), the liquid bits (liquid.glsl, specular.glsl) and GLOW_WHOLE (emis_weight.glsl).
const uint kCtrlPom      = 1u;    // RB_FLAG_POM
const uint kCtrlNoDetile = 32u;   // RB_FLAG_NO_DETILE
const uint kCtrlNoFilth  = 512u;  // RB_FLAG_NO_FILTH
const uint kCtrlCutout   = 2048u; // RB_FLAG_CUTOUT

// DOOM-0855: is a see-through wall open here? uv01 is the 1993 art's UV, 0-1 across it, and
// artHole that art's own answer, which stands for every wall without a cutout picture. The
// three hole tests (mesh.frag, shadow.frag, pathtrace.comp) all ask here, so both views and
// the raster torch's shadow agree. A traced shadow ray takes the wall as solid (pathtrace.comp).
bool hdHole(uint id, vec2 uv01, bool artHole)
{
    if (id >= ctrl.length() || ctrl[id].usePBR == 0u || (ctrl[id].flags & kCtrlCutout) == 0u
        || ctrl[id].maps[6] < 0)
        return artHole;
    return textureLod(hdTex[nonuniformEXT(ctrl[id].maps[6])],
                      uv01 * vec2(ctrl[id].uvScale, ctrl[id].uvScaleV), 0.0).r < 0.5;
}
