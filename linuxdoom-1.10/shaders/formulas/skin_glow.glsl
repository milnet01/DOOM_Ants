// skin_glow.glsl -- DOOM-0851: a soft light behind thin skin, on the hell levels' flesh.
// The one copy of the pattern; mesh.frag and pathtrace.comp include it, so both views and
// both tiers glow in the same places.
//
// It is light SHOWN, never cast: it is added to the surface the eye sees, and no emitter list
// or bounce reads it. DOOM-0850 is why: these floors once lit rooms as lamps do.
//
// The glow lies in patches in world space, so it runs on from wall to wall and wall to floor
// and does not repeat with the art. What the art lets through decides the rest: pale skin
// passes it, veins and folds stay dark across it, and grey iron, bone and stone stop it.
#ifndef SKIN_GLOW_GLSL
#define SKIN_GLOW_GLSL

// Needs pcgHash (pcg_hash.glsl, which has no include guard) from the including shader.

const uint  kCtrlSkin       = 4096u;   // RB_FLAG_SKIN in rb_materials.h
const float kSkinPatch      = 72.0;    // map units across a patch, about
const vec3  kSkinGlowEdge   = vec3(1.0, 0.06, 0.02);   // a patch's rim: deep in the flesh
const vec3  kSkinGlowMiddle = vec3(1.0, 0.27, 0.08);   // and its middle, where it is thinnest

// Smooth noise, 0 to 1, over cells one unit across.
float skinNoise(vec3 p)
{
    const vec3  c = floor(p);
    const vec3  f = p - c;
    const vec3  s = f * f * (3.0 - 2.0 * f);
    float       sum = 0.0;
    for (int i = 0; i < 8; i++)
    {
        const ivec3 o = ivec3(i & 1, (i >> 1) & 1, i >> 2);
        const uvec3 q = uvec3(ivec3(c) + o + 65536);   // far into the positive numbers
        const vec3  w = mix(1.0 - s, s, vec3(o));
        sum += w.x * w.y * w.z * float(pcgHash(q.x ^ pcgHash(q.y ^ pcgHash(q.z))) >> 8);
    }
    return sum / 16777215.0;
}

// The glow's slow beat: it swells to full and sinks to kSkinPulseLow and back. The beat travels,
// so the walls of a room do not blink as one. The period divides the hour the clock wraps at.
const float kSkinPulseSeconds = 5.0;
const float kSkinPulseLow     = 0.45;

float skinPulse(vec3 worldPos, float seconds)
{
    const float turn = seconds / kSkinPulseSeconds - dot(worldPos, vec3(1.0, 0.7, 1.3)) / 640.0;
    return mix(kSkinPulseLow, 1.0, 0.5 + 0.5 * sin(6.2831853 * turn));
}

// The light reaching the eye's side of the skin, before the albedo tints it; the caller
// scales it to its own view. albedo is linear.
vec3 skinGlow(vec3 worldPos, vec3 albedo, float seconds)
{
    const float peak  = max(albedo.r, max(albedo.g, albedo.b));
    const float flesh = smoothstep(0.35, 0.65, (albedo.r - albedo.b) / max(peak, 1e-4));
    const float thin  = smoothstep(0.03, 0.30, albedo.r);
    if (flesh * thin <= 0.0)
        return vec3(0.0);
    const vec3  p     = worldPos / kSkinPatch;
    const float lump  = 0.7 * skinNoise(p) + 0.3 * skinNoise(p * 2.7);
    const float glow  = smoothstep(0.36, 0.88, lump);
    return mix(kSkinGlowEdge, kSkinGlowMiddle, glow) * (glow * thin * flesh * skinPulse(worldPos, seconds));
}

#endif // SKIN_GLOW_GLSL
