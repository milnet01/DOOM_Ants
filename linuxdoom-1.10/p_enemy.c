// Emacs style mode select   -*- C++ -*- 
//-----------------------------------------------------------------------------
//
// $Id:$
//
// Copyright (C) 1993-1996 by id Software, Inc.
//
// This source is available for distribution and/or modification
// only under the terms of the DOOM Source Code License as
// published by id Software. All rights reserved.
//
// The source is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// FITNESS FOR A PARTICULAR PURPOSE. See the DOOM Source Code License
// for more details.
//
// $Log:$
//
// DESCRIPTION:
//	Enemy thinking, AI.
//	Action Pointer Functions
//	that are associated with states/frames. 
//
//-----------------------------------------------------------------------------

static const char
rcsid[] __attribute__((used)) = "$Id: p_enemy.c,v 1.5 1997/02/03 22:45:11 b1 Exp $";

#include <stdlib.h>

#include "m_random.h"
#include "m_bbox.h"
#include "i_system.h"

#include "doomdef.h"
#include "p_local.h"

#include "s_sound.h"

#include "g_game.h"

// State.
#include "doomstat.h"
#include "r_state.h"

// Data.
#include "sounds.h"




//
// A compass direction in eighths of a circle, DI_EAST first, turning
// anticlockwise. The order is load-bearing: opposite[], xspeed[] and
// yspeed[] are indexed by it, A_Chase turns movedir << 29 into an angle,
// P_NewChaseDir sweeps DI_EAST to DI_SOUTHEAST, and P_UnArchiveThinkers
// accepts a saved movedir from DI_EAST to DI_NODIR.
//
typedef enum
{
    DI_EAST,
    DI_NORTHEAST,
    DI_NORTH,
    DI_NORTHWEST,
    DI_WEST,
    DI_SOUTHWEST,
    DI_SOUTH,
    DI_SOUTHEAST,
    DI_NODIR,
    NUMDIRS
    
} dirtype_t;


//
// P_NewChaseDir related LUT.
//
dirtype_t opposite[] =
{
  DI_WEST, DI_SOUTHWEST, DI_SOUTH, DI_SOUTHEAST,
  DI_EAST, DI_NORTHEAST, DI_NORTH, DI_NORTHWEST, DI_NODIR
};

// indexed by (target is south) * 2 + (target is east)
dirtype_t diags[] =
{
    DI_NORTHWEST, DI_NORTHEAST, DI_SOUTHWEST, DI_SOUTHEAST
};





void A_Fall (mobj_t *actor);


//
// ENEMY THINKING
// Enemies are allways spawned
// with target = NULL, threshold = 0
// and lastlook at a random player
// Most monsters are spawned unaware of all players,
// but some can be made preaware
//


//
// Called by P_NoiseAlert.
// Flood the sound through adjacent sectors;
// sound blocking lines cut off traversal.
//
// The walk is depth first on its own stack, not the C stack, so a long chain
// of sectors cannot overflow it. It visits sectors in the order id's
// recursive walk did, so the same monsters wake in the same order; history in
// docs/history/playsim-mobj.md. A sector is entered at most twice on one path
// (soundtraversed goes 2, then 1, and never back), so the stack never holds
// more than 2 * numsectors + 1 frames.
//

mobj_t*		soundtarget;

typedef struct
{
    sector_t*	sec;
    int		soundblocks;
    int		line;		// next line of sec to try
} soundframe_t;

static soundframe_t*	soundstack;
static int		soundstackcap;

// Mark sec as reached and return true, or false if it was already flooded
// at this strength.
static boolean P_SoundEnter (sector_t* sec, int soundblocks)
{
    if (sec->validcount == validcount
	&& sec->soundtraversed <= soundblocks+1)
	return false;		// already flooded

    sec->validcount = validcount;
    sec->soundtraversed = soundblocks+1;
    sec->soundtarget = soundtarget;
    return true;
}

static void
P_RecursiveSound
( sector_t*	start,
  int		startblocks )
{
    int		depth;

    if (soundstackcap < 2*numsectors + 1)
    {
	soundframe_t* grown = realloc (soundstack,
				       (2*numsectors + 1) * sizeof(*soundstack));
	if (!grown)
	    I_Error ("P_RecursiveSound: no memory for %d sectors", numsectors);
	soundstack = grown;
	soundstackcap = 2*numsectors + 1;
    }

    if (!P_SoundEnter (start, startblocks))
	return;
    soundstack[0].sec = start;
    soundstack[0].soundblocks = startblocks;
    soundstack[0].line = 0;
    depth = 1;

    while (depth > 0)
    {
	soundframe_t*	f = &soundstack[depth-1];
	sector_t*	sec = f->sec;
	line_t*		check;
	sector_t*	other;
	int		blocks;

	if (f->line >= sec->linecount)
	{
	    depth--;
	    continue;
	}
	check = sec->lines[f->line++];

	if (! (check->flags & ML_TWOSIDED) )
	    continue;

	P_LineOpening (check);

	if (openrange <= 0)
	    continue;	// closed door

	if ( sides[ check->sidenum[0] ].sector == sec)
	    other = sides[ check->sidenum[1] ] .sector;
	else
	    other = sides[ check->sidenum[0] ].sector;

	if (check->flags & ML_SOUNDBLOCK)
	{
	    if (f->soundblocks)
		continue;
	    blocks = 1;
	}
	else
	    blocks = f->soundblocks;

	if (!P_SoundEnter (other, blocks))
	    continue;
	if (depth >= soundstackcap)	// cannot happen: see the bound above
	    I_Error ("P_RecursiveSound: sound stack overflow");
	soundstack[depth].sec = other;
	soundstack[depth].soundblocks = blocks;
	soundstack[depth].line = 0;
	depth++;
    }
}



//
// P_NoiseAlert
// If a monster yells at a player,
// it will alert other monsters to the player.
//
void
P_NoiseAlert
( mobj_t*	target,
  mobj_t*	emmiter )
{
    soundtarget = target;
    validcount++;
    P_RecursiveSound (emmiter->subsector->sector, 0);
}




//
// P_CheckMeleeRange
//
boolean P_CheckMeleeRange (mobj_t*	actor)
{
    mobj_t*	pl;
    fixed_t	dist;
	
    if (!actor->target)
	return false;
		
    pl = actor->target;
    dist = P_AproxDistance (pl->x-actor->x, pl->y-actor->y);

    // In reach when the centres are closer than MELEERANGE, less 20 units,
    // plus the target's radius.
    if (dist >= MELEERANGE-20*FRACUNIT+pl->info->radius)
	return false;
	
    if (! P_CheckSight (actor, actor->target) )
	return false;
							
    return true;		
}

//
// P_CheckMissileRange
//
boolean P_CheckMissileRange (mobj_t* actor)
{
    fixed_t	dist;
	
    if (! P_CheckSight (actor, actor->target) )
	return false;
	
    if ( actor->flags & MF_JUSTHIT )
    {
	// the target just hit the enemy,
	// so fight back!
	actor->flags &= ~MF_JUSTHIT;
	return true;
    }
	
    if (actor->reactiontime)
	return false;	// do not attack yet
		
    // OPTIMIZE: get this from a global checksight
    dist = P_AproxDistance ( actor->x-actor->target->x,
			     actor->y-actor->target->y) - 64*FRACUNIT;
    
    if (!actor->info->meleestate)
	dist -= 128*FRACUNIT;	// no melee attack, so fire more

    dist >>= 16;

    // dist is now the distance in map units less 64, or less 192 for a
    // monster with no melee attack, and the shot is skipped when P_Random ()
    // (0-255) falls below it: the farther away, the rarer the shot. Halving
    // dist makes a monster keener. The cap of 200 still fires at least 56
    // times in 256 at any range (96 in 256 for the Cyberdemon, capped at 160). The
    // Arch-vile (no melee attack) fires only within 14*64 + 192 units; the
    // Revenant never inside 196 + 64, where it closes in to punch instead.
    if (actor->type == MT_VILE)
    {
	if (dist > 14*64)	
	    return false;	// too far away
    }
	

    if (actor->type == MT_UNDEAD)
    {
	if (dist < 196)	
	    return false;	// close for fist attack
	dist >>= 1;
    }
	

    if (actor->type == MT_CYBORG
	|| actor->type == MT_SPIDER
	|| actor->type == MT_SKULL)
    {
	dist >>= 1;
    }
    
    if (dist > 200)
	dist = 200;
		
    if (actor->type == MT_CYBORG && dist > 160)
	dist = 160;
		
    if (P_Random () < dist)
	return false;
		
    return true;
}


//
// P_Move
// Move in the current direction.
// Returns false if the move is blocked, unless a
// floater can rise or sink past the block or a crossed
// special line activates.
//
// One step per direction; 47000 is close to FRACUNIT * cos 45 degrees, so a
// diagonal step is about as long as a straight one.
fixed_t	xspeed[8] = {FRACUNIT,47000,0,-47000,-FRACUNIT,-47000,0,47000};
fixed_t yspeed[8] = {0,47000,FRACUNIT,47000,0,-47000,-FRACUNIT,-47000};

boolean P_Move (mobj_t*	actor)
{
    fixed_t	tryx;
    fixed_t	tryy;
    
    line_t*	ld;
    
    // warning: 'catch', 'throw', and 'try'
    // are all C++ reserved words
    boolean	try_ok;
    boolean	good;
		
    if (actor->movedir == DI_NODIR)
	return false;
		
    if ((unsigned)actor->movedir >= 8)
	I_Error ("Weird actor->movedir!");
		
    tryx = actor->x + actor->info->speed*xspeed[actor->movedir];
    tryy = actor->y + actor->info->speed*yspeed[actor->movedir];

    try_ok = P_TryMove (actor, tryx, tryy);

    if (!try_ok)
    {
	// open any specials
	if (actor->flags & MF_FLOAT && floatok)
	{
	    // must adjust height
	    if (actor->z < tmfloorz)
		actor->z += FLOATSPEED;
	    else
		actor->z -= FLOATSPEED;

	    actor->flags |= MF_INFLOAT;
	    return true;
	}
		
	if (!numspechit)
	    return false;
			
	actor->movedir = DI_NODIR;
	good = false;
	while (numspechit--)
	{
	    ld = spechit[numspechit];
	    // the move counts as good if any
	    // crossed special activates for it
	    if (P_UseSpecialLine (actor, ld,0))
		good = true;
	}
	return good;
    }
    else
    {
	actor->flags &= ~MF_INFLOAT;
    }
	
	
    if (! (actor->flags & MF_FLOAT) )	
	actor->z = actor->floorz;
    return true; 
}


//
// TryWalk
// Attempts to move actor on
// in its current (actor->movedir) direction.
// If blocked by either a wall or an actor
// returns FALSE
// If move is either clear or blocked only by a door,
// returns TRUE and sets movecount to walk on
// for a random 0-15 tics.
// If a door is in the way, P_Move opens it.
//
boolean P_TryWalk (mobj_t* actor)
{	
    if (!P_Move (actor))
    {
	return false;
    }

    actor->movecount = P_Random()&15;
    return true;
}




//
// P_NewChaseDir
// Picks actor->movedir towards its target, trying in turn: the diagonal
// straight at it, each axis alone, the old direction, a sweep of all
// eight, and last of all turning round. The first that P_TryWalk takes wins.
//
void P_NewChaseDir (mobj_t*	actor)
{
    fixed_t	deltax;
    fixed_t	deltay;
    
    dirtype_t	d[3];
    
    int		tdir;
    dirtype_t	olddir;
    
    dirtype_t	turnaround;

    if (!actor->target)
	I_Error ("P_NewChaseDir: called with no target");
		
    olddir = (dirtype_t) actor->movedir;
    turnaround=opposite[olddir];

    deltax = actor->target->x - actor->x;
    deltay = actor->target->y - actor->y;

    // d[1] is the east/west step towards the target and d[2] the
    // north/south one; DI_NODIR when within 10 units on that axis.
    if (deltax>10*FRACUNIT)
	d[1]= DI_EAST;
    else if (deltax<-10*FRACUNIT)
	d[1]= DI_WEST;
    else
	d[1]=DI_NODIR;

    if (deltay<-10*FRACUNIT)
	d[2]= DI_SOUTH;
    else if (deltay>10*FRACUNIT)
	d[2]= DI_NORTH;
    else
	d[2]=DI_NODIR;

    // try direct route
    if (d[1] != DI_NODIR
	&& d[2] != DI_NODIR)
    {
	actor->movedir = diags[((deltay<0)<<1)+(deltax>0)];
	if (actor->movedir != turnaround && P_TryWalk(actor))
	    return;
    }

    // try other directions: one axis at a time, the longer first, except
    // that 55 times in 256 north/south goes first anyway. Never straight
    // back the way it came.
    if (P_Random() > 200
	||  abs(deltay)>abs(deltax))
    {
	tdir=d[1];
	d[1]=d[2];
	d[2]=(dirtype_t) tdir;
    }

    if (d[1]==turnaround)
	d[1]=DI_NODIR;
    if (d[2]==turnaround)
	d[2]=DI_NODIR;
	
    if (d[1]!=DI_NODIR)
    {
	actor->movedir = d[1];
	if (P_TryWalk(actor))
	{
	    // either moved forward or attacked
	    return;
	}
    }

    if (d[2]!=DI_NODIR)
    {
	actor->movedir =d[2];

	if (P_TryWalk(actor))
	    return;
    }

    // there is no direct path to the player,
    // so pick another direction.
    if (olddir!=DI_NODIR)
    {
	actor->movedir =olddir;

	if (P_TryWalk(actor))
	    return;
    }

    // randomly determine direction of search
    if (P_Random()&1) 	
    {
	for ( tdir=DI_EAST;
	      tdir<=DI_SOUTHEAST;
	      tdir++ )
	{
	    if (tdir!=turnaround)
	    {
		actor->movedir =tdir;
		
		if ( P_TryWalk(actor) )
		    return;
	    }
	}
    }
    else
    {
	for ( tdir=DI_SOUTHEAST;
	      tdir != (DI_EAST-1);
	      tdir-- )
	{
	    if (tdir!=turnaround)
	    {
		actor->movedir =tdir;
		
		if ( P_TryWalk(actor) )
		    return;
	    }
	}
    }

    if (turnaround !=  DI_NODIR)
    {
	actor->movedir =turnaround;
	if ( P_TryWalk(actor) )
	    return;
    }

    actor->movedir = DI_NODIR;	// can not move
}



//
// P_LookForPlayers
// If allaround is false, only look 180 degrees in front.
// Returns true if a player is targeted.
//
boolean
P_LookForPlayers
( mobj_t*	actor,
  boolean	allaround )
{
    int		c;
    int		stop;
    player_t*	player;
    angle_t	an;
    fixed_t	dist;

    // Look at no more than two players a call, going round from lastlook,
    // where the next call carries on. The &3 wraps the index: MAXPLAYERS is 4.
    c = 0;
    stop = (actor->lastlook-1)&3;
	
    for ( ; ; actor->lastlook = (actor->lastlook+1)&3 )
    {
	if (!playeringame[actor->lastlook])
	    continue;
			
	if (c++ == 2
	    || actor->lastlook == stop)
	{
	    // done looking
	    return false;	
	}
	
	player = &players[actor->lastlook];

	if (player->health <= 0)
	    continue;		// dead

#ifdef DOOM_DEV
	// DOOM-0294: the developer "monsters don't notice you" toggle. This is the
	// single choke point for NEW acquisition -- A_Look, A_Chase (both call sites)
	// and the respawn path all route through here. Developer builds only.
	if (player->cheats & CF_NOTARGET)
	    continue;
#endif

	if (!P_CheckSight (actor, player->mo))
	    continue;		// out of sight
			
	if (!allaround)
	{
	    an = R_PointToAngle2 (actor->x,
				  actor->y, 
				  player->mo->x,
				  player->mo->y)
		- actor->angle;
	    
	    if (an > ANG90 && an < ANG270)
	    {
		dist = P_AproxDistance (player->mo->x - actor->x,
					player->mo->y - actor->y);
		// if real close, react anyway
		if (dist > MELEERANGE)
		    continue;	// behind back
	    }
	}
		
	actor->target = player->mo;
	return true;
    }

    return false;
}


#ifdef DOOM_DEV
//
// P_ForgetPlayerTargets  (DOOM-0294)
// Make every monster that is ALREADY awake forget the player it is chasing.
//
// The CF_NOTARGET gate above only blocks NEW acquisition, so without this the
// toggle would appear not to work at all in the case that matters: a room you
// have already walked into stays hostile for the rest of the level. Clearing
// the target is enough to close the loop -- A_Chase re-runs P_LookForPlayers
// when its target is gone, that call now fails, and the monster drops back to
// its spawn (idle) state on its own.
//
// Targets that are not players (infighting, the Arch-vile's corpse target, a
// Lost Soul's charge) are left alone: they are not the player noticing you.
//
void P_ForgetPlayerTargets (void)
{
    mobj_t*	mo;

    for (mo = P_NextMobj (NULL) ; mo ; mo = P_NextMobj (mo))
    {
	// DOOM-0397: for a missile, target is its OWNER, not its prey, and
	// consumers dereference it without a NULL test -- A_BFGSpray hands it
	// straight to P_AimLineAttack (p_map.c), which reads t1->x. Nulling it
	// on a BFG ball already in flight crashes the frame it detonates.
	if (mo->flags & MF_MISSILE)
	    continue;

	if (mo->target && mo->target->player)
	{
	    mo->target    = NULL;
	    mo->threshold = 0;		// drop the "follow this one for 3s" lock
	}
    }

    // The sound-alert path keeps its own pointer at the player (P_NoiseAlert
    // writes sector->soundtarget); A_Look ignores a NOTARGET player's, so it
    // needs no sweep here.
}
#endif  // DOOM_DEV


//
// A_KeenDie
// DOOM II special, map 32.
// Uses special tag 666.
//
void A_KeenDie (mobj_t* mo)
{
    mobj_t*	mo2;
    line_t	junk = {0};	// only tag is set below; zero the rest

    A_Fall (mo);
    
    // scan the remaining thinkers
    // to see if all Keens are dead
    for (mo2 = P_NextMobj (NULL) ; mo2 ; mo2 = P_NextMobj (mo2))
    {
	if (mo2 != mo
	    && mo2->type == mo->type
	    && mo2->health > 0)
	{
	    // other Keen not dead
	    return;		
	}
    }

    junk.tag = 666;
    EV_DoDoor(&junk,openDoor);
}


//
// ACTION ROUTINES
//

//
// P_MonsterSound
// Plays a sight or death sound, picking one of its variants at random
// where it has them. The Spider Mastermind's and the Cyberdemon's play at
// full volume wherever the player is.
//
static void P_MonsterSound (mobj_t* actor, int sound)
{
    switch (sound)
    {
      case sfx_posit1:
      case sfx_posit2:
      case sfx_posit3:
	sound = sfx_posit1+P_Random()%3;
	break;

      case sfx_bgsit1:
      case sfx_bgsit2:
	sound = sfx_bgsit1+P_Random()%2;
	break;

      case sfx_podth1:
      case sfx_podth2:
      case sfx_podth3:
	sound = sfx_podth1 + P_Random ()%3;
	break;
		
      case sfx_bgdth1:
      case sfx_bgdth2:
	sound = sfx_bgdth1 + P_Random ()%2;
	break;

      default:
	break;
    }

    if (actor->type==MT_SPIDER
	|| actor->type == MT_CYBORG)
    {
	// full volume
	S_StartSound (NULL, sound);
    }
    else
	S_StartSound (actor, sound);
}


//
// A_Look
// Stay in state until a player is sighted.
//
void A_Look (mobj_t* actor)
{
    mobj_t*	targ;
	
    actor->threshold = 0;	// any shot will wake up
    targ = actor->subsector->sector->soundtarget;

#ifdef DOOM_DEV
    // DOOM-0294: the sound-alert path does NOT go through P_LookForPlayers, so a
    // monster would still wake on the noise a NOTARGET player makes (P_NoiseAlert
    // flood-fills soundtarget through the sector graph). Gate it here as well, or
    // the toggle only half-works: quiet rooms stay asleep, noisy ones do not.
    if (targ && targ->player && (targ->player->cheats & CF_NOTARGET))
	targ = NULL;
#endif

    if (targ
	&& (targ->flags & MF_SHOOTABLE) )
    {
	actor->target = targ;

	if ( actor->flags & MF_AMBUSH )
	{
	    if (P_CheckSight (actor, actor->target))
		goto seeyou;
	}
	else
	    goto seeyou;
    }
	
	
    if (!P_LookForPlayers (actor, false) )
	return;
		
    // go into chase state
  seeyou:
    if (actor->info->seesound)
	P_MonsterSound (actor, actor->info->seesound);

    P_SetMobjState (actor, actor->info->seestate);
}


//
// A_Chase
// The see-state action of most monsters: turn towards movedir, attack in
// melee or missile range, else step towards the target.
//
void A_Chase (mobj_t*	actor)
{
    int		delta;

    if (actor->reactiontime)
	actor->reactiontime--;
				

    // modify target threshold
    if  (actor->threshold)
    {
	if (!actor->target
	    || actor->target->health <= 0)
	{
	    actor->threshold = 0;
	}
	else
	    actor->threshold--;
    }
    
    // turn towards movement direction if not there yet: 45 degrees a tic.
    // movedir counts eighths of a circle and angle_t is 32 bits, so
    // movedir << 29 is its angle; the mask first snaps the facing down to a
    // multiple of 45 degrees. delta is signed, so it turns the short way.
    if (actor->movedir < 8)
    {
	actor->angle &= (7u<<29);
	delta = actor->angle - ((angle_t)actor->movedir << 29);
	
	if (delta > 0)
	    actor->angle -= ANG90/2;
	else if (delta < 0)
	    actor->angle += ANG90/2;
    }

    if (!actor->target
	|| !(actor->target->flags&MF_SHOOTABLE))
    {
	// look for a new target
	if (P_LookForPlayers(actor,true))
	    return; 	// got a new target
	
	P_SetMobjState (actor, actor->info->spawnstate);
	return;
    }
    
    // do not attack twice in a row
    if (actor->flags & MF_JUSTATTACKED)
    {
	actor->flags &= ~MF_JUSTATTACKED;
	if (gameskill != sk_nightmare && !fastparm)
	    P_NewChaseDir (actor);
	return;
    }
    
    // check for melee attack
    if (actor->info->meleestate
	&& P_CheckMeleeRange (actor))
    {
	if (actor->info->attacksound)
	    S_StartSound (actor, actor->info->attacksound);

	P_SetMobjState (actor, actor->info->meleestate);
	return;
    }
    
    // check for missile attack
    if (actor->info->missilestate)
    {
	if (gameskill < sk_nightmare
	    && !fastparm && actor->movecount)
	{
	    goto nomissile;
	}
	
	if (!P_CheckMissileRange (actor))
	    goto nomissile;
	
	P_SetMobjState (actor, actor->info->missilestate);
	actor->flags |= MF_JUSTATTACKED;
	return;
    }

  nomissile:
    // possibly choose another target
    if (netgame
	&& !actor->threshold
	&& !P_CheckSight (actor, actor->target) )
    {
	if (P_LookForPlayers(actor,true))
	    return;	// got a new target
    }
    
    // chase towards player
    if (--actor->movecount<0
	|| !P_Move (actor))
    {
	P_NewChaseDir (actor);
    }
    
    // make active sound
    if (actor->info->activesound
	&& P_Random () < 3)
    {
	S_StartSound (actor, actor->info->activesound);
    }
}


//
// A_FaceTarget
//
void A_FaceTarget (mobj_t* actor)
{	
    if (!actor->target)
	return;
    
    actor->flags &= ~MF_AMBUSH;
	
    actor->angle = R_PointToAngle2 (actor->x,
				    actor->y,
				    actor->target->x,
				    actor->target->y);
    
    if (actor->target->flags & MF_SHADOW)
	actor->angle += P_SubRandom()<<21;
}


//
// P_ZombieShot
// One bullet from a former human: up to about 22 degrees either side of
// bangle, 3 to 15 damage.
//
static void P_ZombieShot (mobj_t* actor, angle_t bangle, int slope)
{
    angle_t	angle;
    int		damage;

    angle = bangle + (P_SubRandom()<<20);
    damage = ((P_Random()%5)+1)*3;
    P_LineAttack (actor, angle, MISSILERANGE, slope, damage);
}


//
// A_PosAttack
//
void A_PosAttack (mobj_t* actor)
{
    int		angle;
    int		slope;
	
    if (!actor->target)
	return;
		
    A_FaceTarget (actor);
    angle = actor->angle;
    slope = P_AimLineAttack (actor, angle, MISSILERANGE);

    S_StartSound (actor, sfx_pistol);
    P_ZombieShot (actor, angle, slope);
}

void A_SPosAttack (mobj_t* actor)
{
    int		i;
    int		bangle;
    int		slope;
	
    if (!actor->target)
	return;

    S_StartSound (actor, sfx_shotgn);
    A_FaceTarget (actor);
    bangle = actor->angle;
    slope = P_AimLineAttack (actor, bangle, MISSILERANGE);

    for (i=0 ; i<3 ; i++)
	P_ZombieShot (actor, bangle, slope);
}

void A_CPosAttack (mobj_t* actor)
{
    int		bangle;
    int		slope;
	
    if (!actor->target)
	return;

    S_StartSound (actor, sfx_shotgn);
    A_FaceTarget (actor);
    bangle = actor->angle;
    slope = P_AimLineAttack (actor, bangle, MISSILERANGE);

    P_ZombieShot (actor, bangle, slope);
}

void A_CPosRefire (mobj_t* actor)
{	
    // keep firing unless target got out of sight
    A_FaceTarget (actor);

    if (P_Random () < 40)
	return;

    if (!actor->target
	|| actor->target->health <= 0
	|| !P_CheckSight (actor, actor->target) )
    {
	P_SetMobjState (actor, actor->info->seestate);
    }
}


void A_SpidRefire (mobj_t* actor)
{	
    // keep firing unless target got out of sight
    A_FaceTarget (actor);

    if (P_Random () < 10)
	return;

    if (!actor->target
	|| actor->target->health <= 0
	|| !P_CheckSight (actor, actor->target) )
    {
	P_SetMobjState (actor, actor->info->seestate);
    }
}

void A_BspiAttack (mobj_t *actor)
{	
    if (!actor->target)
	return;
		
    A_FaceTarget (actor);

    // launch a missile
    P_SpawnMissile (actor, actor->target, MT_ARACHPLAZ);
}


//
// A_TroopAttack
//
void A_TroopAttack (mobj_t* actor)
{
    int		damage;
	
    if (!actor->target)
	return;
		
    A_FaceTarget (actor);
    if (P_CheckMeleeRange (actor))
    {
	S_StartSound (actor, sfx_claw);
	damage = (P_Random()%8+1)*3;
	P_DamageMobj (actor->target, actor, actor, damage);
	return;
    }

    
    // launch a missile
    P_SpawnMissile (actor, actor->target, MT_TROOPSHOT);
}


void A_SargAttack (mobj_t* actor)
{
    int		damage;

    if (!actor->target)
	return;
		
    A_FaceTarget (actor);
    if (P_CheckMeleeRange (actor))
    {
	damage = ((P_Random()%10)+1)*4;
	P_DamageMobj (actor->target, actor, actor, damage);
    }
}

void A_HeadAttack (mobj_t* actor)
{
    int		damage;
	
    if (!actor->target)
	return;
		
    A_FaceTarget (actor);
    if (P_CheckMeleeRange (actor))
    {
	damage = (P_Random()%6+1)*10;
	P_DamageMobj (actor->target, actor, actor, damage);
	return;
    }
    
    // launch a missile
    P_SpawnMissile (actor, actor->target, MT_HEADSHOT);
}

void A_CyberAttack (mobj_t* actor)
{	
    if (!actor->target)
	return;
		
    A_FaceTarget (actor);
    P_SpawnMissile (actor, actor->target, MT_ROCKET);
}


void A_BruisAttack (mobj_t* actor)
{
    int		damage;
	
    if (!actor->target)
	return;

    // No A_FaceTarget here: the two attack frames before this one
    // (S_BOSS_ATK1-2, S_BOS2_ATK1-2 in info.c) have already turned to it.
    if (P_CheckMeleeRange (actor))
    {
	S_StartSound (actor, sfx_claw);
	damage = (P_Random()%8+1)*10;
	P_DamageMobj (actor->target, actor, actor, damage);
	return;
    }
    
    // launch a missile
    P_SpawnMissile (actor, actor->target, MT_BRUISERSHOT);
}


//
// A_SkelMissile
//
void A_SkelMissile (mobj_t* actor)
{	
    mobj_t*	mo;
	
    if (!actor->target)
	return;
		
    A_FaceTarget (actor);
    actor->z += 16*FRACUNIT;	// so missile spawns higher
    mo = P_SpawnMissile (actor, actor->target, MT_TRACER);
    actor->z -= 16*FRACUNIT;	// back to normal

    mo->x += mo->momx;
    mo->y += mo->momy;
    mo->tracer = actor->target;
}

//
// P_MissileMomFromAngle
// Points a missile's horizontal momentum along its angle, at its own
// speed, after the angle has been changed.
//
static void P_MissileMomFromAngle (mobj_t* mo)
{
    unsigned	an = mo->angle >> ANGLETOFINESHIFT;

    mo->momx = FixedMul (mo->info->speed, finecosine[an]);
    mo->momy = FixedMul (mo->info->speed, finesine[an]);
}

int	TRACEANGLE = 0xc000000;

void A_Tracer (mobj_t* actor)
{
    angle_t	exact;
    fixed_t	dist;
    fixed_t	slope;
    mobj_t*	dest;
    mobj_t*	th;
		
    if (gametic & 3)
	return;
    
    // spawn a puff of smoke behind the rocket. P_SpawnPuff drops the spark
    // when the last line attack was a punch; a demo keeps that.
    if (DEMO_KEEPS_1997_RULES)
	P_SpawnPuff (actor->x, actor->y, actor->z);
    else
	P_SpawnPuffWithSpark (actor->x, actor->y, actor->z, true);
	
    th = P_SpawnMobj (actor->x-actor->momx,
		      actor->y-actor->momy,
		      actor->z, MT_SMOKE);
    
    th->momz = FRACUNIT;
    P_JitterTics (th, 3);
    
    // adjust direction
    dest = actor->tracer;
	
    if (!dest || dest->health <= 0)
	return;
    
    // change angle	
    exact = R_PointToAngle2 (actor->x,
			     actor->y,
			     dest->x,
			     dest->y);

    if (exact != actor->angle)
    {
	if (exact - actor->angle > 0x80000000)
	{
	    actor->angle -= TRACEANGLE;
	    if (exact - actor->angle < 0x80000000)
		actor->angle = exact;
	}
	else
	{
	    actor->angle += TRACEANGLE;
	    if (exact - actor->angle > 0x80000000)
		actor->angle = exact;
	}
    }
	
    P_MissileMomFromAngle (actor);
    
    // change slope
    dist = P_AproxDistance (dest->x - actor->x,
			    dest->y - actor->y);
    
    dist = dist / actor->info->speed;

    if (dist < 1)
	dist = 1;
    slope = (dest->z+40*FRACUNIT - actor->z) / dist;

    if (slope < actor->momz)
	actor->momz -= FRACUNIT/8;
    else
	actor->momz += FRACUNIT/8;
}


void A_SkelWhoosh (mobj_t*	actor)
{
    if (!actor->target)
	return;
    A_FaceTarget (actor);
    S_StartSound (actor,sfx_skeswg);
}

void A_SkelFist (mobj_t*	actor)
{
    int		damage;

    if (!actor->target)
	return;
		
    A_FaceTarget (actor);
	
    if (P_CheckMeleeRange (actor))
    {
	damage = ((P_Random()%10)+1)*6;
	S_StartSound (actor, sfx_skepch);
	P_DamageMobj (actor->target, actor, actor, damage);
    }
}



//
// PIT_VileCheck
// Detect a corpse that could be raised.
//
mobj_t*		corpsehit;
fixed_t		viletryx;
fixed_t		viletryy;

boolean PIT_VileCheck (mobj_t*	thing)
{
    int		maxdist;
    boolean	check;
	
    if (!(thing->flags & MF_CORPSE) )
	return true;	// not a monster
    
    if (thing->tics != -1)
	return true;	// not lying still yet
    
    if (thing->info->raisestate == S_NULL)
	return true;	// monster doesn't have a raise state
    
    maxdist = thing->info->radius + mobjinfo[MT_VILE].radius;
	
    if ( abs(thing->x - viletryx) > maxdist
	 || abs(thing->y - viletryy) > maxdist )
	return true;		// not actually touching
		
    corpsehit = thing;
    // Stop the corpse where its fit is tested; one that fails stays stopped.
    corpsehit->momx = corpsehit->momy = 0;
    if (DEMO_KEEPS_1997_RULES)
    {
	// A corpse's height was cut to a quarter when it died (P_KillMobj):
	// test the fit at full height, as it will stand once raised.
	corpsehit->height <<= 2;
	check = P_CheckPosition (corpsehit, corpsehit->x, corpsehit->y);
	corpsehit->height >>= 2;
    }
    else
    {
	// Test the fit at the size it will stand at once raised. A corpse
	// crushed to gibs has height and radius 0 (PIT_ChangeSector), so its
	// height times four is not that size.
	fixed_t	height = corpsehit->height;
	fixed_t	radius = corpsehit->radius;

	corpsehit->height = thing->info->height;
	corpsehit->radius = thing->info->radius;
	check = P_CheckPosition (corpsehit, corpsehit->x, corpsehit->y);
	corpsehit->height = height;
	corpsehit->radius = radius;
    }

    if (!check)
	return true;		// doesn't fit here
		
    return false;		// got one, so stop checking
}



//
// A_VileChase
// Check for ressurecting a body
//
void A_VileChase (mobj_t* actor)
{
    int			xl;
    int			xh;
    int			yl;
    int			yh;
    
    int			bx;
    int			by;

    mobjinfo_t*		info;
    mobj_t*		temp;
	
    if (actor->movedir != DI_NODIR)
    {
	// check for corpses to raise
	viletryx =
	    actor->x + actor->info->speed*xspeed[actor->movedir];
	viletryy =
	    actor->y + actor->info->speed*yspeed[actor->movedir];

	xl = (viletryx - bmaporgx - MAXRADIUS*2)>>MAPBLOCKSHIFT;
	xh = (viletryx - bmaporgx + MAXRADIUS*2)>>MAPBLOCKSHIFT;
	yl = (viletryy - bmaporgy - MAXRADIUS*2)>>MAPBLOCKSHIFT;
	yh = (viletryy - bmaporgy + MAXRADIUS*2)>>MAPBLOCKSHIFT;
	
	for (bx=xl ; bx<=xh ; bx++)
	{
	    for (by=yl ; by<=yh ; by++)
	    {
		// Call PIT_VileCheck to check
		// whether object is a corpse
		// that canbe raised.
		if (!P_BlockThingsIterator(bx,by,PIT_VileCheck))
		{
		    // got one! A_FaceTarget turns to actor->target, so lend
		    // it the corpse.
		    temp = actor->target;
		    actor->target = corpsehit;
		    A_FaceTarget (actor);
		    actor->target = temp;
					
		    P_SetMobjState (actor, S_VILE_HEAL1);
		    S_StartSound (corpsehit, sfx_slop);
		    info = corpsehit->info;
		    
		    P_SetMobjState (corpsehit,info->raisestate);
		    // Undo the quarter height P_KillMobj gave the corpse. A
		    // crushed corpse has height and radius 0, and four times 0
		    // raises a ghost nothing can hit or block; a demo keeps that.
		    if (DEMO_KEEPS_1997_RULES)
			corpsehit->height <<= 2;
		    else
		    {
			corpsehit->height = info->height;
			corpsehit->radius = info->radius;
		    }
		    corpsehit->flags = info->flags;
		    corpsehit->health = info->spawnhealth;
		    corpsehit->target = NULL;

		    return;
		}
	    }
	}
    }

    // Return to normal attack.
    A_Chase (actor);
}


//
// A_VileStart
//
void A_VileStart (mobj_t* actor)
{
    S_StartSound (actor, sfx_vilatk);
}


//
// A_Fire
// Keep fire in front of player unless out of sight
//
void A_Fire (mobj_t* actor);

void A_StartFire (mobj_t* actor)
{
    S_StartSound(actor,sfx_flamst);
    A_Fire(actor);
}

void A_FireCrackle (mobj_t* actor)
{
    S_StartSound(actor,sfx_flame);
    A_Fire(actor);
}

void A_Fire (mobj_t* actor)
{
    mobj_t*	dest;
    unsigned	an;
		
    dest = actor->tracer;
    if (!dest)
	return;
		
    // don't move it if the vile lost sight
    if (!P_CheckSight (actor->target, dest) )
	return;

    an = dest->angle >> ANGLETOFINESHIFT;

    P_UnsetThingPosition (actor);
    actor->x = dest->x + FixedMul (24*FRACUNIT, finecosine[an]);
    actor->y = dest->y + FixedMul (24*FRACUNIT, finesine[an]);
    actor->z = dest->z;
    P_SetThingPosition (actor);
}



//
// A_VileTarget
// Spawn the hellfire
//
void A_VileTarget (mobj_t*	actor)
{
    mobj_t*	fog;
	
    if (!actor->target)
	return;

    A_FaceTarget (actor);

    // A demo keeps the 1997 spawn spot, target->x for both x and y; otherwise
    // the fire spawns on the target (history: docs/history/playsim-mobj.md).
    // A_Fire moves it onto the target at once when the vile can see it, so
    // mostly this changes where the fire first appears.
    if (DEMO_KEEPS_1997_RULES)
	fog = P_SpawnMobj (actor->target->x,
			   actor->target->x,
			   actor->target->z, MT_FIRE);
    else
	fog = P_SpawnMobj (actor->target->x,
			   actor->target->y,
			   actor->target->z, MT_FIRE);
    
    actor->tracer = fog;
    fog->target = actor;
    fog->tracer = actor->target;
    A_Fire (fog);
}




//
// A_VileAttack
//
void A_VileAttack (mobj_t* actor)
{	
    mobj_t*	fire;
    int		an;
	
    if (!actor->target)
	return;
    
    A_FaceTarget (actor);

    if (!P_CheckSight (actor, actor->target) )
	return;

    S_StartSound (actor, sfx_barexp);
    P_DamageMobj (actor->target, actor, actor, 20);
    actor->target->momz = 1000*FRACUNIT/actor->target->info->mass;
	
    an = actor->angle >> ANGLETOFINESHIFT;

    fire = actor->tracer;

    if (!fire)
	return;
		
    // move the fire between the vile and the player
    fire->x = actor->target->x - FixedMul (24*FRACUNIT, finecosine[an]);
    fire->y = actor->target->y - FixedMul (24*FRACUNIT, finesine[an]);	
    P_RadiusAttack (fire, actor, 70 );
}




//
// Mancubus attack: A_FatAttack1, 2 and 3 each fire two missiles.
// P_SpawnMissile aims from the positions and ignores the shooter's angle,
// so turning actor->angle turns only the Mancubus; a shot is turned by its
// own mo->angle and P_MissileMomFromAngle. The volleys: straight and
// FATSPREAD left, straight and 2*FATSPREAD right, FATSPREAD/2 either side.
//
#define	FATSPREAD	(ANG90/8)

void A_FatRaise (mobj_t *actor)
{
    A_FaceTarget (actor);
    S_StartSound (actor, sfx_manatk);
}


void A_FatAttack1 (mobj_t* actor)
{
    mobj_t*	mo;
	
    if (!actor->target)	// DOOM-0665: NULL after a save load
	return;

    A_FaceTarget (actor);
    // turns only the Mancubus, not the next shot
    actor->angle += FATSPREAD;
    P_SpawnMissile (actor, actor->target, MT_FATSHOT);

    mo = P_SpawnMissile (actor, actor->target, MT_FATSHOT);
    mo->angle += FATSPREAD;
    P_MissileMomFromAngle (mo);
}

void A_FatAttack2 (mobj_t* actor)
{
    mobj_t*	mo;

    if (!actor->target)	// DOOM-0665: NULL after a save load
	return;

    A_FaceTarget (actor);
    // turns only the Mancubus, not the next shot
    actor->angle -= FATSPREAD;
    P_SpawnMissile (actor, actor->target, MT_FATSHOT);

    mo = P_SpawnMissile (actor, actor->target, MT_FATSHOT);
    mo->angle -= FATSPREAD*2;
    P_MissileMomFromAngle (mo);
}

void A_FatAttack3 (mobj_t*	actor)
{
    mobj_t*	mo;

    if (!actor->target)	// DOOM-0665: NULL after a save load
	return;

    A_FaceTarget (actor);
    
    mo = P_SpawnMissile (actor, actor->target, MT_FATSHOT);
    mo->angle -= FATSPREAD/2;
    P_MissileMomFromAngle (mo);

    mo = P_SpawnMissile (actor, actor->target, MT_FATSHOT);
    mo->angle += FATSPREAD/2;
    P_MissileMomFromAngle (mo);
}


//
// SkullAttack
// Fly at the player like a missile.
//
#define	SKULLSPEED		(20*FRACUNIT)

void A_SkullAttack (mobj_t* actor)
{
    mobj_t*		dest;
    angle_t		an;
    int			dist;

    if (!actor->target)
	return;
		
    dest = actor->target;	
    actor->flags |= MF_SKULLFLY;

    S_StartSound (actor, actor->info->attacksound);
    A_FaceTarget (actor);
    an = actor->angle >> ANGLETOFINESHIFT;
    actor->momx = FixedMul (SKULLSPEED, finecosine[an]);
    actor->momy = FixedMul (SKULLSPEED, finesine[an]);
    dist = P_AproxDistance (dest->x - actor->x, dest->y - actor->y);
    dist = dist / SKULLSPEED;
    
    if (dist < 1)
	dist = 1;
    actor->momz = (dest->z+(dest->height>>1) - actor->z) / dist;
}


//
// P_SkullPathClear
// True when no wall stands between a pain elemental and the spot (x,y,z) it
// spawns a lost soul at. A line blocks when it is one-sided, blocks monsters,
// or its opening cannot take the soul at that height as P_TryMove judges a
// step.
//
static fixed_t	skullfromx;
static fixed_t	skullfromy;
static fixed_t	skulltox;
static fixed_t	skulltoy;
static fixed_t	skullz;
static fixed_t	skullbox[4];

static boolean PIT_SkullPathClear (line_t* ld)
{
    divline_t	path;

    if (skullbox[BOXRIGHT] < ld->bbox[BOXLEFT]
	|| skullbox[BOXLEFT] > ld->bbox[BOXRIGHT]
	|| skullbox[BOXTOP] < ld->bbox[BOXBOTTOM]
	|| skullbox[BOXBOTTOM] > ld->bbox[BOXTOP])
	return true;	// the path's box misses the line

    if (P_PointOnLineSide (skullfromx, skullfromy, ld)
	== P_PointOnLineSide (skulltox, skulltoy, ld))
	return true;	// both ends of the path on one side

    path.x = skullfromx;
    path.y = skullfromy;
    path.dx = skulltox - skullfromx;
    path.dy = skulltoy - skullfromy;
    if (P_PointOnDivlineSide (ld->v1->x, ld->v1->y, &path)
	== P_PointOnDivlineSide (ld->v2->x, ld->v2->y, &path))
	return true;	// the line ends short of the path

    if (!(ld->flags & ML_TWOSIDED)
	|| (ld->flags & (ML_BLOCKING|ML_BLOCKMONSTERS)))
	return false;

    P_LineOpening (ld);
    return opentop - skullz >= mobjinfo[MT_SKULL].height
	&& openbottom - skullz <= 24*FRACUNIT;
}

static boolean
P_SkullPathClear
( mobj_t*	actor,
  fixed_t	x,
  fixed_t	y,
  fixed_t	z )
{
    int		xl;
    int		xh;
    int		yl;
    int		yh;
    int		bx;
    int		by;

    skullfromx = actor->x;
    skullfromy = actor->y;
    skulltox = x;
    skulltoy = y;
    skullz = z;
    skullbox[BOXLEFT] = x < actor->x ? x : actor->x;
    skullbox[BOXRIGHT] = x < actor->x ? actor->x : x;
    skullbox[BOXBOTTOM] = y < actor->y ? y : actor->y;
    skullbox[BOXTOP] = y < actor->y ? actor->y : y;

    xl = (skullbox[BOXLEFT] - bmaporgx)>>MAPBLOCKSHIFT;
    xh = (skullbox[BOXRIGHT] - bmaporgx)>>MAPBLOCKSHIFT;
    yl = (skullbox[BOXBOTTOM] - bmaporgy)>>MAPBLOCKSHIFT;
    yh = (skullbox[BOXTOP] - bmaporgy)>>MAPBLOCKSHIFT;

    validcount++;
    for (bx=xl ; bx<=xh ; bx++)
	for (by=yl ; by<=yh ; by++)
	    if (!P_BlockLinesIterator (bx, by, PIT_SkullPathClear))
		return false;

    return true;
}


//
// A_PainShootSkull
// Spawn a lost soul and launch it at the target
//
void
A_PainShootSkull
( mobj_t*	actor,
  angle_t	angle )
{
    fixed_t	x;
    fixed_t	y;
    fixed_t	z;
    
    mobj_t*	newmobj;
    angle_t	an;
    int		prestep;
    int		count;

    // count total number of skull currently on the level. DOOM-0682: kept
    // as things spawn and go (p_local.h), not counted over every thinker.
    count = p_skullcount;

#ifdef DOOM_DEV
    {
	mobj_t*	m;
	int		walked = 0;

	for (m = P_NextMobj (NULL); m; m = P_NextMobj (m))
	    if (m->type == MT_SKULL)
		walked++;
	if (walked != count)
	    I_Error ("A_PainShootSkull: %d lost souls live, %d counted",
		     walked, count);
    }
#endif

    // if there are already 20 skulls on the level,
    // don't spit another one.
    if (count >= 20)
	return;


    // okay, there's playe for another one
    an = angle >> ANGLETOFINESHIFT;
    
    prestep =
	4*FRACUNIT
	+ 3*(actor->info->radius + mobjinfo[MT_SKULL].radius)/2;
    
    x = actor->x + FixedMul (prestep, finecosine[an]);
    y = actor->y + FixedMul (prestep, finesine[an]);
    z = actor->z + 8*FRACUNIT;

    // P_TryMove below tests only the spot, so a wall thinner than prestep
    // let the soul spawn on its far side; a demo keeps that.
    if (!DEMO_KEEPS_1997_RULES && !P_SkullPathClear (actor, x, y, z))
	return;

    newmobj = P_SpawnMobj (x , y, z, MT_SKULL);

    // Check for movements.
    if (!P_TryMove (newmobj, newmobj->x, newmobj->y))
    {
	// kill it immediately
	P_DamageMobj (newmobj,actor,actor,10000);	
	return;
    }
		
    newmobj->target = actor->target;
    A_SkullAttack (newmobj);
}


//
// A_PainAttack
// Spawn a lost soul and launch it at the target
// 
void A_PainAttack (mobj_t* actor)
{
    if (!actor->target)
	return;

    A_FaceTarget (actor);
    A_PainShootSkull (actor, actor->angle);
}


void A_PainDie (mobj_t* actor)
{
    A_Fall (actor);
    A_PainShootSkull (actor, actor->angle+ANG90);
    A_PainShootSkull (actor, actor->angle+ANG180);
    A_PainShootSkull (actor, actor->angle+ANG270);
}






void A_Scream (mobj_t* actor)
{
    if (actor->info->deathsound)
	P_MonsterSound (actor, actor->info->deathsound);
}


void A_XScream (mobj_t* actor)
{
    S_StartSound (actor, sfx_slop);	
}

void A_Pain (mobj_t* actor)
{
    if (actor->info->painsound)
	S_StartSound (actor, actor->info->painsound);	
}



void A_Fall (mobj_t *actor)
{
    // actor is on ground, it can be walked over
    actor->flags &= ~MF_SOLID;

    // So change this if corpse objects
    // are meant to be obstacles.
}


//
// A_Explode
//
void A_Explode (mobj_t* thingy)
{
    P_RadiusAttack ( thingy, thingy->target, 128 );
}


//
// P_IsLevelBoss
// True when mo's kind is the boss that ends this map: DOOM II's MAP07
// Mancubi and Arachnotrons; the E1M8, E2M8, E3M8, E4M6 and E4M8 bosses;
// anything on map 8 of any other episode.
//
static boolean P_IsLevelBoss (mobj_t* mo)
{
    if ( gamemode == commercial)
    {
	if (gamemap != 7)
	    return false;
		
	if ((mo->type != MT_FATSO)
	    && (mo->type != MT_BABY))
	    return false;
    }
    else
    {
	switch(gameepisode)
	{
	  case 1:
	    if (gamemap != 8)
		return false;

	    if (mo->type != MT_BRUISER)
		return false;
	    break;
	    
	  case 2:
	    if (gamemap != 8)
		return false;

	    if (mo->type != MT_CYBORG)
		return false;
	    break;
	    
	  case 3:
	    if (gamemap != 8)
		return false;
	    
	    if (mo->type != MT_SPIDER)
		return false;
	    
	    break;
	    
	  case 4:
	    switch(gamemap)
	    {
	      case 6:
		if (mo->type != MT_CYBORG)
		    return false;
		break;
		
	      case 8: 
		if (mo->type != MT_SPIDER)
		    return false;
		break;
		
	      default:
		return false;
		break;
	    }
	    break;
	    
	  default:
	    if (gamemap != 8)
		return false;
	    break;
	}
		
    }
    return true;
}


//
// P_BossDeathSpecial
// What the last boss's death does to the map: lower or raise the floors,
// or open the doors, tagged 666 (667 for MAP07's Arachnotrons). False
// where it only ends the level.
//
static boolean P_BossDeathSpecial (mobj_t* mo)
{
    line_t	junk = {0};	// only tag is set below; zero the rest

    if ( gamemode == commercial)
    {
	if (gamemap == 7)
	{
	    if (mo->type == MT_FATSO)
	    {
		junk.tag = 666;
		EV_DoFloor(&junk,lowerFloorToLowest);
		return true;
	    }
	    
	    if (mo->type == MT_BABY)
	    {
		junk.tag = 667;
		EV_DoFloor(&junk,raiseToTexture);
		return true;
	    }
	}
    }
    else
    {
	switch(gameepisode)
	{
	  case 1:
	    junk.tag = 666;
	    EV_DoFloor (&junk, lowerFloorToLowest);
	    return true;
	    break;
	    
	  case 4:
	    switch(gamemap)
	    {
	      case 6:
		junk.tag = 666;
		EV_DoDoor (&junk, blazeOpen);
		return true;
		break;
		
	      case 8:
		junk.tag = 666;
		EV_DoFloor (&junk, lowerFloorToLowest);
		return true;
		break;
	    }
	}
    }
    return false;
}


//
// A_BossDeath
// Possibly trigger special effects
// if on first boss level
//
void A_BossDeath (mobj_t* mo)
{
    mobj_t*	mo2;
    int		i;
		
    if (!P_IsLevelBoss (mo))
	return;
    
    // make sure there is a player alive for victory
    for (i=0 ; i<MAXPLAYERS ; i++)
	if (playeringame[i] && players[i].health > 0)
	    break;
    
    if (i==MAXPLAYERS)
	return;	// no one left alive, so do not end game
    
    // scan the remaining thinkers to see
    // if all bosses are dead
    for (mo2 = P_NextMobj (NULL) ; mo2 ; mo2 = P_NextMobj (mo2))
    {
	if (mo2 != mo
	    && mo2->type == mo->type
	    && mo2->health > 0)
	{
	    // other boss not dead
	    return;
	}
    }
	
    // victory!
    if (P_BossDeathSpecial (mo))
	return;
	
    G_ExitLevel ();
}


void A_Hoof (mobj_t* mo)
{
    S_StartSound (mo, sfx_hoof);
    A_Chase (mo);
}

void A_Metal (mobj_t* mo)
{
    S_StartSound (mo, sfx_metal);
    A_Chase (mo);
}

void A_BabyMetal (mobj_t* mo)
{
    S_StartSound (mo, sfx_bspwlk);
    A_Chase (mo);
}

void
A_OpenShotgun2
( player_t*	player,
  pspdef_t*	psp )
{
    S_StartSound (player->mo, sfx_dbopn);
}

void
A_LoadShotgun2
( player_t*	player,
  pspdef_t*	psp )
{
    S_StartSound (player->mo, sfx_dbload);
}

void
A_ReFire
( player_t*	player,
  pspdef_t*	psp );

void
A_CloseShotgun2
( player_t*	player,
  pspdef_t*	psp )
{
    S_StartSound (player->mo, sfx_dbcls);
    A_ReFire(player,psp);
}



#define MAXBRAINTARGETS	32

mobj_t*		braintargets[MAXBRAINTARGETS];
int		numbraintargets;
int		braintargeton;

// DOOM-0665: the list holds mobj pointers, which die with their level. Vanilla
// filled it only when the boss woke, so a list from an earlier level, or from
// before a save was loaded, named freed mobjs. P_SetupLevel and G_DoLoadGame
// rebuild it too: empty on a new level, the spots again after a load.
void P_FindBrainTargets (void)
{
    mobj_t*	m;
	
    // find all the target spots
    numbraintargets = 0;
    braintargeton = 0;
	
    for (m = P_NextMobj (NULL) ; m ; m = P_NextMobj (m))
    {
	if (m->type == MT_BOSSTARGET )
	{
	    // DOOM-0369: numbraintargets is the next object in memory, so an
	    // overrun corrupts the loop's own bound. Cap the spot list.
	    if (numbraintargets == MAXBRAINTARGETS)
		break;

	    braintargets[numbraintargets] = m;
	    numbraintargets++;
	}
    }
}

void A_BrainAwake (mobj_t* mo)
{
    P_FindBrainTargets ();
    S_StartSound (NULL,sfx_bossit);
}


void A_BrainPain (mobj_t*	mo)
{
    S_StartSound (NULL,sfx_bospn);
}


//
// P_SpawnBrainRocket
// One of the explosions the dying boss brain throws up.
//
static void P_SpawnBrainRocket (fixed_t x, fixed_t y, fixed_t z)
{
    mobj_t*	th;

    th = P_SpawnMobj (x,y,z, MT_ROCKET);
    th->momz = P_Random()*512;

    P_SetMobjState (th, S_BRAINEXPLODE1);

    P_JitterTics (th, 7);
}


void A_BrainScream (mobj_t*	mo)
{
    int		x;
    int		y;
    int		z;
	
    for (x=mo->x - 196*FRACUNIT ; x< mo->x + 320*FRACUNIT ; x+= FRACUNIT*8)
    {
	y = mo->y - 320*FRACUNIT;
	// id added a raw 128 (1/512 of a unit), as in A_BrainExplode; a demo
	// keeps it.
	if (DEMO_KEEPS_1997_RULES)
	    z = 128 + P_Random()*2*FRACUNIT;
	else
	    z = 128*FRACUNIT + P_Random()*2*FRACUNIT;
	P_SpawnBrainRocket (x, y, z);
    }
	
    S_StartSound (NULL,sfx_bosdth);
}



void A_BrainExplode (mobj_t* mo)
{
    int		x;
    int		y;
    int		z;
	
    x = mo->x + P_SubRandom()*2048;
    y = mo->y;
    // A demo keeps the 1997 sum, which adds a raw 128 (a fraction of a unit),
    // not 128 units.
    if (DEMO_KEEPS_1997_RULES)
	z = 128 + P_Random()*2*FRACUNIT;
    else
	z = 128*FRACUNIT + P_Random()*2*FRACUNIT;
    P_SpawnBrainRocket (x, y, z);
}


void A_BrainDie (mobj_t*	mo)
{
    G_ExitLevel ();
}

void A_BrainSpit (mobj_t*	mo)
{
    mobj_t*	targ;
    mobj_t*	newmobj;
    
    static int	easy = 0;
	
    // On sk_baby and sk_easy the shooter spits on every other call. The
    // toggle is static, so its phase carries across levels and is not saved.
    // Demos depend on it, so it stays.
    easy ^= 1;
    if (gameskill <= sk_easy && (!easy))
	return;

    // A map with a boss shooter but no MT_BOSSTARGET spots leaves the list
    // empty, and the % below divides by zero. There is nothing to aim at, so
    // do not spit. The list never names a freed mobj: P_FindBrainTargets
    // runs at every level start and save load.
    if (!numbraintargets)
	return;

    // shoot a cube at current target
    targ = braintargets[braintargeton];
    braintargeton = (braintargeton+1)%numbraintargets;

    // spawn brain missile
    newmobj = P_SpawnMissile (mo, targ, MT_SPAWNSHOT);
    newmobj->target = targ;
    // A cube never attacks, so reactiontime holds its flight instead: the
    // state changes until it reaches targ, counted down by A_SpawnFly.
    newmobj->reactiontime =
	((targ->y - mo->y)/newmobj->momy) / newmobj->state->tics;

    // A target close to the spitter in y gives 0 or less here; A_SpawnFly's
    // countdown then steps past 0 and the cube never arrives. It arrives at
    // its next count instead; a demo keeps id's count.
    if (!DEMO_KEEPS_1997_RULES && newmobj->reactiontime < 1)
	newmobj->reactiontime = 1;

    S_StartSound(NULL, sfx_bospit);
}



void A_SpawnFly (mobj_t* mo);

// travelling cube sound
void A_SpawnSound (mobj_t* mo)	
{
    S_StartSound (mo,sfx_boscub);
    A_SpawnFly(mo);
}

void A_SpawnFly (mobj_t* mo)
{
    mobj_t*	newmobj;
    mobj_t*	fog;
    mobj_t*	targ;
    int		r;
    mobjtype_t	type;
	
    if (--mo->reactiontime)
	return;	// still flying
	
    targ = mo->target;

    // DOOM-0665: a cube loaded from a save has lost its target (p_saveg.c
    // clears it). It has nowhere to spawn, so it vanishes on arrival.
    if (!targ)
    {
	P_RemoveMobj (mo);
	return;
    }

    // First spawn teleport fog.
    fog = P_SpawnMobj (targ->x, targ->y, targ->z, MT_SPAWNFIRE);
    S_StartSound (fog, sfx_telept);

    // Randomly select monster to spawn.
    r = P_Random ();

    // Probability distribution (kind of :),
    // decreasing likelihood.
    if ( r<50 )
	type = MT_TROOP;
    else if (r<90)
	type = MT_SERGEANT;
    else if (r<120)
	type = MT_SHADOWS;
    else if (r<130)
	type = MT_PAIN;
    else if (r<160)
	type = MT_HEAD;
    else if (r<162)
	type = MT_VILE;
    else if (r<172)
	type = MT_UNDEAD;
    else if (r<192)
	type = MT_BABY;
    else if (r<222)
	type = MT_FATSO;
    else if (r<246)
	type = MT_KNIGHT;
    else
	type = MT_BRUISER;		

    newmobj	= P_SpawnMobj (targ->x, targ->y, targ->z, type);
    if (P_LookForPlayers (newmobj, true) )
	P_SetMobjState (newmobj, newmobj->info->seestate);
	
    // telefrag anything in this spot
    P_TeleportMove (newmobj, newmobj->x, newmobj->y);

    // remove self (i.e., cube).
    P_RemoveMobj (mo);
}



void A_PlayerScream (mobj_t* mo)
{
    // Default death sound.
    int		sound = sfx_pldeth;
	
    if ( (gamemode == commercial)
	&& 	(mo->health < -50))
    {
	// IF THE PLAYER DIES
	// LESS THAN -50% WITHOUT GIBBING
	sound = sfx_pdiehi;
    }
    
    S_StartSound (mo, sound);
}
