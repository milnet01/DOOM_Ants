// bot_play.c — DOOM-0529: a player for recording demo runs, with nobody at the controls.
//
//   -botplay SEED    fill each ticcmd from the game's state; -record NAME keeps the run
//   -bottics N       end the run after N tics (default BOT_DEFAULT_TICS)
//
// The game quits when the run is over.
//
// Every BOT_WINDOW tics it prints a [botw] line of what the camera had in those tics, so a
// harness can pick the stretch of a long run worth filming.
//
// What it writes is an ordinary demo, so -timedemo replays it on any renderer. It runs
// one tic per frame and draws nothing, so a run takes moments, and a harness can try many
// seeds and keep the best. It reads the world and never calls P_Random, so a run's
// random numbers are the game's own. Developer builds only.
//
// Each tic ends in one of three intentions, nearest danger first: fight what it can see,
// fetch a pickup it can see, or go somewhere it has not been.
#ifdef DOOM_DEV

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "doomdef.h"
#include "doomstat.h"
#include "d_event.h"
#include "d_ticcmd.h"
#include "g_game.h"
#include "i_system.h"
#include "m_argv.h"
#include "m_bbox.h"
#include "m_random.h"
#include "p_local.h"
#include "r_state.h"
#include "tables.h"
#include "bot_play.h"
#include "bot_steer.h"

extern boolean	singletics;
extern boolean	nodrawers;
extern fixed_t	forwardmove[2];
extern fixed_t	sidemove[2];

#define BOT_DEFAULT_TICS	700
#define BOT_ANG1		(ANG45 / 45)
#define BOT_MIN(a, b)		((a) < (b) ? (a) : (b))
#define BOT_MAX(a, b)		((a) > (b) ? (a) : (b))
#define BOT_SIGHT		(1600*FRACUNIT)	// farther than this is not worth aiming at
#define BOT_ITEM_REACH		(500*FRACUNIT)
#define BOT_STUCK_TICS		20
#define BOT_GOAL_TICS		350		// tics of heading for a sector before leaving it alone
#define BOT_BLOCK_TICS		350		// how long a way that stuck it stays closed
#define BOT_MAX_SECTORS		4096
#define BOT_MAX_LINES		16384		// lines past this are never closed: a bot stuck on its way to one keeps pushing
#define BOT_WALL_MARGIN		72.0		// walks no nearer a wall than this if it can
#define BOT_WALL_FILLS		110.0		// a wall this near fills the screen
#define BOT_FIGHT_ANGLE		(BOT_ANG1 * 15)	// the centre third of the picture, either way
#define BOT_LOOK_HOLD		14		// tics a look lasts, so it does not twitch
#define BOT_WINDOW		35
#define BOT_RAY_MAX		2048.0
#define BOT_PI			3.14159265358979
#define BOT_HEADROOM		(56*FRACUNIT)	// a player's height: less is a closed door
#define BOT_ITEM_ABOVE		(24*FRACUNIT)	// a pickup higher than this is out of reach
#define BOT_ITEM_ON		(24*FRACUNIT)	// this near a pickup it should have taken it
#define BOT_CHASE_TICS		105		// tics to reach a pickup before giving up on it
#define BOT_FIGHT_FAR		(500*FRACUNIT)	// close in from farther than this
#define BOT_FIGHT_NEAR		(170*FRACUNIT)	// back off from nearer than this
#define BOT_CHAINGUN_FROM	(300*FRACUNIT)	// prefer the chaingun past this
#define BOT_DOOR_REACH		(90*FRACUNIT)	// near enough a door to press use
#define BOT_USE_EVERY		12		// tics between presses, as a player's would be
#define BOT_UNSTICK_TICS	15		// tics spent backing off a wall
#define BOT_UNSTICK_TURN	1.2		// radians off straight back it backs away
#define BOT_LOOK_DIRS		12		// directions BOT_LookFor tries, all the way round
#define BOT_REPEL_DIRS		8		// directions tested for walls to keep off
// BOT_NextLine returns this for nowhere new, or a map too big; entry_line also
// holds it for a sector the search has not reached.
#define BOT_ROUTE_NONE		(-1)
#define BOT_ROUTE_START		(-2)		// entry_line of the sector the route starts in

boolean		bot_active;

static unsigned	rng;
static int	bot_tics = BOT_DEFAULT_TICS;
static int	tics_run;
static int	damage_seen;
static int	last_health;
static double	walked;
static fixed_t	last_x, last_y;
static int	stuck_tics, stuck_total;
static int	shots;
static int	sway_tics, sway_dir = 1;
static int	unstick_tics, unstick_dir;
static int	aim_phase;
static int	look_tics;
static angle_t	look_off;
static int	win_wall, win_fight, win_sky, win_liquid, win_lit;

static byte	visited[BOT_MAX_SECTORS];
static int	sectors_seen;
static int	blocked_until[BOT_MAX_LINES];
static int	entry_line[BOT_MAX_SECTORS];	// the line each sector was entered by
static short	bfs_queue[BOT_MAX_SECTORS];
// Tics spent heading for each sector. A way can keep the bot moving and never get it
// there, where standing still is never counted: the wall steering holds it off the line
// into a shallow alcove.
static short	goal_tics[BOT_MAX_SECTORS];
static unsigned	route_seed;		// which line each sector's search starts at

// Pickups given up on. Standing on a medikit at full health takes nothing, and the thing
// stays there, so without this the run would stand on it to the end.
#define BOT_MAX_GIVEN_UP	64
static const mobj_t*	given_up[BOT_MAX_GIVEN_UP];
static int		num_given_up;
static const mobj_t*	chasing;
static int		chase_tics;

static unsigned BOT_Rand (void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

static double BOT_Rad (angle_t a)
{
    return (double)a * (2.0 * BOT_PI / 4294967296.0);
}

void BOT_Init (void)
{
    int p = M_CheckParm ("-botplay");
    if (!p || p + 1 >= myargc)
	return;
    rng = (unsigned)atoi (myargv[p + 1]) * 2654435761u + 1u;
    p = M_CheckParm ("-bottics");
    if (p && p + 1 < myargc)
	bot_tics = atoi (myargv[p + 1]);
    aim_phase = (int)(BOT_Rand () % 256);
    route_seed = BOT_Rand ();
    bot_active = true;
    singletics = true;
    nodrawers = true;
}

// A door a player opens with the use key, and can: the key it needs is held.
static boolean BOT_DoorOpens (const line_t* ln, const player_t* pl)
{
    switch (ln->special)
    {
      case 1: case 31: case 117: case 118:
	return true;
      case 26: case 32:
	return pl->cards[it_bluecard] || pl->cards[it_blueskull];
      case 27: case 34:
	return pl->cards[it_yellowcard] || pl->cards[it_yellowskull];
      case 28: case 33:
	return pl->cards[it_redcard] || pl->cards[it_redskull];
    }
    return false;
}

// A line that would end the level, walked over or pressed: the run must not.
static boolean BOT_LineExits (const line_t* ln)
{
    return ln->special == 11 || ln->special == 51 || ln->special == 52
	|| ln->special == 124 || ln->special == 197 || ln->special == 198;
}

static boolean BOT_FloorHurts (const sector_t* sec)
{
    return sec->special == 4 || sec->special == 5 || sec->special == 7
	|| sec->special == 11 || sec->special == 16;
}

// Is the gap between two sectors lower than a player? Then the line is a closed door,
// or a wall.
static boolean BOT_TooLow (const sector_t* a, const sector_t* b)
{
    return BOT_MIN (a->ceilingheight, b->ceilingheight)
	 - BOT_MAX (a->floorheight, b->floorheight) < BOT_HEADROOM;
}

// Can a player get from one side of this line to the other?
static boolean BOT_Crossable (int lnum, const sector_t* from, const sector_t* to,
			      const player_t* pl)
{
    const line_t* ln = &lines[lnum];

    if (lnum < BOT_MAX_LINES && blocked_until[lnum] > tics_run)
	return false;
    if (ln->flags & ML_BLOCKING)
	return false;
    if (BOT_LineExits (ln) || BOT_FloorHurts (to))
	return false;
    // A door that opens leaves the floors where they are, so the step up
    // still has to be climbable.
    if (BOT_TooLow (from, to) && !BOT_DoorOpens (ln, pl))
	return false;
    return to->floorheight - from->floorheight <= MAXSTEPHEIGHT;
}

// The middle of a line, where the bot aims to cross it.
static void BOT_Middle (const line_t* ln, fixed_t* x, fixed_t* y)
{
    *x = ln->v1->x / 2 + ln->v2->x / 2;
    *y = ln->v1->y / 2 + ln->v2->y / 2;
}

// Of the lines the player can cross from its sector into the one line first leads to, the
// one nearest the line the route takes after it. A sector that wraps round another is
// entered by several, and the one the search met first can lead straight back: the bot
// then steps to and fro across it.
static int BOT_NearestWay (int first, int next, const player_t* pl)
{
    const sector_t* start = pl->mo->subsector->sector;
    const sector_t* into = lines[first].frontsector == start
	? lines[first].backsector : lines[first].frontsector;
    fixed_t nx, ny, best_dist = INT_MAX;
    int best = first, i;

    BOT_Middle (&lines[next], &nx, &ny);
    for (i = 0; i < start->linecount; i++)
    {
	const line_t* ln = start->lines[i];
	const int lnum = (int)(ln - lines);
	fixed_t x, y, dist;

	if (!(ln->frontsector == start && ln->backsector == into)
	    && !(ln->backsector == start && ln->frontsector == into))
	    continue;
	if (!BOT_Crossable (lnum, start, into, pl))
	    continue;
	BOT_Middle (ln, &x, &y);
	dist = P_AproxDistance (x - nx, y - ny);
	if (dist < best_dist)
	{
	    best_dist = dist;
	    best = lnum;
	}
    }
    return best;
}

// The line to cross first on the route the search found to sector snum, walking entry_line
// back to the start; BOT_ROUTE_NONE when snum is the start.
static int BOT_FirstLine (int snum, const player_t* pl)
{
    int cur = snum;
    int first = BOT_ROUTE_NONE, next = BOT_ROUTE_NONE;

    while (entry_line[cur] != BOT_ROUTE_START)
    {
	const line_t* ln = &lines[entry_line[cur]];
	next = first;
	first = entry_line[cur];
	cur = (int)((ln->frontsector - sectors) == cur
		    ? ln->backsector - sectors : ln->frontsector - sectors);
    }
    return next == BOT_ROUTE_NONE ? first : BOT_NearestWay (first, next, pl);
}

// Breadth first over sectors from where the player stands, to the nearest one not yet
// walked in and not given up on, which *goal is set to. Returns the first line to cross,
// or BOT_ROUTE_NONE when no such sector is reachable. A map of more than BOT_MAX_SECTORS sectors also gets BOT_ROUTE_NONE, so
// there the bot only fights, fetches and looks around.
static int BOT_NextLine (const player_t* pl, int* goal)
{
    const sector_t* start = pl->mo->subsector->sector;
    int head = 0, tail = 0, i;
    int startnum = (int)(start - sectors);

    if (numsectors > BOT_MAX_SECTORS)
	return BOT_ROUTE_NONE;
    for (i = 0; i < numsectors; i++)
	entry_line[i] = BOT_ROUTE_NONE;	// not reached yet
    entry_line[startnum] = BOT_ROUTE_START;
    bfs_queue[tail++] = (short)startnum;

    while (head < tail)
    {
	const int snum = bfs_queue[head++];
	const sector_t* sec = &sectors[snum];

	if (!visited[snum] && goal_tics[snum] < BOT_GOAL_TICS)
	{
	    *goal = snum;
	    return BOT_FirstLine (snum, pl);
	}
	for (i = 0; i < sec->linecount; i++)
	{
	    const line_t* ln = sec->lines[BOT_NthLine (route_seed, snum, i, sec->linecount)];
	    const sector_t* other;
	    int onum;

	    if (!ln->backsector || !ln->frontsector)
		continue;
	    other = ln->frontsector == sec ? ln->backsector : ln->frontsector;
	    onum = (int)(other - sectors);
	    if (entry_line[onum] != BOT_ROUTE_NONE)
		continue;
	    if (!BOT_Crossable ((int)(ln - lines), sec, other, pl))
		continue;
	    entry_line[onum] = (int)(ln - lines);
	    bfs_queue[tail++] = (short)onum;
	}
    }
    return BOT_ROUTE_NONE;
}

static boolean BOT_GivenUp (const mobj_t* mo)
{
    int i;
    for (i = 0; i < num_given_up; i++)
	if (given_up[i] == mo)
	    return true;
    return false;
}

static void BOT_GiveUp (const mobj_t* mo)
{
    if (num_given_up < BOT_MAX_GIVEN_UP)
	given_up[num_given_up++] = mo;
}

// Sets *enemy to the nearest living monster it can see and *item to the nearest visible
// pickup in reach it has not given up on; either may be NULL.
static void BOT_Look (const player_t* pl, mobj_t** enemy, mobj_t** item)
{
    thinker_t* th;
    fixed_t best_enemy = BOT_SIGHT, best_item = BOT_ITEM_REACH;

    *enemy = *item = NULL;
    for (th = thinkercap.next; th != &thinkercap; th = th->next)
    {
	mobj_t* mo;
	fixed_t dist;

	if (th->function.acp1 != (actionf_p1)P_MobjThinker)
	    continue;
	mo = (mobj_t*)th;
	if (mo == pl->mo)
	    continue;
	dist = P_AproxDistance (mo->x - pl->mo->x, mo->y - pl->mo->y);
	if ((mo->flags & MF_COUNTKILL) && mo->health > 0)
	{
	    if (dist < best_enemy && P_CheckSight (pl->mo, mo))
	    {
		best_enemy = dist;
		*enemy = mo;
	    }
	}
	else if ((mo->flags & MF_SPECIAL) && dist < best_item && !BOT_GivenUp (mo)
		 && mo->z <= pl->mo->z + BOT_ITEM_ABOVE && P_CheckSight (pl->mo, mo))
	{
	    best_item = dist;
	    *item = mo;
	}
    }
}

// A line the camera and the player cannot pass: a solid wall, a closed door it cannot open,
// or a step too tall. A door it can open is not a wall, or it would never walk up to one.
static boolean BOT_LineWalls (const line_t* ln, const player_t* pl)
{
    const sector_t* f = ln->frontsector;
    const sector_t* b = ln->backsector;
    if (!f || !b)
	return true;
    if (BOT_TooLow (f, b))
	return !BOT_DoorOpens (ln, pl);
    return (ln->flags & ML_BLOCKING) != 0;
}

// How far it is to the nearest wall along an angle, up to BOT_RAY_MAX. Tests every line in
// the map on each call.
static double BOT_Clearance (const player_t* pl, double rad)
{
    const double ox = pl->mo->x / (double)FRACUNIT, oy = pl->mo->y / (double)FRACUNIT;
    const double dx = cos (rad), dy = sin (rad);
    double best = BOT_RAY_MAX;
    int i;
    for (i = 0; i < numlines; i++)
    {
	const line_t* ln = &lines[i];
	double t;
	if (!BOT_LineWalls (ln, pl))
	    continue;
	t = BOT_RayToSegment (ox, oy, dx, dy,
			      ln->v1->x / (double)FRACUNIT, ln->v1->y / (double)FRACUNIT,
			      ln->v2->x / (double)FRACUNIT, ln->v2->y / (double)FRACUNIT);
	if (t >= 0.0 && t < best)
	    best = t;
    }
    return best;
}

// Where to look on the way to a goal: at it, unless a wall is in the way of it.
static angle_t BOT_LookFor (const player_t* pl, angle_t goal)
{
    if (--look_tics <= 0)
    {
	const angle_t step = BOT_ANG1 * (360 / BOT_LOOK_DIRS);
	double dist[BOT_LOOK_DIRS];
	int i;
	for (i = 0; i < BOT_LOOK_DIRS; i++)
	    dist[i] = BOT_Clearance (pl, BOT_Rad (goal + (angle_t)i * step));
	look_off = (angle_t)BOT_BestLook (dist, BOT_LOOK_DIRS) * step;
	look_tics = BOT_LOOK_HOLD;
    }
    return goal + look_off;
}

// Tally what the camera has this tic, and print each window.
static void BOT_Tally (const player_t* pl, const mobj_t* enemy)
{
    const mobj_t* mo = pl->mo;
    const sector_t* sec = mo->subsector->sector;
    const fixed_t ahead = 200 * FRACUNIT;
    const unsigned fine = mo->angle >> ANGLETOFINESHIFT;
    const sector_t* front = R_PointInSubsector (mo->x + FixedMul (ahead, finecosine[fine]),
						mo->y + FixedMul (ahead, finesine[fine]))->sector;

    if (BOT_Clearance (pl, BOT_Rad (mo->angle)) < BOT_WALL_FILLS)
	win_wall++;
    if (enemy)
    {
	const angle_t off = R_PointToAngle2 (mo->x, mo->y, enemy->x, enemy->y) - mo->angle;
	if (off < BOT_FIGHT_ANGLE || off > (angle_t)0 - BOT_FIGHT_ANGLE)
	    win_fight++;
    }
    if (sec->ceilingpic == skyflatnum || front->ceilingpic == skyflatnum)
	win_sky++;
    if (BOT_FloorHurts (sec) || BOT_FloorHurts (front))
	win_liquid++;
    if (sec->lightlevel >= 190 && sec->ceilingpic != skyflatnum)
	win_lit++;

    if (tics_run % BOT_WINDOW == 0)
    {
	printf ("[botw] tic=%d wall=%d fight=%d sky=%d liquid=%d lit=%d health=%d kills=%d"
		" pos=%d,%d\n", tics_run, win_wall, win_fight, win_sky, win_liquid, win_lit,
		pl->health, pl->killcount, mo->x >> FRACBITS, mo->y >> FRACBITS);
	win_wall = win_fight = win_sky = win_liquid = win_lit = 0;
    }
}

// Hold the best gun it has for the job, as a player reaching for a number key would.
static void BOT_ChooseWeapon (const player_t* pl, fixed_t dist, ticcmd_t* cmd)
{
    weapontype_t want = pl->readyweapon;

    if (pl->weaponowned[wp_chaingun] && pl->ammo[am_clip] > 0 && dist > BOT_CHAINGUN_FROM)
	want = wp_chaingun;
    else if (pl->weaponowned[wp_shotgun] && pl->ammo[am_shell] > 0)
	want = wp_shotgun;
    else if (pl->weaponowned[wp_chaingun] && pl->ammo[am_clip] > 0)
	want = wp_chaingun;

    if (want != pl->readyweapon && pl->pendingweapon == wp_nochange)
    {
	cmd->buttons |= BT_CHANGE;
	cmd->buttons |= want << BT_WEAPONSHIFT;
    }
}

// What the run has done so far: sectors walked in, distance, stuck tics, damage taken.
static void BOT_TrackRun (const player_t* pl)
{
    const mobj_t* mo = pl->mo;
    const int snum = (int)(mo->subsector->sector - sectors);
    const double step = hypot ((mo->x - last_x) / (double)FRACUNIT,
			       (mo->y - last_y) / (double)FRACUNIT);
    if (snum < BOT_MAX_SECTORS && !visited[snum])
    {
	visited[snum] = 1;
	sectors_seen++;
    }
    walked += step;
    stuck_tics = step < 1.0 ? stuck_tics + 1 : 0;
    if (pl->health < last_health)
	damage_seen += last_health - pl->health;
    last_health = pl->health;
    last_x = mo->x;
    last_y = mo->y;
}

// Fight: face it, drift side to side, keep a distance that suits the gun. Returns the
// angle to face; sets the way to move.
static angle_t BOT_Fight (const player_t* pl, const mobj_t* enemy, ticcmd_t* cmd,
			  double* move_rad)
{
    const mobj_t* mo = pl->mo;
    const fixed_t dist = P_AproxDistance (enemy->x - mo->x, enemy->y - mo->y);
    const angle_t to = R_PointToAngle2 (mo->x, mo->y, enemy->x, enemy->y);
    const double to_rad = BOT_Rad (to);
    const double sway = (double)sway_dir * BOT_PI / 2.0;
    double along = 0.0;
    angle_t face;

    // A hand's aim wanders a little around the target.
    aim_phase++;
    face = to + (angle_t)(int)(sin (aim_phase * 0.11) * sin (aim_phase * 0.037)
			       * (double)(BOT_ANG1 * 2));

    if (--sway_tics <= 0)
    {
	sway_dir = -sway_dir;
	sway_tics = 20 + (int)(BOT_Rand () % 40);
    }
    if (dist > BOT_FIGHT_FAR)
	along = 0.7;
    else if (dist < BOT_FIGHT_NEAR)
	along = -0.8;
    *move_rad = atan2 (sin (to_rad) * along + sin (to_rad + sway),
		       cos (to_rad) * along + cos (to_rad + sway));

    BOT_ChooseWeapon (pl, dist, cmd);

    // Fire when the gun is on it, as a player would, not on the first frame it is seen.
    if (labs ((long)(int)(to - mo->angle)) < (long)(BOT_ANG1 * 4))
    {
	cmd->buttons |= BT_ATTACK;
	shots++;
    }
    return face;
}

// Fetch a pickup it can see. Returns the angle to face; sets the way to move.
static angle_t BOT_Fetch (const player_t* pl, const mobj_t* item, double* move_rad)
{
    const mobj_t* mo = pl->mo;
    const angle_t to = R_PointToAngle2 (mo->x, mo->y, item->x, item->y);

    // On it and it is still there, or too long getting there: not to be had.
    chase_tics = item == chasing ? chase_tics + 1 : 0;
    chasing = item;
    if (P_AproxDistance (item->x - mo->x, item->y - mo->y) < BOT_ITEM_ON
	|| chase_tics > BOT_CHASE_TICS || stuck_tics >= BOT_STUCK_TICS)
	BOT_GiveUp (item);
    *move_rad = BOT_Rad (to);
    return BOT_LookFor (pl, to);
}

// Go somewhere new: at the middle of the next line on the route. Returns the angle to
// face; sets the way to move and *have_move, unless nowhere new is reachable.
static angle_t BOT_Explore (const player_t* pl, ticcmd_t* cmd, double* move_rad,
			    boolean* have_move)
{
    const mobj_t* mo = pl->mo;
    int goal;
    const int lnum = BOT_NextLine (pl, &goal);
    const line_t* ln;
    fixed_t mx, my, dist;
    angle_t to, face;

    if (lnum == BOT_ROUTE_NONE)
	return mo->angle + BOT_ANG1 * 3;	// nowhere new: look around

    if (++goal_tics[goal] == BOT_GOAL_TICS)
	stuck_total++;

    ln = &lines[lnum];
    BOT_Middle (ln, &mx, &my);
    to = R_PointToAngle2 (mo->x, mo->y, mx, my);
    dist = P_AproxDistance (mx - mo->x, my - mo->y);

    face = BOT_LookFor (pl, to);
    *move_rad = BOT_Rad (to);
    *have_move = true;

    // At a door it can open: press use, as often as a player would.
    if (ln->special && dist < BOT_DOOR_REACH && BOT_DoorOpens (ln, pl)
	&& (tics_run % BOT_USE_EVERY) == 0)
	cmd->buttons |= BT_USE;

    // Stuck on the way there: close this way for a while and try another.
    if (stuck_tics >= BOT_STUCK_TICS && lnum < BOT_MAX_LINES)
    {
	blocked_until[lnum] = tics_run + BOT_BLOCK_TICS;
	stuck_total++;
	stuck_tics = 0;
	unstick_tics = BOT_UNSTICK_TICS;
	unstick_dir = (BOT_Rand () & 1) ? 1 : -1;
    }
    return face;
}

// Has the recording run its length, or the player died? Never in a replay, which
// ends where its demo does.
static boolean BOT_RunOver (const player_t* pl)
{
    return !demoplayback && (pl->playerstate != PST_LIVE || tics_run > bot_tics);
}

// Each tic: fight what it can see, else fetch a pickup it can see, else go somewhere
// new; then keep off walls, and back off one it is stuck on.
void BOT_BuildTiccmd (ticcmd_t* cmd)
{
    player_t*	pl = &players[consoleplayer];
    mobj_t*	mo = pl->mo;
    mobj_t*	enemy;
    mobj_t*	item;
    angle_t	face;
    double	move_rad;
    int		forward, side;
    boolean	have_move = false;

    if (gamestate != GS_LEVEL || !mo)
	return;

    if (tics_run == 0)
    {
	last_x = mo->x;
	last_y = mo->y;
	last_health = pl->health;
    }

    // The tic count advances only while the player lives, so the report of a run that
    // reached its length says bot_tics + 1.
    if (pl->playerstate == PST_LIVE)
	tics_run++;
    if (BOT_RunOver (pl))
    {
	BOT_Report ("run");
	G_CheckDemoStatus ();	// writes a recording and ends the program
	I_Quit ();		// with no recording, nothing else ends it
	return;
    }

    BOT_TrackRun (pl);
    BOT_Look (pl, &enemy, &item);
    BOT_Tally (pl, enemy);
    forward = side = 0;

    if (enemy)
    {
	face = BOT_Fight (pl, enemy, cmd, &move_rad);
	have_move = true;
    }
    else if (item)
    {
	face = BOT_Fetch (pl, item, &move_rad);
	have_move = true;
    }
    else
	face = BOT_Explore (pl, cmd, &move_rad, &have_move);

    // Keep off walls: a run hugging one shows nothing else.
    if (have_move)
    {
	double dist[BOT_REPEL_DIRS];
	int i;
	for (i = 0; i < BOT_REPEL_DIRS; i++)
	    dist[i] = BOT_Clearance (pl, i * 2.0 * BOT_PI / BOT_REPEL_DIRS);
	move_rad = BOT_RepelFrom (move_rad, dist, BOT_REPEL_DIRS, BOT_WALL_MARGIN);
    }

    // Backing off a wall takes priority over the plan: a hand does this without thinking.
    if (unstick_tics > 0)
    {
	unstick_tics--;
	move_rad = BOT_Rad (mo->angle) + BOT_PI + unstick_dir * BOT_UNSTICK_TURN;
	have_move = true;
    }

    cmd->angleturn += (short)BOT_TurnFor ((int)(face - mo->angle) >> 16);
    if (have_move)
    {
	BOT_MoveFor (move_rad, BOT_Rad (mo->angle), 1.0,
		     forwardmove[1], sidemove[1], &forward, &side);
	cmd->forwardmove += (signed char)forward;
	cmd->sidemove += (signed char)side;
    }
}

// One line a harness reads, and the check a replay must match: the same run reaches the
// same position, health, kills and random-number index.
void BOT_Report (const char* what)
{
    const player_t* pl = &players[consoleplayer];

    if (!pl->mo)
	return;
    printf ("[bot] %s tics=%d alive=%d health=%d kills=%d/%d sectors=%d walked=%d "
	    "stuck=%d shots=%d hurt=%d state=%d,%d,%d,%d,%d\n",
	    what, tics_run, pl->playerstate == PST_LIVE, pl->health, pl->killcount,
	    totalkills, sectors_seen, (int)walked, stuck_total, shots, damage_seen,
	    pl->mo->x, pl->mo->y, pl->health, pl->killcount, prndindex);
    fflush (stdout);
}

#endif // DOOM_DEV
