// range_limits_test.cpp -- DOOM-0796: sums that ran past their type.
//
// -turbo 400 made the player run backwards, a monster more than 8192 units
// ahead was not drawn in Classic, a very long -timer never ended the level, and
// a WAD with more flats, textures or sprites than a short can number read out
// of bounds. The sums are in range_limits.h; the checks on r_data.c and the
// callers read the source, since running them needs a WAD.
//
// Build/run: `make test` (from linuxdoom-1.10/). No WAD, no GPU.
#include <string>

#include "check_util.h"
#include "scrape_util.h"
#include "../range_limits.h"

#ifndef DOOM_TESTS_ROOT
#define DOOM_TESTS_ROOT "."
#endif

static std::string body(const char* file, const char* function)
{
    std::string out;
    const std::string src =
        scrape_strip_code(scrape_read(std::string(DOOM_TESTS_ROOT) + "/" + file));
    check(scrape_body_of(src, function, &out), function);
    return out;
}

static bool has(const std::string& text, const char* want)
{
    return text.find(want) != std::string::npos;
}

int main()
{
    const int unit = 1 << 16;   // FRACUNIT

    // -turbo 400: forward 200, strafe 160.
    check((signed char)ClampTicMove(200) == 127, "a move of 200 stays forward");
    check((signed char)ClampTicMove(-200) == -127,
          "a move of -200 stays backward and is not the demo end marker");
    check(ClampTicMove(50) == 50 && ClampTicMove(-40) == -40, "an ordinary move is unchanged");

    check(!SpriteOffSide(0, 10000 * unit), "a thing 10000 units straight ahead is in view");
    check(!SpriteOffSide(400 * unit, 100 * unit), "a thing at the limit is in view");
    check(SpriteOffSide(400 * unit + 1, 100 * unit), "a thing past the limit on the right is not");
    check(SpriteOffSide(-401 * unit, 100 * unit), "a thing past the limit on the left is not");

    check(LevelTimerTics(20, 35) == 42000, "20 minutes is 42000 tics");
    check(LevelTimerTics(2000000, 35) > 0, "a very long time limit stays positive");
    check(LevelTimerTics(LONG_MAX, 35) > 0, "the longest time limit stays positive");
    check(LevelTimerTics(0, 35) == 0 && LevelTimerTics(-5, 35) == 0, "no minutes is no limit");

    check((short)(MAXPICS - 1) == MAXPICS - 1, "the last allowed picture number fits a short");

    const std::string cmd = body("g_game.c", "G_BuildTiccmd");
    check(has(cmd, "ClampTicMove (forward)") && has(cmd, "ClampTicMove (side)"),
          "G_BuildTiccmd clamps both moves");
    check(has(body("r_things.c", "R_ProjectSprite"), "SpriteOffSide (tx, tz)"),
          "R_ProjectSprite uses SpriteOffSide");
    check(has(body("p_spec.c", "P_SpawnSpecials"), "LevelTimerTics ("),
          "P_SpawnSpecials uses LevelTimerTics");
    check(has(body("r_data.c", "R_InitTextures"), "numtextures > MAXPICS"),
          "R_InitTextures refuses more textures than a short can number");
    check(has(body("r_data.c", "R_InitFlats"), "numflats > MAXPICS"),
          "R_InitFlats refuses more flats than a short can number");
    check(has(body("r_data.c", "R_InitSpriteLumps"), "numspritelumps > MAXPICS"),
          "R_InitSpriteLumps refuses more sprites than a short can number");

    return check_summary("range_limits_test");
}
