// Behaviour test for the test bot's walkability predicate, BOT_Crossable in
// bot_play.c, and the helpers it decides with: BOT_DoorOpens (which doors a
// player opens with the keys held), BOT_LineExits (lines that end the level),
// BOT_FloorHurts (damaging floors) and BOT_TooLow (headroom). The bot routes
// over every line this returns true for, so a wrong row sends a -botplay run
// into an exit, onto slime, or at a locked door it cannot open.
//
// Also the route search, BOT_NextLine: a sector headed for BOT_GOAL_TICS tics without
// being entered is left alone, the run's seed decides between equally near ways, and of
// several lines into one sector the route takes the one nearest where it goes next.
//
// Single-TU include of bot_play.c. The bot exists only in Developer builds
// (DOOM_DEV), so the test turns that on for its own copy. Everything else
// bot_play.c links against is stubbed; BOT_Crossable reaches none of it.
#include "check_util.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifndef DOOM_DEV
#define DOOM_DEV 1
#endif

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wwrite-strings"
#include "../bot_play.c"
#pragma GCC diagnostic pop

// ---- Stubs for what bot_play.c links against ----
line_t*		lines;
int		numlines;
sector_t*	sectors;
int		numsectors;
int		myargc;
char**		myargv;
boolean		singletics, nodrawers;
int		consoleplayer;
player_t	players[MAXPLAYERS];
int		prndindex;
int		totalkills;
gamestate_t	gamestate;
thinker_t	thinkercap;
int		skyflatnum;
fixed_t		forwardmove[2], sidemove[2];
fixed_t		finesine[5*FINEANGLES/4];
fixed_t*	finecosine = &finesine[FINEANGLES/4];
fixed_t FixedMul (fixed_t, fixed_t) { return 0; }
subsector_t* R_PointInSubsector (fixed_t, fixed_t) { return NULL; }
int M_CheckParm (char*) { return 0; }
angle_t R_PointToAngle2 (fixed_t, fixed_t, fixed_t, fixed_t) { return 0; }
fixed_t P_AproxDistance (fixed_t dx, fixed_t dy) { return std::abs (dx) + std::abs (dy); }
boolean P_CheckSight (mobj_t*, mobj_t*) { return false; }
boolean G_CheckDemoStatus (void) { return false; }
static int	quits;
void I_Quit (void) { quits++; }	// the real one ends the program
boolean		demoplayback;
void P_MobjThinker (mobj_t*) {}

// ---- The map under test: one line between two sectors ----
static line_t		the_line;
static sector_t		from_sec, to_sec;
static player_t		pl;

// Both sectors open, floors level, 128 units of headroom, no specials, no
// keys: the line a player walks straight over.
static void reset ()
{
    std::memset (&the_line, 0, sizeof (the_line));
    std::memset (&from_sec, 0, sizeof (from_sec));
    std::memset (&to_sec, 0, sizeof (to_sec));
    std::memset (&pl, 0, sizeof (pl));
    from_sec.ceilingheight = to_sec.ceilingheight = 128*FRACUNIT;
    lines = &the_line;
    numlines = 1;
    tics_run = 0;
    blocked_until[0] = 0;
}

static bool crossable ()
{
    return BOT_Crossable (0, &from_sec, &to_sec, &pl);
}

// A start sector with an open way into each of two others, and the bot standing in it.
static line_t		way[2];
static line_t*		way_list[2] = { &way[0], &way[1] };
static sector_t		room[3];
static vertex_t		corner;
static subsector_t	here;
static mobj_t		body;

static void two_ways ()
{
    reset ();
    std::memset (way, 0, sizeof (way));
    std::memset (room, 0, sizeof (room));
    std::memset (visited, 0, sizeof (visited));
    std::memset (goal_tics, 0, sizeof (goal_tics));
    for (int i = 0; i < 3; i++)
	room[i].ceilingheight = 128*FRACUNIT;
    for (int i = 0; i < 2; i++)
    {
	way[i].frontsector = &room[0];
	way[i].backsector = &room[i + 1];
	way[i].v1 = way[i].v2 = &corner;
    }
    room[0].lines = way_list;
    room[0].linecount = 2;
    lines = way;
    numlines = 2;
    sectors = room;
    numsectors = 3;
    here.sector = &room[0];
    body.subsector = &here;
    pl.mo = &body;
    visited[0] = 1;
}

static void check_route ()
{
    int goal = -1, first_goal;

    two_ways ();
    route_seed = 0;
    BOT_NextLine (&pl, &first_goal);
    bool parts = false;
    for (unsigned s = 1; s < 8; s++)
    {
	route_seed = s << 16;
	BOT_NextLine (&pl, &goal);
	parts = parts || goal != first_goal;
    }
    check (parts, "another seed takes the other of two equally near ways");
    route_seed = 0;
    BOT_NextLine (&pl, &goal);
    check_eq_int (goal, first_goal, "the same seed takes the same way");

    ticcmd_t cmd = {};
    double move = 0.0;
    boolean have = false;
    for (int i = 0; i < BOT_GOAL_TICS; i++)
	BOT_Explore (&pl, &cmd, &move, &have);
    BOT_NextLine (&pl, &goal);
    check (goal != first_goal, "a sector headed for too long is left for the other");
    for (int i = 0; i < BOT_GOAL_TICS; i++)
	BOT_Explore (&pl, &cmd, &move, &have);
    check_eq_int (BOT_NextLine (&pl, &goal), BOT_ROUTE_NONE, "with both left alone there is nowhere new");
}

// Two ways from the start sector into one sector, and on from there to a third, with the
// onward line beside the second way: whichever way the search meets first, the bot takes
// the second.
static void check_nearest_way ()
{
    static line_t	l[3];
    static line_t*	start_lines[2] = { &l[0], &l[1] };
    static line_t*	middle_lines[3] = { &l[0], &l[1], &l[2] };
    static vertex_t	v[3];
    int			goal = -1;

    two_ways ();
    std::memset (l, 0, sizeof (l));
    v[1].y = 512*FRACUNIT;
    v[2].y = 600*FRACUNIT;
    for (int i = 0; i < 3; i++)
    {
	l[i].frontsector = &room[i < 2 ? 0 : 1];
	l[i].backsector = &room[i < 2 ? 1 : 2];
	l[i].v1 = l[i].v2 = &v[i];
    }
    room[0].lines = start_lines;
    room[0].linecount = 2;
    room[1].lines = middle_lines;
    room[1].linecount = 3;
    lines = l;
    numlines = 3;
    visited[1] = 1;

    bool nearest = true;
    for (unsigned s = 0; s < 8; s++)
    {
	route_seed = s << 16;
	nearest = nearest && BOT_NextLine (&pl, &goal) == 1;
    }
    check (nearest, "of two ways into a sector, the one nearest the way on is taken");
}

// A closed door: no gap at all on the far side.
static void close_door (int special)
{
    reset ();
    to_sec.ceilingheight = to_sec.floorheight;
    the_line.special = special;
}

int main ()
{
    char	what[128];

    reset ();
    check (crossable (), "an open line between level floors is crossable");

    reset ();
    the_line.flags = ML_BLOCKING;
    check (!crossable (), "a blocking line is not crossable");

    reset ();
    blocked_until[0] = 10;
    tics_run = 9;
    check (!crossable (), "a line the bot was stuck at is closed until its time runs out");
    tics_run = 10;
    check (crossable (), "the line opens again once tics_run reaches blocked_until");

    // Exits, walked over or pressed, are never crossed.
    {
	static const int exits[] = { 11, 51, 52, 124, 197, 198 };
	for (int special : exits)
	{
	    reset ();
	    the_line.special = special;
	    std::snprintf (what, sizeof (what), "exit line special %d is not crossable", special);
	    check (!crossable (), what);
	}
	reset ();
	the_line.special = 12;	// a light change, walked over: harmless
	check (crossable (), "a non-exit line special is crossable");
    }

    // Damaging floors on the far side are never entered; one underfoot does
    // not stop the bot leaving it.
    {
	static const int hurts[] = { 4, 5, 7, 11, 16 };
	for (int special : hurts)
	{
	    reset ();
	    to_sec.special = special;
	    std::snprintf (what, sizeof (what), "a sector of special %d is not entered", special);
	    check (!crossable (), what);
	    reset ();
	    from_sec.special = special;
	    std::snprintf (what, sizeof (what), "a sector of special %d is left", special);
	    check (crossable (), what);
	}
	static const int harmless[] = { 1, 8, 9, 10, 12, 13, 14, 17 };
	for (int special : harmless)
	{
	    reset ();
	    to_sec.special = special;
	    std::snprintf (what, sizeof (what), "a sector of special %d (no damage) is entered", special);
	    check (crossable (), what);
	}
    }

    // Steps: up to 24 units is climbed, more is a wall; any drop is walked off.
    reset ();
    to_sec.floorheight = 24*FRACUNIT;
    check (crossable (), "a 24-unit step up is crossable");
    to_sec.floorheight = 24*FRACUNIT + 1;
    check (!crossable (), "a step up of 24 units and one raw unit is not");
    reset ();
    to_sec.floorheight = -200*FRACUNIT;
    check (crossable (), "a 200-unit drop is crossable");

    // Headroom: the gap is the lower ceiling minus the higher floor.
    reset ();
    to_sec.ceilingheight = 56*FRACUNIT;
    check (crossable (), "a 56-unit gap (a player's height) is crossable");
    to_sec.ceilingheight = 56*FRACUNIT - 1;
    check (!crossable (), "a gap one raw unit under 56 is a closed door or wall");
    reset ();
    from_sec.ceilingheight = 70*FRACUNIT;
    to_sec.floorheight = 15*FRACUNIT;
    check (!crossable (), "the gap counts from the higher floor to the lower ceiling");

    // Doors anyone opens.
    {
	static const int open_doors[] = { 1, 31, 117, 118 };
	for (int special : open_doors)
	{
	    close_door (special);
	    std::snprintf (what, sizeof (what), "a closed door of special %d opens without a key", special);
	    check (crossable (), what);
	}
	close_door (0);
	check (!crossable (), "a closed gap with no door special is a wall");
	close_door (1);
	to_sec.floorheight = to_sec.ceilingheight = 25*FRACUNIT;
	check (!crossable (), "a door whose floor is over a step higher is not crossable, open or not");
	close_door (1);
	to_sec.floorheight = to_sec.ceilingheight = 24*FRACUNIT;
	check (crossable (), "a door one 24-unit step up opens and is climbed");
	close_door (11);
	check (!crossable (), "a closed exit switch is still an exit");
    }

    // Locked doors: the card or the skull of the right colour opens each;
    // nothing, or the wrong colour, does not.
    {
	struct lock { int special; card_t card; card_t skull; card_t wrong; };
	static const lock locks[] = {
	    { 26, it_bluecard,   it_blueskull,   it_redcard },
	    { 32, it_bluecard,   it_blueskull,   it_yellowskull },
	    { 27, it_yellowcard, it_yellowskull, it_bluecard },
	    { 34, it_yellowcard, it_yellowskull, it_redskull },
	    { 28, it_redcard,    it_redskull,    it_yellowcard },
	    { 33, it_redcard,    it_redskull,    it_blueskull },
	};
	for (const lock& k : locks)
	{
	    close_door (k.special);
	    std::snprintf (what, sizeof (what), "locked door %d stays shut with no key", k.special);
	    check (!crossable (), what);
	    pl.cards[k.wrong] = true;
	    std::snprintf (what, sizeof (what), "locked door %d stays shut with the wrong colour", k.special);
	    check (!crossable (), what);
	    pl.cards[k.card] = true;
	    std::snprintf (what, sizeof (what), "locked door %d opens with its card", k.special);
	    check (crossable (), what);
	    close_door (k.special);
	    pl.cards[k.skull] = true;
	    std::snprintf (what, sizeof (what), "locked door %d opens with its skull", k.special);
	    check (crossable (), what);
	}
    }

    check_route ();
    check_nearest_way ();

    reset ();
    {
	player_t	pl = {};

	pl.playerstate = PST_LIVE;
	tics_run = bot_tics - 1;
	check (!BOT_RunOver (&pl), "a recording goes on up to its length");
	tics_run = bot_tics;
	check (BOT_RunOver (&pl), "a recording ends at its length");
	demoplayback = true;
	check (!BOT_RunOver (&pl), "a replay plays its whole demo, however long");
	demoplayback = false;
	tics_run = 1;
	pl.playerstate = PST_DEAD;
	check (BOT_RunOver (&pl), "a recording ends when the player dies");
    }

    // With no recording to end, the bot quits the game itself.
    {
	static mobj_t	mo;

	players[0].mo = &mo;
	players[0].playerstate = PST_DEAD;
	gamestate = GS_LEVEL;
	ticcmd_t cmd = {};
	quits = 0;
	BOT_BuildTiccmd (&cmd);
	check_eq_int (quits, 1, "a run with no recording quits when it is over");

	players[0].playerstate = PST_LIVE;
	tics_run = bot_tics;
	BOT_BuildTiccmd (&cmd);
	check_eq_int (tics_run, bot_tics, "the report counts the tics played, and no more");
    }

    return check_summary ("bot_crossable_test");
}
