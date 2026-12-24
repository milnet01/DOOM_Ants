// nee_glsl.h — DOOM-0798: the shipped light picks, shaders/formulas/light_pick.glsl,
// compiled as C++ for the tests, with stand-ins for what its includer declares.
#ifndef NEE_GLSL_H
#define NEE_GLSL_H

#include <cstdint>
#include <cstring>

namespace nee_glsl {
typedef uint32_t uint;

struct Emitters { const float* e; };
struct NeeLists { const uint* w; };
struct EmitSec  { const uint* s; };

// GLSL tests a buffer reference for null through its address as two words.
struct uvec2 {
    bool x, y;
    explicit uvec2(uint v) : x(v != 0u), y(v != 0u) {}
    explicit uvec2(NeeLists n) : x(n.w != nullptr), y(n.w != nullptr) {}
};
struct bvec2 { bool x, y; };
static inline bvec2 equal(uvec2 a, uvec2 b) { return { a.x == b.x, a.y == b.y }; }
static inline bool  all(bvec2 v) { return v.x && v.y; }
static inline float uintBitsToFloat(uint u) { float f; std::memcpy(&f, &u, sizeof f); return f; }
static inline float max(float a, float b) { return a > b ? a : b; }

// The shader's PRNG. A test that wants chosen numbers points `feed` at them.
static const float* feed = nullptr;
#include "../shaders/formulas/pcg_hash.glsl"
static inline float rnd(uint& s)
{
    if (feed) return *feed++;
    s = pcgHash(s);
    return (float)(s >> 8u) * (1.0f / 16777216.0f);   // as pt_common.glsl's rnd
}

#define NEE_OUT(T)   T&
#define NEE_INOUT(T) T&
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "../shaders/formulas/light_pick.glsl"
#pragma GCC diagnostic pop
#undef NEE_OUT
#undef NEE_INOUT
} // namespace nee_glsl

#endif // NEE_GLSL_H
