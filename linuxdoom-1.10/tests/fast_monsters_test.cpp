// fast_monsters_test.cpp — DOOM-0756: the fast-monster tics are halved once.
//
// G_InitNew halves the Demon's tics for -fast or Nightmare and restores them
// after. Keyed on a skill change, a load with -fast, or a fast demo, halved them
// again each time, down to 0 tics and a frozen game. fast_monsters.h keys the
// edit on what the tables hold; this runs the sequences that broke against it,
// on a stand-in for the Demon's run tic, then checks G_InitNew uses it.
#include "../fast_monsters.h"
#include "scrape_util.h"

// One G_InitNew: apply the step to a 2-tic state, as G_InitNew does to states[].
static void init_new(int want, int* applied, int* tics)
{
    const int step = FastMonstersStep(want, applied);
    if (step > 0)
	*tics >>= 1;
    else if (step < 0)
	*tics <<= 1;
}

int main()
{
    // --- -fast, then three loads: every G_InitNew wants fast monsters. ---
    {
	int applied = 0, tics = 2;
	for (int i = 0; i < 4; i++)
	    init_new(1, &applied, &tics);
	check_eq_int(tics, 1, "-fast plus repeated loads halves the Demon's tics once, never to 0");
    }

    // --- A Nightmare game, then its save loaded twice. ---
    {
	int applied = 0, tics = 2;
	init_new(1, &applied, &tics);
	init_new(1, &applied, &tics);
	init_new(1, &applied, &tics);
	check_eq_int(tics, 1, "reloading a Nightmare save keeps the tics halved once");
    }

    // --- Leaving fast monsters restores the original tics. ---
    {
	int applied = 0, tics = 2;
	init_new(1, &applied, &tics);		// a demo with its fast byte set
	init_new(0, &applied, &tics);		// the next game, fastparm reset
	check_eq_int(tics, 2, "a game after a fast demo has the original tics back");
	init_new(0, &applied, &tics);
	check_eq_int(tics, 2, "a second normal game leaves the original tics alone");
    }

    // --- Loading a Nightmare save from a normal game makes monsters fast. ---
    {
	int applied = 0, tics = 2;
	init_new(0, &applied, &tics);
	init_new(1, &applied, &tics);
	check_eq_int(tics, 1, "a Nightmare save loaded from a normal game has fast monsters");
    }

    // --- G_InitNew uses the step, and the skill-change test is gone. ---
    {
	const std::string src = scrape_strip_code(scrape_read(std::string(DOOM_TESTS_ROOT) + "/g_game.c"));
	std::string body;
	check(scrape_body_of(src, "G_InitNew", &body), "g_game.c defines G_InitNew");
	check(scrape_call_pos(body, "FastMonstersStep") != std::string::npos,
	      "G_InitNew decides the fast-monster edit with FastMonstersStep");
	check(body.find("gameskill != sk_nightmare") == std::string::npos
		  && body.find("gameskill == sk_nightmare") == std::string::npos,
	      "G_InitNew no longer keys the fast-monster edit on a skill change");
    }

    return check_summary("fast_monsters_test");
}
