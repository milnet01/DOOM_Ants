// widescreen_pref_test.cpp — DOOM-0765 (D3): the display check never rewrites the
// player's saved Widescreen choice.
//
// I_InitWidescreen used to set `widescreen = 0` on a 4:3 display or a failed display
// query, and m_misc.c saves that global, so a later launch on a 16:9 display stayed 4:3.
// The 4:3 width there comes from the NONWIDEWIDTH clamp instead. I_InitWidescreen needs
// an SDL display, so this scrapes its body.
#include <regex>
#include <string>

#include "check_util.h"
#include "scrape_util.h"

#ifndef DOOM_TESTS_ROOT
#define DOOM_TESTS_ROOT "."
#endif

int main()
{
    std::string body;
    const bool found = scrape_body_of(scrape_strip_code(scrape_read(std::string(DOOM_TESTS_ROOT) + "/i_video.c")),
                                      "I_InitWidescreen", &body);
    check(found, "i_video.c defines I_InitWidescreen");

    check(scrape_count(body, std::regex("\\bwidescreen\\s*=[^=]")) == 0,
          "I_InitWidescreen does not write the saved widescreen preference");
    check(body.find("logical < NONWIDEWIDTH") != std::string::npos,
          "a display at or below 4:3 still clamps to the 4:3 width");

    return check_summary("widescreen_pref");
}
