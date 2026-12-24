// plat_slots_test.cpp — EV_DoPlat in p_plats.c past id's limit of MAXPLATS lifts.
//
// How many sectors one line's tag starts at once is WAD data, so a map can ask
// for more than MAXPLATS. Play starts, stops, wakes and loads them all: a line
// that works once is spent whether or not its lift moved, so a declined lift
// can leave a map impossible to finish. A demo keeps the limit: the extra
// sectors stay still, keep their floor, flat and special, a warning is written,
// and the game goes on, with no I_Error and no thinker left behind.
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
void I_Error (char* error, ...)
{
    std::printf ("  FAIL: I_Error quit the game: %s\n", error);
    std::exit (1);
}
sector_t*	sectors = mapsectors;
int		numsectors = NUMSEC;
int		leveltime;
boolean		demoplayback, demorecording, netkeeps1997;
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
    for (int i = 0; i < NUMSEC; i++)
	if (mapsectors[i].specialdata)
	    P_RemoveActivePlat ((plat_t*) mapsectors[i].specialdata);
    std::memset (mapsectors, 0, sizeof mapsectors);
    for (int i = 0; i < NUMSEC; i++)
    {
	mapsectors[i].tag = 1;
	mapsectors[i].floorpic = 7;
	mapsectors[i].special = 5;
    }
    thinkers = 0;
}

// Lifts whose thinker has a function: a stopped one has none.
static int moving_count (void)
{
    int	n = 0;
    for (int i = 0; i < NUMSEC; i++)
	n += mapsectors[i].specialdata
	     && ((plat_t*) mapsectors[i].specialdata)->thinker.function.acv != NULL;
    return n;
}

static int start_all (plattype_e type, std::string* warned)
{
    static sector_t	frontsec;
    line_t		front = {};
    int			rtn = 0;

    frontsec.floorpic = 9;
    front.tag = 1;
    front.frontsector = &frontsec;
    *warned = stderr_of ([&] { rtn = EV_DoPlat (&front, type, 24); });
    return rtn;
}

// Play: every sector of the tag gets its lift, and every lift answers its tag.
static void check_play (plattype_e type, const char* name)
{
    line_t	line = {};
    std::string	warned;
    char	msg[200];

    reset_map ();
    line.tag = 1;
    const int rtn = start_all (type, &warned);
    std::snprintf (msg, sizeof msg, "play, %s: the line reports it acted", name);
    check_eq_int (rtn, 1, msg);
    std::snprintf (msg, sizeof msg, "play, %s: every tagged sector's lift starts, past id's limit", name);
    check_eq_int (moving_count (), NUMSEC, msg);
    std::snprintf (msg, sizeof msg, "play, %s: one thinker per lift", name);
    check_eq_int (thinkers, NUMSEC, msg);
    std::snprintf (msg, sizeof msg, "play, %s: nothing is warned about", name);
    check_eq_str (warned, "", msg);

    EV_StopPlat (&line);
    std::snprintf (msg, sizeof msg, "play, %s: every lift stops", name);
    check_eq_int (moving_count (), 0, msg);
    P_ActivatePlatsInStasis (1);
    std::snprintf (msg, sizeof msg, "play, %s: every stopped lift wakes", name);
    check_eq_int (moving_count (), NUMSEC, msg);
}

// Demo: MAXPLATS lifts start and the rest of the sectors stay as they were.
static void check_demo (plattype_e type, const char* name)
{
    std::string	warned;
    char	msg[200];

    reset_map ();
    const int rtn = start_all (type, &warned);
    std::snprintf (msg, sizeof msg, "%s: a declined lift is warned about", name);
    check (warned.find ("EV_DoPlat") != std::string::npos, msg);
    std::snprintf (msg, sizeof msg, "%s: the lifts that fit started, so the line reports it acted", name);
    check_eq_int (rtn, 1, msg);
    std::snprintf (msg, sizeof msg, "%s: id's limit of lifts move", name);
    check_eq_int (moving_count (), MAXPLATS, msg);
    std::snprintf (msg, sizeof msg, "%s: one thinker per started lift, none for a declined sector", name);
    check_eq_int (thinkers, MAXPLATS, msg);
    for (int i = MAXPLATS; i < NUMSEC; i++)
    {
	std::snprintf (msg, sizeof msg, "%s: declined sector %d is left idle", name, i);
	check (mapsectors[i].specialdata == NULL, msg);
	std::snprintf (msg, sizeof msg, "%s: declined sector %d keeps its floor flat and special", name, i);
	check (mapsectors[i].floorpic == 7 && mapsectors[i].special == 5, msg);
    }
    std::snprintf (msg, sizeof msg, "%s: a later line with no free slot reports it did nothing", name);
    check_eq_int (start_all (type, &warned), 0, msg);
}

// The savegame loader adds each lift it reads through P_AddActivePlat.
static void check_load (void)
{
    static plat_t	loaded[NUMSEC];
    line_t		line = {};

    reset_map ();
    line.tag = 1;
    for (int i = 0; i < NUMSEC; i++)
    {
	loaded[i].sector = &mapsectors[i];
	loaded[i].tag = 1;
	loaded[i].thinker.function.acp1 = (actionf_p1) T_PlatRaise;
	mapsectors[i].specialdata = &loaded[i];
	P_AddActivePlat (&loaded[i]);
    }
    EV_StopPlat (&line);
    check_eq_int (moving_count (), 0, "a save with more lifts than id's limit loads them all");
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
    check_play (downWaitUpStay, "downWaitUpStay");
    check_play (raiseToNearestAndChange, "raiseToNearestAndChange");
    check_play (perpetualRaise, "perpetualRaise");
    // The list play grew stays grown: a demo after it still stops at the limit.
    demoplayback = true;
    check_demo (downWaitUpStay, "downWaitUpStay, demo playback");
    demoplayback = false;
    demorecording = true;
    check_demo (perpetualRaise, "perpetualRaise, demo recording");
    demorecording = false;
    check_load ();
    return check_summary ("plat_slots_test");
}
