// automap_pan_test.cpp — DOOM-0766 (R65): releasing a pan key stops the automap pan.
//
// AM_Responder sets m_paninc on a pan key-down while follow mode is off, and used to
// clear it on key-up only while follow mode was still off. Turning follow on with F
// while a pan key was held left m_paninc set, so the next AM_changeWindowLoc turned
// follow back off and the map kept panning with no key down. AM_Responder needs the
// player, the cheat table and the frame buffer, so this scrapes its key-up branch.
#include <string>

#include "check_util.h"
#include "scrape_util.h"

#ifndef DOOM_TESTS_ROOT
#define DOOM_TESTS_ROOT "."
#endif

int main()
{
    std::string body;
    const bool found = scrape_body_of(scrape_strip_code(scrape_read(std::string(DOOM_TESTS_ROOT) + "/am_map.c")),
                                      "AM_Responder", &body);
    check(found, "am_map.c defines AM_Responder");

    const size_t keyup = body.find("ev_keyup");
    check(keyup != std::string::npos, "AM_Responder handles ev_keyup");
    if (keyup == std::string::npos)
        return check_summary("automap_pan");

    const std::string up = body.substr(keyup);
    check(up.find("m_paninc.x = 0") != std::string::npos, "a released left/right pan key clears m_paninc.x");
    check(up.find("m_paninc.y = 0") != std::string::npos, "a released up/down pan key clears m_paninc.y");
    check(up.find("followplayer") == std::string::npos,
          "the key-up branch clears the pan whether or not follow mode is on");

    return check_summary("automap_pan");
}
