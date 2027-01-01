#version 460
//
// DOOM-0279 — the traced view drawn straight to the screen: RCAS (formulas/rcas.glsl) over
// this frame's TAAU history. Writing it to an image and copying that to the screen moved
// every pixel twice more. Sharpness Off pushes a scale of 0, which draws the history as it is.
// Full-screen triangle from overlay.vert; the same pixels as rcas.comp.
//
#extension GL_GOOGLE_include_directive : require
#include "formulas/rcas.glsl"

layout(set = 0, binding = 0) uniform sampler2D hist[2];   // TAAU history
layout(push_constant) uniform PC {
    uint  cur;     // the half TAAU wrote this frame
    float scale;   // RB_SharpnessScale
} pc;

layout(location = 0) out vec4 outColor;

vec3 at(ivec2 p)
{
    p = clamp(p, ivec2(0), textureSize(hist[0], 0) - 1);
    // Constant indices, as in taau.comp: a dynamic one needs a feature nobody asks for.
    return pc.cur == 0u ? texelFetch(hist[0], p, 0).rgb : texelFetch(hist[1], p, 0).rgb;
}

void main()
{
    const ivec2 p = ivec2(gl_FragCoord.xy);
    outColor = vec4(doom_rcas(at(p), at(p + ivec2(0, -1)), at(p + ivec2(-1, 0)),
                              at(p + ivec2(1, 0)), at(p + ivec2(0, 1)), pc.scale), 1.0);
}
