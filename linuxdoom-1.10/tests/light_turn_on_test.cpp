// light_turn_on_test.cpp — EV_LightTurnOn with no level given: each tagged
// sector takes the brightest of its own neighbours. A demo keeps id's 1997
// rule, which searches into the level itself, so an earlier tagged sector's
// level carries to the later ones (DEMO_KEEPS_1997_RULES).
//
// Single-TU include of p_lights.c. The map is two tagged sectors, each with one
// neighbour; everything else p_lights.c links against is stubbed.
#include "check_util.h"

#include <cstdlib>

#include "../z_zone.h"

// p_lights.c is C: void* converts silently there, not in C++.
struct VoidPtr { void* p; template<class T> operator T*() const { return (T*)p; } };
#define Z_Malloc(size, tag, user) (VoidPtr{(Z_Malloc)(size, tag, user)})

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wwrite-strings"
#include "../p_lights.c"
#pragma GCC diagnostic pop
#undef Z_Malloc

// ---- Stubs for what p_lights.c links against ----
void* (Z_Malloc) (int size, int, void*) { return std::calloc (1, size); }
sector_t*	sectors;
int		numsectors;
boolean		demoplayback, demorecording, netkeeps1997;
int P_Random (void) { return 0; }
void P_AddThinker (thinker_t*) {}
int P_FindIdleSectorFromLineTag (const line_t*, int) { return -1; }
int P_FindSectorFromLineTag (const line_t*, int) { return -1; }
fixed_t P_FindMinSurroundingLight (sector_t*, int max) { return max; }
sector_t* getNextSector (line_t* line, sector_t* sec)
{
    return line->frontsector == sec ? line->backsector : line->frontsector;
}

static void check_levels (boolean demo)
{
    sector_t	map[4] = {};
    line_t	between[2] = {};
    line_t*	list[2][1] = { { &between[0] }, { &between[1] } };
    line_t	trigger = {};
    const char*	mode = demo ? "demo" : "play";
    char	msg[100];

    // Sectors 0 and 1 are tagged; 2 and 3 are their neighbours.
    for (int i = 0; i < 2; i++)
    {
	map[i].tag = 1;
	map[i].linecount = 1;
	map[i].lines = list[i];
	between[i].frontsector = &map[i];
	between[i].backsector = &map[i+2];
    }
    map[2].lightlevel = 200;
    map[3].lightlevel = 100;
    sectors = map;
    numsectors = 4;
    trigger.tag = 1;
    demoplayback = demo;

    EV_LightTurnOn (&trigger, 0);

    std::snprintf (msg, sizeof msg, "%s: the first sector takes its neighbour's level", mode);
    check_eq_int (map[0].lightlevel, 200, msg);
    std::snprintf (msg, sizeof msg, "%s: the second sector takes %s", mode,
		   demo ? "the first's level, as in 1997" : "its own neighbour's level");
    check_eq_int (map[1].lightlevel, demo ? 200 : 100, msg);
}

int main ()
{
    check_levels (false);
    check_levels (true);
    return check_summary ("light_turn_on_test");
}
