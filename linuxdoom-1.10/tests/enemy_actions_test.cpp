// enemy_actions_test.cpp — DOOM-0763 lane A: monster actions in p_enemy.c that
// fix id's 1997 rules for normal play and keep them while a demo plays or
// records (DEMO_KEEPS_1997_RULES). Each case runs in both modes, so a fix that
// leaks into demos, or a gate that hides the fix, fails here.
//
// Single-TU include of p_maputl.c and p_enemy.c on a hand-built map, with
// everything else they link against stubbed below; spawns are recorded, not
// made.
#include "check_util.h"

#include <cstdlib>
#include <cstring>
#include <vector>

// p_enemy.c is C, where an int converts to an enum silently; C++ refuses.
// Parse the enums' own headers first, then read each enum type as int.
#include "../doomdef.h"
#include "../info.h"
#define statenum_t int
#define mobjtype_t int
#define ammotype_t int

// C: realloc's void* converts silently there, not in C++.
struct VoidPtr { void* p; template<class T> operator T*() const { return (T*)p; } };
#define realloc(p, n) (VoidPtr{std::realloc (p, n)})

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wwrite-strings"
#pragma GCC diagnostic ignored "-Wliteral-suffix"
#define rcsid rcsid_maputl
#include "../p_maputl.c"
#undef rcsid
#define rcsid rcsid_enemy
#include "../p_enemy.c"
#undef rcsid
#pragma GCC diagnostic pop
#undef realloc

// ---- Stubs for what the two files link against ----
boolean		demoplayback, demorecording, netkeeps1997;
int		validcount;
int		gametic;
skill_t		gameskill;
fixed_t		finesine[5*FINEANGLES/4];
fixed_t*	finecosine = &finesine[FINEANGLES/4];
state_t		states[NUMSTATES];
mobjinfo_t	mobjinfo[NUMMOBJTYPES];
fixed_t		bmaporgx, bmaporgy;
int		bmapwidth, bmapheight;
mobj_t**	blocklinks;
short*		blockmap;
int		blockmapsize;
short*		blockmaplump;
int		numlines;
line_t*		lines;
boolean		playeringame[MAXPLAYERS];
player_t	players[MAXPLAYERS];
GameMode_t	gamemode;
int		gamemap, gameepisode;
int		numsectors;
side_t*		sides;
boolean		netgame, fastparm;
int		p_skullcount;

fixed_t FixedMul (fixed_t a, fixed_t b) { return (fixed_t)(((long long) a * b) >> FRACBITS); }
fixed_t FixedDiv (fixed_t a, fixed_t b) { return (fixed_t)(((long long) a << FRACBITS) / b); }
void I_Error (char* fmt, ...) { std::printf ("  FAIL: unexpected I_Error: %s\n", fmt); std::exit (1); }
int P_Random (void) { return 0; }
int P_SubRandom (void) { return 0; }
subsector_t* R_PointInSubsector (fixed_t, fixed_t) { return NULL; }
angle_t R_PointToAngle2 (fixed_t, fixed_t, fixed_t, fixed_t) { return 0; }
void S_StartSound (void*, int) {}
boolean P_CheckSight (mobj_t* t1, mobj_t* t2)
{
    check (t1 && t2, "P_CheckSight is asked about two things that exist");
    return false;
}
boolean P_SetMobjState (mobj_t* mo, statenum_t st) { mo->state = &states[st]; return true; }
void P_JitterTics (mobj_t*, int) {}
boolean P_TryMove (mobj_t*, fixed_t, fixed_t) { return true; }
// The map's things, for P_NextMobj's walk.
static std::vector<mobj_t>	things;
mobj_t* P_NextMobj (mobj_t* mo)
{
    const size_t	next = mo ? mo - things.data () + 1 : 0;

    return next < things.size () ? &things[next] : NULL;
}
int EV_DoDoor (line_t*, vldoor_e) { return 0; }
int EV_DoFloor (line_t*, floor_e) { return 0; }
fixed_t P_AimLineAttack (mobj_t*, angle_t, fixed_t) { return 0; }
void P_LineAttack (mobj_t*, angle_t, fixed_t, fixed_t, int) {}
boolean P_TeleportMove (mobj_t*, fixed_t, fixed_t) { return true; }
void P_RadiusAttack (mobj_t*, mobj_t*, int) {}
void G_ExitLevel (void) {}
void A_ReFire (player_t*, pspdef_t*) {}
void P_RemoveMobj (mobj_t*) {}

// What P_CheckPosition saw of the thing it was asked about.
static fixed_t	checked_height = -1;
static fixed_t	checked_radius = -1;
boolean P_CheckPosition (mobj_t* thing, fixed_t, fixed_t)
{
    checked_height = thing->height;
    checked_radius = thing->radius;
    return true;
}

// Spawns are recorded into a pool, not linked into a map.
struct Spawn { fixed_t x, y, z; int type; };
static std::vector<Spawn>	spawned;
static mobj_t			pool[256];
static int			poolused;
mobj_t* P_SpawnMobj (fixed_t x, fixed_t y, fixed_t z, mobjtype_t type)
{
    mobj_t*	mo = &pool[poolused++ % 256];

    std::memset (mo, 0, sizeof (*mo));
    mo->x = x;
    mo->y = y;
    mo->z = z;
    mo->type = (mobjtype_t) type;
    mo->info = &mobjinfo[type];
    mo->state = &states[0];
    spawned.push_back (Spawn{ x, y, z, type });
    return mo;
}

static mobj_t*	missile;	// what P_SpawnMissile hands back
mobj_t* P_SpawnMissile (mobj_t*, mobj_t*, mobjtype_t) { return missile; }

// The puffs A_Tracer asked for: -1 through P_SpawnPuff, else the spark flag.
static std::vector<int>	puffs;
void P_SpawnPuff (fixed_t, fixed_t, fixed_t) { puffs.push_back (-1); }
void P_SpawnPuffWithSpark (fixed_t, fixed_t, fixed_t, boolean spark) { puffs.push_back (spark ? 1 : 0); }

static void set_mode (bool demo)
{
    demoplayback = demo;
    demorecording = false;
    spawned.clear ();
    puffs.clear ();
}

static const char* mode_name (bool demo) { return demo ? "demo" : "play"; }

// "<mode>: what", for a check's message.
static const char* say (bool demo, const char* what)
{
    static char	buf[200];

    std::snprintf (buf, sizeof buf, "%s: %s", mode_name (demo), what);
    return buf;
}

static void init_info ()
{
    mobjinfo[MT_SKULL].height = 56*FRACUNIT;
    mobjinfo[MT_SKULL].radius = 16*FRACUNIT;
    mobjinfo[MT_PAIN].radius = 31*FRACUNIT;
    mobjinfo[MT_VILE].radius = 20*FRACUNIT;
    mobjinfo[MT_VILE].speed = 15;
    mobjinfo[MT_TROOP].height = 56*FRACUNIT;
    mobjinfo[MT_TROOP].radius = 20*FRACUNIT;
    mobjinfo[MT_TROOP].raisestate = S_TROO_RAISE1;
    mobjinfo[MT_TROOP].spawnhealth = 60;
    mobjinfo[MT_TROOP].flags = MF_SOLID|MF_SHOOTABLE|MF_COUNTKILL;
    finecosine[0] = FRACUNIT;			// angle 0 points along +x
}

// ---- R56: A_BrainSpit's flight count ----
// A target level with the spitter in y: dy/momy is 0.
static int cube_flight (bool demo)
{
    mobj_t	brain = {};
    mobj_t	cube = {};

    set_mode (demo);
    gameskill = sk_medium;
    things.assign (1, mobj_t ());
    things[0].type = MT_BOSSTARGET;
    things[0].x = 512*FRACUNIT;
    states[NUMSTATES-1].tics = 3;
    cube.state = &states[NUMSTATES-1];
    cube.momy = 250;				// 10 units a tic at angle 0
    missile = &cube;
    P_FindBrainTargets ();
    A_BrainSpit (&brain);
    return cube.reactiontime;
}

// How many of a map's 40 spots a boss brain aims at.
static int brain_targets (bool demo)
{
    set_mode (demo);
    things.assign (40, mobj_t ());
    for (mobj_t& spot : things)
	spot.type = MT_BOSSTARGET;
    P_FindBrainTargets ();
    for (int i = 0; i < numbraintargets; i++)
	check (braintargets[i] == &things[i], "the brain's targets are the map's spots, in order");
    return numbraintargets;
}

// ---- C144: the lost soul's path ----
// One block holding at most one line, at x = 60 from y = 0 to y = 128.
enum wall_e { NO_WALL, ONE_SIDED, TWO_SIDED_OPEN, TWO_SIDED_LOW };

static sector_t	front_sec;
static sector_t	back_sec;
static vertex_t	wall_v1;
static vertex_t	wall_v2;
static line_t	wall;
static short	wall_blockmap[3] = { 1, 0, -1 };	// block 0's list: line 0, end

static void build_wall (wall_e kind)
{
    std::memset (&wall, 0, sizeof wall);
    front_sec = sector_t ();
    back_sec = sector_t ();
    front_sec.ceilingheight = back_sec.ceilingheight = 128*FRACUNIT;
    if (kind == TWO_SIDED_LOW)
	back_sec.ceilingheight = 40*FRACUNIT;
    wall_v1.x = wall_v2.x = 60*FRACUNIT;
    wall_v1.y = 0;
    wall_v2.y = 128*FRACUNIT;
    wall.v1 = &wall_v1;
    wall.v2 = &wall_v2;
    wall.dx = 0;
    wall.dy = 128*FRACUNIT;
    wall.bbox[BOXLEFT] = wall.bbox[BOXRIGHT] = 60*FRACUNIT;
    wall.bbox[BOXBOTTOM] = 0;
    wall.bbox[BOXTOP] = 128*FRACUNIT;
    wall.frontsector = &front_sec;
    wall.sidenum[0] = 0;
    wall.sidenum[1] = -1;
    if (kind == TWO_SIDED_OPEN || kind == TWO_SIDED_LOW)
    {
	wall.flags = ML_TWOSIDED;
	wall.sidenum[1] = 1;
	wall.backsector = &back_sec;
    }
    lines = &wall;
    numlines = kind == NO_WALL ? 0 : 1;
    blockmap = blockmaplump = wall_blockmap;
    blockmapsize = 3;
    bmaporgx = bmaporgy = 0;
    bmapwidth = bmapheight = 1;
}

// A pain elemental at (20,64) facing +x; the soul's spot is 74.5 units on,
// past the wall. Returns how many lost souls it spawned, with 'alive' on the
// level already.
static int souls_spat (bool demo, wall_e kind, int alive = 0)
{
    mobj_t	pe = {};
    mobj_t	player = {};
    int		souls = 0;

    build_wall (kind);
    set_mode (demo);
    p_skullcount = alive;
    pe.x = 20*FRACUNIT;
    pe.y = 64*FRACUNIT;
    pe.type = MT_PAIN;
    pe.info = &mobjinfo[MT_PAIN];
    pe.target = &player;
    A_PainShootSkull (&pe, 0);
    for (const Spawn& s : spawned)
	souls += s.type == MT_SKULL;
    return souls;
}

static boolean path_clear (wall_e kind)
{
    mobj_t	pe = {};

    build_wall (kind);
    pe.x = 20*FRACUNIT;
    pe.y = 64*FRACUNIT;
    return P_SkullPathClear (&pe, 100*FRACUNIT, 64*FRACUNIT, 8*FRACUNIT);
}

int main ()
{
    init_info ();

    for (int d = 0; d < 2; d++)
    {
	const bool	demo = d;

	// R56
	check_eq_int (cube_flight (demo), demo ? 0 : 1,
		      say (demo, "R56: a cube level with its target in y flies 1 count in play, 0 (never lands) in a demo"));

	// DOOM-0843
	check_eq_int (brain_targets (demo), demo ? 32 : 40,
		      say (demo, "a boss brain aims at every spot in play, id's first 32 in a demo"));

	// R57
	{
	    mobj_t	rev = {};

	    set_mode (demo);
	    gametic = 0;
	    A_Tracer (&rev);
	    check (puffs.size () == 1 && puffs[0] == (demo ? -1 : 1),
		   say (demo, "R57: the tracer's puff has its spark in play; a demo calls P_SpawnPuff as in 1997"));
	}

	// R108 and C141: the boss brain's explosions
	{
	    mobj_t	brain = {};

	    set_mode (demo);
	    A_BrainScream (&brain);
	    check (!spawned.empty () && spawned[0].z == (demo ? 128 : 128*FRACUNIT),
		   say (demo, "R108: A_BrainScream's base height is 128 units in play, a raw 128 in a demo"));
	    set_mode (demo);
	    A_BrainExplode (&brain);
	    check (spawned.size () == 1 && spawned[0].z == (demo ? 128 : 128*FRACUNIT),
		   say (demo, "C141: A_BrainExplode's base height is 128 units in play, a raw 128 in a demo"));
	}

	// C141: A_VileTarget's fire
	{
	    mobj_t	vile = {};
	    mobj_t	targ = {};

	    targ.x = 100*FRACUNIT;
	    targ.y = 200*FRACUNIT;
	    vile.target = &targ;
	    set_mode (demo);
	    A_VileTarget (&vile);
	    check (!spawned.empty () && spawned[0].y == (demo ? 100 : 200)*FRACUNIT,
		   say (demo, "C141: the vile's fire spawns at the target's y in play, its x in a demo"));
	}

	// DOOM-0843: a flame whose vile was removed, but not its victim
	{
	    mobj_t	flame = {};
	    mobj_t	victim = {};

	    flame.tracer = &victim;
	    set_mode (demo);
	    A_Fire (&flame);
	}

	// C142: a crushed corpse (height and radius 0)
	{
	    mobj_t	corpse = {};

	    corpse.flags = MF_CORPSE;
	    corpse.tics = -1;
	    corpse.type = MT_TROOP;
	    corpse.info = &mobjinfo[MT_TROOP];
	    viletryx = viletryy = 0;
	    set_mode (demo);
	    checked_height = checked_radius = -1;
	    check (!PIT_VileCheck (&corpse), say (demo, "C142: PIT_VileCheck picks the corpse"));
	    check_eq_int (checked_height, demo ? 0 : 56*FRACUNIT,
			  say (demo, "C142: the fit is tested at full height in play, 0 in a demo"));
	    check_eq_int (checked_radius, demo ? 0 : 20*FRACUNIT,
			  say (demo, "C142: the fit is tested at full radius in play, 0 in a demo"));
	    check (corpse.height == 0 && corpse.radius == 0,
		   say (demo, "C142: the corpse keeps its size after the test"));
	}
	{
	    mobj_t	vile = {};
	    mobj_t	corpse = {};
	    mobj_t*	block[1] = { &corpse };

	    vile.x = vile.y = 64*FRACUNIT;
	    vile.movedir = DI_EAST;
	    vile.info = &mobjinfo[MT_VILE];
	    corpse.flags = MF_CORPSE;
	    corpse.tics = -1;
	    corpse.type = MT_TROOP;
	    corpse.info = &mobjinfo[MT_TROOP];
	    corpse.x = 79*FRACUNIT;			// where the vile steps to
	    corpse.y = 64*FRACUNIT;
	    blocklinks = block;
	    bmaporgx = bmaporgy = 0;
	    bmapwidth = bmapheight = 1;
	    set_mode (demo);
	    A_VileChase (&vile);
	    check_eq_int (corpse.height, demo ? 0 : 56*FRACUNIT,
			  say (demo, "C142: a crushed corpse rises at full height in play, 0 (a ghost) in a demo"));
	    check_eq_int (corpse.radius, demo ? 0 : 20*FRACUNIT,
			  say (demo, "C142: a crushed corpse rises at full radius in play, 0 in a demo"));
	    blocklinks = NULL;
	}

	// C144
	check_eq_int (souls_spat (demo, ONE_SIDED), demo ? 1 : 0,
		      say (demo, "C144: no soul spawns past a one-sided wall in play; a demo spawns it"));
	check_eq_int (souls_spat (demo, NO_WALL), 1,
		      say (demo, "C144: with no wall the soul spawns"));

	// The lost soul limit
	check_eq_int (souls_spat (demo, NO_WALL, 19), 1,
		      say (demo, "a 20th lost soul spawns"));
	check_eq_int (souls_spat (demo, NO_WALL, 20), demo ? 1 : 0,
		      say (demo, "no 21st lost soul in play; a demo keeps id's 21st"));
	check_eq_int (souls_spat (demo, NO_WALL, 21), 0,
		      say (demo, "no 22nd lost soul"));
    }

    // P_SkullPathClear itself, which only normal play calls.
    check (path_clear (NO_WALL), "C144: no line: the path is clear");
    check (!path_clear (ONE_SIDED), "C144: a one-sided line blocks the path");
    check (path_clear (TWO_SIDED_OPEN), "C144: a two-sided line with room for the soul is clear");
    check (!path_clear (TWO_SIDED_LOW), "C144: a two-sided line too low for the soul blocks the path");

    return check_summary ("enemy_actions");
}
