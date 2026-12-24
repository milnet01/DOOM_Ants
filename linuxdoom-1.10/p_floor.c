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
//	Floors, stairs, and T_MovePlane, the plane mover that ceilings,
//	doors and plats also use.
//
//-----------------------------------------------------------------------------

static const char
rcsid[] __attribute__((used)) = "$Id: p_floor.c,v 1.4 1997/02/03 16:47:54 b1 Exp $";


#include <stdint.h>

#include "z_zone.h"
#include "doomdef.h"
#include "p_local.h"

#include "s_sound.h"

// State.
#include "doomstat.h"
#include "r_state.h"
// Data.
#include "sounds.h"


//
// FLOORS
//

//
// Move a plane (floor or ceiling) and check for crushing.
// The four branches below look alike but differ on purpose, and demos depend
// on every difference:
//  - A move that reaches dest snaps to it. If that squeezes a thing the plane
//    goes back, but the result is still pastdest, not crushed.
//  - A floor going down that squeezes a thing goes back: crushed.
//  - A floor going up or a ceiling going down that squeezes a thing goes back
//    unless crush is set; then it stays, and keeps crushing: crushed either way.
//  - A ceiling going up never goes back: opening space squeezes nothing.
//
result_e
T_MovePlane
( sector_t*	sector,
  fixed_t	speed,
  fixed_t	dest,
  boolean	crush,
  plane_e	floorOrCeiling,
  int		direction )
{
    boolean	blocked;	// a thing no longer fits
    fixed_t	lastpos;
	
    switch(floorOrCeiling)
    {
      case PLANE_FLOOR:
	// FLOOR
	switch(direction)
	{
	  case -1:
	    // DOWN
	    if (sector->floorheight - speed < dest)
	    {
		lastpos = sector->floorheight;
		sector->floorheight = dest;
		blocked = P_ChangeSector(sector,crush);
		if (blocked == true)
		{
		    sector->floorheight =lastpos;
		    P_ChangeSector(sector,crush);
		}
		return pastdest;
	    }
	    else
	    {
		lastpos = sector->floorheight;
		sector->floorheight -= speed;
		blocked = P_ChangeSector(sector,crush);
		if (blocked == true)
		{
		    sector->floorheight = lastpos;
		    P_ChangeSector(sector,crush);
		    return crushed;
		}
	    }
	    break;
						
	  case 1:
	    // UP
	    if (sector->floorheight + speed > dest)
	    {
		lastpos = sector->floorheight;
		sector->floorheight = dest;
		blocked = P_ChangeSector(sector,crush);
		if (blocked == true)
		{
		    sector->floorheight = lastpos;
		    P_ChangeSector(sector,crush);
		}
		return pastdest;
	    }
	    else
	    {
		// COULD GET CRUSHED
		lastpos = sector->floorheight;
		sector->floorheight += speed;
		blocked = P_ChangeSector(sector,crush);
		if (blocked == true)
		{
		    if (crush == true)
			return crushed;
		    sector->floorheight = lastpos;
		    P_ChangeSector(sector,crush);
		    return crushed;
		}
	    }
	    break;
	}
	break;
									
      case PLANE_CEILING:
	// CEILING
	switch(direction)
	{
	  case -1:
	    // DOWN
	    if (sector->ceilingheight - speed < dest)
	    {
		lastpos = sector->ceilingheight;
		sector->ceilingheight = dest;
		blocked = P_ChangeSector(sector,crush);

		if (blocked == true)
		{
		    sector->ceilingheight = lastpos;
		    P_ChangeSector(sector,crush);
		}
		return pastdest;
	    }
	    else
	    {
		// COULD GET CRUSHED
		lastpos = sector->ceilingheight;
		sector->ceilingheight -= speed;
		blocked = P_ChangeSector(sector,crush);

		if (blocked == true)
		{
		    if (crush == true)
			return crushed;
		    sector->ceilingheight = lastpos;
		    P_ChangeSector(sector,crush);
		    return crushed;
		}
	    }
	    break;
						
	  case 1:
	    // UP
	    // A door in a room with no neighbour heads for nearly the highest
	    // height an int holds, and a fast one's last sum wraps: id's
	    // ceiling jumped to the lowest height, which demos keep.
	    if ((DEMO_KEEPS_1997_RULES ? sector->ceilingheight + speed
				       : (int64_t)sector->ceilingheight + speed) > dest)
	    {
		lastpos = sector->ceilingheight;
		sector->ceilingheight = dest;
		blocked = P_ChangeSector(sector,crush);
		if (blocked == true)
		{
		    sector->ceilingheight = lastpos;
		    P_ChangeSector(sector,crush);
		}
		return pastdest;
	    }
	    else
	    {
		sector->ceilingheight += speed;
		P_ChangeSector(sector,crush);
	    }
	    break;
	}
	break;
		
    }
    return ok;
}


//
// MOVE A FLOOR TO IT'S DESTINATION (UP OR DOWN)
//
void T_MoveFloor(floormove_t* floor)
{
    result_e	res;
	
    res = T_MovePlane(floor->sector,
		      floor->speed,
		      floor->floordestheight,
		      floor->crush,PLANE_FLOOR,floor->direction);
    
    if (!(leveltime&7))
	S_StartSound((mobj_t *)&floor->sector->soundorg,
		     sfx_stnmov);
    
    if (res == pastdest)
    {
	floor->sector->specialdata = NULL;

	if (floor->direction == 1)
	{
	    switch(floor->type)
	    {
	      case donutRaise:
		floor->sector->special = floor->newspecial;
		floor->sector->floorpic = floor->texture;
		break;
	      default:
		break;
	    }
	}
	else if (floor->direction == -1)
	{
	    switch(floor->type)
	    {
	      case lowerAndChange:
		floor->sector->special = floor->newspecial;
		floor->sector->floorpic = floor->texture;
		break;
	      default:
		break;
	    }
	}
	P_RemoveThinker(&floor->thinker);

	S_StartSound((mobj_t *)&floor->sector->soundorg,
		     sfx_pstop);
    }

}

//
// HANDLE FLOOR TYPES
//
int
EV_DoFloor
( line_t*	line,
  floor_e	floortype )
{
    int			secnum;
    int			rtn;
    int			i;
    sector_t*		sec;
    sector_t*		other;	// DOOM-0665: lowerAndChange's neighbour
    int			linebound;	// lowerAndChange's loop bound
    floormove_t*	floor;

    secnum = -1;
    rtn = 0;
    while ((secnum = P_FindIdleSectorFromLineTag(line,secnum)) >= 0)
    {
	sec = &sectors[secnum];
	
	// new floor thinker
	rtn = 1;
	floor = P_SpawnSectorThinker (sizeof(*floor), sec, (actionf_p1) T_MoveFloor);
	floor->sector = sec;
	floor->type = floortype;
	floor->crush = false;

	switch(floortype)
	{
	  case lowerFloor:
	    floor->direction = -1;
	    floor->speed = FLOORSPEED;
	    floor->floordestheight = 
		P_FindHighestFloorSurrounding(sec);
	    break;

	  case lowerFloorToLowest:
	    floor->direction = -1;
	    floor->speed = FLOORSPEED;
	    floor->floordestheight = 
		P_FindLowestFloorSurrounding(sec);
	    break;

	  case turboLower:
	    floor->direction = -1;
	    floor->speed = FLOORSPEED * 4;
	    floor->floordestheight = 
		P_FindHighestFloorSurrounding(sec);
	    if (floor->floordestheight != sec->floorheight)
		floor->floordestheight += 8*FRACUNIT;
	    break;

	  case raiseFloorCrush:
	    floor->crush = true;
	    // fall through: it rises like raiseFloor, 8 units short
	  case raiseFloor:
	    floor->direction = 1;
	    floor->speed = FLOORSPEED;
	    floor->floordestheight = 
		P_FindLowestCeilingSurrounding(sec);
	    if (floor->floordestheight > sec->ceilingheight)
		floor->floordestheight = sec->ceilingheight;
	    floor->floordestheight -= (8*FRACUNIT)*
		(floortype == raiseFloorCrush);
	    break;

	  case raiseFloorTurbo:
	    floor->direction = 1;
	    floor->speed = FLOORSPEED*4;
	    floor->floordestheight = 
		P_FindNextHighestFloor(sec,sec->floorheight);
	    break;

	  case raiseFloorToNearest:
	    floor->direction = 1;
	    floor->speed = FLOORSPEED;
	    floor->floordestheight = 
		P_FindNextHighestFloor(sec,sec->floorheight);
	    break;

	  case raiseFloor24:
	    floor->direction = 1;
	    floor->speed = FLOORSPEED;
	    floor->floordestheight = floor->sector->floorheight +
		24 * FRACUNIT;
	    break;
	  case raiseFloor512:
	    floor->direction = 1;
	    floor->speed = FLOORSPEED;
	    floor->floordestheight = floor->sector->floorheight +
		512 * FRACUNIT;
	    break;

	  case raiseFloor24AndChange:
	    floor->direction = 1;
	    floor->speed = FLOORSPEED;
	    floor->floordestheight = floor->sector->floorheight +
		24 * FRACUNIT;
	    sec->floorpic = line->frontsector->floorpic;
	    sec->special = line->frontsector->special;
	    break;

	  case raiseToTexture:
	  {
	      int	minsize = MAXINT;
	      side_t*	side;
				
	      floor->direction = 1;
	      floor->speed = FLOORSPEED;
	      for (i = 0; i < sec->linecount; i++)
	      {
		  if (twoSided (secnum, i) )
		  {
		      side = getSide(secnum,i,0);
		      if (side->bottomtexture >= 0)
			  if (textureheight[side->bottomtexture] < 
			      minsize)
			      minsize = 
				  textureheight[side->bottomtexture];
		      side = getSide(secnum,i,1);
		      if (side->bottomtexture >= 0)
			  if (textureheight[side->bottomtexture] < 
			      minsize)
			      minsize = 
				  textureheight[side->bottomtexture];
		  }
	      }
	      // No two-sided line leaves minsize at MAXINT, and the sum wraps:
	      // id's floor jumped to a far height, which demos keep. Normal
	      // play leaves the floor where it is.
	      if (minsize == MAXINT && !DEMO_KEEPS_1997_RULES)
		  minsize = 0;
	      floor->floordestheight =
		  floor->sector->floorheight + minsize;
	  }
	  break;
	  
	  case lowerAndChange:
	    floor->direction = -1;
	    floor->speed = FLOORSPEED;
	    floor->floordestheight = 
		P_FindLowestFloorSurrounding(sec);
	    floor->texture = sec->floorpic;
	    // Texture and newspecial are copied into the sector together when
	    // the move finishes. Seed both from the sector: the loop below
	    // overwrites both, or neither when no neighbour is at the
	    // destination height.
	    floor->newspecial = sec->special;

	    // The neighbour is `other`, so `sec` and its lines stay put. A
	    // demo keeps id's 1997 rule, which takes the loop bound from the
	    // neighbour. Past this sector's own lines that reads on into the
	    // next sectors': P_GroupLines lays them all in one buffer, in
	    // sector order, whose end is the only cap.
	    linebound = sec->linecount;
	    for (i = 0; i < linebound; i++)
	    {
		if ( twoSided(secnum, i) )
		{
		    if (getSide(secnum,i,0)->sector-sectors == secnum)
			other = getSector(secnum,i,1);
		    else
			other = getSector(secnum,i,0);

		    if (DEMO_KEEPS_1997_RULES)
		    {
			const sector_t*	last = &sectors[numsectors-1];
			int		left = last->lines + last->linecount
					       - sec->lines;

			linebound = other->linecount < left
				    ? other->linecount : left;
		    }

		    if (other->floorheight == floor->floordestheight)
		    {
			floor->texture = other->floorpic;
			floor->newspecial = other->special;
			break;
		    }
		}
	    }
	    break;

	  default:
	    // A type with no case here would leave T_MoveFloor no direction,
	    // speed or destination, so undo the spawn (history:
	    // docs/history/playsim-movers.md).
	    sec->specialdata = NULL;
	    P_RemoveThinker (&floor->thinker);
	    break;
	}
    }
    return rtn;
}




//
// BUILD A STAIRCASE!
//
int
EV_BuildStairs
( line_t*	line,
  stair_e	type )
{
    int			secnum;
    int			height;
    int			i;
    int			newsecnum;
    int			texture;
    int			ok;
    int			rtn;
    
    sector_t*		sec;
    sector_t*		tsec;

    floormove_t*	floor;
    
    fixed_t		stairsize;
    fixed_t		speed;

    secnum = -1;
    rtn = 0;
    while ((secnum = P_FindIdleSectorFromLineTag(line,secnum)) >= 0)
    {
	sec = &sectors[secnum];
	
	// new floor thinker
	rtn = 1;
	floor = P_SpawnSectorThinker (sizeof(*floor), sec, (actionf_p1) T_MoveFloor);
	// A stair step has no floor_e of its own: type stays zeroed, which
	// reads as lowerFloor on a rising floor. Do not test it for stairs.
	floor->direction = 1;
	floor->sector = sec;
	// Both stair_e cases set these, but the switch has no default, so
	// -O2's -Wmaybe-uninitialized cannot see it and warns without this.
	speed = 0; stairsize = 0;
	switch(type)
	{
	  case build8:
	    speed = FLOORSPEED/4;
	    stairsize = 8*FRACUNIT;
	    break;
	  case turbo16:
	    speed = FLOORSPEED*4;
	    stairsize = 16*FRACUNIT;
	    break;
	}
	floor->speed = speed;
	height = sec->floorheight + stairsize;
	floor->floordestheight = height;
		
	texture = sec->floorpic;
	
	// Find next sector to raise
	// 1.	Find 2-sided line with same sector side[0]
	// 2.	Other side is the next sector to raise
	do
	{
	    ok = 0;
	    for (i = 0;i < sec->linecount;i++)
	    {
		if ( !P_LineTwoSided(sec->lines[i]) )
		    continue;
					
		tsec = (sec->lines[i])->frontsector;
		newsecnum = tsec-sectors;
		
		if (secnum != newsecnum)
		    continue;

		tsec = (sec->lines[i])->backsector;
		newsecnum = tsec - sectors;

		if (tsec->floorpic != texture)
		    continue;
					
		height += stairsize;

		if (tsec->specialdata)
		    continue;
					
		sec = tsec;
		// This is also the outer search's cursor, so after a staircase
		// the next tagged sector is sought from its last step, not from
		// the tagged one. Which stairs get built depends on it; keep it.
		secnum = newsecnum;
		floor = P_SpawnSectorThinker (sizeof(*floor), sec, (actionf_p1) T_MoveFloor);
		floor->direction = 1;
		floor->sector = sec;
		floor->speed = speed;
		floor->floordestheight = height;
		ok = 1;
		break;
	    }
	} while(ok);
    }
    return rtn;
}

