// fog_bake_timer_test.cpp -- DOOM-0845: the fog-light grid is baked again after a plane
// moves, however slow the frames are.
//
// Why this exists: the timer counted the frame a plane moved in as stillness, so a frame
// longer than kFogLightSettle settled on every tick. Each bake it began was dropped by
// the next frame's movement, and the overdue bake was never reached.
//
// Contract, at a fast and a slow frame rate:
//   1. While a plane moves in every frame the timer never settles, and an overdue bake
//      comes about every kFogLightMaxWait seconds.
//   2. Once the planes stop it settles once, after kFogLightSettle of still frames.
//   3. An overdue bake that is still being worked through is not started over.
//   4. The renderer asks this timer (source scrape).
//
// Build/run: `make test` (from linuxdoom-1.10/). No WAD, no GPU.
#include "../fog_bake_timer.h"
#include "wiring_util.h"

#include <string>

static void check_moving(float dt, const char* rate)
{
    FogBakeTimer t;
    int settled = 0, overdue = 0;
    const int frames = (int)(20.0f / dt);
    for (int i = 0; i < frames; i++)
    {
        FogBakeMoved(t);
        const FogBakeDue due = FogBakeTick(t, dt, false);
        settled += due == FOG_BAKE_SETTLED;
        overdue += due == FOG_BAKE_OVERDUE;
    }
    check_eq_int(settled, 0, (std::string("1: a plane that keeps moving never settles, ") + rate).c_str());
    check(overdue >= 3 && overdue <= 5,
          (std::string("1: 20 s of movement gives a bake about every 4 s, ") + rate).c_str());

    // It stops.
    float waited = 0.0f, settledAt = -1.0f;
    settled = 0;
    for (int i = 0; i < frames; i++)
    {
        waited += dt;
        if (FogBakeTick(t, dt, false) == FOG_BAKE_SETTLED && settled++ == 0)
            settledAt = waited;
    }
    check_eq_int(settled, 1, (std::string("2: stopping settles exactly once, ") + rate).c_str());
    check(settledAt >= kFogLightSettle - 0.001f && settledAt <= kFogLightSettle + 2.0f * dt,
          (std::string("2: it settles kFogLightSettle after the stop, ") + rate).c_str());
}

int main()
{
    check_moving(0.02f, "at 50 frames a second");
    check_moving(0.20f, "at 5 frames a second");

    {
        FogBakeTimer t;
        int overdue = 0;
        for (int i = 0; i < 100; i++)
        {
            FogBakeMoved(t);
            overdue += FogBakeTick(t, 0.2f, true) == FOG_BAKE_OVERDUE;
        }
        check_eq_int(overdue, 0, "3: a held bake still under way is not started over");
    }

    body_has("r_vulkan.cpp", "BuildFrameReheight", "FogBakeMoved(g.fogTimer)",
             "4: a moved plane arms the timer");
    body_has("r_vulkan.cpp", "RecordSeepRefresh", "FogBakeTick(g.fogTimer,dt,FogLightBakeHeld())",
             "4: each traced frame ticks the timer");
    return check_summary("fog_bake_timer");
}
