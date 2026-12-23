// exposure_slider_test.cpp — the Brightness slider's mapping to the tonemap's EV.
//
// Why this exists: DOOM-0096 mapped a larger slider value to a larger EV, and the
// tonemap's gain is 1 / (2^EV * 1.2), so moving Brightness right darkened the picture.
// Nothing read the direction, so it stayed that way until a sweep showed it.
//
// Contract:
//   1. Every step right makes the picture brighter.
//   2. The default position gives the EV it always gave, so a default picture does not
//      change.
//   3. A value outside the slider's range acts as its nearest end.
//
// Contract 1 needs the tonemap's gain curve, which is GLSL. It is read from
// shaders/formulas/formulas.glsl (exposureEv) and tonemap_encode.glsl, not
// copied here, so a change to the shader's curve reaches this test.
#include <cmath>
#include <cstdlib>
#include <regex>
#include <string>

#ifndef DOOM_TESTS_ROOT
#define DOOM_TESTS_ROOT "."
#endif

#include "../rb_exposure.h"
#include "check_util.h"
#include "scrape_util.h"

// `s` with all whitespace removed.
static std::string nows(const std::string& s)
{
    std::string o;
    for (char c : s) if (!std::isspace((unsigned char)c)) o += c;
    return o;
}

// The shader's gain 1 / (2^EV * k) at a slider position; k is its calibration constant.
static double gain(int slider, double k)
{
    return 1.0 / (std::pow(2.0, RB_ExposureEV(slider)) * k);
}

int main()
{
    double k = 0.0;   // read from the shader; 0 when it no longer has that shape
    {
        std::string body;
        const std::string f =
            scrape_strip_comments(scrape_read(DOOM_TESTS_ROOT "/shaders/formulas/formulas.glsl"));
        std::smatch m;
        const std::string b = scrape_body_of(f, "exposureEv", &body) ? nows(body) : std::string();
        if (std::regex_search(b, m, std::regex(R"(returnsafeDiv\(1\.0,\(safePow\(2\.0,ev\)\*([0-9.]+)\)\);)")))
            k = std::strtod(m[1].str().c_str(), nullptr);
        check(k > 0.0, "exposureEv in formulas.glsl is still 1 / (2^ev * k) with k > 0");

        std::string enc;
        const std::string t =
            scrape_strip_comments(scrape_read(DOOM_TESTS_ROOT "/shaders/formulas/tonemap_encode.glsl"));
        check(scrape_body_of(t, "toneExposeEncode", &enc) &&
                  nows(enc).find("*exposureEv(ev);") != std::string::npos,
              "toneExposeEncode multiplies the picture by exposureEv(ev)");
        if (k <= 0.0) return check_summary("exposure_slider_test");
    }

    // 1.
    for (int s = RB_EXPOSURE_MIN; s < RB_EXPOSURE_MAX; s++)
        check(gain(s + 1, k) > gain(s, k), "a step right is brighter");

    // 2.
    check_eq_dbl(RB_ExposureEV(RB_EXPOSURE_DEFAULT), -1.5f, "the default keeps its EV");

    // 3.
    check_eq_dbl(RB_ExposureEV(-5), RB_ExposureEV(RB_EXPOSURE_MIN), "below the range is the left end");
    check_eq_dbl(RB_ExposureEV(99), RB_ExposureEV(RB_EXPOSURE_MAX), "above the range is the right end");

    // The slider reaches the picture: r_vulkan.cpp hands its EV to the traced composite
    // in misc3.x, which is the EV the composite tonemaps by.
    {
        const std::string vk = nows(scrape_read_stripped(DOOM_TESTS_ROOT "/r_vulkan.cpp"));
        check(vk.find("floatev=RB_ExposureEV(rb_exposure);std::memcpy(&spc.misc3[0],&ev,sizeof(float));")
                  != std::string::npos,
              "the renderer puts RB_ExposureEV(rb_exposure) in the composite's misc3.x");
        const std::string sc = nows(scrape_read_stripped(DOOM_TESTS_ROOT "/shaders/svgf_composite.comp"));
        check(sc.find("toneExposeEncode(L,uintBitsToFloat(pc.misc3.x))") != std::string::npos,
              "svgf_composite.comp tonemaps by the EV in misc3.x");
    }

    return check_summary("exposure_slider_test");
}
