// ceiling_activate_test.cpp — EV_DoCeiling's answer when activeceilings[] fills.
//
// P_AddActiveCeiling declines a ceiling when every slot is taken. EV_DoCeiling
// returns whether the line did anything: the switch flips, and a one-shot line
// loses its special, only on a nonzero answer. So a line whose first sector
// moved and whose second was declined did act, and must say so; a line whose
// every sector was declined did nothing.
//
// In play a declined ceiling is warned about. A demo keeps id's 1997 rule: it
// moves, listed nowhere, and nothing is written.
//
// Single-TU include of p_ceilng.c. P_FindIdleSectorFromLineTag and
// P_SpawnSectorThinker are small copies of p_spec.c's; everything else it
// links against is stubbed.
#include "check_util.h"
#include "capture_stderr.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "../z_zone.h"
#include "../p_local.h"

// p_ceilng.c is C: void* converts silently there, not in C++.
struct VoidPtr { void* p; template<class T> operator T*() const { return (T*)p; } };
#define P_SpawnSectorThinker(size, sec, func) (VoidPtr{(P_SpawnSectorThinker)(size, sec, func)})

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wwrite-strings"
#include "../p_ceilng.c"
#pragma GCC diagnostic pop
#undef P_SpawnSectorThinker

// ---- The map under test ----
#define NUMSEC	4
static sector_t		mapsectors[NUMSEC];
static int		thinkers;	// added minus removed

// ---- Stubs for what p_ceilng.c links against ----
void I_Error (char* error, ...)
{
    std::printf ("  FAIL: unexpected I_Error: %s\n", error);
    std::exit (1);
}
sector_t*	sectors = mapsectors;
int		numsectors = NUMSEC;
int		leveltime;
boolean		demoplayback, demorecording, netkeeps1997;
void P_AddThinker (thinker_t*) { thinkers++; }
void P_RemoveThinker (thinker_t*) { thinkers--; }
void S_StartSound (void*, int) {}
result_e T_MovePlane (sector_t*, fixed_t, fixed_t, boolean, plane_e, int) { return ok; }
fixed_t P_FindHighestCeilingSurrounding (sector_t* sec) { return sec->ceilingheight; }

int P_FindIdleSectorFromLineTag (const line_t* line, int start)
{
    for (start++; start < numsectors; start++)
	if (sectors[start].tag == line->tag && !sectors[start].specialdata)
	    return start;
    return -1;
}

void* (P_SpawnSectorThinker) (size_t size, sector_t* sec, actionf_p1 func)
{
    thinker_t*	th = (thinker_t*) std::calloc (1, size);

    P_AddThinker (th);
    sec->specialdata = th;
    th->function.acp1 = func;
    return th;
}

static ceiling_t	placeholder;

// A map with two sectors tagged 1, and all but 'free' ceiling slots taken.
static void reset_map (int free)
{
    std::memset (mapsectors, 0, sizeof mapsectors);
    for (int i = 0; i < 2; i++)
	mapsectors[i].tag = 1;
    for (int i = 0; i < MAXCEILINGS; i++)
	activeceilings[i] = i < MAXCEILINGS - free ? &placeholder : NULL;
    thinkers = 0;
}

int main ()
{
    line_t	line = {};
    line.tag = 1;

    reset_map (1);
    check_eq_int (EV_DoCeiling (&line, lowerToFloor), 1,
		  "first sector moved, second declined: the line reports it acted");
    check (mapsectors[0].specialdata != NULL && mapsectors[1].specialdata == NULL,
	   "first sector moved, second declined: only the first sector is claimed");
    check_eq_int (thinkers, 1, "first sector moved, second declined: one thinker left running");

    reset_map (0);
    int	rtn = 1;
    std::string warned = stderr_of ([&] { rtn = EV_DoCeiling (&line, lowerToFloor); });
    check_eq_int (rtn, 0, "every sector declined: the line reports it did nothing");
    check (warned.find ("P_AddActiveCeiling") != std::string::npos,
	   "every sector declined: a declined ceiling is warned about");
    check_eq_int (thinkers, 0, "every sector declined: no thinker left running");

    reset_map (2);
    check_eq_int (EV_DoCeiling (&line, lowerToFloor), 1, "both sectors moved: the line reports it acted");

    // A demo keeps id's 1997 rule: the ceiling over the limit moves, untracked.
    for (boolean* mode : { &demoplayback, &demorecording })
    {
	*mode = true;
	reset_map (0);
	warned = stderr_of ([&] { rtn = EV_DoCeiling (&line, lowerToFloor); });
	check_eq_int (rtn, 1, "demo, every slot taken: the line reports it acted");
	check (mapsectors[0].specialdata != NULL && mapsectors[1].specialdata != NULL,
	       "demo, every slot taken: both sectors are claimed");
	check_eq_int (thinkers, 2, "demo, every slot taken: both thinkers run");
	check_eq_str (warned, "", "demo, every slot taken: nothing is warned about");
	*mode = false;
    }

    return check_summary ("ceiling_activate_test");
}
