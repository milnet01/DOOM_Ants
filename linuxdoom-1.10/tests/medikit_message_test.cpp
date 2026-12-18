// medikit_message_test.cpp — the message for a medikit pickup, in
// P_TouchSpecialThing (p_inter.c).
//
// A player under 25 health who picks up a medikit is told it was one they
// "REALLY need" (GOTMEDINEED); anyone else gets the plain GOTMEDIKIT. The
// 1997 code tested the health after the 25-point heal, when it is always at
// least 26, so the first message never showed. The message changes nothing
// a demo's sync reads, so no demo rule applies.
//
// Single-TU include of p_inter.c. Everything else it links against is
// stubbed; the medikit path reaches only P_RemoveMobj and S_StartSound.
#include "check_util.h"

#include <cstdlib>
#include <cstring>

// p_inter.c is C, where an int converts to an enum silently; C++ refuses.
// Parse the enums' own headers first, then read each enum type as int for
// the rest, so the C file compiles here unchanged.
#include "../doomdef.h"
#include "../info.h"
#define statenum_t int
#define mobjtype_t int
#define ammotype_t int

// boolean is C++'s bool here, so P_GiveWeapon's "deathmatch!=2" warns; and
// d_englsh.h joins string macros with no space, which C++11 reads as a
// literal suffix.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wwrite-strings"
#pragma GCC diagnostic ignored "-Wbool-compare"
#pragma GCC diagnostic ignored "-Wliteral-suffix"
#include "../p_inter.c"
#pragma GCC diagnostic pop

// ---- Stubs for what p_inter.c links against ----
boolean		automapactive;
int		consoleplayer;
boolean		deathmatch, netgame;
fixed_t		finesine[5*FINEANGLES/4];
fixed_t*	finecosine = &finesine[FINEANGLES/4];
GameMode_t	gamemode;
skill_t		gameskill;
player_t	players[MAXPLAYERS];
state_t		states[NUMSTATES];
weaponinfo_t	weaponinfo[NUMWEAPONS];

void AM_Stop (void) {}
fixed_t FixedMul (fixed_t a, fixed_t b) { return (fixed_t)(((long long) a * b) >> FRACBITS); }
void I_Error (char* fmt, ...) { std::printf ("I_Error: %s\n", fmt); std::exit (2); }
void I_Tactile (int, int, int) {}
void P_DropWeapon (player_t*) {}
void P_JitterTics (mobj_t*, int) {}
int P_Random (void) { return 0; }
void P_RemoveMobj (mobj_t*) {}
boolean P_SetMobjState (mobj_t*, int) { return true; }
mobj_t* P_SpawnMobj (fixed_t, fixed_t, fixed_t, int) { return NULL; }
angle_t R_PointToAngle2 (fixed_t, fixed_t, fixed_t, fixed_t) { return 0; }
void S_StartSound (void*, int) {}

// The message a player at `health` is given for walking onto a medikit,
// or NULL when it is not picked up.
static const char* medikit_message (int health)
{
    mobj_t	medikit, body;

    std::memset (&medikit, 0, sizeof (medikit));
    std::memset (&body, 0, sizeof (body));
    std::memset (&players[0], 0, sizeof (players[0]));
    medikit.sprite = SPR_MEDI;
    body.height = 56*FRACUNIT;
    body.health = health;
    body.player = &players[0];
    players[0].mo = &body;
    players[0].health = health;

    P_TouchSpecialThing (&medikit, &body);
    return players[0].message;
}

static bool is (const char* got, const char* want)
{
    return got && std::strcmp (got, want) == 0;
}

int main ()
{
    check (is (medikit_message (10), GOTMEDINEED),
	   "a player at 10 health is told the medikit was one they really need");
    check (is (medikit_message (24), GOTMEDINEED),
	   "a player at 24 health is told so too");
    check (is (medikit_message (25), GOTMEDIKIT),
	   "a player at 25 health gets the plain medikit message");
    check (is (medikit_message (99), GOTMEDIKIT),
	   "a player at 99 health gets the plain medikit message");
    check (medikit_message (100) == NULL,
	   "a player at full health does not pick the medikit up");

    return check_summary ("medikit_message_test");
}
