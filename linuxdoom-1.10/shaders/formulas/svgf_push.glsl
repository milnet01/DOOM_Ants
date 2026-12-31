// svgf_push.glsl — the push-constant block the SVGF temporal, a-trous and composite passes
// share: r_vulkan.cpp's SvgfPC. The table above that struct says what each lane of misc,
// misc2 and misc3 holds for each pass; each shader notes only what it reads.
//
// gposUnpack (gpos.glsl) turns a gpos texel back into a world point with a camera from here.
//
// The composite's block ends in the emission table's address: it defines SVGF_PC_MATEMIS and
// declares MatEmis before including this. The other passes' block stops short of it.
#ifndef SVGF_PUSH_GLSL
#define SVGF_PUSH_GLSL

layout(push_constant) uniform PC {
    vec4  prevPos;    // xyz = previous-frame camera position, w = its sub-pixel jitter x
    vec4  prevDir;    // xyz = previous-frame forward,         w = its sub-pixel jitter y
    vec4  prevRight;  // xyz = previous-frame right, w = tan(hFov/2)
    vec4  prevUp;     // xyz = previous-frame up,    w = tan(vFov/2)
    uvec4 misc;
    uvec4 misc2;
    uvec4 misc3;
    vec4  curPos;     // this frame's camera, as prevPos to prevUp give the last one's
    vec4  curDir;
    vec4  curRight;
    vec4  curUp;
#ifdef SVGF_PC_MATEMIS
    MatEmis matEmis;
#endif
} pc;

#endif // SVGF_PUSH_GLSL
