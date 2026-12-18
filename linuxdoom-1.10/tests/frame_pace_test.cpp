// frame_pace_test.cpp -- DOOM-0277: the traced view's even frame rate.
#include <cctype>
#include <string>

#include "../frame_pace.h"
#include "check_util.h"
#include "scrape_util.h"

int main()
{
    // Refreshes per frame: the most that still shows 30 a second.
    check_eq_int(FpRefreshes(60.0), 2, "60 Hz shows each frame for 2 refreshes");
    check_eq_int(FpRefreshes(59.94), 2, "59.94 Hz counts as 60");
    check_eq_int(FpRefreshes(59.0), 2, "SDL's whole-number 59 counts as 60");
    check_eq_int(FpRefreshes(120.0), 4, "120 Hz shows each frame for 4 refreshes");
    check_eq_int(FpRefreshes(144.0), 4, "144 Hz shows each frame for 4 (36 a second)");
    check_eq_int(FpRefreshes(75.0), 2, "75 Hz shows each frame for 2 (37.5 a second)");
    check_eq_int(FpRefreshes(50.0), 1, "50 Hz cannot halve and stay at 30: every refresh");
    check_eq_int(FpRefreshes(0.0), 2, "an unreported rate reads as 60 Hz");
    check_eq_int(FpRefreshes(-1.0), 2, "a negative rate reads as 60 Hz");
    for (int hz = 30; hz <= 360; hz++)
        check(hz / (double)FpRefreshes(hz) >= FP_FLOOR_FPS - 0.5,
              "no whole rate from 30 to 360 Hz paces below 30 a second");

    // With the screen's own time, on a display that holds a frame until its
    // refresh: the last frame was handed over just after the refresh before
    // the one it showed on. The answer is just after the refresh before the
    // target, and the timer floor does not bind.
    const double p = 1000.0 / 60.0;
    const double handed = 100.0 - p + FP_MARGIN_MS;
    check_near(FpPresentAt(100.0, handed, 60.0), 100.0 + p + FP_MARGIN_MS, 1e-9,
               "60 Hz: hand over one refresh and a margin after the last showed");
    const double p120 = 1000.0 / 120.0;
    check_near(FpPresentAt(100.0, 100.0 - 3 * p120 + FP_MARGIN_MS, 120.0),
               100.0 + 3 * p120 + FP_MARGIN_MS, 1e-9,
               "120 Hz: three refreshes and a margin after the last showed");
    check(FpPresentAt(100.0, handed, 60.0) < 100.0 + 2 * p,
          "the hand-over lands before the target refresh");
    check(FpPresentAt(100.0, handed, 60.0) > 100.0 + p,
          "the hand-over lands after the refresh before the target");
    check_near(FpPresentAt(100.0, 100.0 - 5.0, 50.0), 100.0 + FP_MARGIN_MS, 1e-9,
               "one refresh per frame: no hold beyond the margin");

    // A display that shows a frame at once (no refresh to wait for) reports it
    // shown just after the hand-over. The timer, less two margins, is the floor,
    // so the pace stays near the paced period instead of one refresh.
    check_near(FpPresentAt(92.0, 90.0, 60.0), 90.0 + 2 * p - 2 * FP_MARGIN_MS, 1e-9,
               "an at-once display: the timer floor, not one refresh after it showed");
    // A frame handed over late but shown on the right refresh: the timer floor
    // may push the next hand-over later, never past the target refresh.
    check(FpPresentAt(100.0, 100.0 - p + 10.0, 60.0) < 100.0 + 2 * p,
          "after a late hand-over the next still lands before its target refresh");

    // Without it: a plain timer from the last hand-over.
    check_near(FpPresentAt(-1.0, 90.0, 60.0), 90.0 + 2 * p, 1e-9,
               "no screen time: one paced period after the last hand-over");

    // The Dynamic render scale's traced budget.
    check_near(FpTracedBudgetMs(0, 144.0), 1000.0f / 30.0f, 1e-4, "unpaced: the floor's 33.3 ms");
    check_near(FpTracedBudgetMs(1, 60.0), 1000.0f / 30.0f, 1e-3, "paced at 60 Hz: still 33.3 ms");
    check_near(FpTracedBudgetMs(1, 144.0), 4000.0f / 144.0f, 1e-3, "paced at 144 Hz: the 27.8 ms period");
    check_near(FpTracedBudgetMs(1, 50.0), 1000.0f / 30.0f, 1e-4, "paced at 50 Hz: the floor, not 20 ms");

    // The renderer waits for FpPresentAt's moment before a paced present, and records
    // the hand-over the next frame's moment is counted from.
    {
        std::string body, b;
        const std::string vk = scrape_read_stripped(DOOM_TESTS_ROOT "/r_vulkan.cpp");
        check(scrape_body_of(vk, "PaceBeforePresent", &body), "r_vulkan.cpp defines PaceBeforePresent");
        for (char c : body) if (!std::isspace((unsigned char)c)) b += c;
        check(b.find("constdoubleat=FpPresentAt(g.paceShownAt,g.paceLastPresent,g.refreshHz);") != std::string::npos
                  && b.find("while(now<at)") != std::string::npos,
              "PaceBeforePresent holds the frame until FpPresentAt's moment");
        check(b.find("g.paceLastPresent=now;") != std::string::npos,
              "PaceBeforePresent records the hand-over time");
        std::string all;
        for (char c : vk) if (!std::isspace((unsigned char)c)) all += c;
        check(all.find("paced?PaceBeforePresent():0.0") != std::string::npos,
              "a paced present waits in PaceBeforePresent");
    }

    return check_summary("frame_pace_test");
}
