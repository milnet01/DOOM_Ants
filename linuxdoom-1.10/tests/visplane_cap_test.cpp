// visplane_cap_test.cpp — DOOM-0762 (C95): running out of visplanes no longer
// ends the game.
//
// Vanilla held 128 visplanes and called I_Error ("no more visplanes") on the
// 129th, so a large PWAD map closed the game mid-play, while the drawseg and
// vissprite limits beside it drop the extra silently. R_FindPlane and
// R_CheckPlane need a loaded map and a view, so this scrapes r_plane.c: the cap
// is raised (within a memory bound) and neither function calls I_Error.
#include <regex>
#include <string>

#include "check_util.h"
#include "scrape_util.h"

#ifndef DOOM_TESTS_ROOT
#define DOOM_TESTS_ROOT "."
#endif

static long define_value(const std::string& src, const char* name)
{
    std::smatch m;
    const std::regex re(std::string("#define\\s+") + name + "\\s+(\\d+)");
    return std::regex_search(src, m, re) ? std::stol(m[1].str()) : -1;
}

int main()
{
    const std::string root = DOOM_TESTS_ROOT;
    const std::string plane = scrape_strip_code(scrape_read(root + "/r_plane.c"));
    const long cap = define_value(plane, "MAXVISPLANES");
    const long maxwidth = define_value(scrape_strip_code(scrape_read(root + "/doomdef.h")), "MAXWIDTH");
    check(cap > 0 && maxwidth > 0, "MAXVISPLANES and MAXWIDTH are found");

    check(cap > 128, "MAXVISPLANES is above vanilla's 128");

    // visplane_t: five ints, then top[] and bottom[] of MAXWIDTH unsigned ints,
    // each with a pad on both sides (r_defs.h).
    const long bytes = cap * (5 * 4 + 2 * (maxwidth + 2) * 4);
    check(bytes <= 4L * 1024 * 1024, "visplanes[] stays within 4 MiB");

    for (const char* fn : {"R_FindPlane", "R_CheckPlane"})
    {
        std::string body;
        check(scrape_body_of(plane, fn, &body), (std::string("r_plane.c defines ") + fn).c_str());
        check(scrape_call_pos(body, "I_Error") == std::string::npos,
              (std::string(fn) + " does not end the game when visplanes run out").c_str());
        check(body.find("NULL") == std::string::npos,
              (std::string(fn) + " never hands its caller a NULL plane").c_str());
    }

    return check_summary("visplane_cap");
}
