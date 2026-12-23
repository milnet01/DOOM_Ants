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
// DESCRIPTION:
//	Play functions, animation, global header.
//
//-----------------------------------------------------------------------------


#ifndef __P_LOCAL__
#define __P_LOCAL__

#ifndef __R_LOCAL__
#include "r_local.h"
#endif

#define FLOATSPEED		(FRACUNIT*4)


#define MAXHEALTH		100
#define VIEWHEIGHT		(41*FRACUNIT)

// The tallest step up a thing can take, and the deepest drop one without
// MF_DROPOFF or MF_FLOAT will stand over.
#define MAXSTEPHEIGHT		(24*FRACUNIT)

// mapblocks are used to check movement
// against lines and things
#define MAPBLOCKUNITS	128
#define MAPBLOCKSIZE	(MAPBLOCKUNITS*FRACUNIT)
#define MAPBLOCKSHIFT	(FRACBITS+7)
#define MAPBTOFRAC		(MAPBLOCKSHIFT-FRACBITS)


// player radius for movement checking
#define PLAYERRADIUS	(16*FRACUNIT)

// MAXRADIUS is for precalculated sector block boxes
// the spider demon is larger,
// but we do not have any moving sectors nearby
#define MAXRADIUS		(32*FRACUNIT)

#define GRAVITY		FRACUNIT
#define MAXMOVE		(30*FRACUNIT)

#define USERANGE		(64*FRACUNIT)
#define MELEERANGE		(64*FRACUNIT)
#define MISSILERANGE	(32*64*FRACUNIT)

// follow a player exlusively for 3 seconds
#define	BASETHRESHOLD	 	100



//
// P_TICK
//

// both the head and tail of the thinker list
extern	thinker_t	thinkercap;	


void P_InitThinkers (void);

// DOOM-0682: kept in step with the thinker list by P_SpawnMobj, P_RemoveMobj,
// P_InitThinkers and the savegame loader. The live lost souls, for
// A_PainShootSkull's limit; and a mark that EV_Teleport's list of teleport
// destinations must be gathered again.
extern int	p_skullcount;
void P_TeleportMenChanged (void);
void P_AddThinker (thinker_t* thinker);
void P_RemoveThinker (thinker_t* thinker);
void P_SweepRemovedMobj (void);	// P_RemoveMobj: a target or the like may name it

// The next mobj in the thinker list after mo, or the first when mo is NULL;
// NULL at the end. Walks every mobj: for (mo = P_NextMobj (NULL); mo;
// mo = P_NextMobj (mo)). The body may remove mo: a removed thinker stays
// linked until P_RunThinkers unlinks it.
mobj_t* P_NextMobj (mobj_t* mo);

#ifdef DOOM_DEV
// DOOM-0294 developer view (make DEV=1 only). P_ForgetPlayerTargets clears every
// monster's player target -- the other half of CF_NOTARGET, which on its own only
// stops NEW acquisition. Defined in p_enemy.c; dev_freezemonsters in p_tick.c.
void P_ForgetPlayerTargets (void);
extern int dev_freezemonsters;
#endif


//
// P_PSPR
//
void P_SetupPsprites (player_t* curplayer);
void P_MovePsprites (player_t* curplayer);
void P_DropWeapon (player_t* player);


//
// P_USER
//
void	P_PlayerThink (player_t* player);


//
// P_MOBJ
//
// A map thing's facing, in degrees, as an engine angle: the eighth of a circle
// it falls in, rounded toward zero. Unsigned, so G_CheckSpot can shift it down
// to an index into the sine table.
static inline angle_t P_MapThingAngle (short degrees)
{
    return (angle_t)ANG45 * (degrees/45);
}

#define ONFLOORZ		MININT
#define ONCEILINGZ		MAXINT

// Length of the item respawn queue. It must be a power of two: the queue
// indices wrap by masking with ITEMQUESIZE-1.
#define ITEMQUESIZE		128

extern mapthing_t	itemrespawnque[ITEMQUESIZE];
extern int		itemrespawntime[ITEMQUESIZE];
extern int		iquehead;
extern int		iquetail;


void P_RespawnSpecials (void);

mobj_t*
P_SpawnMobj
( fixed_t	x,
  fixed_t	y,
  fixed_t	z,
  mobjtype_t	type );

void 	P_RemoveMobj (mobj_t* th);
void	P_JitterTics (mobj_t* mo, int mask);
boolean	P_SetMobjState (mobj_t* mobj, statenum_t state);
void 	P_MobjThinker (mobj_t* mobj);

void	P_SpawnPuff (fixed_t x, fixed_t y, fixed_t z);
void	P_SpawnPuffWithSpark (fixed_t x, fixed_t y, fixed_t z, boolean spark);
void 	P_SpawnBlood (fixed_t x, fixed_t y, fixed_t z, int damage);
mobj_t* P_SpawnMissile (mobj_t* source, mobj_t* dest, mobjtype_t type);
void	P_SpawnPlayerMissile (mobj_t* source, mobjtype_t type);

// Points a missile's horizontal momentum along its angle, at its own speed.
static inline void P_MissileMomFromAngle (mobj_t* mo)
{
    unsigned	an = mo->angle >> ANGLETOFINESHIFT;

    mo->momx = FixedMul (mo->info->speed, finecosine[an]);
    mo->momy = FixedMul (mo->info->speed, finesine[an]);
}


//
// P_ENEMY
//
void P_NoiseAlert (mobj_t* target, mobj_t* emmiter);

// DOOM-0665: rebuild the boss shooter's target list from the live thinkers.
void P_FindBrainTargets (void);


//
// P_MAPUTL
//
typedef struct
{
    fixed_t	x;
    fixed_t	y;
    fixed_t	dx;
    fixed_t	dy;
    
} divline_t;

typedef struct
{
    fixed_t	frac;		// along trace line
    boolean	isaline;
    union {
	mobj_t*	thing;
	line_t*	line;
    }			d;
} intercept_t;

#define FIRSTINTERCEPTS	128	// the list's first size; it grows (DOOM-0522)

extern intercept_t*	intercept_p;

typedef boolean (*traverser_t) (intercept_t *in);

fixed_t P_AproxDistance (fixed_t dx, fixed_t dy);

// How many tics something at this speed takes to cross the flat distance from
// one mobj to another, at least 1. The missiles and the lost soul's charge
// divide their height difference by it to aim up or down.
static inline int P_FlightTics (mobj_t* from, mobj_t* to, fixed_t speed)
{
    int		dist;

    dist = P_AproxDistance (to->x - from->x, to->y - from->y);
    dist = dist / speed;

    if (dist < 1)
	dist = 1;

    return dist;
}
int 	P_PointOnLineSide (fixed_t x, fixed_t y, line_t* line);
int 	P_PointOnDivlineSide (fixed_t x, fixed_t y, divline_t* line);
void 	P_MakeDivline (line_t* li, divline_t* dl);
fixed_t P_InterceptVector (divline_t* v2, divline_t* v1);
int 	P_BoxOnLineSide (fixed_t* tmbox, line_t* ld);

extern fixed_t		opentop;
extern fixed_t 		openbottom;
extern fixed_t		openrange;
extern fixed_t		lowfloor;

void 	P_LineOpening (line_t* linedef);

boolean P_BlockLinesIterator (int x, int y, boolean(*func)(line_t*) );
boolean P_BlockThingsIterator (int x, int y, boolean(*func)(mobj_t*) );

#define PT_ADDLINES		1
#define PT_ADDTHINGS	2
#define PT_EARLYOUT		4

extern divline_t	trace;

boolean
P_PathTraverse
( fixed_t	x1,
  fixed_t	y1,
  fixed_t	x2,
  fixed_t	y2,
  int		flags,
  boolean	(*trav) (intercept_t *));

void P_UnsetThingPosition (mobj_t* thing);
void P_SetThingPosition (mobj_t* thing);


//
// P_MAP
//

// If "floatok" true, move would be ok
// if within "tmfloorz - tmceilingz".
extern boolean		floatok;
extern fixed_t		tmfloorz;
extern fixed_t		tmceilingz;


extern	line_t*		ceilingline;

// The special lines a P_TryMove crossed, kept until the move is proven
// valid; P_Move also reads them to open doors for monsters.
#define MAXSPECIALCROSS		8
extern line_t*		spechit[MAXSPECIALCROSS];
extern int		numspechit;

boolean P_CheckPosition (mobj_t *thing, fixed_t x, fixed_t y);
boolean P_TryMove (mobj_t* thing, fixed_t x, fixed_t y);
boolean P_TeleportMove (mobj_t* thing, fixed_t x, fixed_t y);
void	P_SlideMove (mobj_t* mo);
boolean P_CheckSight (mobj_t* t1, mobj_t* t2);
// DOOM-0011 L3: the same BSP walk with both ends as world coordinates and no REJECT
// pass, for callers that have points rather than objects (the fog-light bake).
boolean P_CheckSightTrace (fixed_t x1, fixed_t y1, fixed_t z1,
			   fixed_t x2, fixed_t y2, fixed_t zBot, fixed_t zTop);
void 	P_UseLines (player_t* player);

// Would this corpse fit at x,y at the size it has when alive? Crushing one to
// gibs leaves it radius and height 0 (PIT_ChangeSector), and a dead one is
// shorter. The corpse keeps the size it has.
static inline boolean P_CorpseFitsAlive (mobj_t* corpse, fixed_t x, fixed_t y)
{
    fixed_t	height = corpse->height;
    fixed_t	radius = corpse->radius;
    boolean	fits;

    corpse->height = corpse->info->height;
    corpse->radius = corpse->info->radius;
    fits = P_CheckPosition (corpse, x, y);
    corpse->height = height;
    corpse->radius = radius;
    return fits;
}

boolean P_ChangeSector (sector_t* sector, boolean crunch);

extern mobj_t*	linetarget;	// who got hit (or NULL)

fixed_t
P_AimLineAttack
( mobj_t*	t1,
  angle_t	angle,
  fixed_t	distance );

void
P_LineAttack
( mobj_t*	t1,
  angle_t	angle,
  fixed_t	distance,
  fixed_t	slope,
  int		damage );

void
P_RadiusAttack
( mobj_t*	spot,
  mobj_t*	source,
  int		damage );



//
// P_SETUP
//
extern byte*		rejectmatrix;	// for fast sight rejection
extern short*		blockmaplump;	// offsets in blockmap are from here
extern short*		blockmap;
extern int		blockmapsize;	// shorts in the BLOCKMAP lump (DOOM-0370)
extern int		bmapwidth;
extern int		bmapheight;	// in mapblocks
extern fixed_t		bmaporgx;
extern fixed_t		bmaporgy;	// origin of block map
extern mobj_t**		blocklinks;	// for thing chains



//
// P_INTER
//
extern int		maxammo[NUMAMMO];
extern int		clipammo[NUMAMMO];

void
P_TouchSpecialThing
( mobj_t*	special,
  mobj_t*	toucher );

void
P_DamageMobj
( mobj_t*	target,
  mobj_t*	inflictor,
  mobj_t*	source,
  int		damage );


//
// P_SPEC
//
#include "p_spec.h"


#endif	// __P_LOCAL__
//-----------------------------------------------------------------------------
//
// $Log:$
//
//-----------------------------------------------------------------------------


