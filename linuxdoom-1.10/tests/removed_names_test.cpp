// removed_names_test.cpp — a removed thing must never be freed while a pointer
// that outlives the tic still names it (DOOM-0843).
//
// target, tracer, a sector's soundtarget and a player's attacker name things.
// P_RemoveMobj marks a thing and P_RunThinkers frees it, so each of those
// pointers must be cleared by then, or the block kept: an arch-vile reads and
// writes its target long after a lost soul can have died. Play clears the
// pointer. A demo keeps id's reads of the removed thing, so it keeps the block
// for as long as something names it.
//
// Single-TU include of p_mobj.c and p_tick.c, so the real P_RemoveMobj and
// P_RunThinkers run. Z_Free only records what it was given, so a test that
// fails here does not itself read freed memory.
#include "check_util.h"

#include <cstdarg>
#include <cstdlib>
#include <cstring>
#include <set>

// The C files convert an int to an enum silently; C++ refuses. Parse the
// enums' own headers first, then read each enum type as int.
#include "../doomdef.h"
#include "../info.h"
#define statenum_t int
#define mobjtype_t int
#define ammotype_t int

#include "../z_zone.h"
struct VoidPtr { void* p; template<class T> operator T*() const { return (T*)p; } };
#define Z_Malloc(size, tag, user) (VoidPtr{Z_Malloc (size, tag, user)})

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wwrite-strings"
#pragma GCC diagnostic ignored "-Wbool-compare"
#pragma GCC diagnostic ignored "-Wliteral-suffix"
#define rcsid rcsid_mobj
#include "../p_mobj.c"
#undef rcsid
#define rcsid rcsid_tick
#include "../p_tick.c"
#undef rcsid
#pragma GCC diagnostic pop
#undef Z_Malloc

// ---- Stubs for what the two files link against ----
fixed_t		attackrange;
line_t*		ceilingline;
int		consoleplayer;
boolean		deathmatch;
mapthing_t	deathmatchstarts[MAX_DM_STARTS];
mapthing_t*	deathmatch_p;
boolean		demoplayback, demorecording, netkeeps1997;
fixed_t		finesine[5*FINEANGLES/4];
fixed_t*	finecosine = &finesine[FINEANGLES/4];
skill_t		gameskill;
mobj_t*		linetarget;
mobjinfo_t	mobjinfo[NUMMOBJTYPES];
boolean		netgame, nomonsters, respawnmonsters;
boolean		playeringame[MAXPLAYERS];
player_t	players[MAXPLAYERS];
mapthing_t	playerstarts[MAXPLAYERS];
int		skyflatnum;
state_t		states[NUMSTATES];
int		totalitems, totalkills;

fixed_t FixedMul (fixed_t a, fixed_t b) { return (fixed_t)(((long long) a * b) >> FRACBITS); }
void G_PlayerReborn (int) {}
void HU_Start (void) {}
void I_Error (char* fmt, ...) { std::printf ("I_Error: %s\n", fmt); std::exit (2); }
fixed_t P_AimLineAttack (mobj_t*, angle_t, fixed_t) { return 0; }
fixed_t P_AproxDistance (fixed_t, fixed_t) { return 0; }
boolean P_CheckPosition (mobj_t*, fixed_t, fixed_t) { return true; }
int P_Random (void) { return 0; }
void P_SetThingPosition (mobj_t*) {}
void P_SetupPsprites (player_t*) {}
void P_SlideMove (mobj_t*) {}
int P_SubRandom (void) { return 0; }
void P_TeleportMenChanged (void) {}
boolean P_TryMove (mobj_t*, fixed_t, fixed_t) { return true; }
void P_UnsetThingPosition (mobj_t*) {}
subsector_t* R_PointInSubsector (fixed_t, fixed_t) { return NULL; }
angle_t R_PointToAngle2 (fixed_t, fixed_t, fixed_t, fixed_t) { return 0; }
void S_StartSound (void*, int) {}
void S_StopSound (void*) {}
void ST_Start (void) {}
void* Z_Malloc (int size, int, void*) { return std::calloc (1, size); }
static std::set<void*>	freed;
void Z_Free (void* p) { freed.insert (p); }
int		numsectors;
sector_t*	sectors;
boolean		paused, menuactive;
void P_PlayerThink (player_t*) {}
void P_UpdateSpecials (void) {}

// ---- The things under test ----
static sector_t		room;
static subsector_t	room_sub;

static mobj_t* add_thing (int type)
{
    mobj_t*	mo = (mobj_t*) std::calloc (1, sizeof (*mo));

    mo->type = (decltype (mo->type)) type;
    mo->info = &mobjinfo[type];
    mo->tics = -1;
    mo->subsector = &room_sub;
    mo->thinker.function.acp1 = (actionf_p1) P_MobjThinker;
    P_AddThinker (&mo->thinker);
    return mo;
}

// A thinker that removes one thing when its turn comes.
struct Remover { thinker_t thinker; mobj_t* victim; };
static void T_Remover (Remover* r)
{
    if (r->victim)
	P_RemoveMobj (r->victim);
    r->victim = NULL;
}

static void new_level (void)
{
    room = sector_t ();
    room_sub.sector = &room;
    sectors = &room;
    numsectors = 1;
    freed.clear ();
    P_InitThinkers ();
}

static const char* say (bool demo, const char* what)
{
    static char	buf[200];

    std::snprintf (buf, sizeof buf, "%s: %s", demo ? "demo" : "play", what);
    return buf;
}

// Every kind of pointer names one lost soul, which is removed: before the tic,
// or during it by a thinker whose turn comes after the soul's.
static void test_names (bool demo, bool midtic)
{
    static Remover	remover;
    mobj_t		*soul, *vile, *flame, *other;

    demoplayback = demo;
    new_level ();
    soul = add_thing (MT_SKULL);
    vile = add_thing (MT_VILE);
    flame = add_thing (MT_FIRE);
    vile->target = soul;
    flame->tracer = soul;
    room.soundtarget = soul;
    players[0].attacker = soul;

    remover = Remover ();
    remover.thinker.function.acp1 = (actionf_p1) T_Remover;
    remover.victim = midtic ? soul : NULL;
    P_AddThinker (&remover.thinker);
    if (!midtic)
	P_RemoveMobj (soul);

    mobj_t* const*	names[4] = { &vile->target, &flame->tracer, &room.soundtarget,
				     &players[0].attacker };
    static const char*	const what[4] = { "target", "tracer", "soundtarget", "attacker" };
    for (int tic = 0; tic < 4; tic++)
    {
	P_RunThinkers ();
	for (int i = 0; i < 4; i++)
	{
	    char	msg[200];

	    std::snprintf (msg, sizeof msg, "%s, removed %s the tic: tic %d: no %s names a freed thing",
			   demo ? "demo" : "play", midtic ? "during" : "before", tic, what[i]);
	    check (!*names[i] || !freed.count (*names[i]), msg);
	}
    }

    if (!demo)
    {
	check (!vile->target && !flame->tracer && !room.soundtarget && !players[0].attacker,
	       "play: every pointer to the removed thing is cleared");
	check (freed.count (soul) == 1, "play: the removed thing is freed");
	return;
    }

    check (vile->target == soul && flame->tracer == soul && room.soundtarget == soul
	   && players[0].attacker == soul, "demo: every pointer still names the removed thing, as in 1997");
    check (!freed.count (soul), "demo: a removed thing that is still named is kept");

    // Let go one at a time. The next removal's sweep frees it once none is left.
    vile->target = NULL;
    flame->tracer = NULL;
    room.soundtarget = NULL;
    other = add_thing (MT_SKULL);
    P_RemoveMobj (other);
    P_RunThinkers ();
    P_RunThinkers ();
    check (freed.count (other) == 1, "demo: a removed thing that nothing names is freed");
    check (!freed.count (soul), "demo: one last pointer keeps the thing");
    players[0].attacker = NULL;
    P_RemoveMobj (add_thing (MT_SKULL));
    P_RunThinkers ();
    P_RunThinkers ();
    check (freed.count (soul) == 1, "demo: the thing is freed once nothing names it");
}

int main ()
{
    mobjinfo[MT_TROOPSHOT].flags = MF_MISSILE;

    for (int d = 0; d < 2; d++)
    {
	test_names (d, false);
	test_names (d, true);

	// A kind that nothing names goes on its next turn, with no sweep, also
	// while a named thing waits.
	demoplayback = d;
	for (int type : { (int) MT_PUFF, (int) MT_BLOOD, (int) MT_TROOPSHOT })
	{
	    new_level ();
	    mobj_t*	mo = add_thing (type);
	    P_RemoveMobj (mo);
	    P_RunThinkers ();
	    check (freed.count (mo) == 1, say (d, "a puff, blood or a missile is freed on its next turn"));
	    check (thinkercap.next == &thinkercap, say (d, "a freed thing leaves the list"));
	}
    }
    demoplayback = false;

    // The things of the last level are gone with its thinker list.
    players[0].attacker = add_thing (MT_SKULL);
    P_InitThinkers ();
    check (!players[0].attacker, "a new thinker list leaves no player naming a thing of the old one");

    return check_summary ("removed_names_test");
}
