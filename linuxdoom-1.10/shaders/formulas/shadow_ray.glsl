// shadow_ray.glsl — DOOM-0836: where a shadow ray starts and how far it goes.
// pt_common.glsl's occluded() includes it, and tests/shadow_ray_test.cpp compiles this
// same file as C++.
#ifndef SHADOW_OUT
#define SHADOW_OUT(T) out T
#endif

// The ray from a point on a surface (normal n) to the sampled light point, which is dist
// along wi. It starts `lift` off the surface and is aimed again from there: kept parallel to
// wi it would pass the light's own plane before its end, where the light sits at a slant.
// It stops two lifts short of the light, so the light's face does not block it.
// tMin is `lift`. False when the light is too close for a ray that starts at tMin to have
// any length (DOOM-0093: tMax below tMin is not allowed); nothing blocks a light that close.
bool shadowRay(vec3 hitP, vec3 n, vec3 wi, float dist, float lift,
               SHADOW_OUT(vec3) origin, SHADOW_OUT(vec3) dir, SHADOW_OUT(float) tMax)
{
    origin = hitP + n * lift;
    vec3  d   = wi * dist - n * lift;
    float len = length(d);
    dir  = wi;
    tMax = lift;
    if (!(len > 3.0 * lift)) return false;
    dir  = d / len;
    tMax = len - 2.0 * lift;
    return true;
}
