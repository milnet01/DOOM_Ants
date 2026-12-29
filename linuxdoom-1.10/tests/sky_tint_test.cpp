// sky_tint_test.cpp — DOOM-0509: each level's sky gives its fog and sky light their colour.
//
// Why this exists: the fog, the sky light and the mist below the horizon were fixed colours,
// so fog under a red or orange sky read white and a red courtyard was lit pale blue.
//
// Contract:
//   1. A grey sky gives white, so its levels keep white fog.
//   2. A red sky gives red air: red stays 1, green keeps the share the strength leaves it,
//      and blue is below green, or the air reads pink.
//   3. A blue sky keeps its blue, and a green one its balance: the warmth step is for red
//      skies alone.
//   4. Only the rows above the horizon count: mist hides most of the art below row 100.
//   5. An all-black or empty sky gives white, never black fog or a division by zero.
//   6. The engine passes the tint to the bake, the traced view and the raster view, and the
//      traced view's uniform block is bound and allocated at one size (source scrape: they
//      need the engine). Bound short, the tint reads as zero and the fog goes black.
//   7. The level mesh fills the tint, and each shader uses it: the fog, the baked sky light
//      at one luminance, and the mist in both views (source scrape).
#include <cmath>
#include <string>
#include <vector>

#ifndef DOOM_TESTS_ROOT
#define DOOM_TESTS_ROOT "."
#endif

#include "../sky_tint.h"
#include "check_util.h"
#include "scrape_util.h"

static bool near(float a, float b) { return std::fabs(a - b) < 0.002f; }

int main()
{
    // A palette of 0 black, 1 mid grey, 2 red, 3 blue, 4 green.
    std::vector<unsigned char> pal(768, 0);
    const unsigned char rgb[5][3] = { {0,0,0}, {128,128,128}, {200,0,0}, {0,0,200}, {0,200,0} };
    for (int i = 0; i < 5; i++)
        for (int c = 0; c < 3; c++) pal[(size_t)i * 3 + c] = rgb[i][c];

    const int w = 4, h = 128;
    const auto tint = [&](int above, int below, float out[3]) {
        std::vector<unsigned char> pix((size_t)w * h, (unsigned char)below);
        for (int i = 0; i < w * RB_SKY_TINT_ROWS; i++) pix[(size_t)i] = (unsigned char)above;
        RB_SkyTint(pix.data(), w, h, pal.data(), out);
    };
    float t[3];

    // 1.
    tint(1, 1, t);
    check(near(t[0], 1) && near(t[1], 1) && near(t[2], 1), "a grey sky gives white");

    // 2.
    tint(2, 2, t);
    check(near(t[0], 1), "a red sky keeps red at 1");
    check(near(t[1], 1.0f - RB_SKY_TINT_STRENGTH), "a red sky takes green down by the strength");
    check(t[2] < t[1] && t[2] > 0.0f, "a red sky takes blue below green, not to nothing");

    // 3.
    tint(3, 3, t);
    check(near(t[2], 1) && near(t[0], t[1]), "a blue sky keeps its blue");
    tint(4, 4, t);
    check(near(t[1], 1) && near(t[0], t[2]), "a green sky loses no extra blue");

    // 4.
    tint(2, 4, t);
    check(near(t[0], 1) && near(t[1], 1.0f - RB_SKY_TINT_STRENGTH), "rows below the horizon do not count");

    // 5.
    tint(0, 0, t);
    check(t[0] == 1.0f && t[1] == 1.0f && t[2] == 1.0f, "a black sky gives white");
    RB_SkyTint(pal.data(), 0, 0, pal.data(), t);
    check(t[0] == 1.0f && t[1] == 1.0f && t[2] == 1.0f, "an empty sky gives white");

    // 6.
    const std::string root = DOOM_TESTS_ROOT;
    const std::string vk = scrape_strip_code(scrape_read(root + "/r_vulkan.cpp"));
    check(scrape_count(vk, std::regex("memcpy\\(&bp\\.misc2\\[1\\], LevelSkyTint\\(\\)")) == 1,
          "the bake gets the sky tint");
    check(scrape_count(vk, std::regex("memcpy\\(x \\+ 8, LevelSkyTint\\(\\)")) == 1,
          "the traced view gets the sky tint");
    check(scrape_count(vk, std::regex("memcpy\\(&pcData\\[26\\], &tint8")) == 1,
          "the raster view gets the sky tint");
    check(scrape_count(vk, std::regex("bufInfo\\.range\\s*=\\s*kSeepXformBytes")) == 1
          && scrape_count(vk, std::regex("CreateRtBuffer\\(kSeepXformBytes")) == 1,
          "the traced view's uniform block is bound and allocated at one size");

    // 7.
    const auto code = [&](const char* name) { return scrape_strip_code(scrape_read(root + name)); };
    const auto has  = [](const std::string& s, const char* t) { return s.find(t) != std::string::npos; };
    check(has(code("/r_mesh.c"), "level_sky_tint(mesh->skyTint);"), "the level mesh fills the tint");
    const std::string pt = code("/shaders/pathtrace.comp"), pc = code("/shaders/pt_common.glsl");
    std::string b;
    check(scrape_body_of(pt, "fogMediumTint", &b) && has(b, "return seep.skyTint.rgb;"),
          "the fog takes the sky tint");
    check(scrape_body_of(pt, "skyPanorama", &b) && has(b, "skyMistColor(seep.skyTint.rgb)"),
          "the traced view's mist takes the sky tint");
    check(has(code("/shaders/mesh.frag"), "skyMistColor(unpackUnorm4x8(pc.skyTint).rgb)"),
          "the raster view's mist takes the sky tint");
    check(has(code("/shaders/bake.comp"), "skyFill(uintBitsToFloat(pc.misc2.yzw)) * skyGain"),
          "the baked sky light takes the sky tint");
    check(scrape_body_of(pc, "skyFill", &b)
          && has(b, "tint * (SKY_FILL_LUM / dot(tint, vec3(0.2126, 0.7152, 0.0722)))"),
          "every sky lights at one luminance");

    return check_summary("sky_tint_test");
}
