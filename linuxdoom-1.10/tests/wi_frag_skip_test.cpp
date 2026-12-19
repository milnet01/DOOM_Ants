// wi_frag_skip_test.cpp -- skipping the deathmatch tally shows the same
// numbers as watching it count.
//
// The counting path clamps each frag count and total to +-99 (the table draws
// two digits); the skip path copied them unclamped, so a count past 99 drew
// differently when the player skipped. WI_updateDeathmatchStats needs the
// intermission's patches and players, so its source is read here.
#include <string>

#include "wiring_util.h"

int main()
{
    std::string b;
    if (get_body("wi_stuff.c", scrape_strip_code(slurp("wi_stuff.c")), "WI_updateDeathmatchStats", &b))
    {
	const std::string s = nows(b);
	check(s.find("dm_frags[i][j]=WI_clampFrags(plrs[i].frags[j]);") != std::string::npos,
	      "skipping the tally clamps each frag count to +-99");
	check(s.find("dm_totals[i]=WI_clampFrags(WI_fragSum(i));") != std::string::npos,
	      "skipping the tally clamps each total to +-99");
    }
    return check_summary("wi_frag_skip");
}
