// effects_clock_test.cpp -- the effects clock wraps hourly, so the float the shaders read
// keeps a fine step on a long session (effects_clock.h).
#include <cmath>
#include <string>

#include "../effects_clock.h"
#include "check_util.h"
#include "scrape_util.h"

// The gap from x to the next float: the clock's smallest step at x seconds.
static double float_step(float x) { return (double)std::nextafter(x, 2.0f * x + 1.0f) - (double)x; }

int main()
{
    check_eq_dbl(EffectsClockWrap(100.0), 100.0, "a short session's clock reads as before");
    check_eq_dbl(EffectsClockWrap(0.0), 0.0, "the clock starts at zero");

    const double day = 18.0 * 3600.0 + 1234.5;   // 18 hours and a bit
    const float  w   = EffectsClockWrap(day);
    check(w >= 0.0f && w < (float)EFFECTS_CLOCK_PERIOD_SEC, "an 18-hour clock wraps below the period");
    check_near(w, 1234.5, 1e-3, "the wrap keeps the time within the hour");
    check(float_step(w) <= 0.25e-3, "an 18-hour clock still steps by 0.25 ms or less");
    check(float_step(EffectsClockWrap(EFFECTS_CLOCK_PERIOD_SEC - 1e-3)) <= 0.25e-3,
          "the clock's coarsest step, just below the wrap, is 0.25 ms or less");

    // The renderer's clock goes through the wrap.
    std::string body;
    const std::string vk = scrape_read_stripped(std::string(DOOM_TESTS_ROOT) + "/r_vulkan.cpp");
    check(scrape_body_of(vk, "EffectsSeconds", &body), "EffectsSeconds is still defined");
    check(scrape_call_pos(body, "EffectsClockWrap") != std::string::npos,
          "EffectsSeconds wraps its clock with EffectsClockWrap");

    return check_summary("effects_clock_test");
}
