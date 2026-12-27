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
//	Implements special effects:
//	Texture animation, height or lighting changes
//	 according to adjacent sectors, respective
//	 utility functions, etc.
//	Line Tag handling. Line and Sector triggers.
//
//-----------------------------------------------------------------------------

static const char
rcsid[] __attribute__((used)) = "$Id: p_spec.c,v 1.6 1997/02/03 22:45:12 b1 Exp $";

#include <stdlib.h>
#include <string.h>

#include "doomdef.h"
#include "doomstat.h"

#include "i_system.h"
#include "z_zone.h"
#include "m_argv.h"
#include "m_random.h"
#include "w_wad.h"

#include "r_local.h"
#include "p_local.h"

#include "g_game.h"

#include "s_sound.h"

// State.
#include "r_state.h"

// Data.
#include "sounds.h"

#include "range_limits.h"	// LevelTimerTics
#include "grow_list.h"
#include "hu_stuff.h"	// DOOM-0158: HU_TriggerSecret (centred secret popup)


//
// Animating textures and planes
// There is another anim_t used in wi_stuff, unrelated.
//
typedef struct
{
    boolean	istexture;
    int		picnum;		// the cycle's last frame; only sizes numpics
    int		basepic;
    int		numpics;
    int		speed;
    
} anim_t;

//
//      source animation definition
//
typedef struct
{
    boolean	istexture;	// if false, it is a flat
    char	endname[9];
    char	startname[9];
    int		speed;
} animdef_t;



#define MAXANIMS                32

extern anim_t	anims[MAXANIMS];
extern anim_t*	lastanim;

//
// P_InitPicAnims
//

// Floor/ceiling animation sequences,
//  defined by first and last frame,
//  i.e. the flat (64x64 tile) name to
//  be used.
// The full animation sequence is given
//  using all the flats between the start
//  and end entry, in the order found in
//  the WAD file.
//
animdef_t		animdefs[] =
{
    {false,	"NUKAGE3",	"NUKAGE1",	8},
    {false,	"FWATER4",	"FWATER1",	8},
    {false,	"SWATER4",	"SWATER1", 	8},
    {false,	"LAVA4",	"LAVA1",	8},
    {false,	"BLOOD3",	"BLOOD1",	8},

    // DOOM II flat animations.
    {false,	"RROCK08",	"RROCK05",	8},		
    {false,	"SLIME04",	"SLIME01",	8},
    {false,	"SLIME08",	"SLIME05",	8},
    {false,	"SLIME12",	"SLIME09",	8},

    {true,	"BLODGR4",	"BLODGR1",	8},
    {true,	"SLADRIP3",	"SLADRIP1",	8},

    {true,	"BLODRIP4",	"BLODRIP1",	8},
    {true,	"FIREWALL",	"FIREWALA",	8},
    {true,	"GSTFONT3",	"GSTFONT1",	8},
    {true,	"FIRELAVA",	"FIRELAV3",	8},
    {true,	"FIREMAG3",	"FIREMAG1",	8},
    {true,	"FIREBLU2",	"FIREBLU1",	8},
    {true,	"ROCKRED3",	"ROCKRED1",	8},

    {true,	"BFALL4",	"BFALL1",	8},
    {true,	"SFALL4",	"SFALL1",	8},
    {true,	"WFALL4",	"WFALL1",	8},
    {true,	"DBRAIN4",	"DBRAIN1",	8},
};

anim_t		anims[MAXANIMS];
anim_t*		lastanim;


//
//      Animating line specials
//
static line_t**	linespeciallist;	// the map's scrolling lines
static int	numlinespecials;
static int	maxlinespecials;	// how many linespeciallist has room for



void P_InitPicAnims (void)
{
    int		i;

    
    //	Init animation
    lastanim = anims;
    for (i=0 ; i < (int)(sizeof(animdefs)/sizeof(animdefs[0])) ; i++)
    {
	if (animdefs[i].istexture)
	{
	    // different episode ?
	    if (R_CheckTextureNumForName(animdefs[i].startname) == -1)
		continue;	

	    lastanim->picnum = R_TextureNumForName (animdefs[i].endname);
	    lastanim->basepic = R_TextureNumForName (animdefs[i].startname);
	}
	else
	{
	    if (W_CheckNumForName(animdefs[i].startname) == -1)
		continue;

	    lastanim->picnum = R_FlatNumForName (animdefs[i].endname);
	    lastanim->basepic = R_FlatNumForName (animdefs[i].startname);
	}

	lastanim->istexture = animdefs[i].istexture;
	lastanim->numpics = lastanim->picnum - lastanim->basepic + 1;

	// The numbers follow lump order, so a PWAD that replaces only the first
	// frame puts it after the last. Its flat or wall then stands still.
	if (lastanim->numpics < 2)
	{
	    fprintf (stderr, "P_InitPicAnims: bad cycle from %s to %s, not animated\n",
		     animdefs[i].startname,
		     animdefs[i].endname);
	    continue;
	}
	
	lastanim->speed = animdefs[i].speed;
	lastanim++;
    }
	
}



// The i-th animation's frame count, 0 past the last. Its frames are the numbers from *first up,
// wall textures where *istexture is set, else flats. DOOM-0854: Ultra's art loader asks.
int P_AnimCycle (int i, int* istexture, int* first)
{
    if (i < 0 || i >= lastanim - anims)
	return 0;
    *istexture = anims[i].istexture;
    *first = anims[i].basepic;
    return anims[i].numpics;
}


//
// UTILITIES
//



//
// getSide()
// Will return a side_t*
//  given the number of the current sector,
//  the line number, and the side (0/1) that you want.
//
side_t*
getSide
( int		currentSector,
  int		line,
  int		side )
{
    return &sides[ (sectors[currentSector].lines[line])->sidenum[side] ];
}


//
// getSector()
// Will return a sector_t*
//  given the number of the current sector,
//  the line number and the side (0/1) that you want.
//
sector_t*
getSector
( int		currentSector,
  int		line,
  int		side )
{
    return sides[ (sectors[currentSector].lines[line])->sidenum[side] ].sector;
}


//
// twoSided()
// Given the sector number and the line number,
//  it will tell you whether the line is two-sided or not.
//
int
twoSided
( int	sector,
  int	line )
{
    // getSide() and getSector() are only ever reached through this test, so
    // P_LineTwoSided's guarantee of both sidedefs keeps sides[-1] out of all
    // five of their call sites.
    return P_LineTwoSided (sectors[sector].lines[line]);
}




//
// getNextSector()
// Return sector_t * of sector next to current.
// NULL if not two-sided line
//
sector_t*
getNextSector
( line_t*	line,
  sector_t*	sec )
{
    if (!P_LineTwoSided (line))
	return NULL;
		
    if (line->frontsector == sec)
	return line->backsector;
	
    return line->frontsector;
}



//
// P_ScanNeighbours
// The lowest (or highest) floor (or ceiling) height among sec's neighbours,
// or seed when none goes past it. The four P_Find*Surrounding below differ
// only in these three choices.
//
static fixed_t
P_ScanNeighbours
( sector_t*	sec,
  fixed_t	seed,
  boolean	ceiling,
  boolean	highest )
{
    int			i;
    sector_t*		other;
    fixed_t		h;

    for (i=0 ;i < sec->linecount ; i++)
    {
	other = getNextSector(sec->lines[i],sec);

	if (!other)
	    continue;

	h = ceiling ? other->ceilingheight : other->floorheight;
	if (highest ? h > seed : h < seed)
	    seed = h;
    }
    return seed;
}


//
// P_FindLowestFloorSurrounding()
// FIND LOWEST FLOOR HEIGHT IN SURROUNDING SECTORS
// Seeded at sec's own floor: a sector whose every neighbour floor is
// higher gets its own floor back.
//
fixed_t	P_FindLowestFloorSurrounding(sector_t* sec)
{
    return P_ScanNeighbours (sec, sec->floorheight, false, false);
}



//
// P_FindHighestFloorSurrounding()
// FIND HIGHEST FLOOR HEIGHT IN SURROUNDING SECTORS
// Seeded at -500: a sector whose every neighbour floor is lower gets
// -500, not its highest neighbour. Recorded demos depend on it.
//
fixed_t	P_FindHighestFloorSurrounding(sector_t *sec)
{
    return P_ScanNeighbours (sec, -500*FRACUNIT, false, true);
}



//
// P_FindNextHighestFloor
// FIND NEXT HIGHEST FLOOR IN SURROUNDING SECTORS
// The lowest neighbour floor above currentheight, or currentheight when
// there is none.

// id kept the higher floors in a 20-entry array and stopped once it was
// full, ignoring later neighbours. Demos keep that limit.
#define MAX_ADJOINING_SECTORS    	20

fixed_t
P_FindNextHighestFloor
( sector_t*	sec,
  int		currentheight )
{
    int			i;
    int			found;
    fixed_t		min = currentheight;
    sector_t*		other;

    for (i=0, found=0 ;i < sec->linecount ; i++)
    {
	other = getNextSector(sec->lines[i],sec);

	if (!other || other->floorheight <= currentheight)
	    continue;

	if (!found || other->floorheight < min)
	    min = other->floorheight;

	if (++found >= MAX_ADJOINING_SECTORS && DEMO_KEEPS_1997_RULES)
	    break;
    }
    return min;
}


//
// FIND LOWEST CEILING IN THE SURROUNDING SECTORS
// Seeded at MAXINT: a sector with no neighbour gets MAXINT, not a height.
//
fixed_t
P_FindLowestCeilingSurrounding(sector_t* sec)
{
    return P_ScanNeighbours (sec, MAXINT, true, false);
}


//
// FIND HIGHEST CEILING IN THE SURROUNDING SECTORS
// Seeded at 0: a sector whose every neighbour ceiling is lower gets 0,
// not its highest neighbour. Recorded demos depend on it.
//
fixed_t	P_FindHighestCeilingSurrounding(sector_t* sec)
{
    return P_ScanNeighbours (sec, 0, true, true);
}



//
// P_InitTagLists
// DOOM-0682: chains the sectors by tag, so a tagged activation walks its own
// sectors rather than every sector on the map. A sector joins bucket
// (tag, read as unsigned, mod numsectors), and each chain runs in ascending
// order, the order the scan it replaces returned. Built at level load, and
// again after a save restores the tags.
//
static int P_TagBucket (short tag)
{
    return (int)((unsigned)(unsigned short)tag % (unsigned)numsectors);
}

void P_InitTagLists (void)
{
    int	i;

    for (i=0 ; i<numsectors ; i++)
	sectors[i].firsttag = -1;

    for (i=numsectors-1 ; i>=0 ; i--)
    {
	const int b = P_TagBucket (sectors[i].tag);

	sectors[i].nexttag = sectors[b].firsttag;
	sectors[b].firsttag = i;
    }
}


//
// RETURN NEXT SECTOR # THAT LINE TAG REFERS TO
//
int
P_FindSectorFromLineTag
( const line_t*	line,
  int		start )
{
    int	i;

    if (numsectors <= 0)
	return -1;

    if (start < 0)
	i = sectors[P_TagBucket (line->tag)].firsttag;
    else if (start < numsectors && sectors[start].tag == line->tag)
	i = sectors[start].nexttag;
    else
    {
	// A start on another tag, as EV_BuildStairs passes after walking up a
	// stair: it is not on this chain, so keep the scan's answer.
	for (i=start+1;i<numsectors;i++)
	    if (sectors[i].tag == line->tag)
		return i;
	return -1;
    }

    while (i >= 0 && sectors[i].tag != line->tag)
	i = sectors[i].nexttag;

#ifdef DOOM_DEV
    {
	int	j;

	for (j=(start < 0 ? 0 : start+1) ; j<numsectors ; j++)
	    if (sectors[j].tag == line->tag)
		break;
	if (i != (j < numsectors ? j : -1))
	    I_Error ("P_FindSectorFromLineTag: chain gave %d, scan %d",
		     i, j < numsectors ? j : -1);
    }
#endif
    return i;
}


//
// P_FindIdleSectorFromLineTag
//
int
P_FindIdleSectorFromLineTag
( const line_t*	line,
  int		start )
{
    while ((start = P_FindSectorFromLineTag (line, start)) >= 0)
	if (!sectors[start].specialdata)
	    break;
    return start;
}




//
// Find minimum light from an adjacent sector
//
int
P_FindMinSurroundingLight
( sector_t*	sector,
  int		max )
{
    int		i;
    int		min;
    line_t*	line;
    sector_t*	check;
	
    min = max;
    for (i=0 ; i < sector->linecount ; i++)
    {
	line = sector->lines[i];
	check = getNextSector(line,sector);

	if (!check)
	    continue;

	if (check->lightlevel < min)
	    min = check->lightlevel;
    }
    return min;
}


//
// P_SpawnSectorThinker
// Start a sector special: allocate it, link its thinker, claim the sector.
// Zeroed because Z_Malloc does not zero, so a field a spawn does not set
// reads as 0.
//
void*
P_SpawnSectorThinker
( size_t	size,
  sector_t*	sec,
  actionf_p1	func )
{
    thinker_t*	th = Z_Malloc (size, PU_LEVSPEC, 0);

    memset (th, 0, size);
    P_AddThinker (th);
    sec->specialdata = th;
    th->function.acp1 = func;
    return th;
}



//
// EVENTS
// Events are operations triggered by using, crossing,
// or shooting special lines, or by timed thinkers.
//

//
// P_CrossSpecialLine - TRIGGER
// Called every time a thing origin is about
//  to cross a line with a non 0 special.
//
void
P_CrossSpecialLine
( int		linenum,
  int		side,
  mobj_t*	thing )
{
    line_t*	line;
    int		ok;

    line = &lines[linenum];
    
    //	Triggers that other things can activate
    if (!thing->player)
    {
	// Things that should NOT trigger specials...
	switch(thing->type)
	{
	  case MT_ROCKET:
	  case MT_PLASMA:
	  case MT_BFG:
	  case MT_TROOPSHOT:
	  case MT_HEADSHOT:
	  case MT_BRUISERSHOT:
	    return;
	    break;
	    
	  default: break;
	}
		
	ok = 0;
	switch(line->special)
	{
	  case 39:	// TELEPORT TRIGGER
	  case 97:	// TELEPORT RETRIGGER
	  case 125:	// TELEPORT MONSTERONLY TRIGGER
	  case 126:	// TELEPORT MONSTERONLY RETRIGGER
	  case 4:	// RAISE DOOR
	  case 10:	// PLAT DOWN-WAIT-UP-STAY TRIGGER
	  case 88:	// PLAT DOWN-WAIT-UP-STAY RETRIGGER
	    ok = 1;
	    break;
	}
	if (!ok)
	    return;
    }

    
    // Note: could use some const's here.
    switch (line->special)
    {
	// TRIGGERS.
	// All from here to RETRIGGERS.
      case 2:
	// Open Door
	EV_DoDoor(line,openDoor);
	line->special = 0;
	break;

      case 3:
	// Close Door
	EV_DoDoor(line,closeDoor);
	line->special = 0;
	break;

      case 4:
	// Raise Door
	EV_DoDoor(line,normal);
	line->special = 0;
	break;
	
      case 5:
	// Raise Floor
	EV_DoFloor(line,raiseFloor);
	line->special = 0;
	break;
	
      case 6:
	// Fast Ceiling Crush & Raise
	EV_DoCeiling(line,fastCrushAndRaise);
	line->special = 0;
	break;
	
      case 8:
	// Build Stairs
	EV_BuildStairs(line,build8);
	line->special = 0;
	break;
	
      case 10:
	// PlatDownWaitUp
	EV_DoPlat(line,downWaitUpStay,0);
	line->special = 0;
	break;
	
      case 12:
	// Light Turn On - brightest near
	EV_LightTurnOn(line,0);
	line->special = 0;
	break;
	
      case 13:
	// Light Turn On 255
	EV_LightTurnOn(line,255);
	line->special = 0;
	break;
	
      case 16:
	// Close Door 30
	EV_DoDoor(line,close30ThenOpen);
	line->special = 0;
	break;
	
      case 17:
	// Start Light Strobing
	EV_StartLightStrobing(line);
	line->special = 0;
	break;
	
      case 19:
	// Lower Floor
	EV_DoFloor(line,lowerFloor);
	line->special = 0;
	break;
	
      case 22:
	// Raise floor to nearest height and change texture
	EV_DoPlat(line,raiseToNearestAndChange,0);
	line->special = 0;
	break;
	
      case 25:
	// Ceiling Crush and Raise
	EV_DoCeiling(line,crushAndRaise);
	line->special = 0;
	break;
	
      case 30:
	// Raise floor to shortest texture height
	//  on either side of lines.
	EV_DoFloor(line,raiseToTexture);
	line->special = 0;
	break;
	
      case 35:
	// Lights Very Dark
	EV_LightTurnOn(line,35);
	line->special = 0;
	break;
	
      case 36:
	// Lower Floor (TURBO)
	EV_DoFloor(line,turboLower);
	line->special = 0;
	break;
	
      case 37:
	// LowerAndChange
	EV_DoFloor(line,lowerAndChange);
	line->special = 0;
	break;
	
      case 38:
	// Lower Floor To Lowest
	EV_DoFloor( line, lowerFloorToLowest );
	line->special = 0;
	break;
	
      case 39:
	// TELEPORT!
	EV_Teleport( line, side, thing );
	line->special = 0;
	break;

      case 40:
	// RaiseCeilingLowerFloor
	EV_DoCeiling( line, raiseToHighest );
	EV_DoFloor( line, lowerFloorToLowest );
	line->special = 0;
	break;
	
      case 44:
	// Ceiling Crush
	EV_DoCeiling( line, lowerAndCrush );
	line->special = 0;
	break;
	
      case 52:
	// EXIT!
	G_ExitLevel ();
	break;
	
      case 53:
	// Perpetual Platform Raise
	EV_DoPlat(line,perpetualRaise,0);
	line->special = 0;
	break;
	
      case 54:
	// Platform Stop
	EV_StopPlat(line);
	line->special = 0;
	break;

      case 56:
	// Raise Floor Crush
	EV_DoFloor(line,raiseFloorCrush);
	line->special = 0;
	break;

      case 57:
	// Ceiling Crush Stop
	EV_CeilingCrushStop(line);
	line->special = 0;
	break;
	
      case 58:
	// Raise Floor 24
	EV_DoFloor(line,raiseFloor24);
	line->special = 0;
	break;

      case 59:
	// Raise Floor 24 And Change
	EV_DoFloor(line,raiseFloor24AndChange);
	line->special = 0;
	break;
	
      case 104:
	// Turn lights off in sector(tag)
	EV_TurnTagLightsOff(line);
	line->special = 0;
	break;
	
      case 108:
	// Blazing Door Raise (faster than TURBO!)
	EV_DoDoor (line,blazeRaise);
	line->special = 0;
	break;
	
      case 109:
	// Blazing Door Open (faster than TURBO!)
	EV_DoDoor (line,blazeOpen);
	line->special = 0;
	break;
	
      case 100:
	// Build Stairs Turbo 16
	EV_BuildStairs(line,turbo16);
	line->special = 0;
	break;
	
      case 110:
	// Blazing Door Close (faster than TURBO!)
	EV_DoDoor (line,blazeClose);
	line->special = 0;
	break;

      case 119:
	// Raise floor to nearest surr. floor
	EV_DoFloor(line,raiseFloorToNearest);
	line->special = 0;
	break;
	
      case 121:
	// Blazing PlatDownWaitUpStay
	EV_DoPlat(line,blazeDWUS,0);
	line->special = 0;
	break;
	
      case 124:
	// Secret EXIT
	G_SecretExitLevel ();
	break;
		
      case 125:
	// TELEPORT MonsterONLY
	if (!thing->player)
	{
	    EV_Teleport( line, side, thing );
	    line->special = 0;
	}
	break;
	
      case 130:
	// Raise Floor Turbo
	EV_DoFloor(line,raiseFloorTurbo);
	line->special = 0;
	break;
	
      case 141:
	// Silent Ceiling Crush & Raise
	EV_DoCeiling(line,silentCrushAndRaise);
	line->special = 0;
	break;
	
	// RETRIGGERS.  All from here till end.
      case 72:
	// Ceiling Crush
	EV_DoCeiling( line, lowerAndCrush );
	break;

      case 73:
	// Ceiling Crush and Raise
	EV_DoCeiling(line,crushAndRaise);
	break;

      case 74:
	// Ceiling Crush Stop
	EV_CeilingCrushStop(line);
	break;
	
      case 75:
	// Close Door
	EV_DoDoor(line,closeDoor);
	break;
	
      case 76:
	// Close Door 30
	EV_DoDoor(line,close30ThenOpen);
	break;
	
      case 77:
	// Fast Ceiling Crush & Raise
	EV_DoCeiling(line,fastCrushAndRaise);
	break;
	
      case 79:
	// Lights Very Dark
	EV_LightTurnOn(line,35);
	break;
	
      case 80:
	// Light Turn On - brightest near
	EV_LightTurnOn(line,0);
	break;
	
      case 81:
	// Light Turn On 255
	EV_LightTurnOn(line,255);
	break;
	
      case 82:
	// Lower Floor To Lowest
	EV_DoFloor( line, lowerFloorToLowest );
	break;
	
      case 83:
	// Lower Floor
	EV_DoFloor(line,lowerFloor);
	break;

      case 84:
	// LowerAndChange
	EV_DoFloor(line,lowerAndChange);
	break;

      case 86:
	// Open Door
	EV_DoDoor(line,openDoor);
	break;
	
      case 87:
	// Perpetual Platform Raise
	EV_DoPlat(line,perpetualRaise,0);
	break;
	
      case 88:
	// PlatDownWaitUp
	EV_DoPlat(line,downWaitUpStay,0);
	break;
	
      case 89:
	// Platform Stop
	EV_StopPlat(line);
	break;
	
      case 90:
	// Raise Door
	EV_DoDoor(line,normal);
	break;
	
      case 91:
	// Raise Floor
	EV_DoFloor(line,raiseFloor);
	break;
	
      case 92:
	// Raise Floor 24
	EV_DoFloor(line,raiseFloor24);
	break;
	
      case 93:
	// Raise Floor 24 And Change
	EV_DoFloor(line,raiseFloor24AndChange);
	break;
	
      case 94:
	// Raise Floor Crush
	EV_DoFloor(line,raiseFloorCrush);
	break;
	
      case 95:
	// Raise floor to nearest height
	// and change texture.
	EV_DoPlat(line,raiseToNearestAndChange,0);
	break;
	
      case 96:
	// Raise floor to shortest texture height
	// on either side of lines.
	EV_DoFloor(line,raiseToTexture);
	break;
	
      case 97:
	// TELEPORT!
	EV_Teleport( line, side, thing );
	break;
	
      case 98:
	// Lower Floor (TURBO)
	EV_DoFloor(line,turboLower);
	break;

      case 105:
	// Blazing Door Raise (faster than TURBO!)
	EV_DoDoor (line,blazeRaise);
	break;
	
      case 106:
	// Blazing Door Open (faster than TURBO!)
	EV_DoDoor (line,blazeOpen);
	break;

      case 107:
	// Blazing Door Close (faster than TURBO!)
	EV_DoDoor (line,blazeClose);
	break;

      case 120:
	// Blazing PlatDownWaitUpStay.
	EV_DoPlat(line,blazeDWUS,0);
	break;
	
      case 126:
	// TELEPORT MonsterONLY.
	if (!thing->player)
	    EV_Teleport( line, side, thing );
	break;
	
      case 128:
	// Raise To Nearest Floor
	EV_DoFloor(line,raiseFloorToNearest);
	break;
	
      case 129:
	// Raise Floor Turbo
	EV_DoFloor(line,raiseFloorTurbo);
	break;
    }
}



//
// P_ShootSpecialLine - IMPACT SPECIALS
// Called when a thing shoots a special line.
//
void
P_ShootSpecialLine
( mobj_t*	thing,
  line_t*	line )
{
    int		ok;
    
    //	Impacts that other things can activate.
    if (!thing->player)
    {
	ok = 0;
	switch(line->special)
	{
	  case 46:
	    // OPEN DOOR IMPACT
	    ok = 1;
	    break;
	}
	if (!ok)
	    return;
    }

    switch(line->special)
    {
      case 24:
	// RAISE FLOOR
	EV_DoFloor(line,raiseFloor);
	P_ChangeSwitchTexture(line,0);
	break;
	
      case 46:
	// OPEN DOOR
	EV_DoDoor(line,openDoor);
	P_ChangeSwitchTexture(line,1);
	break;
	
      case 47:
	// RAISE FLOOR NEAR AND CHANGE
	EV_DoPlat(line,raiseToNearestAndChange,0);
	P_ChangeSwitchTexture(line,0);
	break;
    }
}



//
// P_PlayerInSpecialSector
// Called every tic frame
//  that the player origin is in a special sector
//
void P_PlayerInSpecialSector (player_t* player)
{
    sector_t*	sector;
	
    sector = player->mo->subsector->sector;

    // Falling, not all the way down yet?
    if (player->mo->z != sector->floorheight)
	return;	

    // Has hitten ground.
    switch (sector->special)
    {
      case 5:
	// HELLSLIME DAMAGE
	if (!player->powers[pw_ironfeet])
	    if (!(leveltime&0x1f))
		P_DamageMobj (player->mo, NULL, NULL, 10);
	break;
	
      case 7:
	// NUKAGE DAMAGE
	if (!player->powers[pw_ironfeet])
	    if (!(leveltime&0x1f))
		P_DamageMobj (player->mo, NULL, NULL, 5);
	break;
	
      case 16:
	// SUPER HELLSLIME DAMAGE
      case 4:
	// STROBE HURT
	if (!player->powers[pw_ironfeet]
	    || (P_Random()<5) )
	{
	    if (!(leveltime&0x1f))
		P_DamageMobj (player->mo, NULL, NULL, 20);
	}
	break;
			
      case 9:
	// SECRET SECTOR
	player->secretcount++;
	sector->special = 0;
	// DOOM-0158: announce the find with a centred gold HUD popup + a distinct
	// chime. HU_TriggerSecret draws the message itself (separate from the
	// top-left plr->message feed); the sound is global (S_StartSound(NULL,...)).
	// Both surface in Classic, Solid and Ultra. Every machine in a net game
	// runs this for each player, so only the finder's own announces it.
	if (player == &players[consoleplayer])
	{
	    HU_TriggerSecret();
	    S_StartSound(NULL, sfx_itmbk);
	}
	break;
			
      case 11:
	// EXIT SUPER DAMAGE! (for E1M8 finale)
	player->cheats &= ~CF_GODMODE;

	if (!(leveltime&0x1f))
	    P_DamageMobj (player->mo, NULL, NULL, 20);

	if (player->health <= 10)
	    G_ExitLevel();
	break;
			
      default:
	// DOOM-0398: a sector special is WAD data, and vanilla quit the game on
	// any value outside the set above -- so a single bad number in a PWAD's
	// SECTORS lump ended the session the moment a player stood on it. No
	// IWAD map carries one, so ignoring it changes nothing that ships;
	// every modern port does the same.
	break;
    };
}




boolean		levelTimer;
int		levelTimeCount;

//
// P_UpdateSpecials
// Animate planes, scroll walls, etc.
//
void P_UpdateSpecials (void)
{
    anim_t*	anim;
    int		pic;
    int		i;
    line_t*	line;

    
    //	LEVEL TIMER
    if (levelTimer == true)
    {
	levelTimeCount--;
	if (!levelTimeCount)
	    G_ExitLevel();
    }
    
    //	ANIMATE FLATS AND TEXTURES GLOBALLY
    for (anim = anims ; anim < lastanim ; anim++)
    {
	for (i=anim->basepic ; i<anim->basepic+anim->numpics ; i++)
	{
	    pic = anim->basepic + ( (leveltime/anim->speed + i)%anim->numpics );
	    if (anim->istexture)
		texturetranslation[i] = pic;
	    else
		flattranslation[i] = pic;
	}
    }

    
    //	ANIMATE LINE SPECIALS
    for (i = 0; i < numlinespecials; i++)
    {
	line = linespeciallist[i];
	switch(line->special)
	{
	  case 48:
	    // EFFECT FIRSTCOL SCROLL +
	    // P_SpawnSpecials collects these lines: a new scroller goes there too.
	    sides[line->sidenum[0]].textureoffset += FRACUNIT;
	    break;
	}
    }

    
    //	DO BUTTONS
    for (i = 0; i < MAXBUTTONS; i++)
	if (buttonlist[i].btimer)
	{
	    buttonlist[i].btimer--;
	    if (!buttonlist[i].btimer)
	    {
		switch(buttonlist[i].where)
		{
		  case top:
		    sides[buttonlist[i].line->sidenum[0]].toptexture =
			buttonlist[i].btexture;
		    break;
		    
		  case middle:
		    sides[buttonlist[i].line->sidenum[0]].midtexture =
			buttonlist[i].btexture;
		    break;
		    
		  case bottom:
		    sides[buttonlist[i].line->sidenum[0]].bottomtexture =
			buttonlist[i].btexture;
		    break;
		}
		// soundorg is already the pointer to the sound's origin.
		S_StartSound(buttonlist[i].soundorg,sfx_swtchn);
		memset(&buttonlist[i],0,sizeof(button_t));
	    }
	}
	
}



// Is this sector a donut's ring, already rising?
static boolean P_IsRisingRing (const sector_t* sec)
{
    const thinker_t*	mover = (const thinker_t *) sec->specialdata;

    return mover
	&& mover->function.acp1 == (actionf_p1) T_MoveFloor
	&& ((const floormove_t *) mover)->type == donutRaise;
}


//
// Special Stuff that can not be categorized
// A donut is three sectors, each inside the next: s1, the tagged hole, is
// ringed by s2, its neighbour across s1's first line, and s3 is the outer
// sector, the back of s2's first two-sided line not backed by s1. The hole
// lowers and the ring rises, both to s3's floor, and the ring takes s3's flat.
//
int EV_DoDonut(line_t*	line)
{
    sector_t*		s1;
    sector_t*		s2;
    sector_t*		s3;
    int			secnum;
    int			rtn;
    int			i;
    boolean		ringbusy;
    floormove_t*	floor;
	
    secnum = -1;
    rtn = 0;
    while ((secnum = P_FindIdleSectorFromLineTag(line,secnum)) >= 0)
    {
	s1 = &sectors[secnum];
			
	// id counted the donut as started before it knew anything could move,
	// so a switch that moved nothing still flipped. Normal play counts it
	// once both floors move, below.
	if (DEMO_KEEPS_1997_RULES)
	    rtn = 1;
	// DOOM-0755: a sector with no lines has no lines[0]; P_GroupLines points
	// it at the next sector's lines, or past the end of the buffer.
	if (!s1->linecount)
	    continue;
	s2 = getNextSector(s1->lines[0],s1);
	// DOOM-0093: a malformed WAD can make lines[0] one-sided, so getNextSector
	// returns NULL here -- skip rather than deref (every other caller guards this).
	if (!s2)
	    continue;
	// The ring may have a mover: id gave it a second one, and the two
	// fought over its floor, which demos keep. In play a lift or the like
	// puts the donut off until a later press; a ring that another hole of
	// this donut raises needs no second mover, so only this hole starts.
	ringbusy = s2->specialdata && !DEMO_KEEPS_1997_RULES;
	if (ringbusy && !P_IsRisingRing (s2))
	    continue;
	for (i = 0;i < s2->linecount;i++)
	{
	    // DOOM-0138: skip lines that aren't two-sided, or whose back sector is s1.
	    // Demos use any line with a back sector, flagged two-sided or not, as
	    // id's code did.
	    if ((DEMO_KEEPS_1997_RULES ? !s2->lines[i]->backsector
				       : !P_LineTwoSided(s2->lines[i])) ||
		(s2->lines[i]->backsector == s1))
		continue;
	    s3 = s2->lines[i]->backsector;
	    
	    //	Spawn rising slime
	    if (!ringbusy)
	    {
		floor = (floormove_t*) P_SpawnSectorThinker (sizeof(*floor), s2, (actionf_p1) T_MoveFloor);
		floor->type = donutRaise;
		floor->crush = false;
		floor->direction = 1;
		floor->sector = s2;
		floor->speed = FLOORSPEED / 2;
		floor->texture = s3->floorpic;
		floor->newspecial = 0;
		floor->floordestheight = s3->floorheight;
	    }
	    
	    //	Spawn lowering donut-hole
	    floor = (floormove_t*) P_SpawnSectorThinker (sizeof(*floor), s1, (actionf_p1) T_MoveFloor);
	    floor->type = lowerFloor;
	    floor->crush = false;
	    floor->direction = -1;
	    floor->sector = s1;
	    floor->speed = FLOORSPEED / 2;
	    floor->floordestheight = s3->floorheight;
	    rtn = 1;
	    break;
	}
    }
    return rtn;
}



//
// SPECIAL SPAWNING
//

//
// P_SpawnSpecials
// After the map has been loaded: reads -avg and -timer,
// spawns the thinkers for sector specials, counts secret
// sectors, lists the scrolling lines and clears the
// active ceiling, plat and button lists.
//
void P_SpawnSpecials (void)
{
    sector_t*	sector;
    int		i;


    
    // -avg and -timer put a time limit on each level of a deathmatch; single
    // player and co-op ignore both. -timer, read second, wins over -avg.
    levelTimer = false;
	
    i = M_CheckParm("-avg");
    if (i && deathmatch)
    {
	levelTimer = true;
	levelTimeCount = 20 * 60 * TICRATE;
    }
	
    i = M_CheckParm("-timer");
    if (i && i < myargc-1 && deathmatch)	// -timer needs its minutes
    {
	levelTimeCount = LevelTimerTics (strtol (myargv[i+1], NULL, 10), TICRATE);
	levelTimer = levelTimeCount > 0;
    }
    
    //	Init special SECTORs.
    sector = sectors;
    for (i=0 ; i<numsectors ; i++, sector++)
    {
	if (!sector->special)
	    continue;
	
	switch (sector->special)
	{
	  case 1:
	    // FLICKERING LIGHTS
	    P_SpawnLightFlash (sector);
	    break;

	  case 2:
	    // STROBE FAST
	    P_SpawnStrobeFlash(sector,FASTDARK,0);
	    break;
	    
	  case 3:
	    // STROBE SLOW
	    P_SpawnStrobeFlash(sector,SLOWDARK,0);
	    break;
	    
	  case 4:
	    // STROBE FAST/DEATH SLIME
	    // P_SpawnStrobeFlash clears the special, as every light and door
	    // spawner here does; 4 goes back so P_PlayerInSpecialSector hurts.
	    P_SpawnStrobeFlash(sector,FASTDARK,0);
	    sector->special = 4;
	    break;
	    
	  case 8:
	    // GLOWING LIGHT
	    P_SpawnGlowingLight(sector);
	    break;
	  case 9:
	    // SECRET SECTOR
	    totalsecret++;
	    break;
	    
	  case 10:
	    // DOOR CLOSE IN 30 SECONDS
	    P_SpawnDoorCloseIn30 (sector);
	    break;
	    
	  case 12:
	    // SYNC STROBE SLOW
	    P_SpawnStrobeFlash (sector, SLOWDARK, 1);
	    break;

	  case 13:
	    // SYNC STROBE FAST
	    P_SpawnStrobeFlash (sector, FASTDARK, 1);
	    break;

	  case 14:
	    // DOOR RAISE IN 5 MINUTES
	    P_SpawnDoorRaiseIn5Mins (sector, i);
	    break;
	    
	  case 17:
	    P_SpawnFireFlicker(sector);
	    break;
	}
    }

    
    //	Init line EFFECTs
    numlinespecials = 0;
    for (i = 0;i < numlines; i++)
    {
	switch(lines[i].special)
	{
	  case 48:
	    // EFFECT FIRSTCOL SCROLL+
	    // P_UpdateSpecials scrolls these lines: a new scroller goes there too.
	    // A line with no front sidedef would make the per-tic textureoffset
	    // write land on sides[-1]. P_LoadLineDefs refuses one, so that test
	    // is defence in depth.
	    if (lines[i].sidenum[0] != -1)
	    {
		if (numlinespecials == maxlinespecials)
		    linespeciallist = (line_t **)GrowList (linespeciallist, &maxlinespecials,
							   sizeof(*linespeciallist));
		linespeciallist[numlinespecials] = &lines[i];
		numlinespecials++;
	    }
	    break;
	}
    }

    
    //	Init other misc stuff
    P_ClearActiveCeilings ();
    P_ClearActivePlats ();

    for (i = 0;i < MAXBUTTONS;i++)
	memset(&buttonlist[i],0,sizeof(button_t));
}
