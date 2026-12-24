// Behaviour test for the sector specials that keep id's 1997 rule while a demo
// plays or records (DEMO_KEEPS_1997_RULES) and are fixed for normal play:
// the donut (EV_DoDonut), the next-highest-floor scan (P_FindNextHighestFloor),
// raise-to-texture and lower-and-change floors (EV_DoFloor), and a manual press
// on a busy door (EV_VerticalDoor). Each case runs once per mode, so a fix that
// leaks into demos, or a gate that hides the fix, fails here.
//
// Single-TU include of p_spec.c, p_floor.c and p_doors.c on a synthetic map,
// with everything else they link against stubbed below.
#include "check_util.h"
#include "capture_stderr.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "../z_zone.h"

// These files are C: a void* converts silently there, not in C++.
struct VoidPtr { void* p; template<class T> operator T*() const { return (T*)p; } };
#define Z_Malloc(size, tag, user) (VoidPtr{(Z_Malloc)(size, tag, user)})

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wwrite-strings"
#pragma GCC diagnostic ignored "-Wliteral-suffix"
#define rcsid rcsid_spec
#include "../p_spec.c"
#undef rcsid
#define P_SpawnSectorThinker(size, sec, func) (VoidPtr{(P_SpawnSectorThinker)(size, sec, func)})
#define rcsid rcsid_floor
#include "../p_floor.c"
#undef rcsid
#define rcsid rcsid_doors
#include "../p_doors.c"
#undef rcsid
#pragma GCC diagnostic pop

// ---- Stubs for what the three files link against ----
void I_Error (char* error, ...)
{
    std::printf ("  FAIL: unexpected I_Error: %s\n", error);
    std::exit (1);
}
void* (Z_Malloc) (int size, int, void*) { return std::malloc (size); }
sector_t*	sectors;
int		numsectors;
side_t*		sides;
line_t*		lines;
int		numlines;
int		myargc;
char**		myargv;
int		leveltime, totalsecret;
player_t	players[MAXPLAYERS];
int		consoleplayer;
boolean		deathmatch;
boolean		demoplayback, demorecording, netkeeps1997;
int*		texturetranslation;
int*		flattranslation;
fixed_t*	textureheight;
button_t	buttonlist[MAXBUTTONS];
void P_ClearActiveCeilings (void) {}
void P_ClearActivePlats (void) {}
static const void*	active_plat;	// the one lift, for the busy-door cases
boolean P_IsActivePlat (const void* thinker) { return thinker && thinker == active_plat; }
int M_CheckParm (char*) { return 0; }
int R_CheckTextureNumForName (char*) { return 0; }
// Every cycle's frames in order, by the number or letter ending the name, but one:
// a PWAD's NUKAGE1 comes after the original NUKAGE3.
int R_FlatNumForName (char* name)
{
    const char*	last = name + std::strlen (name) - 1;

    if (!std::strcmp (name, "NUKAGE1"))
	return 200;
    return *last + (last[-1] >= '0' && last[-1] <= '9' ? 10 * (last[-1] - '0') : 0);
}
int R_TextureNumForName (char* name) { return R_FlatNumForName (name); }
int W_CheckNumForName (char*) { return 0; }
static int	thinkers;	// how many were added
void P_AddThinker (thinker_t*) { thinkers++; }
void P_RemoveThinker (thinker_t*) {}
boolean P_ChangeSector (sector_t*, boolean) { return false; }
int EV_Teleport (line_t*, int, mobj_t*) { return 0; }
void EV_LightTurnOn (line_t*, int) {}
int EV_DoPlat (line_t*, plattype_e, int) { return 0; }
int EV_DoCeiling (line_t*, ceiling_e) { return 0; }
void EV_StopPlat (line_t*) {}
void EV_StartLightStrobing (line_t*) {}
void EV_TurnTagLightsOff (line_t*) {}
int EV_CeilingCrushStop (line_t*) { return 0; }
static int	popups;		// secrets announced on this screen
void HU_TriggerSecret (void) { popups++; }
void P_DamageMobj (mobj_t*, mobj_t*, mobj_t*, int) {}
int P_Random (void) { return 0; }
static int	secretchimes;
void S_StartSound (void*, int sound) { secretchimes += sound == sfx_itmbk; }
void G_ExitLevel (void) {}
void G_SecretExitLevel (void) {}
void P_SpawnLightFlash (sector_t*) {}
void P_SpawnFireFlicker (sector_t*) {}
void P_SpawnStrobeFlash (sector_t*, int, int) {}
void P_SpawnGlowingLight (sector_t*) {}
void P_ChangeSwitchTexture (line_t*, int) {}

// ---- The map under test ----
static std::vector<sector_t>			map_sectors;
static std::vector<line_t>			map_lines;
static std::vector<side_t>			map_sides;
static std::vector<std::vector<line_t*> >	map_sector_lines;
static std::vector<line_t*>		map_linebuffer;

static void new_map (int nsectors, int nlines)
{
    map_sectors.assign (nsectors, sector_t ());
    map_lines.assign (nlines, line_t ());
    map_sides.assign (2 * nlines, side_t ());
    map_sector_lines.assign (nsectors, std::vector<line_t*> ());
    sectors = map_sectors.data ();
    numsectors = nsectors;
    lines = map_lines.data ();
    numlines = nlines;
    sides = map_sides.data ();
}

// Line li runs between front and back (-1: one-sided). twosided sets
// ML_TWOSIDED; a back sector without it is a line the 1997 donut still used.
static void join (int li, int front, int back, bool twosided)
{
    line_t*	ld = &lines[li];

    ld->sidenum[0] = (short) (2 * li);
    sides[2 * li].sector = &sectors[front];
    ld->frontsector = &sectors[front];
    map_sector_lines[front].push_back (ld);
    ld->sidenum[1] = -1;
    if (back >= 0)
    {
	ld->sidenum[1] = (short) (2 * li + 1);
	sides[2 * li + 1].sector = &sectors[back];
	ld->backsector = &sectors[back];
	map_sector_lines[back].push_back (ld);
    }
    if (twosided)
	ld->flags |= ML_TWOSIDED;
}

// One buffer holds every sector's lines in sector order, as P_GroupLines lays
// them out. NULLs follow it, so a walk past the end crashes the test.
static void finish_map ()
{
    size_t	at = 0;

    map_linebuffer.clear ();
    for (const std::vector<line_t*>& own : map_sector_lines)
	map_linebuffer.insert (map_linebuffer.end (), own.begin (), own.end ());
    map_linebuffer.resize (map_linebuffer.size () + 8, NULL);
    for (int i = 0; i < numsectors; i++)
    {
	sectors[i].linecount = (int) map_sector_lines[i].size ();
	sectors[i].lines = &map_linebuffer[at];
	at += map_sector_lines[i].size ();
    }
    P_InitTagLists ();
}

static void set_mode (bool demo)
{
    demoplayback = demo;
    demorecording = false;
}

// ---- EV_DoDonut ----
// s0 the hole (tag 1), s1 the ring around it. s1's lines: the hole's edge
// (back sector s0, skipped), then whatever 'extra' adds.
static int donut (bool demo, bool flagless_back, bool twosided_outer)
{
    line_t	trigger = {};

    new_map (4, 4);
    join (0, 1, 0, true);			// ring to hole
    sectors[0].tag = 1;
    sectors[2].floorheight = 16 * FRACUNIT;
    sectors[3].floorheight = 32 * FRACUNIT;
    if (flagless_back)
	join (1, 1, 2, false);			// a back sector, no ML_TWOSIDED
    else
	join (1, 1, -1, false);			// a plain wall
    if (twosided_outer)
	join (2, 1, 3, true);			// ring to the outer sector
    finish_map ();
    set_mode (demo);
    trigger.tag = 1;
    return EV_DoDonut (&trigger);
}

static void test_donut ()
{
    // R86: nothing to raise the ring to, so nothing moves.
    for (int demo = 0; demo < 2; demo++)
    {
	int rtn = donut (demo, false, false);
	check (!sectors[0].specialdata && !sectors[1].specialdata,
	       "a donut with no outer sector moves nothing");
	if (demo)
	    check_eq_int (rtn, 1, "a demo flips a donut switch that moved nothing, as in 1997");
	else
	    check_eq_int (rtn, 0, "normal play leaves a donut switch that moved nothing unflipped");
    }

    // C156: the first outer line has a back sector but no ML_TWOSIDED flag.
    for (int demo = 0; demo < 2; demo++)
    {
	int rtn = donut (demo, true, true);
	floormove_t* ring = (floormove_t*) sectors[1].specialdata;

	check_eq_int (rtn, 1, "a donut with an outer sector starts");
	if (!ring)
	{
	    check (false, "the donut ring got a floor mover");
	    continue;
	}
	if (demo)
	    check_eq_int (ring->floordestheight, 16 * FRACUNIT,
			  "a demo's donut takes a flagless line's back sector, as in 1997");
	else
	    check_eq_int (ring->floordestheight, 32 * FRACUNIT,
			  "normal play's donut skips a line not flagged two-sided");
    }
}

// A lift already moves the donut's ring: play leaves both sectors alone and the
// switch unspent; a demo starts a second mover on the ring, as in 1997.
static void test_donut_busy_ring ()
{
    for (int demo = 0; demo < 2; demo++)
    {
	line_t	trigger = {};
	plat_t	lift = {};

	donut (demo, false, true);		// builds the map; started once
	lift.thinker.function.acp1 = (actionf_p1) T_PlatRaise;
	sectors[0].specialdata = NULL;
	sectors[1].specialdata = &lift;
	trigger.tag = 1;
	thinkers = 0;
	int rtn = EV_DoDonut (&trigger);
	check_eq_int (rtn, demo, "a donut switch whose ring is busy is spent only in a demo");
	check_eq_int (thinkers, demo ? 2 : 0, "a busy ring gets a second mover only in a demo");
	check ((sectors[1].specialdata == &lift) == !demo,
	       "in play a busy ring stays with its own mover");
    }

    // Two tagged holes share one ring: each hole lowers, and in play the ring
    // has one mover.
    for (int demo = 0; demo < 2; demo++)
    {
	line_t	trigger = {};

	new_map (4, 3);
	join (0, 1, 3, true);			// ring to the outer sector
	join (1, 1, 0, true);			// ring to the first hole
	join (2, 1, 2, true);			// ring to the second hole
	sectors[0].tag = sectors[2].tag = 1;
	sectors[3].floorheight = 32 * FRACUNIT;
	finish_map ();
	set_mode (demo);
	trigger.tag = 1;
	thinkers = 0;
	check_eq_int (EV_DoDonut (&trigger), 1, "a donut with two holes starts");
	check (sectors[0].specialdata && sectors[2].specialdata, "both holes of one ring lower");
	check_eq_int (thinkers, demo ? 4 : 3, "a ring with two holes gets one mover in play, two in a demo");
    }
}

// ---- P_FindNextHighestFloor ----
// Sector 0 has 25 higher neighbours; the lowest of them is the 23rd.
static void test_next_highest_floor ()
{
    const int n = 25;

    new_map (n + 1, n);
    for (int i = 0; i < n; i++)
    {
	join (i, 0, i + 1, true);
	sectors[i + 1].floorheight = (i == 22 ? 8 : 100 + i) * FRACUNIT;
    }
    finish_map ();
    for (int demo = 0; demo < 2; demo++)
    {
	set_mode (demo);
	fixed_t h = P_FindNextHighestFloor (&sectors[0], 0);
	if (demo)
	    check_eq_int (h, 100 * FRACUNIT,
			  "a demo looks at only the first 20 higher floors, as in 1997");
	else
	    check_eq_int (h, 8 * FRACUNIT,
			  "normal play finds the next floor up among every neighbour");
    }

    // Exactly 20 higher neighbours: both modes see them all.
    new_map (21, 20);
    for (int i = 0; i < 20; i++)
    {
	join (i, 0, i + 1, true);
	sectors[i + 1].floorheight = (200 - i) * FRACUNIT;
    }
    finish_map ();
    for (int demo = 0; demo < 2; demo++)
    {
	set_mode (demo);
	check_eq_int (P_FindNextHighestFloor (&sectors[0], 0), 181 * FRACUNIT,
		      "the 20th higher floor still counts");
    }
}

// ---- EV_DoFloor: raiseToTexture with no two-sided line ----
static void test_raise_to_texture ()
{
    for (int demo = 0; demo < 2; demo++)
    {
	line_t	trigger = {};

	new_map (1, 1);
	join (0, 0, -1, false);
	sectors[0].tag = 1;
	sectors[0].floorheight = 64 * FRACUNIT;
	finish_map ();
	set_mode (demo);
	trigger.tag = 1;
	EV_DoFloor (&trigger, raiseToTexture);
	floormove_t* f = (floormove_t*) sectors[0].specialdata;
	if (!f)
	{
	    check (false, "raiseToTexture spawned a floor mover");
	    continue;
	}
	if (demo)
	    check_eq_int (f->floordestheight,
			  (fixed_t) ((unsigned) (64 * FRACUNIT) + (unsigned) MAXINT),
			  "a demo's raiseToTexture with no lower texture wraps, as in 1997");
	else
	    check_eq_int (f->floordestheight, 64 * FRACUNIT,
			  "normal play's raiseToTexture with no lower texture stays put");
    }
}

// ---- EV_DoFloor: lowerAndChange's loop bound ----
// Sector 0's first neighbour (sector 1) has one line; the neighbour at the
// destination height (sector 2) is reached through sector 0's second line.
static void test_lower_and_change ()
{
    for (int demo = 0; demo < 2; demo++)
    {
	line_t	trigger = {};

	new_map (3, 3);
	join (0, 0, 1, true);
	join (1, 0, 2, true);
	join (2, 2, -1, false);
	sectors[0].tag = 1;
	sectors[0].floorheight = 64 * FRACUNIT;
	sectors[0].floorpic = 5;
	sectors[0].special = 0;
	sectors[1].floorheight = 128 * FRACUNIT;
	sectors[2].floorheight = 0;
	sectors[2].floorpic = 7;
	sectors[2].special = 9;
	finish_map ();
	set_mode (demo);
	trigger.tag = 1;
	EV_DoFloor (&trigger, lowerAndChange);
	floormove_t* f = (floormove_t*) sectors[0].specialdata;
	if (!f)
	{
	    check (false, "lowerAndChange spawned a floor mover");
	    continue;
	}
	check_eq_int (f->floordestheight, 0, "lowerAndChange lowers to the lowest neighbour");
	if (demo)
	    check_eq_int (f->texture, 5,
			  "a demo's lowerAndChange stops at the first neighbour's line count, as in 1997");
	else
	{
	    check_eq_int (f->texture, 7, "normal play's lowerAndChange takes the matching neighbour's floor");
	    check_eq_int (f->newspecial, 9, "normal play's lowerAndChange takes the matching neighbour's special");
	}
    }
}

// Sector 0 is already lower than its one neighbour, sector 1, which has more
// lines. id's loop then read on into sector 1's lines and matched sector 2,
// which sector 0 does not touch.
static void test_lower_and_change_past_own_lines ()
{
    for (int demo = 0; demo < 2; demo++)
    {
	line_t	trigger = {};

	new_map (3, 3);
	join (0, 0, 1, true);
	join (1, 2, 1, true);
	join (2, 1, -1, false);
	sectors[0].tag = 1;
	sectors[0].floorpic = 5;
	sectors[1].floorheight = 128 * FRACUNIT;
	sectors[2].floorpic = 7;
	sectors[2].special = 9;
	finish_map ();
	set_mode (demo);
	trigger.tag = 1;
	EV_DoFloor (&trigger, lowerAndChange);
	floormove_t* f = (floormove_t*) sectors[0].specialdata;
	check_eq_int (f->texture, demo ? 7 : 5,
		      demo ? "a demo's lowerAndChange reads on into the next sector's lines, as in 1997"
			   : "normal play's lowerAndChange keeps its own floor with no match among its own lines");
	check_eq_int (f->newspecial, demo ? 9 : 0,
		      demo ? "a demo's lowerAndChange takes the special found there too"
			   : "normal play's lowerAndChange keeps its own special");
    }

    // The tagged sector is the last one: the buffer ends with its lines, and a
    // demo stops there.
    {
	line_t	trigger = {};

	new_map (2, 3);
	join (0, 0, 1, true);
	join (1, 0, -1, false);
	join (2, 0, -1, false);
	sectors[1].tag = 1;
	sectors[1].floorpic = 5;
	sectors[0].floorheight = 128 * FRACUNIT;
	finish_map ();
	set_mode (true);
	trigger.tag = 1;
	EV_DoFloor (&trigger, lowerAndChange);
	check_eq_int (((floormove_t*) sectors[1].specialdata)->texture, 5,
		      "a demo's lowerAndChange stops at the end of the map's line buffer");
    }
}

// ---- EV_VerticalDoor on a busy sector ----
// Sector 0 is the door; line 0 is its manual-door line, front sector 1.
static void door_map (short special)
{
    new_map (2, 2);
    join (0, 1, 0, true);
    join (1, 1, -1, false);
    lines[0].special = special;
    sectors[0].ceilingheight = 0;
    sectors[1].ceilingheight = 128 * FRACUNIT;
    finish_map ();
}

static void test_busy_door ()
{
    player_t	player = {};
    mobj_t	thing = {};

    thing.player = &player;

    // R88: a press on a door waiting to rise in 5 minutes.
    for (int demo = 0; demo < 2; demo++)
    {
	door_map (1);
	P_SpawnDoorRaiseIn5Mins (&sectors[0], 0);
	set_mode (demo);
	EV_VerticalDoor (&lines[0], &thing);
	vldoor_t* door = (vldoor_t*) sectors[0].specialdata;
	if (demo)
	    check_eq_int (door->direction, -1,
			  "a demo's press turns a waiting 5-minute door down, as in 1997");
	else
	    check_eq_int (door->direction, 2,
			  "normal play's press leaves a 5-minute door waiting to rise");
    }

    // C156: an open special pressed while the door already moves.
    for (int demo = 0; demo < 2; demo++)
    {
	door_map (31);
	set_mode (demo);
	EV_VerticalDoor (&lines[0], &thing);
	void* first = sectors[0].specialdata;
	lines[0].special = 31;
	EV_VerticalDoor (&lines[0], &thing);
	if (demo)
	    check (sectors[0].specialdata != first,
		   "a demo's open press on a moving door spawns a second door, as in 1997");
	else
	    check (sectors[0].specialdata == first,
		   "normal play's open press on a moving door starts nothing");
    }

    // A lift owns the sector, moving or stopped (no function). Play leaves it
    // alone. id wrote the door's direction over the lift's wait, so a demo does:
    // -1 from a player, back to 1 from anyone once it is -1.
    for (int demo = 0; demo < 2; demo++)
	for (int stopped = 0; stopped < 2; stopped++)
	{
	    plat_t	lift = {};
	    plat_t	want;
	    mobj_t	monster = {};

	    door_map (1);
	    lift.thinker.function.acp1 = stopped ? NULL : (actionf_p1) T_PlatRaise;
	    lift.wait = 105;
	    sectors[0].specialdata = &lift;
	    active_plat = &lift;
	    std::memcpy (&want, &lift, sizeof (lift));
	    set_mode (demo);
	    EV_VerticalDoor (&lines[0], &monster);
	    check (!std::memcmp (&want, &lift, sizeof (lift)),
		   "a monster's press leaves a lift with a wait alone");
	    EV_VerticalDoor (&lines[0], &thing);
	    if (demo)
		want.wait = -1;
	    check (sectors[0].specialdata == &lift && !std::memcmp (&want, &lift, sizeof (lift)),
		   demo ? "a demo's raise press on a lift's sector sets only its wait, to -1, as in 1997"
			: "normal play's raise press on a lift's sector leaves the lift alone");
	    EV_VerticalDoor (&lines[0], &monster);
	    if (demo)
		want.wait = 1;
	    check (!std::memcmp (&want, &lift, sizeof (lift)),
		   demo ? "a demo's second press sets the lift's wait to 1, as in 1997"
			: "normal play's second press leaves the lift alone too");
	    active_plat = NULL;
	}

    // A crusher owns the sector: play does not write through it as a door.
    {
	ceiling_t	crusher = {};
	ceiling_t	before;

	door_map (1);
	crusher.thinker.function.acp1 = (actionf_p1) T_MoveCeiling;
	crusher.speed = FRACUNIT;
	sectors[0].specialdata = &crusher;
	std::memcpy (&before, &crusher, sizeof (crusher));
	set_mode (false);
	EV_VerticalDoor (&lines[0], &thing);
	check (!std::memcmp (&before, &crusher, sizeof (crusher)),
	       "normal play's raise press on a crusher's sector leaves the crusher alone");
    }
}

// ---- P_PlayerInSpecialSector: a secret, in a net game ----
static void test_secret ()
{
    for (int finder = 0; finder < 2; finder++)
    {
	static subsector_t	sub;
	mobj_t			body = {};

	new_map (1, 1);
	join (0, 0, -1, false);
	finish_map ();
	sectors[0].special = 9;
	sub.sector = &sectors[0];
	body.subsector = &sub;
	players[finder] = player_t ();
	players[finder].mo = &body;
	consoleplayer = 0;
	popups = secretchimes = 0;
	P_PlayerInSpecialSector (&players[finder]);
	check_eq_int (players[finder].secretcount, 1, "whoever finds the secret is credited");
	check_eq_int (popups, finder == 0, "only the finder's own screen says a secret was found");
	check_eq_int (secretchimes, finder == 0, "only the finder's own machine plays the chime");
    }
}

// ---- P_InitPicAnims: a cycle whose first frame a PWAD replaced ----
static void test_bad_cycle ()
{
    const int	defs = sizeof (animdefs) / sizeof (animdefs[0]);
    std::string	warned = stderr_of ([] { P_InitPicAnims (); });

    check (warned.find ("NUKAGE1") != std::string::npos, "the cycle left still is named in a message");
    check_eq_int (lastanim - anims, defs - 1, "every other cycle still animates");
    check (anims[0].basepic == '1' && anims[0].numpics == 4,
	   "the next cycle takes the skipped one's place whole");
    lastanim = anims;
}

// ---- Scrolling walls: all of a map's lines of special 48 move ----
static void test_scrollers ()
{
    const int	n = 100;
    int		moved = 0;

    new_map (1, n);
    for (int i = 0; i < n; i++)
    {
	join (i, 0, -1, false);
	lines[i].special = 48;
    }
    finish_map ();
    P_SpawnSpecials ();
    P_UpdateSpecials ();
    for (int i = 0; i < n; i++)
	moved += sides[2 * i].textureoffset == FRACUNIT;
    check_eq_int (moved, n, "every scrolling wall on the map moves");

    // The list starts again with the next map.
    new_map (1, 1);
    join (0, 0, -1, false);
    finish_map ();
    P_SpawnSpecials ();
    P_UpdateSpecials ();
    check_eq_int (sides[0].textureoffset, 0, "a map with no scrolling wall moves none");
}

// ---- T_MovePlane: a fast door in a room with no neighbour ----
static void test_sealed_door ()
{
    for (int demo = 0; demo < 2; demo++)
    {
	const fixed_t	top = MAXINT - 4 * FRACUNIT;	// where such a door heads
	result_e	res;

	new_map (1, 0);
	finish_map ();
	set_mode (demo);
	sectors[0].ceilingheight = 32760 * FRACUNIT;
	res = T_MovePlane (&sectors[0], VDOORSPEED * 4, top, false, PLANE_CEILING, 1);
	if (demo)
	    check_eq_int (sectors[0].ceilingheight, MININT,
			  "a demo's sealed fast door wraps to the lowest height, as in 1997");
	else
	    check (res == pastdest && sectors[0].ceilingheight == top,
		   "in play a sealed fast door stops at the top");
    }
    set_mode (false);
}
void T_PlatRaise (plat_t*) {}
void T_MoveCeiling (ceiling_t*) {}

int main ()
{
    textureheight = (fixed_t*) std::calloc (1, sizeof (fixed_t));
    test_donut ();
    test_donut_busy_ring ();
    test_next_highest_floor ();
    test_raise_to_texture ();
    test_lower_and_change ();
    test_lower_and_change_past_own_lines ();
    test_busy_door ();
    test_secret ();
    test_scrollers ();
    test_sealed_door ();
    test_bad_cycle ();
    return check_summary ("sector_specials_rules_test");
}
