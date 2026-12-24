// ceiling_activate_test.cpp — EV_DoCeiling in p_ceilng.c past id's limit of
// MAXCEILINGS moving ceilings.
//
// Play lists every ceiling, so the lines that stop and restart them reach them
// all, and the line that started them reports that it acted: a one-shot line
// is spent either way. A demo keeps id's 1997 rule: a ceiling past the limit
// moves, listed nowhere, so nothing stops it.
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
#define NUMSEC	(MAXCEILINGS + 3)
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

// Takes every ceiling off the list and gives every sector tag 1.
static void reset_map (void)
{
    for (int i = 0; i < NUMSEC; i++)
	if (mapsectors[i].specialdata)
	    P_RemoveActiveCeiling ((ceiling_t*) mapsectors[i].specialdata);
    std::memset (mapsectors, 0, sizeof mapsectors);
    for (int i = 0; i < NUMSEC; i++)
	mapsectors[i].tag = 1;
    thinkers = 0;
}

// Ceilings whose thinker has a function: a stopped one has none.
static int moving_count (void)
{
    int	n = 0;
    for (int i = 0; i < NUMSEC; i++)
	n += mapsectors[i].specialdata
	     && ((ceiling_t*) mapsectors[i].specialdata)->thinker.function.acv != NULL;
    return n;
}

int main ()
{
    line_t	line = {};
    int		rtn = 0;
    std::string	warned;

    line.tag = 1;

    warned = (reset_map (), stderr_of ([&] { rtn = EV_DoCeiling (&line, crushAndRaise); }));
    check_eq_int (rtn, 1, "play: the line reports it acted");
    check_eq_int (moving_count (), NUMSEC, "play: every tagged ceiling moves, past id's limit");
    check_eq_int (thinkers, NUMSEC, "play: one thinker per ceiling");
    check_eq_str (warned, "", "play: nothing is warned about");
    check_eq_int (EV_CeilingCrushStop (&line), 1, "play: the stop line reports it acted");
    check_eq_int (moving_count (), 0, "play: every ceiling stops");
    P_ActivateInStasisCeiling (&line);
    check_eq_int (moving_count (), NUMSEC, "play: every stopped ceiling restarts");

    // The list play grew stays grown: a demo after it still lists id's limit.
    for (boolean* mode : { &demoplayback, &demorecording })
    {
	reset_map ();
	*mode = true;
	warned = stderr_of ([&] { rtn = EV_DoCeiling (&line, crushAndRaise); });
	check_eq_int (rtn, 1, "demo: the line reports it acted");
	check_eq_int (moving_count (), NUMSEC, "demo: a ceiling past the limit moves too");
	check_eq_int (thinkers, NUMSEC, "demo: one thinker per ceiling");
	check_eq_str (warned, "", "demo: nothing is warned about");
	EV_CeilingCrushStop (&line);
	check_eq_int (moving_count (), NUMSEC - MAXCEILINGS,
		      "demo: only the listed ceilings stop");
	*mode = false;
    }

    return check_summary ("ceiling_activate_test");
}
