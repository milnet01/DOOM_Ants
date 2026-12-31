// gpos.glsl — the traced view's per-pixel hit record, gpos (DOOM-0279), in ONE place:
// pathtrace.comp packs it, the three SVGF passes unpack it, and r_vulkan.cpp's -svgfdump
// unpacks it the same way.
//
// Hand-written, not exported from the Vestige Formula Workbench.
//
// Every denoiser pass reads gpos, and what those passes cost is mostly the bytes they move,
// so it holds 8 bytes a pixel, not a world position:
//   x  the hit's distance along the camera's forward axis, as float bits
//   y  bits 0-15 the material id, 0xFFFF for sky; bits 16-23 and 24-31 the bend, x and y
// The pixel's own ray gives the rest of the position. Behind a Spectre that ray was bent, so
// the bend says how far away, on screen, the hit really lies: signed steps of 1/512 of the
// picture's width. It is zero on every other pixel. Without it a moving Spectre left a trail
// of stale wall, because the denoiser took what was behind it for the wall straight ahead.
#ifndef GPOS_GLSL
#define GPOS_GLSL

const uint kGposSky = 0xFFFFu;

// The camera is pathtrace.comp's: pos.w and dir.w its sub-pixel jitter, right.w and up.w the
// tangents of its half angles.
uvec2 gposPack(vec3 hitP, uint id, bool bent, ivec2 p, vec4 pos, vec4 dir, vec4 right, vec4 up,
               int w, int h)
{
    vec3  rel   = hitP - pos.xyz;
    float depth = dot(rel, dir.xyz);
    ivec2 bend  = ivec2(0);
    if (bent && depth > 1e-3) {
        vec2 ndc = vec2(dot(rel, right.xyz) / right.w, -dot(rel, up.xyz) / up.w) / depth;
        vec2 at  = (ndc + 1.0) * 0.5 * vec2(w, h) - 0.5 - vec2(pos.w, dir.w);
        bend = ivec2(clamp(round((at - vec2(p)) * 512.0 / float(w)), -127.0, 127.0));
    }
    return uvec2(floatBitsToUint(depth),
                 min(id, kGposSky - 1u) | (uint(bend.x & 0xFF) << 16) | (uint(bend.y & 0xFF) << 24));
}

// The world point, and the material id in w (< 0 = sky).
vec4 gposUnpack(uvec2 g, ivec2 p, vec4 pos, vec4 dir, vec4 right, vec4 up, int w, int h)
{
    vec2  at   = vec2(p) + vec2(ivec2(g.yy << uvec2(8u, 0u)) >> 24) * (float(w) / 512.0);
    float ndcX = 2.0 * (at.x + 0.5 + pos.w) / float(w) - 1.0;
    float ndcY = 2.0 * (at.y + 0.5 + dir.w) / float(h) - 1.0;
    uint  id   = g.y & 0xFFFFu;
    return vec4(pos.xyz + uintBitsToFloat(g.x)
                        * (dir.xyz + right.xyz * (ndcX * right.w) - up.xyz * (ndcY * up.w)),
                id == kGposSky ? -1.0 : float(id));
}

#endif // GPOS_GLSL
