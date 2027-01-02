// light_glsl_test.cpp -- DOOM-0655: the shipped GLSL lighting reads against the C copies
// in light_grid.h that the other tests check.
//
// shaders/formulas/raster_lights.glsl and gi_probe.glsl are compiled as C++ through the
// shim below and run on the same buffers as the C: polarCoord/PolarCoord,
// rasterLightAt/PolarLit, StepsLit and RasterFalloff, giProbeSees/ProbeSeesAcross,
// giIrradianceAt/ProbeBlendSH. shader_mirror_test holds the constants equal.
//
// DOOM-0474: bounce_shown.glsl too. The raster view adds the bounce to the sector light in
// linear light, as the traced view does, and mesh.frag uses it for surfaces and Things alike.
//
// Build/run: `make test` (from linuxdoom-1.10/). No WAD, no GPU, no display.
#include "../light_grid.h"
#include "check_util.h"
#include "scrape_util.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace glsl {
typedef uint32_t uint;
struct vec2 {
    float x, y;
    vec2(float a, float b) : x(a), y(b) {}
};
static vec2 operator-(vec2 a, vec2 b) { return vec2(a.x - b.x, a.y - b.y); }
static vec2 operator*(vec2 a, float s) { return vec2(a.x * s, a.y * s); }
static vec2 operator+(vec2 a, float s) { return vec2(a.x + s, a.y + s); }
struct ivec3;
struct vec3 {
    float x, y, z;
    vec3() : x(0), y(0), z(0) {}
    vec3(float s) : x(s), y(s), z(s) {}
    vec3(float a, float b, float c) : x(a), y(b), z(c) {}
    explicit vec3(const ivec3& v);
    vec2 xy_() const { return vec2(x, y); }
};
static vec3 operator+(vec3 a, vec3 b) { return vec3(a.x + b.x, a.y + b.y, a.z + b.z); }
static vec3 operator-(vec3 a, vec3 b) { return vec3(a.x - b.x, a.y - b.y, a.z - b.z); }
static vec3 operator/(vec3 a, vec3 b) { return vec3(a.x / b.x, a.y / b.y, a.z / b.z); }
static vec3 operator*(vec3 a, float s) { return vec3(a.x * s, a.y * s, a.z * s); }
static vec3 operator*(float s, vec3 a) { return a * s; }
static vec3 operator-(float s, vec3 a) { return vec3(s - a.x, s - a.y, s - a.z); }
[[maybe_unused]] static vec3 operator+(float s, vec3 a) { return vec3(s + a.x, s + a.y, s + a.z); }
[[maybe_unused]] static vec3& operator+=(vec3& a, vec3 b) { a.x += b.x; a.y += b.y; a.z += b.z; return a; }
[[maybe_unused]] static vec3& operator*=(vec3& a, float s) { a.x *= s; a.y *= s; a.z *= s; return a; }
[[maybe_unused]] static vec3& operator/=(vec3& a, float s) { a.x /= s; a.y /= s; a.z /= s; return a; }
struct ivec3 {
    int x, y, z;
    ivec3() : x(0), y(0), z(0) {}
    ivec3(int s) : x(s), y(s), z(s) {}
    ivec3(int a, int b, int c) : x(a), y(b), z(c) {}
    explicit ivec3(const vec3& v) : x((int)v.x), y((int)v.y), z((int)v.z) {}
};
vec3::vec3(const ivec3& v) : x((float)v.x), y((float)v.y), z((float)v.z) {}
static ivec3 operator+(ivec3 a, ivec3 b) { return ivec3(a.x + b.x, a.y + b.y, a.z + b.z); }
struct bvec3 { bool x, y, z; };
static bvec3 lessThan(ivec3 a, ivec3 b) { return { a.x < b.x, a.y < b.y, a.z < b.z }; }
static bvec3 greaterThanEqual(ivec3 a, ivec3 b) { return { a.x >= b.x, a.y >= b.y, a.z >= b.z }; }
static bool any(bvec3 v) { return v.x || v.y || v.z; }
struct ivec2 {
    int x, y;
    ivec2(int s) : x(s), y(s) {}
    ivec2(int a, int b) : x(a), y(b) {}
    explicit ivec2(vec2 v) : x((int)v.x), y((int)v.y) {}
};
static ivec2 operator-(ivec2 a, int s) { return ivec2(a.x - s, a.y - s); }
struct uvec2 {
    uint x, y;
    explicit uvec2(ivec2 v) : x((uint)v.x), y((uint)v.y) {}
};
struct vec4 {
    float x, y, z, w;
    vec4(float s) : x(s), y(s), z(s), w(s) {}
    vec4(float a, float b, float c, float d) : x(a), y(b), z(c), w(d) {}
    vec4(float a, vec3 v) : x(a), y(v.x), z(v.y), w(v.z) {}
    vec3 xyz_() const { return vec3(x, y, z); }
};
static vec4 operator*(float s, vec4 a) { return vec4(s * a.x, s * a.y, s * a.z, s * a.w); }
static vec4 operator/(vec4 a, float s) { return vec4(a.x / s, a.y / s, a.z / s, a.w / s); }
static vec4& operator+=(vec4& a, vec4 b) { a.x += b.x; a.y += b.y; a.z += b.z; a.w += b.w; return a; }

static float uintBitsToFloat(uint u) { float f; std::memcpy(&f, &u, sizeof f); return f; }
static float max(float a, float b) { return a > b ? a : b; }
static float min(float a, float b) { return a < b ? a : b; }
static float clamp(float v, float lo, float hi) { return min(max(v, lo), hi); }
static ivec2 clamp(ivec2 v, ivec2 lo, ivec2 hi)
{
    return ivec2((int)clamp((float)v.x, (float)lo.x, (float)hi.x),
                 (int)clamp((float)v.y, (float)lo.y, (float)hi.y));
}
static float abs(float v) { return std::fabs(v); }
static float floor(float v) { return std::floor(v); }
static vec2 floor(vec2 v) { return vec2(std::floor(v.x), std::floor(v.y)); }
static vec3 floor(vec3 v) { return vec3(std::floor(v.x), std::floor(v.y), std::floor(v.z)); }
static float sqrt(float v) { return std::sqrt(v); }
static float inversesqrt(float v) { return 1.0f / std::sqrt(v); }
static float mix(float a, float b, float t) { return a + (b - a) * t; }
static vec3 mix(vec3 a, vec3 b, vec3 t) { return vec3(mix(a.x, b.x, t.x), mix(a.y, b.y, t.y), mix(a.z, b.z, t.z)); }
static float length(vec2 v) { return std::sqrt(v.x * v.x + v.y * v.y); }
static float dot(vec3 a, vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static float dot(vec4 a, vec4 b) { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }
static float length(vec3 a) { return std::sqrt(dot(a, a)); }
[[maybe_unused]] static vec4 unpackSnorm4x8(uint w)
{
    const auto s = [w](int k) { return std::fmax((float)(int8_t)(w >> (8 * k)) / 127.0f, -1.0f); };
    return vec4(s(0), s(1), s(2), s(3));
}
static vec3 max(vec3 a, vec3 b) { return vec3(max(a.x, b.x), max(a.y, b.y), max(a.z, b.z)); }

// The shader's buffer blocks, as the address each holds. RL_OUT and `inout` make the
// shader's output parameters write back.
struct LightsRO { const uint* u; };
struct ProbesRO { const float* p; };
#define GLSL_AS_CPP
#define RL_OUT(T) T&
#define inout
#define xy xy_()
#define xyz xyz_()
#define r x
#define g y
#define b z
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-variable"
#include "../shaders/formulas/raster_lights.glsl"
#include "../shaders/formulas/gi_probe.glsl"
// formulas.glsl's sRGB curve, which bounce_shown.glsl needs from its includer.
static float srgbToLinear(float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); }
static float linearToSrgb(float c) { return c <= 0.0031308f ? 12.92f * c : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f; }
#include "../shaders/formulas/bounce_shown.glsl"
#pragma GCC diagnostic pop
#undef GLSL_AS_CPP
#undef RL_OUT
#undef inout
#undef xy
#undef xyz
#undef r
#undef g
#undef b
} // namespace glsl

namespace {

uint32_t seed = 12345u;
float rnd(float lo, float hi)
{
    seed = seed * 1664525u + 1013904223u;
    return lo + (hi - lo) * (float)(seed >> 8) / 16777216.0f;
}
uint32_t bits(float f) { uint32_t u; std::memcpy(&u, &f, sizeof u); return u; }

void checkPolarCoord()
{
    float worst = 0.0f;
    for (int i = 0; i < 20000; i++)
    {
        // The axes and the origin first, then anywhere.
        const float dx = i < 9 ? (float)(i % 3 - 1) : rnd(-500.0f, 500.0f);
        const float dy = i < 9 ? (float)(i / 3 - 1) : rnd(-500.0f, 500.0f);
        float e = std::fabs(glsl::polarCoord(glsl::vec2(dx, dy)) - lgrid::PolarCoord(dx, dy));
        e = std::fmin(e, (float)lgrid::RASTER_POLAR_BINS - e);   // 0 and BINS are one direction
        worst = std::fmax(worst, e);
    }
    check(worst < 1e-3f, "polarCoord gives PolarCoord's bin");
}

// One light in a one-cell grid, read by rasterLightAt, against PolarLit times RasterFalloff:
// in turn a moving pickup, a moving lamp, and a static light, whose last word is the way it
// faces (DOOM-0868).
void checkRasterLight()
{
    const uint32_t bins = (uint32_t)lgrid::RASTER_POLAR_BINS;
    const uint32_t slots = lgrid::RASTER_STEP_SLOTS;
    enum { IDX = 17, LIGHT = 18, MAP = 26 };
    const uint32_t steps = MAP + bins;
    std::vector<uint32_t> u(steps + bins * slots, 0u);
    u[glsl::RG_STATIC_LIGHTS] = LIGHT;
    u[glsl::RG_STATIC_POLAR] = MAP;
    u[glsl::RG_DYN_LIGHTS] = LIGHT;
    u[glsl::RG_DYN_POLAR] = MAP;
    u[glsl::RG_STATIC_STEPS] = u[glsl::RG_DYN_STEPS] = steps;
    glsl::LightsRO L;
    int bad = 0, lit = 0, walled = 0, far = 0, ledged = 0, hidden = 0;
    for (int i = 0; i < 40000; i++)
    {
        const float lx = rnd(-100.0f, 100.0f), ly = rnd(-100.0f, 100.0f), lz = rnd(0.0f, 100.0f);
        const float range = rnd(60.0f, 600.0f);
        const bool  st    = i % 3 == 2;
        const float reach = i % 3 == 0 ? rnd(40.0f, 400.0f) : 0.0f;
        const float rec[8] = { lx, ly, lz, range, 1.0f, 1.0f, 1.0f, reach };
        for (int k = 0; k < 8; k++) u[LIGHT + k] = bits(rec[k]);
        // Mean normals of every length up to 1, in the signed bytes the record keeps.
        float n[3] = { rnd(-1.0f, 1.0f), rnd(-1.0f, 1.0f), rnd(-1.0f, 1.0f) };
        const float len = std::fmax(1.0f, std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]));
        for (float& a : n) a = std::round(a / len * 127.0f) / 127.0f;
        const float area = rnd(1.0f, 60000.0f), size = st ? std::fmin(std::round(std::sqrt(area / 3.14159265f)), 127.0f) : 0.0f;
        if (st) u[LIGHT + 7] = lgrid::PackLightFacing(n[0] * 2.0f * area, n[1] * 2.0f * area, n[2] * 2.0f * area, area);
        std::vector<float> map(bins);
        const float base = rnd(20.0f, 700.0f);
        for (uint32_t k = 0; k < bins; k++)
        {
            map[k] = base + rnd(-6.0f, 6.0f);
        }
        // One in two lights has edges: each slot one lip for most bins, now and then another or none.
        for (uint32_t k = 0; k < bins * slots; k++)
            u[steps + k] = i % 4 < 2 || rnd(0.0f, 1.0f) < 0.1f ? 0u
                : lgrid::PackStep(40.0f + 30.0f * (float)(k % slots) + rnd(-3.0f, 3.0f),
                                  rnd(0.0f, 1.0f) < 0.2f ? 70.0f : 40.0f, k % slots != 0);
        for (uint32_t k = 0; k < bins; k++)
            u[MAP + k] = bits(lgrid::StepBinSign(map[k], &u[steps + k * slots]));
        const float px = lx + rnd(-500.0f, 500.0f), py = ly + rnd(-500.0f, 500.0f), pz = rnd(0.0f, 100.0f);
        const float wx = px + rnd(-4.0f, 4.0f), wy = py + rnd(-4.0f, 4.0f);

        const float dx = px - lx, dy = py - ly, dz = pz - lz;
        const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
        const float flat = std::sqrt((wx - lx) * (wx - lx) + (wy - ly) * (wy - ly));
        const float seen = 1.0f + (std::fmin(std::fabs(dz) / std::fmax(flat, 1.0f), 1.0f) - 1.0f) * (st ? std::fabs(n[2]) : 0.0f);
        const float past = lgrid::StepsLit(&u[steps], wx - lx, wy - ly, lz, pz, size * seen);
        ledged += past > 0.0f && past < 1.0f;
        const float vis = lgrid::PolarLit(map.data(), wx - lx, wy - ly) * past;
        // The surface's normal, or none: a light behind it is skipped.
        const float s[3] = { i % 5 ? 0.0f : rnd(-1.0f, 1.0f), i % 5 ? 0.0f : rnd(-1.0f, 1.0f), i % 5 ? 0.0f : rnd(-1.0f, 1.0f) };
        const bool behind = -(s[0] * dx + s[1] * dy + s[2] * dz) < 0.0f;
        hidden += behind;
        const bool wantOn = d < range && vis > 0.0f && !behind;
        const float face = !st ? 1.0f : std::fmax(std::fabs(n[0] * dx + n[1] * dy + n[2] * dz) - lgrid::RASTER_LIGHT_PLANE, 0.0f) / d
            + 0.5f * std::fmax(1.0f - std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]), 0.0f);
        const float want = wantOn ? vis * face * lgrid::RasterFalloff(d, range, reach, size) : 0.0f;

        L.u = u.data();
        glsl::RasterCell c;
        c.ns = st ? 1u : 0u; c.nd = st ? 0u : 1u; c.sIdx = c.dIdx = IDX;
        glsl::vec3 dir, col;
        float outReach = 0.0f;
        const bool on = glsl::rasterLightAt(L, c, 0u, glsl::vec3(px, py, pz), glsl::vec2(wx, wy),
                                            glsl::vec3(s[0], s[1], s[2]), dir, col, outReach);
        const float got = on ? col.x : 0.0f;
        if (on != wantOn || std::fabs(got - want) > 1e-4f || (on && outReach != reach))
            bad++;
        lit += wantOn && vis == 1.0f;
        walled += d < range && vis < 1.0f;
        far += d >= range;
    }
    check(lit > 0 && walled > 0 && far > 0 && ledged > 0 && hidden > 0,
          "the samples reach lit, walled, ledged, turned-away and out-of-range points");
    check_eq_int(bad, 0, "rasterLightAt lights a point as PolarLit, StepsLit, RasterFalloff and its facing do");
}

static_assert(lgrid::RASTER_LIGHT_PLANE > lgrid::RASTER_LIGHT_LIFT, "a light's own face is inside the plane it skips");

// DOOM-0868: a brighter sum is never dimmer, never passes the ceiling, and keeps its hue.
void checkLightMix()
{
    float last = 0.0f;
    bool  rises = true, capped = true, hue = true;
    for (float e = 1e-3f; e < 1e4f; e *= 2.0f)
    {
        const glsl::vec3 m = glsl::rasterLightMix(glsl::vec3(e, 0.25f * e, 0.0f), glsl::vec3(0.0f));
        rises  = rises && m.x > last;
        capped = capped && m.x <= glsl::POINT_LIGHT_CEIL;
        hue    = hue && std::fabs(m.y / m.x - 0.25f) < 1e-4f;
        last   = m.x;
    }
    check(rises, "a stronger light always shows brighter");
    check(capped && last > 0.99f * glsl::POINT_LIGHT_CEIL, "the lights' sum rises to POINT_LIGHT_CEIL and no further");
    check(hue, "a light keeps its colour however strong it is");
    check_near(glsl::rasterLightMix(glsl::vec3(1e-4f), glsl::vec3(0.0f)).x, 1e-4 * glsl::POINT_LIGHT_GAIN, 1e-6,
               "a faint light is its own output times the gain");
}

void checkProbeSees()
{
    const int bins = lgrid::RB_PROBE_POLAR_BINS;
    int bad = 0, seen = 0, hidden = 0, fading = 0;
    for (int i = 0; i < 20000; i++)
    {
        std::vector<float> map(bins);
        for (float& v : map) v = rnd(20.0f, 300.0f);
        const float dx = rnd(-250.0f, 250.0f), dy = rnd(-250.0f, 250.0f);
        glsl::ProbesRO pr;
        pr.p = map.data();
        const float want = lgrid::ProbeSeesAcross(map.data(), dx, dy);
        bad += std::fabs(glsl::giProbeSees(pr, 0u, glsl::vec2(dx, dy)) - want) > 1e-4f;
        seen += want == 1.0f;
        hidden += want == 0.0f;
        fading += want > 0.0f && want < 1.0f;
    }
    check(seen > 0 && hidden > 0 && fading > 0, "the samples reach seen, hidden and fading points");
    check_eq_int(bad, 0, "giProbeSees answers as ProbeSeesAcross does");
}

// Random 3 x 3 x 2 lattices: missing and invalid corners, short reaches and wall maps.
void checkIrradiance()
{
    const int nx = 3, ny = 3, nz = 2, points = nx * ny * nz;
    const size_t rec0 = lgrid::PROBE_HDR + points;
    const size_t mapBase = rec0 + (size_t)points * lgrid::PROBE_REC;
    const int bins = lgrid::RB_PROBE_POLAR_BINS;
    int bad = 0, blended = 0, dark = 0;
    for (int trial = 0; trial < 400; trial++)
    {
        std::vector<float> buf(mapBase + (size_t)points * bins, 0.0f);
        const float hdr[8] = { 0.0f, 0.0f, 0.0f, 128.0f, 96.0f, (float)nx, (float)ny, (float)nz };
        std::memcpy(buf.data(), hdr, sizeof hdr);
        // Every eighth lattice is mostly empty, so some points have no corner at all.
        const float missing = trial % 8 == 0 ? 0.9f : 0.15f;
        for (int i = 0; i < points; i++)
        {
            buf[lgrid::PROBE_HDR + i] = rnd(0.0f, 1.0f) < missing ? -1.0f : (float)i;
            float* rec = &buf[rec0 + (size_t)i * lgrid::PROBE_REC];
            rec[0] = 128.0f * (float)(i % nx);
            rec[1] = 128.0f * (float)(i / nx % ny);
            rec[2] = 96.0f * (float)(i / (nx * ny));
            rec[3] = rnd(0.0f, 1.0f) < 0.15f ? 0.0f : 1.0f;
            for (int k = 4; k < 16; k++) rec[k] = rnd(-0.2f, 1.0f);
            for (int k = 16; k < 22; k++) rec[k] = rnd(20.0f, 200.0f);
            const size_t m = mapBase + (size_t)i * bins;
            rec[lgrid::PROBE_MAP] = rnd(0.0f, 1.0f) < 0.3f ? -1.0f : (float)m;
            const float open = rnd(20.0f, 250.0f);
            for (int k = 0; k < bins; k++) buf[m + k] = open + rnd(-10.0f, 10.0f);
        }
        glsl::ProbesRO pr;
        pr.p = buf.data();
        for (int s = 0; s < 100; s++)
        {
            const float px = rnd(-60.0f, 320.0f), py = rnd(-60.0f, 320.0f), pz = rnd(-60.0f, 160.0f);
            float nX = rnd(-1.0f, 1.0f), nY = rnd(-1.0f, 1.0f), nZ = rnd(-1.0f, 1.0f);
            const float len = std::sqrt(nX * nX + nY * nY + nZ * nZ);
            nX /= len; nY /= len; nZ /= len;
            float sh[12];
            const bool any = lgrid::ProbeBlendSH(buf.data(), px + nX * lgrid::RB_PROBE_NBIAS,
                                                 py + nY * lgrid::RB_PROBE_NBIAS,
                                                 pz + nZ * lgrid::RB_PROBE_NBIAS, sh);
            const glsl::vec3 n(nX, nY, nZ);
            const glsl::vec3 want = any ? glsl::giEvalSH(glsl::vec4(sh[0], sh[1], sh[2], sh[3]),
                                                         glsl::vec4(sh[4], sh[5], sh[6], sh[7]),
                                                         glsl::vec4(sh[8], sh[9], sh[10], sh[11]), n)
                                        : glsl::vec3(0.0f);
            const glsl::vec3 got = glsl::giIrradianceAt(pr, glsl::vec3(px, py, pz), n);
            bad += std::fabs(got.x - want.x) > 1e-4f || std::fabs(got.y - want.y) > 1e-4f
                || std::fabs(got.z - want.z) > 1e-4f;
            blended += any;
            dark += !any;
        }
    }
    check(blended > 0 && dark > 0, "the samples reach points with probes and without");
    check_eq_int(bad, 0, "giIrradianceAt blends the probes as ProbeBlendSH does");
}

// Decoding what the screen shows must give the two lights' linear sum, whatever the room's own.
void checkBounceShown()
{
    for (const float sect : { 0.0f, 0.05f, 0.3f, 0.75f })
        for (const float gi : { 0.0f, 0.002f, 0.05f, 0.4f })
        {
            const glsl::vec3 add = glsl::bounceShown(sect, glsl::vec3(gi, 0.0f, 2.0f * gi));
            check_near(glsl::srgbToLinear(sect + add.x), glsl::srgbToLinear(sect) + gi, 1e-4, "red: sector light plus bounce, in linear light");
            check_near(add.y, 0.0, 1e-4, "green: no bounce adds nothing");
            check_near(glsl::srgbToLinear(sect + add.z), glsl::srgbToLinear(sect) + 2.0f * gi, 1e-4, "blue: each channel takes its own");
        }
    const std::string mf = scrape_read_stripped(DOOM_TESTS_ROOT "/shaders/mesh.frag");
    check(scrape_count(mf, std::regex("giIrradianceAt\\(")) == 1
              && mf.find("bounceShown(sect, gi + rasterLightMix(plight, ppool) * diffW) - bounce") != std::string::npos,
          "mesh.frag's surfaces show their bounce and point light through bounceShown");
    check(mf.find("albedo * bounceShown(sect, GI_BOUNCE_STRENGTH * vThingGi + vThingLit)") != std::string::npos,
          "and so do its Things and the weapon");
}

}  // namespace

int main()
{
    checkBounceShown();
    checkPolarCoord();
    checkRasterLight();
    checkLightMix();
    checkProbeSees();
    checkIrradiance();
    return check_summary("light_glsl");
}
