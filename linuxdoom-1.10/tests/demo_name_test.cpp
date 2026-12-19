// demo_name_test.cpp — DOOM-0764: -record refuses a demo name that does not
// fit, instead of cutting it short.
//
// G_RecordDemo wrote name + ".lmp" into a 32-byte buffer with snprintf, which
// cut a longer name off silently: the demo went to the cut-off path, with no
// ".lmp", possibly over an unrelated file, and the end message named it.
// DemoFileName (demo_bounds.h) now says whether the name fits, and G_RecordDemo,
// which needs a WAD and a level, is read here to check it refuses when not.
#include <cstring>

#include <string>

#include "../demo_bounds.h"
#include "wiring_util.h"

int main()
{
    char out[10];

    check(DemoFileName(out, sizeof out, "abcde") != 0,
	  "a name whose .lmp file fits exactly (9 characters and the end) is accepted");
    check(!std::strcmp(out, "abcde.lmp"), "the accepted file is the name plus .lmp");
    check(DemoFileName(out, sizeof out, "abcdef") == 0,
	  "a name one character too long for the buffer is refused, not cut short");
    check(DemoFileName(out, sizeof out, "a/long/path/to/a/demo") == 0,
	  "a long path is refused");

    std::string b;
    if (get_body("g_game.c", scrape_strip_code(slurp("g_game.c")), "G_RecordDemo", &b))
	check(nows(b).find("if(!DemoFileName(demoname,sizeofdemoname,name))I_Error(") != std::string::npos,
	      "G_RecordDemo stops with an error when the demo name does not fit");
    return check_summary("demo_name");
}
