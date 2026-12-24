// fireflicker_save_test.cpp — DOOM-0765 (C107): a fire-flicker light survives
// a save and a load.
//
// P_ArchiveSpecials saved every lighting thinker but T_FireFlicker, so a sector
// that flickered like fire went still after a load. This saves a level holding
// one fire flicker, clears the thinker list as a load does, loads it back, and
// runs the loaded thinkers to see the sector's light still change.
//
// It also loads crafted players and things (DOOM-0837): a state of the wrong
// kind is refused, and the fields the status bar indexes tables with are put
// in range.
//
// Single-TU include of p_saveg.c and p_lights.c, with everything else they link
// against stubbed below.
#include "check_util.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "../z_zone.h"
#include "../doomdef.h"

// P_UnArchivePlayers assigns an int to a weapontype_t, which C allows.
#define weapontype_t int

// These files are C: a void* converts silently there, not in C++.
struct VoidPtr { void* p; template<class T> operator T*() const { return (T*)p; } };
#define Z_Malloc(size, tag, user) (VoidPtr{(Z_Malloc)(size, tag, user)})

// p_saveg.c reallocs only the byte buffer it saves into.
#define realloc(p, n) ((byte*)std::realloc(p, n))

// P_UnArchiveSpecial is a static void* function inside p_saveg.c, so the macro
// above cannot wrap it. Its definition is the one use whose first argument
// starts with size_t; every call starts with sizeof. Pasting that first token
// renames the definition and routes each call through a VoidPtr.
static void* P_UnArchiveSpecialRaw (size_t size, const char* what);
static VoidPtr P_UnArchiveSpecialConverted (size_t size, const char* what)
{
    return VoidPtr{P_UnArchiveSpecialRaw (size, what)};
}
#define P_UnArchiveSpecial(first, what)	UNARCHIVE_##first, what)
#define UNARCHIVE_size_t	P_UnArchiveSpecialRaw (size_t
#define UNARCHIVE_sizeof	P_UnArchiveSpecialConverted (sizeof

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wwrite-strings"
#pragma GCC diagnostic ignored "-Wliteral-suffix"
#define rcsid rcsid_saveg
#include "../p_saveg.c"
#undef rcsid
#define rcsid rcsid_lights
#include "../p_lights.c"
#undef rcsid
#pragma GCC diagnostic pop

// ---- Stubs for what the two files link against ----
static bool	refusal_expected;	// I_Error throws instead of failing
void I_Error (char* error, ...)
{
    if (refusal_expected)
	throw 1;
    std::printf ("  FAIL: unexpected I_Error: %s\n", error);
    std::exit (1);
}
void* (Z_Malloc) (int size, int, void*) { return std::calloc (1, size); }
byte*		savebuffer;
sector_t*	sectors;
int		numsectors;
thinker_t	thinkercap;
boolean P_IsActiveCeiling (const void*) { return false; }
boolean P_IsActivePlat (const void*) { return false; }
static int	random_value;
int P_Random (void) { return random_value; }
void P_AddThinker (thinker_t* t)
{
    thinkercap.prev->next = t;
    t->next = &thinkercap;
    t->prev = thinkercap.prev;
    thinkercap.prev = t;
}
int P_FindMinSurroundingLight (sector_t*, int max) { return max - 64; }

// What the rest of p_saveg.c links against; nothing below is called.
player_t	players[MAXPLAYERS];
boolean		playeringame[MAXPLAYERS];
state_t		states[NUMSTATES];
mobjinfo_t	mobjinfo[NUMMOBJTYPES];
int		p_skullcount;
int		numflats, numtextures, numlines;
line_t*		lines;
side_t*		sides;
void P_MobjThinker (mobj_t*) {}
void Z_Free (void*) {}
void P_InitThinkers (void) {}
void P_InitTagLists (void) {}
void P_SetThingPosition (mobj_t*) {}
void P_RemoveMobj (mobj_t*) {}
void T_MoveCeiling (ceiling_t*) {}
void T_VerticalDoor (vldoor_t*) {}
void T_MoveFloor (floormove_t*) {}
void T_PlatRaise (plat_t*) {}
void P_AddActiveCeiling (ceiling_t*) {}
void P_AddActivePlat (plat_t*) {}
int P_FindIdleSectorFromLineTag (const line_t*, int) { return -1; }
sector_t* getNextSector (line_t*, sector_t*) { return NULL; }

static fireflicker_t* find_flicker (void)
{
    for (thinker_t* th = thinkercap.next; th != &thinkercap; th = th->next)
	if (th->function.acp1 == (actionf_p1)T_FireFlicker)
	    return (fireflicker_t*)th;
    return NULL;
}

static void run_thinkers (int tics)
{
    for (int t = 0; t < tics; t++)
	for (thinker_t* th = thinkercap.next; th != &thinkercap; th = th->next)
	    th->function.acp1 (th);
}

// Loads one thing whose saved state is number `state`; false when refused.
static bool loads_thing (int state)
{
    static subsector_t	sub;
    mobj_t		mo = mobj_t ();

    sub.sector = &sectors[0];
    mo.subsector = &sub;	// P_SetThingPosition is a stub
    mo.state = (state_t*)(intptr_t)state;
    save_p = (byte*)&mo;
    save_end = save_p + sizeof mo;
    refusal_expected = true;
    try { P_UnArchiveMobj (); }
    catch (int) { refusal_expected = false; return false; }
    refusal_expected = false;
    return true;
}

// Loads player 1 as `saved`; false when refused.
static bool loads_player (player_t saved)
{
    playeringame[0] = true;
    save_p = (byte*)&saved;
    save_end = save_p + sizeof saved;
    refusal_expected = true;
    try { P_UnArchivePlayers (); }
    catch (int) { refusal_expected = false; return false; }
    refusal_expected = false;
    return true;
}

static void check_crafted (void)
{
    player_t	p = player_t ();

    check (loads_thing (S_NULL), "a thing with no state, a teleport spot, loads");
    check (loads_thing (S_BLOOD1), "a thing in the first thing state loads");
    check (loads_thing (NUMSTATES - 1), "a thing in the last state loads");
    check (!loads_thing (S_PISTOL1), "a thing in a weapon state is refused");
    check (!loads_thing (S_BFGFLASH2), "a thing in the last weapon state is refused");
    check (!loads_thing (NUMSTATES), "a thing past the last state is refused");

    p.pendingweapon = wp_nochange;
    p.psprites[0].state = (state_t*)(intptr_t)S_BFGFLASH2;
    p.health = 100;
    p.damagecount = 5;
    p.weaponowned[wp_pistol] = 1;
    check (loads_player (p) && players[0].psprites[0].state == &states[S_BFGFLASH2]
	   && players[0].health == 100 && players[0].damagecount == 5
	   && players[0].weaponowned[wp_pistol] == 1 && !players[0].weaponowned[wp_bfg],
	   "a player this engine saved loads as it was");
    p.health = -50000;
    p.damagecount = p.bonuscount = -50000;
    p.weaponowned[wp_bfg] = 50000;
    check (loads_player (p) && players[0].health == 0 && players[0].damagecount == 0
	   && players[0].bonuscount == 0 && players[0].weaponowned[wp_bfg] == 1,
	   "a crafted player's status bar fields are put in range");
    p.psprites[0].state = (state_t*)(intptr_t)S_BLOOD1;
    check (!loads_player (p), "a player's weapon in a thing state is refused");
}

int main()
{
    sector_t	level[2];

    std::memset (level, 0, sizeof level);
    sectors = level;
    numsectors = 2;
    level[1].lightlevel = 160;
    thinkercap.prev = thinkercap.next = &thinkercap;

    // A level with one fire flicker: maxlight 160, minlight 160 - 64 + 16.
    P_SpawnFireFlicker (&level[1]);
    check (find_flicker () != NULL, "the level holds a fire flicker before the save");

    savebuffer = (byte*)std::malloc (4);
    save_p = savebuffer;
    save_max = savebuffer + 4;
    P_ArchiveSpecials ();
    const size_t length = (size_t)(save_p - savebuffer);
    check (length >= 1 && savebuffer[length - 1] == 7,
	   "the end marker keeps the value 7, so saves written before still load");

    // The save holds T_FireFlicker's address, which is another one in the next run of
    // the game: spoil it, so the load has to set it again.
    actionf_p1	saved = (actionf_p1)T_FireFlicker;
    int		spoiled = 0;
    for (int i = 0; i + (int)sizeof saved <= length; i++)
	if (!std::memcmp (savebuffer + i, &saved, sizeof saved))
	{
	    std::memset (savebuffer + i, 0, sizeof saved);
	    spoiled++;
	}
    check (spoiled == 1, "the save holds the flicker's address once");

    // A load starts from an empty thinker list and the level's own light.
    thinkercap.prev = thinkercap.next = &thinkercap;
    level[1].lightlevel = 160;
    save_p = savebuffer;
    save_end = savebuffer + length;
    P_UnArchiveSpecials ();
    check (save_p == save_end, "the load reads the whole specials block");

    fireflicker_t* flick = find_flicker ();
    check (flick != NULL, "the fire flicker is saved and loaded back");
    if (flick)
    {
	check (flick->sector == &level[1], "the loaded flicker lights its own sector");
	check (flick->maxlight == 160 && flick->minlight == 112,
	       "the loaded flicker keeps its light range");
	random_value = 1;
	run_thinkers (4);
	check (level[1].lightlevel == 160 - 16,
	       "the loaded flicker still changes its sector's light");
    }

    // A save from before this fix holds only the end marker: it loads empty.
    byte	old_save[1] = { 7 };
    thinkercap.prev = thinkercap.next = &thinkercap;
    save_p = old_save;
    save_end = old_save + 1;
    P_UnArchiveSpecials ();
    check (thinkercap.next == &thinkercap && save_p == save_end,
	   "a save with no specials, written before the fix, still loads");

    std::free (savebuffer);
    check_crafted ();
    return check_summary ("fireflicker_save");
}
