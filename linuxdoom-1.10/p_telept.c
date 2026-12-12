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
//	Teleportation.
//
//-----------------------------------------------------------------------------

static const char
rcsid[] __attribute__((used)) = "$Id: p_telept.c,v 1.3 1997/01/28 22:08:29 b1 Exp $";



#include <stdlib.h>	// realloc: the destination list (DOOM-0682)

#include "doomdef.h"
#include "i_system.h"

#include "s_sound.h"

#include "p_local.h"


// Data.
#include "sounds.h"

// State.
#include "r_state.h"



//
// DOOM-0682: every live teleport destination, in thinker order. EV_Teleport
// read them by walking every thinker once per tagged sector, which in a
// crowded map is thousands of thinkers per tagged sector. The list is gathered
// again on the first teleport after P_SpawnMobj or P_RemoveMobj touches a
// destination, or the thinker list starts again (P_TeleportMenChanged).
//
static mobj_t**	teleportmen;
static int	numteleportmen;
static int	maxteleportmen;
static boolean	teleportmen_ok;

void P_TeleportMenChanged (void)
{
    teleportmen_ok = false;
}

// The thinker as a live teleport destination, or NULL.
static mobj_t* P_TeleportManOf (thinker_t* th)
{
    if (th->function.acp1 != (actionf_p1)P_MobjThinker)
	return NULL;
    if (((mobj_t*)th)->type != MT_TELEPORTMAN)
	return NULL;
    return (mobj_t*)th;
}

static void P_GatherTeleportMen (void)
{
    thinker_t*	th;
    mobj_t*	m;

    numteleportmen = 0;
    for (th = thinkercap.next; th != &thinkercap; th = th->next)
    {
	if (!(m = P_TeleportManOf (th)))
	    continue;
	if (numteleportmen == maxteleportmen)
	{
	    maxteleportmen = maxteleportmen ? maxteleportmen*2 : 16;
	    teleportmen = realloc (teleportmen,
				   maxteleportmen * sizeof(*teleportmen));
	    if (!teleportmen)
		I_Error ("P_GatherTeleportMen: out of memory");
	}
	teleportmen[numteleportmen++] = m;
    }
    teleportmen_ok = true;
}

#ifdef DOOM_DEV
// A list that missed a change would send a teleport to a freed thing.
static void P_CheckTeleportMen (void)
{
    thinker_t*	th;
    mobj_t*	m;
    int		n = 0;

    for (th = thinkercap.next; th != &thinkercap; th = th->next)
	if ((m = P_TeleportManOf (th)) && (n >= numteleportmen || teleportmen[n++] != m))
	    I_Error ("EV_Teleport: the destination list is stale");
    if (n != numteleportmen)
	I_Error ("EV_Teleport: the destination list is stale");
}
#endif


//
// TELEPORTATION
//
int
EV_Teleport
( line_t*	line,
  int		side,
  mobj_t*	thing )
{
    int		i;
    int		j;
    mobj_t*	m;
    mobj_t*	fog;
    unsigned	an;
    sector_t*	sector;
    fixed_t	oldx;
    fixed_t	oldy;
    fixed_t	oldz;

    // don't teleport missiles
    if (thing->flags & MF_MISSILE)
	return 0;		

    // Don't teleport if hit back of line,
    //  so you can get out of teleporter.
    if (side == 1)		
	return 0;	

    
    if (!teleportmen_ok)
	P_GatherTeleportMen ();
#ifdef DOOM_DEV
    P_CheckTeleportMen ();
#endif

    // The tagged sectors in ascending order, then each one's destinations in
    // thinker order: the order id's two nested scans found them in.
    for (i = P_FindSectorFromLineTag (line, -1);
	 i >= 0;
	 i = P_FindSectorFromLineTag (line, i))
    {
	for (j = 0; j < numteleportmen; j++)
	{
	    m = teleportmen[j];
	    sector = m->subsector->sector;
	    // wrong sector
	    if (sector-sectors != i )
		continue;	

	    oldx = thing->x;
	    oldy = thing->y;
	    oldz = thing->z;
				
	    if (!P_TeleportMove (thing, m->x, m->y))
		return 0;
		
	    thing->z = thing->floorz;  // P_TeleportMove sets floorz, not z
	    if (thing->player)
		thing->player->viewz = thing->z+thing->player->viewheight;
				
	    // spawn teleport fog at source and destination
	    fog = P_SpawnMobj (oldx, oldy, oldz, MT_TFOG);
	    S_StartSound (fog, sfx_telept);
	    an = m->angle >> ANGLETOFINESHIFT;
	    fog = P_SpawnMobj (m->x+20*finecosine[an], m->y+20*finesine[an]
			       , thing->z, MT_TFOG);

	    // and its sound at the destination too
	    S_StartSound (fog, sfx_telept);
		
	    // don't move for a bit
	    if (thing->player)
		thing->reactiontime = 18;	

	    thing->angle = m->angle;
	    thing->momx = thing->momy = thing->momz = 0;
	    return 1;
	}	
    }
    return 0;
}

