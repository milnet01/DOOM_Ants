// respawn_start_test.cpp — where a netgame respawn may put a player. A map need
// not place all the player starts, and playerstarts[] keeps the last map's (or
// zeros) for the rest. Play respawns only at starts the current map placed; a
// demo keeps id's 1997 rule, which tries every entry (DEMO_KEEPS_1997_RULES).
//
// Also where a Nightmare monster may come back: play tests the spot at the size
// the monster will have, a demo at its body's, which is 0 once crushed.
//
// Single-TU include of g_game.c and p_mobj.c: the map's things go through
// P_SpawnMapThing and the respawn through G_DoReborn. Only what those paths
// reach is stubbed; the link drops the rest of g_game.c.
#include "check_util.h"

#include <cstdlib>
#include <cstring>

// The C files convert an int to an enum silently, which C++ refuses. Parse the
// enums' own headers first, then read each enum type as int.
#include "../doomdef.h"
#include "../info.h"
#define statenum_t int
#define mobjtype_t int
#define ammotype_t int
#define skill_t int
#define _Static_assert static_assert   // C's spelling (g_game.c)

#include "../z_zone.h"
struct VoidPtr { void* p; template<class T> operator T*() const { return (T*)p; } };
#define Z_Malloc(size, tag, user) (VoidPtr{Z_Malloc (size, tag, user)})
#include <stdlib.h>
#include "../doomtype.h"
#include "../w_wad.h"
#define malloc(n) (VoidPtr{std::malloc (n)})
#define W_CacheLumpName(name, tag) (VoidPtr{(W_CacheLumpName) (name, tag)})

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wwrite-strings"
#pragma GCC diagnostic ignored "-Wbool-compare"
#define rcsid rcsid_mobj
#include "../p_mobj.c"
#undef rcsid
#define rcsid rcsid_game
#include "../g_game.c"
#undef rcsid
#pragma GCC diagnostic pop
#undef Z_Malloc
#undef malloc
#undef W_CacheLumpName

// ---- Stubs for what the two paths link against ----
void* (Z_Malloc) (int size, int, void*) { return std::calloc (1, size); }
void I_Error (char* fmt, ...) { std::printf ("  FAIL: unexpected I_Error: %s\n", fmt); std::exit (1); }
mapthing_t	playerstarts[MAXPLAYERS];
boolean		playerstartplaced[MAXPLAYERS];
boolean		netkeeps1997;
mapthing_t	deathmatchstarts[MAX_DM_STARTS];
mapthing_t*	deathmatch_p = deathmatchstarts;
state_t		states[NUMSTATES];
mobjinfo_t	mobjinfo[NUMMOBJTYPES];
fixed_t		finesine[5*FINEANGLES/4];
fixed_t*	finecosine = &finesine[FINEANGLES/4];
static sector_t		spot_sector;
static subsector_t	spot_subsector;
subsector_t* R_PointInSubsector (fixed_t, fixed_t) { spot_subsector.sector = &spot_sector; return &spot_subsector; }
void P_SetThingPosition (mobj_t* mo) { mo->subsector = R_PointInSubsector (mo->x, mo->y); }
void P_AddThinker (thinker_t*) {}
void T_MobjThinker (mobj_t*);
int P_Random (void) { return 0; }
void S_StartSound (void*, int) {}
void P_SetupPsprites (player_t*) {}
void ST_Start (void) {}
void HU_Start (void) {}
void S_StopSound (void*) {}
// Reached only by the mobj thinker, which these paths never run.
line_t*		ceilingline;
int		skyflatnum;
int		maxammo[NUMAMMO];
fixed_t FixedMul (fixed_t a, fixed_t b) { return (fixed_t)(((long long) a * b) >> FRACBITS); }
fixed_t P_AproxDistance (fixed_t dx, fixed_t dy) { return abs (dx) + abs (dy); }
void P_RemoveThinker (thinker_t*) {}
void P_SweepRemovedMobj (void) {}
void P_SlideMove (mobj_t*) {}
void P_TeleportMenChanged (void) {}
boolean P_TryMove (mobj_t*, fixed_t, fixed_t) { return false; }
void P_UnsetThingPosition (mobj_t*) {}

// Every spot at one of these x positions is occupied.
static int	blocked[4];
static int	nblocked;
static fixed_t	checked_radius;		// the size the last test was made at
boolean P_CheckPosition (mobj_t* mo, fixed_t x, fixed_t)
{
    checked_radius = mo->radius;
    for (int i = 0; i < nblocked; i++)
	if (x == blocked[i] * FRACUNIT)
	    return false;
    return true;
}

static void place (int type, int x)
{
    mapthing_t	mt = {};

    mt.type = type;
    mt.x = x;
    P_SpawnMapThing (&mt);
}

// Forget the map's starts, as P_SetupLevel does before loading its things.
static void new_map (void)
{
    memset (playerstartplaced, 0, sizeof playerstartplaced);
    deathmatch_p = deathmatchstarts;
}

// Player 1 dies and respawns. Returns the x where the new body stands, or -1.
static int respawn (void)
{
    static mobj_t	corpse;

    corpse = mobj_t ();
    corpse.player = &players[0];
    players[0].mo = &corpse;
    players[0].playerstate = PST_REBORN;
    G_DoReborn (0);
    return players[0].mo == &corpse ? -1 : players[0].mo->x >> FRACBITS;
}

static const char* say (bool demo, const char* what)
{
    static char	buf[200];

    std::snprintf (buf, sizeof buf, "%s: %s", demo ? "demo" : "play", what);
    return buf;
}

int main ()
{
    netgame = true;
    playeringame[0] = true;

    for (int d = 0; d < 2; d++)
    {
	const bool	demo = d;

	demoplayback = demo;

	// A co-op map placing starts 1 and 3, after a map that placed start 2.
	deathmatch = false;
	new_map ();
	place (2, 200);
	new_map ();
	players[0].playerstate = PST_LIVE;
	players[0].mo = NULL;
	place (1, 100);
	place (3, 300);
	nblocked = 1;
	blocked[0] = 100;
	check_eq_int (respawn (), demo ? 200 : 300,
		      say (demo, "own start blocked: the next start this map placed, the last map's in a demo"));

	// A deathmatch map with no player start, every spot occupied.
	deathmatch = true;
	memset (playerstarts, 0, sizeof playerstarts);
	new_map ();
	for (int i = 0; i < 4; i++)
	    place (11, 500);
	nblocked = 1;
	blocked[0] = 500;
	check_eq_int (respawn (), demo ? -1 : 500,
		      say (demo, "no spot free and no own start: a deathmatch spot in play, no body in a demo"));
    }

    for (int d = 0; d < 2; d++)
    {
	const bool	demo = d;
	mobj_t		gibs = {};

	demoplayback = demo;
	mobjinfo[MT_SERGEANT].radius = 30*FRACUNIT;
	mobjinfo[MT_SERGEANT].height = 56*FRACUNIT;
	gibs.type = (decltype (gibs.type)) MT_SERGEANT;
	gibs.info = &mobjinfo[MT_SERGEANT];
	gibs.subsector = R_PointInSubsector (0, 0);
	gibs.spawnpoint.x = 700;
	nblocked = 1;
	blocked[0] = 700;		// taken: the monster does not come back
	P_NightmareRespawn (&gibs);
	check_eq_int (checked_radius, demo ? 0 : 30*FRACUNIT,
		      say (demo, "a crushed Demon's respawn spot is tested at its full radius in play, 0 in a demo"));
	check (gibs.radius == 0 && gibs.height == 0, say (demo, "the crushed body keeps its size"));
    }
    demoplayback = false;

    return check_summary ("respawn_start_test");
}
