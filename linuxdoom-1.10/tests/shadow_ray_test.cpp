// shadow_ray_test.cpp — DOOM-0836: a shadow ray ends before the light's own face at every
// slant. Compiles the shipped shaders/formulas/shadow_ray.glsl as C++. No GPU needed.
#include "check_util.h"

#include <cmath>
#include <cstdio>

namespace {
struct vec3 { float x, y, z; };
vec3  operator+(vec3 a, vec3 b)  { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
vec3  operator-(vec3 a, vec3 b)  { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
vec3  operator*(vec3 a, float s) { return { a.x * s, a.y * s, a.z * s }; }
vec3  operator/(vec3 a, float s) { return { a.x / s, a.y / s, a.z / s }; }
float length(vec3 a)             { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }
#define SHADOW_OUT(T) T&
#include "../shaders/formulas/shadow_ray.glsl"
}

int main()
{
    // A floor point under a glowing ceiling, near the map's origin. Heights are floats around
    // 128, so an end within one float step of the ceiling is not told apart from it.
    const vec3  up = { 0.0f, 1.0f, 0.0f }, p = { 0.0f, 0.0f, 0.0f };
    const float H = 128.0f, lift = 1e-3f, step = 128.0f / 8388608.0f;
    for (int deg = 0; deg <= 85; deg += 5)
    {
        const float a    = (float)deg * 3.14159265f / 180.0f;
        const vec3  wi   = { std::sin(a), std::cos(a), 0.0f };
        const float dist = H / wi.y;
        vec3 o, d; float tMax;
        char msg[128];
        const bool cast = shadowRay(p, up, wi, dist, lift, o, d, tMax);
        const vec3 end  = o + d * tMax;
        std::snprintf(msg, sizeof msg, "%d degrees off vertical: the ray ends below the ceiling (%.6f)", deg, end.y);
        check(cast && end.y < H - step, msg);
        // It still reaches all but the last two lifts of the way, so a blocker is not missed.
        std::snprintf(msg, sizeof msg, "%d degrees off vertical: the ray stops two lifts from the light", deg);
        check(std::fabs(length(wi * dist - end) - 2.0f * lift) < 4e-4f, msg);
        check(std::fabs(length(d) - 1.0f) < 1e-5f, "the direction is a unit vector");
        check(o.y == lift, "the ray starts one lift off the surface");
    }

    // A light within three lifts casts nothing, and what it returns is still a legal ray.
    for (float dist : { 0.0f, 1e-3f, 2e-3f, 3.9e-3f })
    {
        vec3 o, d; float tMax;
        check(!shadowRay(p, up, up, dist, lift, o, d, tMax), "a light within reach of the lift is not blocked");
        check(tMax >= lift && std::fabs(length(d) - 1.0f) < 1e-5f, "a ray not cast is still a legal one");
    }
    return check_summary("shadow_ray");
}
