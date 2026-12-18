// automap_mark_test.cpp — DOOM-0762 (R24): a wall the software renderer sees is
// marked on the automap even when the frame's drawsegs[] is full.
//
// R_StoreWallRange (r_segs.c) sets ML_MAPPED on each visible linedef, and returns
// early once ds_p reaches &drawsegs[MAXDRAWSEGS]. The return used to come first, so
// a wall seen past the drawseg limit never appeared on the automap. R_StoreWallRange
// needs a loaded map and a view, so this scrapes the order of the two.
#include <string>

#include "check_util.h"
#include "scrape_util.h"

#ifndef DOOM_TESTS_ROOT
#define DOOM_TESTS_ROOT "."
#endif

int main()
{
    std::string body;
    const bool found = scrape_body_of(scrape_strip_code(scrape_read(std::string(DOOM_TESTS_ROOT) + "/r_segs.c")),
                                      "R_StoreWallRange", &body);
    check(found, "r_segs.c defines R_StoreWallRange");

    const size_t mapped = body.find("ML_MAPPED");
    const size_t full = body.find("drawsegs[MAXDRAWSEGS]");
    check(mapped != std::string::npos, "R_StoreWallRange sets ML_MAPPED");
    check(full != std::string::npos, "R_StoreWallRange checks for a full drawsegs[]");
    check(mapped < full, "the linedef is marked mapped before the drawsegs-full return");

    return check_summary("automap_mark");
}
