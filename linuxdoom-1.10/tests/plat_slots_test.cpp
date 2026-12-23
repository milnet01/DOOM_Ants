// plat_slots_test.cpp — EV_DoPlat in p_plats.c when activeplats[] is full.
//
// activeplats[] holds MAXPLATS moving lifts. How many sectors one line's tag
// starts at once is WAD data, so a map can ask for more. In play the extra
// sectors must stay still, keep their floor, flat and special, a warning is
// written, and the game must go on: no I_Error, no thinker left behind for a
// sector that never moves. A demo keeps id's 1997 rule: the game stops with
// I_Error.
//
// Single-TU include of p_plats.c. P_FindIdleSectorFromLineTag and
// P_SpawnSectorThinker are small copies of p_spec.c's; everything else it
// links against is stubbed.
#include "check_util.h"
#include "capture_stderr.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "../z_zone.h"
#include "../p_local.h"
#include "../m_random.h"

// p_plats.c is C: void* converts silently there, not in C++.
struct VoidPtr { void* p; template<class T> operator T*() const { return (T*)p; } };
#define P_SpawnSectorThinker(size, sec, func) (VoidPtr{(P_SpawnSectorThinker)(size, sec, func)})
// perpetualRaise stores P_Random()&1 in an enum, which C allows and C++ does not.
struct RandomByte { int v; };
static plat_e operator& (RandomByte r, int mask) { return (plat_e) (r.v & mask); }
#define P_Random() (RandomByte{0})

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wwrite-strings"
#include "../p_plats.c"
#pragma GCC diagnostic pop
#undef P_SpawnSectorThinker
#undef P_Random

// ---- The map under test ----
#define NUMSEC	(MAXPLATS + 3)
static sector_t		mapsectors[NUMSEC];
static int		thinkers;	// added minus removed

// ---- Stubs for what p_plats.c links against ----
static boolean		error_expected;	// I_Error throws instead of failing
void I_Error (char* error, ...)
{
    if (error_expected)
	throw std::string (error);
    std::printf ("  FAIL: I_Error quit the game: %s\n", error);
    std::exit (1);
}
sector_t*	sectors = mapsectors;
int		numsectors = NUMSEC;
int		leveltime;
boolean		demoplayback, demorecording;
void P_AddThinker (thinker_t*) { thinkers++; }
void P_RemoveThinker (thinker_t*) { thinkers--; }
int P_Random (void) { return 0; }
void S_StartSound (void*, int) {}
result_e T_MovePlane (sector_t*, fixed_t, fixed_t, boolean, plane_e, int) { return ok; }
fixed_t P_FindLowestFloorSurrounding (sector_t* sec) { return sec->floorheight; }
fixed_t P_FindHighestFloorSurrounding (sector_t* sec) { return sec->floorheight; }
fixed_t P_FindNextHighestFloor (sector_t* sec, int) { return sec->floorheight; }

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

static void reset_map (void)
{
    std::memset (mapsectors, 0, sizeof mapsectors);
    std::memset (activeplats, 0, sizeof activeplats);
    for (int i = 0; i < NUMSEC; i++)
    {
	mapsectors[i].tag = 1;
	mapsectors[i].floorpic = 7;
	mapsectors[i].special = 5;
    }
    thinkers = 0;
}

static int active_count (void)
{
    int	n = 0;
    for (int i = 0; i < MAXPLATS; i++)
	n += activeplats[i] != NULL;
    return n;
}

static void check_overflow (plattype_e type, const char* name)
{
    line_t	front = {};
    sector_t	frontsec = {};
    char	msg[200];

    reset_map ();
    frontsec.floorpic = 9;
    front.tag = 1;
    front.frontsector = &frontsec;

    int	rtn = 0;
    std::string warned = stderr_of ([&] { rtn = EV_DoPlat (&front, type, 24); });

    std::snprintf (msg, sizeof msg, "%s: a declined lift is warned about", name);
    check (warned.find ("EV_DoPlat") != std::string::npos, msg);

    std::snprintf (msg, sizeof msg, "%s: the lifts that fit started, so the line reports it acted", name);
    check_eq_int (rtn, 1, msg);
    std::snprintf (msg, sizeof msg, "%s: every activeplats slot is filled", name);
    check_eq_int (active_count (), MAXPLATS, msg);
    std::snprintf (msg, sizeof msg, "%s: one thinker per started lift, none for a declined sector", name);
    check_eq_int (thinkers, MAXPLATS, msg);
    for (int i = MAXPLATS; i < NUMSEC; i++)
    {
	std::snprintf (msg, sizeof msg, "%s: declined sector %d is left idle", name, i);
	check (mapsectors[i].specialdata == NULL, msg);
	std::snprintf (msg, sizeof msg, "%s: declined sector %d keeps its floor flat and special", name, i);
	check (mapsectors[i].floorpic == 7 && mapsectors[i].special == 5, msg);
    }

    // A full table declines a later line too, and says it did nothing.
    line_t	other = front;
    other.tag = 2;
    mapsectors[NUMSEC-1].tag = 2;
    std::snprintf (msg, sizeof msg, "%s: a later line with no free slot reports it did nothing", name);
    check_eq_int (EV_DoPlat (&other, type, 24), 0, msg);
}

// A demo keeps id's 1997 rule: the lift over the limit quits the game.
static void check_demo_overflow (boolean playback, boolean recording, plattype_e type)
{
    line_t	line = {};
    sector_t	frontsec = {};
    std::string	error;

    reset_map ();
    line.tag = 1;
    line.frontsector = &frontsec;
    demoplayback = playback;
    demorecording = recording;
    error_expected = true;
    try { EV_DoPlat (&line, type, 24); }
    catch (const std::string& e) { error = e; }
    error_expected = false;
    demoplayback = demorecording = false;

    check_eq_str (error, "P_AddActivePlat: no more plats!",
		  playback ? "demo playback: a full list quits, as in 1997"
			   : "demo recording: a full list quits, as in 1997");
    check_eq_int (active_count (), MAXPLATS, "demo: the lifts that fit were listed first");
}

// A lift turned back by a crush waits a count of 0 at the bottom: the "and
// change" types' wait. Play starts it up again; a demo keeps id's rule, which
// counts past 0 and leaves it waiting.
static void check_zero_wait (boolean demo)
{
    sector_t	sec = {};
    plat_t	plat = {};
    char	msg[200];

    demoplayback = demo;
    plat.sector = &sec;
    plat.type = raiseAndChange;
    plat.status = waiting;
    plat.count = 0;
    T_PlatRaise (&plat);
    std::snprintf (msg, sizeof msg, "%s: a lift with a zero wait %s", demo ? "demo" : "play",
		   demo ? "goes on waiting, as in 1997" : "starts up again");
    check_eq_int (plat.status, demo ? waiting : up, msg);
    demoplayback = false;
}

int main ()
{
    check_zero_wait (false);
    check_zero_wait (true);
    check_overflow (downWaitUpStay, "downWaitUpStay");
    check_overflow (raiseToNearestAndChange, "raiseToNearestAndChange");
    check_overflow (perpetualRaise, "perpetualRaise");
    check_demo_overflow (true, false, downWaitUpStay);
    check_demo_overflow (false, true, perpetualRaise);
    return check_summary ("plat_slots_test");
}
