// net_setup_test.cpp -- the episode and map round-trip through a net start's
// setup packet (net_setup.h). The starttic byte used to carry episode*64 + map,
// so episode 4 wrapped to 0 and the other players started episode 0.
#include "check_util.h"
#include "scrape_util.h"
#include "../net_setup.h"

int main ()
{
    for (int episode = 1; episode <= 4; episode++)
	for (int map = 1; map <= 9; map++)
	{
	    const unsigned char b = NetStartPack (episode, map);
	    check (NetStartEpisode (b) == episode && NetStartMap (b) == map,
		   "every episode 1-4 and map 1-9 round-trips");
	}
    // DOOM II plays episode 1, maps 1-32.
    for (int map = 1; map <= 32; map++)
    {
	const unsigned char b = NetStartPack (1, map);
	check (NetStartEpisode (b) == 1 && NetStartMap (b) == map,
	       "episode 1 with every map 1-32 round-trips");
    }
    check_eq_int (NetStartEpisode (NetStartPack (4, 3)), 4, "E4M3 arrives as episode 4");
    check_eq_int (NetStartMap (NetStartPack (4, 3)), 3, "E4M3 arrives as map 3");

    // The bytes id's code sent, so an older build still reads episodes 1-3.
    check_eq_int (NetStartPack (1, 1), 1*64 + 1, "E1M1 is the byte id sent");
    check_eq_int (NetStartPack (3, 9), 3*64 + 9, "E3M9 is the byte id sent");
    check_eq_int (NetStartPack (4, 2), (4*64 + 2) & 0xff, "E4M2 is id's wrapped byte");
    check_eq_int (NetStartEpisode ((4*64 + 5) & 0xff), 4,
		  "a wrapped E4 byte from an older sender decodes as episode 4");

    // Out-of-range episodes clamp as G_InitNew clamps them; maps stay in their bits.
    check_eq_int (NetStartEpisode (NetStartPack (0, 1)), 1, "episode 0 is sent as episode 1");
    check_eq_int (NetStartEpisode (NetStartPack (9, 1)), 4, "episode 9 is sent as episode 4");
    check_eq_int (NetStartEpisode (NetStartPack (2, 99)), 2, "a map past 63 does not change the episode");
    check_eq_int (NetStartMap (NetStartPack (2, 99)), 63, "a map past 63 is sent as 63");

    // A recording machine keeps id's 1997 rules, so all of them must (DOOM-0834).
    for (int skill = 0; skill <= 4; skill++)
	for (int keeps = 0; keeps <= 1; keeps++)
	{
	    const unsigned char b = NetStartPackSkill (skill, keeps) | 0xf0;
	    check (NetStartSkill (b) == skill && NetStartKeeps1997 (b) == keeps,
		   "every skill round-trips with the 1997-rules flag, whatever the other bits");
	}
    check_eq_int (NetStartPackSkill (4, 0), 4, "with no recording the skill is the value id sent");

    const std::string root = DOOM_TESTS_ROOT;
    std::string body;
    check (scrape_body_of (scrape_strip_code (scrape_read (root + "/d_net.c")), "D_ArbitrateNetStart", &body)
	   && scrape_call_pos (body, "NetStartPackSkill") != std::string::npos
	   && scrape_call_pos (body, "NetStartKeeps1997") != std::string::npos,
	   "the key player sends the 1997-rules flag and the others read it");
    check (scrape_body_of (scrape_strip_code (scrape_read (root + "/g_game.c")), "G_RecordDemo", &body)
	   && body.find ("netkeeps1997") != std::string::npos
	   && body.find ("netkeeps1997") < body.find ("demorecording"),
	   "a net game records only when every machine keeps the 1997 rules");

    return check_summary ("net_setup_test");
}
