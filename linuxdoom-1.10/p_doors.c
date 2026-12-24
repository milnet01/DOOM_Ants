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
// DESCRIPTION: Door animation code (opening/closing)
//
//-----------------------------------------------------------------------------

static const char
rcsid[] __attribute__((used)) = "$Id: p_doors.c,v 1.4 1997/02/03 16:47:53 b1 Exp $";


#include "z_zone.h"
#include "doomdef.h"
#include "p_local.h"

#include "s_sound.h"


// State.
#include "doomstat.h"
#include "r_state.h"

// Data.
#include "dstrings.h"
#include "sounds.h"

//
// VERTICAL DOORS
//

//
// T_VerticalDoor
//
void T_VerticalDoor (vldoor_t* door)
{
    result_e	res;
	
    switch(door->direction)
    {
      case 0:
	// WAITING
	if (!--door->topcountdown)
	{
	    switch(door->type)
	    {
	      case blazeRaise:
		door->direction = -1; // time to go back down
		S_StartSound((mobj_t *)&door->sector->soundorg,
			     sfx_bdcls);
		break;
		
	      case normal:
		door->direction = -1; // time to go back down
		S_StartSound((mobj_t *)&door->sector->soundorg,
			     sfx_dorcls);
		break;
		
	      case close30ThenOpen:
		door->direction = 1;
		S_StartSound((mobj_t *)&door->sector->soundorg,
			     sfx_doropn);
		break;
		
	      default:
		break;
	    }
	}
	break;
	
      case 2:
	//  INITIAL WAIT
	if (!--door->topcountdown)
	{
	    switch(door->type)
	    {
	      case raiseIn5Mins:
		door->direction = 1;
		door->type = normal;
		S_StartSound((mobj_t *)&door->sector->soundorg,
			     sfx_doropn);
		break;
		
	      default:
		break;
	    }
	}
	break;
	
      case -1:
	// DOWN
	res = T_MovePlane(door->sector,
			  door->speed,
			  door->sector->floorheight,
			  false,PLANE_CEILING,door->direction);
	if (res == pastdest)
	{
	    switch(door->type)
	    {
	      case blazeRaise:
	      case blazeClose:
		door->sector->specialdata = NULL;
		P_RemoveThinker (&door->thinker);  // unlink and free
		S_StartSound((mobj_t *)&door->sector->soundorg,
			     sfx_bdcls);
		break;
		
	      case normal:
	      case closeDoor:
		door->sector->specialdata = NULL;
		P_RemoveThinker (&door->thinker);  // unlink and free
		break;
		
	      case close30ThenOpen:
		door->direction = 0;
		door->topcountdown = 30*TICRATE;
		break;
		
	      default:
		break;
	    }
	}
	else if (res == crushed)
	{
	    switch(door->type)
	    {
	      case blazeClose:
	      case closeDoor:		// DO NOT GO BACK UP!
		break;
		
	      default:
		door->direction = 1;
		S_StartSound((mobj_t *)&door->sector->soundorg,
			     sfx_doropn);
		break;
	    }
	}
	break;
	
      case 1:
	// UP
	res = T_MovePlane(door->sector,
			  door->speed,
			  door->topheight,
			  false,PLANE_CEILING,door->direction);
	
	if (res == pastdest)
	{
	    switch(door->type)
	    {
	      case blazeRaise:
	      case normal:
		door->direction = 0; // wait at top
		door->topcountdown = door->topwait;
		break;
		
	      case close30ThenOpen:
	      case blazeOpen:
	      case openDoor:
		door->sector->specialdata = NULL;
		P_RemoveThinker (&door->thinker);  // unlink and free
		break;
		
	      default:
		break;
	    }
	}
	break;
    }
}


//
// P_CheckKeyOrGrunt
// True if p holds the card or the skull of one colour. If not, it says which
// key is missing and grunts. A thing with no player (a monster) never holds
// a key, and is refused silently.
//
static boolean
P_CheckKeyOrGrunt
( player_t*	p,
  card_t	card,
  card_t	skull,
  char*		message )
{
    if (!p)
	return false;

    if (p->cards[card] || p->cards[skull])
	return true;

    p->message = message;
    S_StartSound(NULL,sfx_oof);
    return false;
}


//
// P_DoorTopHeight
// How high a door on this sector opens: 4 units short of the lowest
// neighbouring ceiling, leaving the bottom edge of the door showing.
//
static fixed_t P_DoorTopHeight (sector_t* sec)
{
    return P_FindLowestCeilingSurrounding(sec) - 4*FRACUNIT;
}


//
// EV_DoLockedDoor
// Move a locked door up/down
//

int
EV_DoLockedDoor
( line_t*	line,
  vldoor_e	type,
  mobj_t*	thing )
{
    player_t*	p;
	
    p = thing->player;
	
    switch(line->special)
    {
      case 99:	// Blue Lock
      case 133:
	if (!P_CheckKeyOrGrunt (p, it_bluecard, it_blueskull, PD_BLUEO))
	    return 0;
	break;
	
      case 134: // Red Lock
      case 135:
	if (!P_CheckKeyOrGrunt (p, it_redcard, it_redskull, PD_REDO))
	    return 0;
	break;
	
      case 136:	// Yellow Lock
      case 137:
	if (!P_CheckKeyOrGrunt (p, it_yellowcard, it_yellowskull, PD_YELLOWO))
	    return 0;
	break;

      default:
	// Only P_UseSpecialLine calls this, with the six specials above. A
	// new locked special that misses its case stays shut, not open.
	return 0;
    }

    return EV_DoDoor(line,type);
}


int
EV_DoDoor
( line_t*	line,
  vldoor_e	type )
{
    int		secnum,rtn;
    sector_t*	sec;
    vldoor_t*	door;
	
    secnum = -1;
    rtn = 0;
    
    while ((secnum = P_FindIdleSectorFromLineTag(line,secnum)) >= 0)
    {
	sec = &sectors[secnum];
	
	// new door thinker
	rtn = 1;
	door = P_SpawnSectorThinker (sizeof(*door), sec, (actionf_p1) T_VerticalDoor);
	door->sector = sec;
	door->type = type;
	door->topwait = VDOORWAIT;
	door->speed = VDOORSPEED;
		
	switch(type)
	{
	  case blazeClose:
	    door->topheight = P_DoorTopHeight(sec);
	    door->direction = -1;
	    door->speed = VDOORSPEED * 4;
	    S_StartSound((mobj_t *)&door->sector->soundorg,
			 sfx_bdcls);
	    break;
	    
	  case closeDoor:
	    door->topheight = P_DoorTopHeight(sec);
	    door->direction = -1;
	    S_StartSound((mobj_t *)&door->sector->soundorg,
			 sfx_dorcls);
	    break;
	    
	  case close30ThenOpen:
	    door->topheight = sec->ceilingheight;
	    door->direction = -1;
	    S_StartSound((mobj_t *)&door->sector->soundorg,
			 sfx_dorcls);
	    break;
	    
	  case blazeRaise:
	  case blazeOpen:
	    door->direction = 1;
	    door->topheight = P_DoorTopHeight(sec);
	    door->speed = VDOORSPEED * 4;
	    if (door->topheight != sec->ceilingheight)
		S_StartSound((mobj_t *)&door->sector->soundorg,
			     sfx_bdopn);
	    break;
	    
	  case normal:
	  case openDoor:
	    door->direction = 1;
	    door->topheight = P_DoorTopHeight(sec);
	    if (door->topheight != sec->ceilingheight)
		S_StartSound((mobj_t *)&door->sector->soundorg,
			     sfx_doropn);
	    break;
	    
	  default:
	    break;
	}
		
    }
    return rtn;
}


//
// EV_VerticalDoor : open a door manually, no tag value
// A new manual-door special needs adding to the switches here, to
// P_UseSpecialLine's list in p_switch.c, which is what calls this, and to
// RB_ReliefManualDoor in wall_relief.h.
//
void
EV_VerticalDoor
( line_t*	line,
  mobj_t*	thing )
{
    player_t*	player;
    sector_t*	sec;
    vldoor_t*	door;
    int		side;
	
    side = 0;	// only front sides can be used

    //	Check for locks
    player = thing->player;
		
    switch(line->special)
    {
      case 26: // Blue Lock
      case 32:
	if (!P_CheckKeyOrGrunt (player, it_bluecard, it_blueskull, PD_BLUEK))
	    return;
	break;
	
      case 27: // Yellow Lock
      case 34:
	if (!P_CheckKeyOrGrunt (player, it_yellowcard, it_yellowskull, PD_YELLOWK))
	    return;
	break;
	
      case 28: // Red Lock
      case 33:
	if (!P_CheckKeyOrGrunt (player, it_redcard, it_redskull, PD_REDK))
	    return;
	break;
    }
	
    // if the sector has an active thinker, use it
    // DOOM-0372: side is the front, so this reads the BACK sidedef, and a
    // manual-door special on a one-sided linedef has none. sides[-1].sector
    // would be stored in door->sector and written through every tic.
    if (line->sidenum[side^1] == -1)
	return;

    sec = sides[ line->sidenum[side^1]] .sector;

    // The sector is busy. A raise special turns its door around.
    if (sec->specialdata)
    {
	switch(line->special)
	{
	  case	1: // ONLY FOR "RAISE" DOORS, NOT "OPEN"s
	  case	26:
	  case	27:
	  case	28:
	  case	117:
	    // A lift or crusher may own the sector. id read it as a door: in
	    // his 32-bit build a door's direction lay where a lift keeps its
	    // wait, so a press left the lift waiting for good at its next stop.
	    // A demo keeps that for a lift.
	    if (((thinker_t*)sec->specialdata)->function.acp1
		!= (actionf_p1) T_VerticalDoor)
	    {
		if (DEMO_KEEPS_1997_RULES && P_IsActivePlat (sec->specialdata))
		{
		    plat_t*	plat = (plat_t*) sec->specialdata;

		    if (plat->wait == -1)
			plat->wait = 1;
		    else if (thing->player)
			plat->wait = -1;
		}
		return;
	    }
	    door = (vldoor_t*) sec->specialdata;
	    if (door->direction == -1)
		door->direction = 1;	// go back up
	    else
	    {
		if (!thing->player)
		    return;		// JDC: bad guys never close doors
		
		// A door waiting to rise in 5 minutes (direction 2) has no
		// thinker case to finish a close, so id's press left it shut
		// for good. Normal play leaves it waiting.
		if (door->direction == 2 && !DEMO_KEEPS_1997_RULES)
		    return;
		door->direction = -1;	// start going down immediately
	    }
	    return;
	}
	// An open special on a busy sector: id fell through and spawned a
	// second door thinker, orphaning the first. Normal play starts nothing.
	if (!DEMO_KEEPS_1997_RULES)
	    return;
    }
	
    // for proper sound
    switch(line->special)
    {
      case 117:	// BLAZING DOOR RAISE
      case 118:	// BLAZING DOOR OPEN
	S_StartSound((mobj_t *)&sec->soundorg,sfx_bdopn);
	break;
	
      default:	// NORMAL AND LOCKED DOORS SOUND THE SAME
	S_StartSound((mobj_t *)&sec->soundorg,sfx_doropn);
	break;
    }
	
    
    // new door thinker
    door = P_SpawnSectorThinker (sizeof(*door), sec, (actionf_p1) T_VerticalDoor);
    door->sector = sec;
    door->direction = 1;
    door->speed = VDOORSPEED;
    door->topwait = VDOORWAIT;

    switch(line->special)
    {
      case 1:
      case 26:
      case 27:
      case 28:
	door->type = normal;
	break;
	
      case 31:
      case 32:
      case 33:
      case 34:
	door->type = openDoor;
	line->special = 0;
	break;
	
      case 117:	// blazing door raise
	door->type = blazeRaise;
	door->speed = VDOORSPEED*4;
	break;
      case 118:	// blazing door open
	door->type = blazeOpen;
	line->special = 0;
	door->speed = VDOORSPEED*4;
	break;
    }
    
    // find the top and bottom of the movement range
    door->topheight = P_DoorTopHeight(sec);
}


//
// Spawn a door that closes after 30 seconds
//
void P_SpawnDoorCloseIn30 (sector_t* sec)
{
    vldoor_t*	door;
	
    door = P_SpawnSectorThinker (sizeof(*door), sec, (actionf_p1) T_VerticalDoor);
    sec->special = 0;

    door->sector = sec;
    door->direction = 0;
    door->type = normal;
    door->speed = VDOORSPEED;
    door->topcountdown = 30 * TICRATE;
    // It starts open, so topheight is its ceiling; T_VerticalDoor uses
    // both when the door goes back up while closing (history:
    // docs/history/playsim-movers.md).
    door->topheight = sec->ceilingheight;
    door->topwait = VDOORWAIT;
}

//
// Spawn a door that opens after 5 minutes
//
void
P_SpawnDoorRaiseIn5Mins
( sector_t*	sec,
  int		secnum )
{
    vldoor_t*	door;
	
    door = P_SpawnSectorThinker (sizeof(*door), sec, (actionf_p1) T_VerticalDoor);
    sec->special = 0;

    door->sector = sec;
    door->direction = 2;
    door->type = raiseIn5Mins;
    door->speed = VDOORSPEED;
    door->topheight = P_DoorTopHeight(sec);
    door->topwait = VDOORWAIT;
    door->topcountdown = 5 * 60 * TICRATE;
}

