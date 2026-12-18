// blit_screen_test.cpp — DOOM-0762: V_BlitPatch checks its screen index
// before it reads bufferwidth[] with it.
//
// V_BlitPatch read bufferwidth[scrn] in its declarations and tested
// (unsigned)scrn > 4 only later, inside the destination-bounds gate, so a bad
// index read past the five-entry array first. Every caller passes a constant
// screen, so no WAD reaches it; the order is what is locked. v_video.c wants the
// zone, the WAD and the video layer, so this scrapes the code: comments and
// literals blanked, the function's body cut out by brace matching.
//
// Not caught: a check in the right place with the wrong bound.
#include "check_util.h"
#include "scrape_util.h"

#include <string>

#ifndef DOOM_TESTS_ROOT
#define DOOM_TESTS_ROOT "."
#endif

int main ()
{
    const std::string src = scrape_strip_code (scrape_read (std::string (DOOM_TESTS_ROOT) + "/v_video.c"));
    std::string b;
    check (scrape_body_of (src, "V_BlitPatch", &b), "v_video.c defines V_BlitPatch");

    std::string nows;			// spacing is not the point
    for (char c : b)
	if (c != ' ' && c != '\t' && c != '\n')
	    nows += c;
    b = nows;

    const size_t guard = b.find ("(unsigned)scrn>4");
    const size_t read = b.find ("bufferwidth[scrn]");
    check (guard != std::string::npos, "V_BlitPatch tests its screen index");
    check (read != std::string::npos, "V_BlitPatch reads bufferwidth[scrn]");
    check (guard < read, "V_BlitPatch tests the screen index before the first bufferwidth[scrn] read");

    return check_summary ("blit_screen_test");
}
