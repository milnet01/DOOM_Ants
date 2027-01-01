// sharpness_slider_test.cpp — the Sharpness slider's mapping to RCAS's lobe scale.
//
// Why this exists: DOOM-0599's sharpening adds shimmer at every strength, so it ships
// as a player's choice that starts at Off. Off must mean no sharpening.
//
// Contract:
//   1. Off (0) gives scale 0, which leaves every pixel as it is.
//   2. Every step right is stronger, and the ends are the measured strengths
//      (step 1 = 2 stops, step 5 = 0.4 stops).
//   3. A value outside the slider's range acts as its nearest end.
#include <cmath>
#include <string>

#ifndef DOOM_TESTS_ROOT
#define DOOM_TESTS_ROOT "."
#endif

#include "../rb_sharpness.h"
#include "check_util.h"
#include "scrape_util.h"

int main()
{
    // 1.
    check_eq_dbl(RB_SharpnessScale(RB_SHARPNESS_MIN), 0.0f, "Off gives no sharpening");

    // 2.
    for (int s = 1; s < RB_SHARPNESS_MAX; s++)
        check(RB_SharpnessScale(s + 1) > RB_SharpnessScale(s), "a step right is stronger");
    check_near(RB_SharpnessScale(1), std::exp2(-2.0f), 1e-6f, "step 1 is 2 stops");
    check_near(RB_SharpnessScale(RB_SHARPNESS_MAX), std::exp2(-0.4f), 1e-6f, "step 5 is 0.4 stops");

    // 3.
    check_eq_dbl(RB_SharpnessScale(-5), RB_SharpnessScale(RB_SHARPNESS_MIN), "below the range is Off");
    check_eq_dbl(RB_SharpnessScale(99), RB_SharpnessScale(RB_SHARPNESS_MAX), "above the range is the right end");

    // The slider reaches RCAS on both ways to the screen (DOOM-0279): the renderer pushes its
    // scale to sharpen.frag, and in jitter.z to rcas.comp, which it skips at 0.
    {
        const std::string vk = nows(scrape_read_stripped(DOOM_TESTS_ROOT "/r_vulkan.cpp"));
        check(vk.find("constfloatrcasScale=RB_SharpnessScale(rb_sharpness);"
                      "constboolrcas=rcasScale>0.0f&&") != std::string::npos,
              "the renderer runs RCAS only when RB_SharpnessScale(rb_sharpness) is above 0");
        check(vk.find("tpc.jitter[2]=rcasScale;") != std::string::npos,
              "the renderer pushes the scale in jitter.z");
        check(vk.find("g.sharpenPush={svgfParity,rcas?rcasScale:0.0f};") != std::string::npos,
              "the renderer pushes the scale to sharpen.frag, 0 at Off");
        const std::string rf = nows(scrape_read_stripped(DOOM_TESTS_ROOT "/shaders/formulas/rcas.glsl"));
        const std::string rc = nows(scrape_read_stripped(DOOM_TESTS_ROOT "/shaders/rcas.comp"));
        const std::string sf = nows(scrape_read_stripped(DOOM_TESTS_ROOT "/shaders/sharpen.frag"));
        check(rf.find(",0.0))*scale*nz;") != std::string::npos, "doom_rcas scales its lobe by its scale");
        check(rc.find("doom_rcas(e,b,d,f,h,pc.jitter.z)") != std::string::npos, "rcas.comp passes jitter.z");
        check(sf.find("doom_rcas(at(p),at(p+ivec2(0,-1)),at(p+ivec2(-1,0)),at(p+ivec2(1,0)),at(p+ivec2(0,1)),pc.scale)")
                  != std::string::npos,
              "sharpen.frag takes the same five pixels, in the same order, and the pushed scale");
    }

    return check_summary("sharpness_slider_test");
}
