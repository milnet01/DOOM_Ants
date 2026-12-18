// raster_viewz_test — DOOM-0761 (2026-12-17 review): the viewZ tag the raster scene pass
// writes in DIRECT's alpha (formulas/view_depth.glsl) reaches its readers intact.
//
// No GPU harness runs these shaders, so the checks read the source with its comments
// blanked (scrape_util.h) and assert the shape of each guard.

#include "scrape_util.h"

#include <cmath>
#include <regex>
#include <string>

static std::string code(const char* rel)
{
    return scrape_strip_comments(scrape_read(std::string(DOOM_TESTS_ROOT) + "/" + rel));
}

// The text with every run of whitespace squeezed to one space.
static std::string squeeze(const std::string& s)
{
    std::string o;
    for (char c : s)
    {
        const bool ws = std::isspace((unsigned char)c) != 0;
        if (ws && (o.empty() || o.back() == ' ')) continue;
        o += ws ? ' ' : c;
    }
    return o;
}

static bool has(const std::string& s, const char* text) { return s.find(text) != std::string::npos; }

// v stored in a 16-bit float, as DIRECT (R16G16B16A16_SFLOAT) stores its alpha: 11
// significant bits rounded to nearest even, and anything past 65504 is infinity.
// Subnormals do not matter to the tags and are not modelled.
static double to_half(double v)
{
    if (v == 0.0) return 0.0;
    int e;
    const double m = std::frexp(std::fabs(v), &e);
    const double r = std::ldexp(std::nearbyint(m * 2048.0) / 2048.0, e);
    return std::copysign(r > 65504.0 ? INFINITY : r, v);
}

// The value of `const float <name> = <number>;` in src, or NAN.
static double glsl_const(const std::string& src, const char* name)
{
    std::smatch m;
    const std::regex re(std::string("const\\s+float\\s+") + name + "\\s*=\\s*([-0-9.eE+]+)\\s*;");
    return std::regex_search(src, m, re) ? std::stod(m[1].str()) : NAN;
}

int main()
{
    const std::string cf = squeeze(code("shaders/composite.frag"));

    // C62: the tag is a sentinel (sky, sprite, weapon), and a filtered read blends it with
    // its neighbour below 100% render scale, so the weapon's outline took the bloom and the
    // sky's edge took invulnerability's invert. composite.frag reads the colour filtered and
    // the tag from one texel, as ssao.frag and the bloom extract do.
    check(!has(cf, "textureLod(directTex, suv, 0.0), aoTex"),
          "C62: composite.frag does not hand sceneRecombineParts a filtered DIRECT alpha");
    check(has(cf, ".a = texelFetch(directTex,"),
          "C62: composite.frag reads DIRECT's viewZ tag with texelFetch");

    // C63: DIRECT is a 16-bit float target, so the sky's tag must be finite there (it was
    // 100000, past fp16's 65504) and still at or past the readers' sky test, and a world
    // depth must stay below that test (the raster far plane is 100000, so a long view on
    // a big map read as sky: no AO, no bloom, no invulnerability invert).
    const std::string vd = code("shaders/formulas/view_depth.glsl");
    const double sky = glsl_const(vd, "VIEWZ_SKY"), skyMin = glsl_const(vd, "VIEWZ_SKY_MIN");
    const double worldMax = glsl_const(vd, "VIEWZ_WORLD_MAX");
    check(std::isfinite(to_half(sky)), "C63: VIEWZ_SKY is finite in a 16-bit float");
    check(to_half(sky) >= skyMin, "C63: VIEWZ_SKY, stored in 16 bits, still reads as sky");
    check(to_half(worldMax) < skyMin, "C63: VIEWZ_WORLD_MAX, stored in 16 bits, stays below VIEWZ_SKY_MIN");
    check(has(squeeze(code("shaders/mesh.frag")),
              "float d = clamp(dot(vWorldPos - vec3(pc.eyeX, pc.eyeY, pc.eyeZ), vfwd), 1.0, VIEWZ_WORLD_MAX);"),
          "C63: mesh.frag clamps a world depth to VIEWZ_WORLD_MAX");

    // r_vulkan.cpp clears DIRECT to the sky's tag; C++ cannot read the GLSL constant.
    std::smatch m;
    const std::string vk = squeeze(code("r_vulkan.cpp"));
    const bool clear = std::regex_search(vk, m,
        std::regex("clears\\[1\\]\\.color = \\{ \\{ 0\\.0f, 0\\.0f, 0\\.0f, ([0-9.]+)f \\} \\}"));
    check(clear && std::stod(m[1].str()) == sky, "C63: DIRECT clears to VIEWZ_SKY");

    return check_summary("raster_viewz_test");
}
