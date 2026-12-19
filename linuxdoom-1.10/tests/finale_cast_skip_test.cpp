// finale_cast_skip_test.cpp -- holding a button during DOOM II's cast call
// does not restart it.
//
// F_Ticker's skip check (DOOM II, past 50 tics) ran on every tic, the cast
// call included, so a held button called F_StartCast each tic: the cast stayed
// on its first monster and the wipe and music restarted. The check now stops
// once the cast is up (finalestage 2). The cast touches no P_Random and no
// game state, so demos need no 1997 rule here. F_Ticker needs the finale's
// globals, so its source is read here.
#include <string>

#include "wiring_util.h"

int main()
{
    std::string b;
    if (get_body("f_finale.c", scrape_strip_code(slurp("f_finale.c")), "F_Ticker", &b))
	check(nows(b).find("if((gamemode==commercial)&&(finalecount>50)&&finalestage!=2)")
		  != std::string::npos,
	      "the skip check does not run once the cast call is up");
    return check_summary("finale_cast_skip");
}
