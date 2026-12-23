// step_wall_test.cpp — DOOM-0500: step walls follow a plane that moves past
// its neighbour's.
//
// Why this exists: the 3D mesh built a lower step only on the side whose floor
// was lower when the level loaded, and an upper step only on the side whose
// ceiling was higher. When the barons die on E1M8, sector 30 (floor 208) sinks
// to -136, below its neighbours at -96, 0 and 8. Its own steps were never built,
// so Solid showed sector 31's red floor from underneath and the sky beyond it.
//
// Contract:
//   1  RB_LowerStepTop is the other side's floor, never below this side's.
//      RB_UpperStepBottom is the other side's ceiling, never above this side's.
//   2  r_mesh.c builds both steps on every two-sided seg with the far edge on
//      the clamped plane tags, and RB_UpdateMeshHeights moves those tags with
//      the two helpers above. (Source scrape: the moving case needs a level.)
//   3  RB_LowerPegFromBack picks the ceiling a lower-unpegged step hangs from.
//   4  A step's texture pegs to the other side's own plane, not the clamped edge:
//      RB_StepPegEdge, called by peg_wall_texture (which emit_wall calls) for both edges. A step hidden at load
//      pegged to the near side's plane, so its art was shifted by the difference
//      once a plane moved and the step showed (full review 2026-11-28).
//
// Heights are fixed_t passed as int, so the numbers below are map units << 16.
#include <cstdio>
#include <string>

#ifndef DOOM_TESTS_ROOT
#define DOOM_TESTS_ROOT "."
#endif

#include "../step_wall.h"
#include "check_util.h"
#include "scrape_util.h"

namespace {

int fx(int mapUnits) { return mapUnits << 16; }

// Whole file as text, comments blanked, for the r_mesh.c scrape. A missing file
// is a failure.
std::string slurp(const char* path)
{
    return scrape_strip_comments(scrape_read(path));
}

} // namespace

int main()
{
    // ---- 1: the clamp, on E1M8's sector 30 against sector 31 ---------------
    {
        // Load: sector 30 stands at 208, sector 31's floor is 0. Seen from 30's
        // side the lower step is hidden, so it has zero height.
        check_eq_int(RB_LowerStepTop(fx(208), fx(0)), fx(208),
                     "1: own floor above the other's -> the step's top is the own floor (zero height)");
        // After the barons die: 30 is at -136, so 30's step rises to 31's floor.
        check_eq_int(RB_LowerStepTop(fx(-136), fx(0)), fx(0),
                     "1: own floor below the other's -> the step's top is the other floor");
        check_eq_int(RB_LowerStepTop(fx(8), fx(8)), fx(8),
                     "1: equal floors -> zero height at that floor");

        check_eq_int(RB_UpperStepBottom(fx(208), fx(176)), fx(176),
                     "1: own ceiling above the other's -> the step's bottom is the other ceiling");
        check_eq_int(RB_UpperStepBottom(fx(0), fx(176)), fx(0),
                     "1: own ceiling below the other's -> the step's bottom is the own ceiling (zero height)");
    }

    // ---- 2: r_mesh.c builds and moves both sides (source scrape) -----------
    {
        const std::string src = slurp(DOOM_TESTS_ROOT "/r_mesh.c");
        check(src.find("bi, RB_PLANE_FLOOR_STEP") != std::string::npos,
              "2: r_mesh.c tags a lower step's top edge with RB_PLANE_FLOOR_STEP on the back sector");
        check(src.find("bi, RB_PLANE_CEIL_STEP") != std::string::npos,
              "2: r_mesh.c tags an upper step's bottom edge with RB_PLANE_CEIL_STEP on the back sector");
        // Both call sites: the build places the edge, and RB_UpdateMeshHeights moves it
        // each tic. A build-time call alone does not satisfy the moving half.
        std::string upd;
        check(scrape_body_of(src, "RB_UpdateMeshHeights", &upd),
              "2: r_mesh.c defines RB_UpdateMeshHeights");
        const size_t updAt = src.find(upd);
        const std::string build = upd.empty() || updAt == std::string::npos
            ? src : src.substr(0, updAt) + src.substr(updAt + upd.size());
        check(scrape_call_pos(build, "RB_LowerStepTop") != std::string::npos,
              "2: r_mesh.c builds a lower step's top edge with RB_LowerStepTop");
        check(scrape_call_pos(build, "RB_UpperStepBottom") != std::string::npos,
              "2: r_mesh.c builds an upper step's bottom edge with RB_UpperStepBottom");
        check(scrape_call_pos(upd, "RB_LowerStepTop") != std::string::npos,
              "2: RB_UpdateMeshHeights moves a lower step's top edge with RB_LowerStepTop");
        check(scrape_call_pos(upd, "RB_UpperStepBottom") != std::string::npos,
              "2: RB_UpdateMeshHeights moves an upper step's bottom edge with RB_UpperStepBottom");
    }

    // ---- 3: DOOM-0635, the ceiling a lower-unpegged step hangs from --------
    // Photographed 2026-11-20 at E3M6 linedef 662 (SW1BLUE, front ceiling 96,
    // back ceiling 256, both sky), camera 896,3010 facing north: Classic drew
    // the switch at eye level, Solid at the floor.
    {
        check_eq_int(RB_LowerPegFromBack(1, 1), 1,
                     "3: both ceilings sky -> the texture hangs from the back ceiling");
        check_eq_int(RB_LowerPegFromBack(1, 0), 0,
                     "3: only the front ceiling sky -> the front ceiling");
        check_eq_int(RB_LowerPegFromBack(0, 1), 0,
                     "3: only the back ceiling sky -> the front ceiling");
        check_eq_int(RB_LowerPegFromBack(0, 0), 0,
                     "3: neither sky -> the front ceiling");

        const std::string src = slurp(DOOM_TESTS_ROOT "/r_mesh.c");
        check(src.find("RB_LowerPegFromBack(") != std::string::npos,
              "3: r_mesh.c picks a lower-unpegged step's ceiling with RB_LowerPegFromBack");
    }

    // ---- 4: a step's texture pegs to the other side's real plane -----------
    {
        // E1M8's sector 30 at load: its lower step's top edge is built at its own
        // floor (208), but the art pegs to sector 31's floor (0), as Classic's does.
        check_eq_int(RB_StepPegEdge(RB_LowerStepTop(fx(208), fx(0)), 1, fx(0)), fx(0),
                     "4: hidden lower step -> pegs to the other floor, not the clamped edge");
        check_eq_int(RB_StepPegEdge(RB_LowerStepTop(fx(-136), fx(0)), 1, fx(0)), fx(0),
                     "4: showing lower step -> the same height as its built edge");
        check_eq_int(RB_StepPegEdge(RB_UpperStepBottom(fx(96), fx(256)), 1, fx(256)), fx(256),
                     "4: hidden upper step -> pegs to the other ceiling");
        check_eq_int(RB_StepPegEdge(fx(96), 0, fx(256)), fx(96),
                     "4: not a step edge -> its own built height");

        const std::string src = slurp(DOOM_TESTS_ROOT "/r_mesh.c");
        std::string body;
        check(scrape_body_of(src, "emit_wall", &body),
              "4: r_mesh.c defines emit_wall");
        check(scrape_call_pos(body, "peg_wall_texture") != std::string::npos,
              "4: emit_wall places its texture with peg_wall_texture");
        check(scrape_body_of(src, "peg_wall_texture", &body),
              "4: r_mesh.c defines peg_wall_texture");
        check(body.find("RB_StepPegEdge(bottomz, botplane == RB_PLANE_CEIL_STEP") != std::string::npos,
              "4: peg_wall_texture pegs an upper step's bottom edge with RB_StepPegEdge");
        check(body.find("RB_StepPegEdge(topz, topplane == RB_PLANE_FLOOR_STEP") != std::string::npos,
              "4: peg_wall_texture pegs a lower step's top edge with RB_StepPegEdge");
    }

    return check_summary("step_wall_test");
}
