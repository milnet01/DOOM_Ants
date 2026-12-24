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
//	Plats (i.e. elevator platforms) code, raising/lowering.
//
//-----------------------------------------------------------------------------

static const char
rcsid[] __attribute__((used)) = "$Id: p_plats.c,v 1.5 1997/02/03 22:45:12 b1 Exp $";


#include "i_system.h"
#include "z_zone.h"
#include "m_random.h"

#include "doomdef.h"
#include "p_local.h"

#include "s_sound.h"
#include "grow_list.h"

// State.
#include "doomstat.h"
#include "r_state.h"

// Data.
#include "sounds.h"


// Every lift that moves, waits or is stopped; NULL marks a free slot. A new
// lift takes the first free one, the order demos were made with.
static plat_t**	activeplats;
static int	numplatslots;


// The first free slot, or numplatslots when none is.
static int P_FirstFreePlatSlot (void)
{
    int		i;

    for (i = 0;i < numplatslots;i++)
	if (activeplats[i] == NULL)
	    break;
    return i;
}

// Forget every lift: a new level starts.
void P_ClearActivePlats (void)
{
    int		i;

    for (i = 0;i < numplatslots;i++)
	activeplats[i] = NULL;
}

// Is this thinker a lift, moving or stopped? A stopped one has no function to
// tell it by.
boolean P_IsActivePlat (const void* thinker)
{
    int		i;

    for (i = 0;i < numplatslots;i++)
	if (thinker && activeplats[i] == thinker)
	    return true;
    return false;
}



//
// Move a plat up and down
//
void T_PlatRaise(plat_t* plat)
{
    result_e	res;
	
    switch(plat->status)
    {
      case up:
	res = T_MovePlane(plat->sector,
			  plat->speed,
			  plat->high,
			  plat->crush,PLANE_FLOOR,1);
					
	if (plat->type == raiseAndChange
	    || plat->type == raiseToNearestAndChange)
	{
	    if (!(leveltime&7))
		S_StartSound((mobj_t *)&plat->sector->soundorg,
			     sfx_stnmov);
	}
	
				
	// Every plat EV_DoPlat makes has crush false, so one that reports
	// crushed always turns back. The field stays: plat_t is saved whole.
	if (res == crushed && (!plat->crush))
	{
	    plat->count = plat->wait;
	    plat->status = down;
	    S_StartSound((mobj_t *)&plat->sector->soundorg,
			 sfx_pstart);
	}
	else
	{
	    if (res == pastdest)
	    {
		plat->count = plat->wait;
		plat->status = waiting;
		S_StartSound((mobj_t *)&plat->sector->soundorg,
			     sfx_pstop);

		switch(plat->type)
		{
		  case blazeDWUS:
		  case downWaitUpStay:
		  case raiseAndChange:
		  case raiseToNearestAndChange:
		    P_RemoveActivePlat(plat);
		    break;
		    
		  default:
		    break;
		}
	    }
	}
	break;
	
      case	down:
	res = T_MovePlane(plat->sector,plat->speed,plat->low,false,PLANE_FLOOR,-1);

	if (res == pastdest)
	{
	    plat->count = plat->wait;
	    plat->status = waiting;
	    S_StartSound((mobj_t *)&plat->sector->soundorg,sfx_pstop);
	}
	break;
	
      case	waiting:
	// The "and change" types enter waiting with count 0, so play tests
	// <= 0. A demo keeps id's == 0, which counts past it and leaves the
	// lift waiting.
	if (DEMO_KEEPS_1997_RULES ? !--plat->count : --plat->count <= 0)
	{
	    if (plat->sector->floorheight == plat->low)
		plat->status = up;
	    else
		plat->status = down;
	    S_StartSound((mobj_t *)&plat->sector->soundorg,sfx_pstart);
	}
	break;
      case	in_stasis:
	break;
    }
}


//
// Do Platforms
//  "amount" is only used for SOME platforms.
//
int
EV_DoPlat
( line_t*	line,
  plattype_e	type,
  int		amount )
{
    plat_t*	plat;
    int		secnum;
    int		rtn;
    sector_t*	sec;
	
    secnum = -1;
    rtn = 0;

    
    //	Activate all <type> plats that are in_stasis
    switch(type)
    {
      case perpetualRaise:
	P_ActivatePlatsInStasis(line->tag);
	break;
	
      default:
	break;
    }
	
    while ((secnum = P_FindIdleSectorFromLineTag(line,secnum)) >= 0)
    {
	sec = &sectors[secnum];

	// How many sectors one tag starts is WAD data, so play takes them all.
	// id's game quit past MAXPLATS. A demo made here leaves the rest
	// still, checked before anything about the sector or the random number
	// sequence changes.
	if (DEMO_KEEPS_1997_RULES && P_FirstFreePlatSlot () >= MAXPLATS)
	{
	    fprintf (stderr, "EV_DoPlat: no free plat slot, lift declined\n");
	    break;
	}
	
	// Find lowest & highest floors around sector
	rtn = 1;
	plat = P_SpawnSectorThinker (sizeof(*plat), sec, (actionf_p1) T_PlatRaise);
	plat->type = type;
	plat->sector = sec;
	plat->crush = false;
	plat->tag = line->tag;
	
	switch(type)
	{
	  case raiseToNearestAndChange:
	  case raiseAndChange:
	    plat->speed = PLATSPEED/2;
	    // DOOM-0398: neither "and change" type set low, and Z_Malloc does
	    // not zero. T_PlatRaise's crushed path switches status to down,
	    // which moves the plane toward low -- a garbage height. The plat
	    // starts here, so here is where a retreat belongs.
	    plat->low = sec->floorheight;
	    // Defence in depth: P_LoadLineDefs refuses a linedef with no front
	    // sidedef, so frontsector is always set.
	    if (line->frontsector)
		sec->floorpic = line->frontsector->floorpic;
	    if (type == raiseToNearestAndChange)
	    {
		plat->high = P_FindNextHighestFloor(sec,sec->floorheight);
		// NO MORE DAMAGE, IF APPLICABLE
		sec->special = 0;
	    }
	    else
		plat->high = sec->floorheight + amount*FRACUNIT;
	    plat->wait = 0;
	    plat->status = up;

	    S_StartSound((mobj_t *)&sec->soundorg,sfx_stnmov);
	    break;
	    
	  case downWaitUpStay:
	  case blazeDWUS:
	    plat->speed = PLATSPEED * (type == blazeDWUS ? 8 : 4);
	    plat->low = P_FindLowestFloorSurrounding(sec);

	    if (plat->low > sec->floorheight)
		plat->low = sec->floorheight;

	    plat->high = sec->floorheight;
	    plat->wait = TICRATE*PLATWAIT;
	    plat->status = down;
	    S_StartSound((mobj_t *)&sec->soundorg,sfx_pstart);
	    break;
	    
	  case perpetualRaise:
	    plat->speed = PLATSPEED;
	    plat->low = P_FindLowestFloorSurrounding(sec);

	    if (plat->low > sec->floorheight)
		plat->low = sec->floorheight;

	    plat->high = P_FindHighestFloorSurrounding(sec);

	    if (plat->high < sec->floorheight)
		plat->high = sec->floorheight;

	    plat->wait = TICRATE*PLATWAIT;
	    // Starts up or down at random: this relies on plat_e's up == 0 and
	    // down == 1, and demos need its one random draw.
	    plat->status = P_Random()&1;

	    S_StartSound((mobj_t *)&sec->soundorg,sfx_pstart);
	    break;
	}
	P_AddActivePlat(plat);
    }
    return rtn;
}



void P_ActivatePlatsInStasis(int tag)
{
    int		i;
	
    for (i = 0;i < numplatslots;i++)
	if (activeplats[i]
	    && (activeplats[i])->tag == tag
	    && (activeplats[i])->status == in_stasis)
	{
	    (activeplats[i])->status = (activeplats[i])->oldstatus;
	    (activeplats[i])->thinker.function.acp1
	      = (actionf_p1) T_PlatRaise;
	}
}

void EV_StopPlat(line_t* line)
{
    int		j;
	
    for (j = 0;j < numplatslots;j++)
	if (activeplats[j]
	    && ((activeplats[j])->status != in_stasis)
	    && ((activeplats[j])->tag == line->tag))
	{
	    (activeplats[j])->oldstatus = (activeplats[j])->status;
	    (activeplats[j])->status = in_stasis;
	    // Frozen the way EV_CeilingCrushStop freezes a ceiling: a NULL
	    // function, kept in activeplats for P_ActivatePlatsInStasis.
	    (activeplats[j])->thinker.function.acv = (actionf_v)NULL;
	}
}

void P_AddActivePlat(plat_t* plat)
{
    int		slot = P_FirstFreePlatSlot ();

    if (slot == numplatslots)
	activeplats = (plat_t **)GrowList (activeplats, &numplatslots,
					   sizeof(*activeplats));
    activeplats[slot] = plat;
}

void P_RemoveActivePlat(plat_t* plat)
{
    int		i;
    for (i = 0;i < numplatslots;i++)
	if (plat == activeplats[i])
	{
	    (activeplats[i])->sector->specialdata = NULL;
	    P_RemoveThinker(&(activeplats[i])->thinker);
	    activeplats[i] = NULL;
	    
	    return;
	}
    I_Error ("P_RemoveActivePlat: can't find plat!");
}
