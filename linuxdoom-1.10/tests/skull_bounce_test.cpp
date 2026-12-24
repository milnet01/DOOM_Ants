// skull_bounce_test.cpp — a charging lost soul hitting the ceiling, in
// P_ZMovement (p_mobj.c).
//
// A skull in flight (MF_SKULLFLY) that hits the floor bounces: its vertical
// speed is reversed. At the ceiling the 1997 code clamped an upward speed to 0
// first and reversed it after, so an upward skull reversed 0 and slid along
// the ceiling. Play now bounces it down, as at the floor; a demo, played or
// recorded, keeps the 1997 order so it plays out as it was made.
//
// Single-TU include of p_mobj.c. Everything else it links against is stubbed;
// P_ZMovement reaches none of it on these paths.
#include "check_util.h"

#include <cstdarg>
#include <cstdlib>
#include <cstring>

// p_mobj.c is C, where an int converts to an enum silently; C++ refuses.
// Parse the enums' own headers first, then read each enum type as int for
// the rest, so the C file compiles here unchanged.
#include "../doomdef.h"
#include "../info.h"
#define statenum_t int
#define mobjtype_t int
#define ammotype_t int

// p_mobj.c is C: Z_Malloc's void* converts silently there, not in C++.
#include "../z_zone.h"
struct VoidPtr { void* p; template<class T> operator T*() const { return (T*)p; } };
#define Z_Malloc(size, tag, user) (VoidPtr{Z_Malloc (size, tag, user)})

// boolean is C++'s bool here, so P_SpawnPlayer's "deathmatch == 2" warns.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wwrite-strings"
#pragma GCC diagnostic ignored "-Wbool-compare"
#include "../p_mobj.c"
#pragma GCC diagnostic pop
#undef Z_Malloc

// ---- Stubs for what p_mobj.c links against ----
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
int		leveltime;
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
void P_AddThinker (thinker_t*) {}
fixed_t P_AimLineAttack (mobj_t*, angle_t, fixed_t) { return 0; }
fixed_t P_AproxDistance (fixed_t, fixed_t) { return 0; }
boolean P_CheckPosition (mobj_t*, fixed_t, fixed_t) { return true; }
int P_Random (void) { return 0; }
void P_RemoveThinker (thinker_t*) {}
void P_SweepRemovedMobj (void) {}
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

// A skull charging up at 8 units a tic, its top 4 units under the ceiling:
// this tic's move takes it into the ceiling. Returns its speed after.
static fixed_t skull_up_into_ceiling ()
{
    mobj_t	mo;

    std::memset (&mo, 0, sizeof (mo));
    mo.flags = MF_SKULLFLY | MF_NOGRAVITY | MF_FLOAT;
    mo.height = 56*FRACUNIT;
    mo.floorz = 0;
    mo.ceilingz = 128*FRACUNIT;
    mo.z = mo.ceilingz - mo.height - 4*FRACUNIT;
    mo.momz = 8*FRACUNIT;

    P_ZMovement (&mo);
    check_eq_int (mo.z, mo.ceilingz - mo.height, "the skull stops at the ceiling");
    return mo.momz;
}

int main ()
{
    demoplayback = demorecording = false;
    check_eq_int (skull_up_into_ceiling (), -8*FRACUNIT,
		  "in play, a charging skull bounces down off the ceiling");

    demoplayback = true;
    check_eq_int (skull_up_into_ceiling (), 0,
		  "in demo playback, the skull keeps the 1997 rule and slides along the ceiling");
    demoplayback = false;

    demorecording = true;
    check_eq_int (skull_up_into_ceiling (), 0,
		  "while recording a demo, the skull keeps the 1997 rule too");
    demorecording = false;

    return check_summary ("skull_bounce_test");
}
