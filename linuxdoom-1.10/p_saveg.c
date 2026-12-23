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
//	Archiving: SaveGame I/O.
//
//-----------------------------------------------------------------------------

static const char
rcsid[] __attribute__((used)) = "$Id: p_tick.c,v 1.4 1997/02/03 16:47:55 b1 Exp $";

#include "i_system.h"
#include <stdint.h>
#include <stddef.h>	// offsetof, for the specials table
#include <stdlib.h>	// realloc: DOOM-0421 grows the save buffer
#include "z_zone.h"
#include "p_local.h"
#include "p_saveg.h"	// savebuffer (DOOM-0421) and the prototypes below
#include "save_bounds.h"

// State.
#include "doomstat.h"
#include "r_state.h"
#include "r_main.h"	// NUMCOLORMAPS, for the fixedcolormap bound

byte*		save_p;

// One past the last byte of the loaded savegame. G_DoLoadGame sets it from
// M_ReadFile's length, which vanilla discarded; the save path bounds itself
// against save_max below instead.
byte*		save_end;

// One past the last byte the save buffer can hold. G_DoSaveGame sets it from the
// allocation it makes; the load path does not use it.
byte*		save_max;



//
// P_SaveNeed / P_SaveNeedAligned
//
// Every read in the load path goes through one of these first, so the file's own
// extent bounds the cursor rather than the structures the file claims to hold.
// Together they keep the invariant the checks depend on: save_p never moves past
// save_end, because nothing advances it that has not been asked for here.
//
// The two forms exist because vanilla pads some reads and not others, and where
// it pads is part of the on-disk layout. Padding where vanilla did not would
// shift the cursor and make every existing .dsg unreadable.
//
// pad is passed through to SaveFits, not added to count here, so the sum
// SaveFits guards against overflow is formed only inside it.
static void P_SaveNeedPadded (size_t pad, size_t count, const char* what)
{
    size_t	left = (size_t)(save_end - save_p);

    if (!SaveFits (left, pad, count))
    {
	size_t	avail = pad > left ? 0 : left - pad;

	I_Error ("P_UnArchive: savegame ends %d byte(s) before its %s",
		 (int)(count - avail), what);
    }
}

void P_SaveNeed (size_t count, const char* what)
{
    P_SaveNeedPadded (0, count, what);
}

void P_SaveNeedAligned (size_t count, const char* what)
{
    size_t	pad = SavePadBytes (save_p);

    P_SaveNeedPadded (pad, count, what);
    save_p += pad;
}


//
// P_SaveReserve / P_SaveReserveAligned
//
// The write side's mirror of P_SaveNeed, keeping the same invariant: save_p
// never moves past save_max, because nothing advances it that has not been asked
// for here.
//
// A write that does not fit grows the buffer instead of refusing, so a large
// modern PWAD, whose thinkers alone run past SAVEGAMESIZE, still saves.
// The buffer is malloc'd rather than zone-allocated because the whole zone heap
// is a few megabytes and holds the level too. Growing moves the buffer, so no
// caller may hold a pointer into it across one of these calls: each takes its
// pointer from save_p afterwards, and P_ArchiveWorld asks for its whole block
// before taking its short* cursor. The padding survives the move because
// malloc's alignment is a multiple of the 4 bytes SavePadBytes aligns to.
//
// pad is passed through, not added to count, as on the read side above.
static void P_SaveReservePadded (size_t pad, size_t count, const char* what)
{
    size_t	left = (size_t)(save_max - save_p);
    size_t	used = (size_t)(save_p - savebuffer);
    size_t	capacity;
    byte*	grown;

    if (SaveFits (left, pad, count))
	return;

    capacity = SaveGrowCapacity ((size_t)(save_max - savebuffer),
				 used, pad, count);
    grown = capacity ? realloc (savebuffer, capacity) : NULL;
    if (!grown)
	I_Error ("P_Archive: out of memory growing the savegame buffer for its %s",
		 what);

    savebuffer = grown;
    save_p = grown + used;
    save_max = grown + capacity;
}

void P_SaveReserve (size_t count, const char* what)
{
    P_SaveReservePadded (0, count, what);
}

void P_SaveReserveAligned (size_t count, const char* what)
{
    size_t	pad = SavePadBytes (save_p);

    P_SaveReservePadded (pad, count, what);
    save_p += pad;
}


//
// A savegame is untrusted input for the same reason a PWAD is: it is a file the
// engine is handed, not one it wrote this session, and players do trade them.
// Vanilla stored array indices in pointer fields and cast them straight back on
// load, so a truncated or edited .dsg dereferences whatever integer it contains.
// Same posture and same shape as P_WadIndex in p_setup.c: refuse the save rather
// than read past the array.
//
static int P_SaveIndex (int value, int count, const char* what)
{
    if (value < 0 || value >= count)
	I_Error ("P_UnArchive: bad %s index %d (game has %d)", what, value, count);
    return value;
}



//
// P_ArchivePlayers
//
void P_ArchivePlayers (void)
{
    int		i;
    int		j;
    player_t*	dest;
		
    for (i=0 ; i<MAXPLAYERS ; i++)
    {
	if (!playeringame[i])
	    continue;
	
	P_SaveReserveAligned (sizeof(player_t), "players");

	dest = (player_t *)save_p;
	memcpy (dest,&players[i],sizeof(player_t));
	save_p += sizeof(player_t);
	for (j=0 ; j<NUMPSPRITES ; j++)
	{
	    if (dest->psprites[j].state)
	    {
		dest->psprites[j].state 
		    = (state_t *)(dest->psprites[j].state-states);
	    }
	}
    }
}



// The states below S_BLOOD1 are weapon states: their actions take a player_t*,
// and the others' a mobj_t*. So a saved player's weapon may name only the first
// kind and a saved thing only the second. Things may also hold S_NULL.
#define NUMWEAPONSTATES	S_BLOOD1

static state_t* P_SaveMobjState (const state_t* saved)
{
    int	n = P_SaveIndex ((int)(intptr_t)saved, NUMSTATES, "mobj state");

    if (n != S_NULL && n < NUMWEAPONSTATES)
	I_Error ("P_UnArchiveThinkers: save gives a thing the weapon state %d", n);
    return &states[n];
}

//
// P_UnArchivePlayers
//
void P_UnArchivePlayers (void)
{
    int		i;
    int		j;
	
    for (i=0 ; i<MAXPLAYERS ; i++)
    {
	if (!playeringame[i])
	    continue;

	P_SaveNeedAligned (sizeof(player_t), "players");

	memcpy (&players[i],save_p, sizeof(player_t));
	save_p += sizeof(player_t);
	
	// will be set when unarc thinker
	players[i].mo = NULL;	
	players[i].message = NULL;
	players[i].attacker = NULL;

	// DOOM-0373: these three index fixed tables, and two of them reach a
	// write. weaponinfo[] is NUMWEAPONS entries and the ammo index it
	// yields is used to decrement player->ammo[NUMAMMO]; fixedcolormap
	// becomes a raw pointer offset into colormaps in R_SetupFrame, read
	// once per rendered pixel. wp_nochange is a legitimate pendingweapon.
	players[i].readyweapon =
	    P_SaveIndex (players[i].readyweapon, NUMWEAPONS, "readyweapon");

	if (players[i].pendingweapon != wp_nochange)
	    players[i].pendingweapon =
		P_SaveIndex (players[i].pendingweapon, NUMWEAPONS,
			     "pendingweapon");

	// 0 means "none" and NUMCOLORMAPS is the inverse map, so both ends
	// of the range are valid.
	players[i].fixedcolormap =
	    P_SaveIndex (players[i].fixedcolormap, NUMCOLORMAPS + 1,
			 "fixedcolormap");

	// The status bar and the screen tints index tables from these with
	// no lower bound of their own, and take weaponowned as 0 or 1.
	if (players[i].health < 0)
	    players[i].health = 0;
	if (players[i].damagecount < 0)
	    players[i].damagecount = 0;
	if (players[i].bonuscount < 0)
	    players[i].bonuscount = 0;
	for (j=0 ; j<NUMWEAPONS ; j++)
	    players[i].weaponowned[j] = players[i].weaponowned[j] != 0;

	for (j=0 ; j<NUMPSPRITES ; j++)
	{
	    if (players[i]. psprites[j].state)
	    {
		players[i]. psprites[j].state
		    = &states[ P_SaveIndex ((int)(intptr_t)players[i].psprites[j].state,
					    NUMWEAPONSTATES, "psprite state") ];
	    }
	}
    }
}


//
// P_WorldBytes
//
// The world block is a flat run of fixed-size shorts whose extent is fully
// determined by the level currently loaded, so both directions measure it up
// front and check once instead of per element — their loops then walk a raw
// short* exactly as vanilla did. Sides are counted the way those loops visit
// them, so a one-sided linedef contributes its line record and no side record.
//
// The record sizes below are the number of shorts each loop in P_ArchiveWorld
// and P_UnArchiveWorld moves per sector, line and side. A field added to one
// loop goes in the other and in its count here; both loops check the total.
//
#define WORLD_SECTOR_SHORTS	7	// floor and ceiling heights and flats, light, special, tag
#define WORLD_LINE_SHORTS	3	// flags, special, tag
#define WORLD_SIDE_SHORTS	5	// texture and row offsets, top, bottom, middle textures

static size_t P_WorldBytes (void)
{
    int			i;
    int			j;
    line_t*		li;
    size_t		need;

    need = (size_t)numsectors * WORLD_SECTOR_SHORTS;
    for (i=0, li = lines ; i<numlines ; i++,li++)
    {
	need += WORLD_LINE_SHORTS;
	for (j=0 ; j<2 ; j++)
	    if (li->sidenum[j] != -1)
		need += WORLD_SIDE_SHORTS;
    }
    return need * sizeof(short);
}


//
// P_ArchiveWorld
//
void P_ArchiveWorld (void)
{
    int			i;
    int			j;
    sector_t*		sec;
    line_t*		li;
    side_t*		si;
    short*		put;
    size_t		bytes = P_WorldBytes ();

    P_SaveReserve (bytes, "world state");

    put = (short *)save_p;
    
    // do sectors
    for (i=0, sec = sectors ; i<numsectors ; i++,sec++)
    {
	*put++ = sec->floorheight >> FRACBITS;
	*put++ = sec->ceilingheight >> FRACBITS;
	*put++ = sec->floorpic;
	*put++ = sec->ceilingpic;
	*put++ = sec->lightlevel;
	*put++ = sec->special;		// needed?
	*put++ = sec->tag;		// needed?
    }

    
    // do lines
    for (i=0, li = lines ; i<numlines ; i++,li++)
    {
	*put++ = li->flags;
	*put++ = li->special;
	*put++ = li->tag;
	for (j=0 ; j<2 ; j++)
	{
	    if (li->sidenum[j] == -1)
		continue;
	    
	    si = &sides[li->sidenum[j]];

	    *put++ = si->textureoffset >> FRACBITS;
	    *put++ = si->rowoffset >> FRACBITS;
	    *put++ = si->toptexture;
	    *put++ = si->bottomtexture;
	    *put++ = si->midtexture;	
	}
    }

    if ((size_t)((byte *)put - save_p) != bytes)
	I_Error ("P_ArchiveWorld: wrote %d bytes, not the %d P_WorldBytes counted",
		 (int)((byte *)put - save_p), (int)bytes);
    save_p = (byte *)put;
}



//
// P_UnArchiveWorld
//
void P_UnArchiveWorld (void)
{
    int			i;
    int			j;
    sector_t*		sec;
    line_t*		li;
    side_t*		si;
    short*		get;
    size_t		bytes = P_WorldBytes ();

    P_SaveNeed (bytes, "world state");

    get = (short *)save_p;

    // do sectors
    for (i=0, sec = sectors ; i<numsectors ; i++,sec++)
    {
	sec->floorheight = *get++ << FRACBITS;
	sec->ceilingheight = *get++ << FRACBITS;
	// DOOM-0373: raw shorts from the file, and r_plane.c indexes
	// flattranslation[] with them unguarded.
	sec->floorpic = P_SaveIndex (*get++, numflats, "sector floorpic");
	sec->ceilingpic = P_SaveIndex (*get++, numflats, "sector ceilingpic");
	sec->lightlevel = *get++;
	sec->special = *get++;		// needed?
	sec->tag = *get++;		// needed?
	sec->specialdata = 0;
	sec->soundtarget = 0;
    }
    P_InitTagLists ();		// DOOM-0682: the chains follow the tags just read
    
    // do lines
    for (i=0, li = lines ; i<numlines ; i++,li++)
    {
	li->flags = *get++;
	if (li->sidenum[1] == -1)	// DOOM-0523, as P_LoadLineDefs: one-sided
	    li->flags &= ~ML_TWOSIDED;
	li->special = *get++;
	li->tag = *get++;
	for (j=0 ; j<2 ; j++)
	{
	    if (li->sidenum[j] == -1)
		continue;
	    si = &sides[li->sidenum[j]];
	    si->textureoffset = *get++ << FRACBITS;
	    si->rowoffset = *get++ << FRACBITS;
	    // DOOM-0373: raw shorts from the file, and r_segs.c indexes
	    // texturetranslation[] with them unguarded.
	    si->toptexture =
		P_SaveIndex (*get++, numtextures, "side toptexture");
	    si->bottomtexture =
		P_SaveIndex (*get++, numtextures, "side bottomtexture");
	    si->midtexture =
		P_SaveIndex (*get++, numtextures, "side midtexture");
	}
    }
    if ((size_t)((byte *)get - save_p) != bytes)
	I_Error ("P_UnArchiveWorld: read %d bytes, not the %d P_WorldBytes counted",
		 (int)((byte *)get - save_p), (int)bytes);
    save_p = (byte *)get;	
}





//
// Thinkers
//
typedef enum
{
    tc_end,
    tc_mobj

} thinkerclass_t;



//
// P_ArchiveThinkers
//
void P_ArchiveThinkers (void)
{
    thinker_t*		th;
    mobj_t*		mobj;
	
    // save off the current thinkers
    for (th = thinkercap.next ; th != &thinkercap ; th=th->next)
    {
	if (th->function.acp1 == (actionf_p1)P_MobjThinker)
	{
	    P_SaveReserve (1, "thinker tag");
	    *save_p++ = tc_mobj;
	    P_SaveReserveAligned (sizeof(*mobj), "thinker");
	    mobj = (mobj_t *)save_p;
	    memcpy (mobj, th, sizeof(*mobj));
	    save_p += sizeof(*mobj);
	    mobj->state = (state_t *)(mobj->state - states);
	    
	    if (mobj->player)
		mobj->player = (player_t *)((mobj->player-players) + 1);
	    continue;
	}
		
	// I_Error ("P_ArchiveThinkers: Unknown thinker function");
    }

    // add a terminating marker
    P_SaveReserve (1, "thinker end marker");
    *save_p++ = tc_end;	
}



//
// P_FreeAllThinkers
// Empties the thinker list, ready for the thinkers a save holds.
//
static void P_FreeAllThinkers (void)
{
    thinker_t*		currentthinker;
    thinker_t*		next;

    currentthinker = thinkercap.next;
    while (currentthinker != &thinkercap)
    {
	next = currentthinker->next;
	
	if (currentthinker->function.acp1 == (actionf_p1)P_MobjThinker)
	    P_RemoveMobj ((mobj_t *)currentthinker);
	else
	    Z_Free (currentthinker);

	currentthinker = next;
    }
    P_InitThinkers ();
}


//
// P_UnArchiveMobj
// Reads one map object after its tag, rebuilds its pointers, checks the
// numbers used as table indices, and puts it back in the world.
//
static void P_UnArchiveMobj (void)
{
    mobj_t*	mobj;
	
    P_SaveNeedAligned (sizeof(*mobj), "thinker");
    mobj = Z_Malloc (sizeof(*mobj), PU_LEVEL, NULL);
    memcpy (mobj, save_p, sizeof(*mobj));
    save_p += sizeof(*mobj);
    mobj->state = P_SaveMobjState (mobj->state);
    // DOOM-0675: sprite and frame came raw from the file and index
    // sprites[] and its frames when drawn. Only P_SetMobjState and
    // P_SpawnMobj write them, both from the state, so they are taken
    // from the state just checked.
    mobj->sprite = mobj->state->sprite;
    mobj->frame = mobj->state->frame;
    mobj->target = NULL;
    // tracer is the other mobj pointer in the image, and vanilla left it
    // as the raw address it held in the session that SAVED -- every mobj
    // of which P_RemoveMobj has just freed. A_Tracer and A_Fire read
    // through it, and A_VileAttack writes the x/y of the mobj it names,
    // so a stale or crafted value is a use-after-free write. (A_Fire
    // also hands the target cleared above to P_CheckSight, which
    // dereferences it.) Cleared like target: a revenant missile in
    // flight stops homing, and an arch-vile's flame stops following.
    mobj->tracer = NULL;
    if (mobj->player)
    {
	// Stored 1-based so that 0 can mean "not a player" in the field
	// above; index the array only after the -1 lands in range.
	int	pnum = P_SaveIndex ((int)(intptr_t)mobj->player - 1,
				    MAXPLAYERS, "mobj player");

	// DOOM-0399: in range is not the same as in the game. A save
	// naming a slot that is not playing gets a body nothing drives,
	// wearing a player pointer every "is this a player?" test in
	// the playsim believes.
	if (!playeringame[pnum])
	    I_Error ("P_UnArchiveThinkers: save gives a body to "
		     "player %d, who is not in this game", pnum + 1);

	mobj->player = &players[pnum];
	mobj->player->mo = mobj;
    }
    P_SetThingPosition (mobj);
    mobj->info = &mobjinfo[P_SaveIndex (mobj->type, NUMMOBJTYPES,
					"mobj type")];
    if (mobj->type == MT_SKULL)
	p_skullcount++;		// DOOM-0682: see p_local.h
    // Two more raw ints from the file that index tables before anything
    // checks them. movedir indexes p_enemy.c's opposite[] in
    // P_NewChaseDir and xspeed[]/yspeed[] in A_VileChase; it is a
    // dirtype_t, DI_EAST (0) through DI_NODIR (8). lastlook indexes
    // playeringame[] and then players[] on P_LookForPlayers' first pass,
    // before its own &3 wraps it; P_SpawnMobj draws it from 0..3. Every
    // save this engine writes is inside both ranges.
    mobj->movedir = P_SaveIndex (mobj->movedir, 9, "mobj movedir");
    mobj->lastlook = P_SaveIndex (mobj->lastlook, MAXPLAYERS,
				  "mobj lastlook");
    mobj->floorz = mobj->subsector->sector->floorheight;
    mobj->ceilingz = mobj->subsector->sector->ceilingheight;
    mobj->thinker.function.acp1 = (actionf_p1)P_MobjThinker;
    P_AddThinker (&mobj->thinker);
}


//
// P_UnArchiveThinkers
//
void P_UnArchiveThinkers (void)
{
    byte		tclass;
    
    P_FreeAllThinkers ();
	
    // read in saved thinkers
    while (1)
    {
	P_SaveNeed (1, "thinker tag");
	tclass = *save_p++;
	switch (tclass)
	{
	  case tc_end:
	    // P_UnArchivePlayers cleared every player's mo, and only a mobj
	    // the save names as that player's body sets it again. A save that
	    // marks a player in the game but gives them no body left mo NULL,
	    // which P_PlayerThink dereferences on the first tic -- DOOM-0397's
	    // P_SetupLevel check, for the bodies that come from a save.
	    {
		int	i;

		for (i=0 ; i<MAXPLAYERS ; i++)
		    if (playeringame[i] && !players[i].mo)
			I_Error ("P_UnArchiveThinkers: save has no body for "
				 "player %d, who is in this game", i + 1);
	    }
	    return; 	// end of list

	  case tc_mobj:
	    P_UnArchiveMobj ();
	    break;
			
	  default:
	    I_Error ("Unknown tclass %i in savegame",tclass);
	}
	
    }

}


//
// P_ArchiveSpecials
//
enum
{
    tc_ceiling,
    tc_door,
    tc_floor,
    tc_plat,
    tc_flash,
    tc_strobe,
    tc_glow,
    tc_endspecials,	// the end-of-list marker, not a special
    // New tags go after the marker, so its value and every older save's tags
    // keep their meaning. An older build stops on a save holding one of these
    // with its "Unknown tclass" error.
    tc_fireflicker,
    tc_numspecials
};


//
// The specials a save keeps, by tag: the thinker function that marks one, its
// struct, and where in that struct its sector pointer sits. Each is saved as a
// copy of the struct, with the sector stored as an index into sectors[].
// A tag added here also needs its case in P_UnArchiveSpecials' switch, or
// loading a save that holds one stops with "Unknown tclass".
//
typedef struct
{
    actionf_p1	func;
    size_t	size;
    size_t	sectoroff;
    const char*	what;		// for the out-of-room error
} specialtype_t;

// The marker's slot is empty: its NULL func never matches, because a NULL
// thinker is handled before the table is searched.
static const specialtype_t specialtypes[tc_numspecials] =
{
    [tc_ceiling] = { (actionf_p1)T_MoveCeiling, sizeof(ceiling_t),
		     offsetof(ceiling_t, sector), "ceiling" },
    [tc_door]    = { (actionf_p1)T_VerticalDoor, sizeof(vldoor_t),
		     offsetof(vldoor_t, sector), "door" },
    [tc_floor]   = { (actionf_p1)T_MoveFloor, sizeof(floormove_t),
		     offsetof(floormove_t, sector), "floor" },
    [tc_plat]    = { (actionf_p1)T_PlatRaise, sizeof(plat_t),
		     offsetof(plat_t, sector), "platform" },
    [tc_flash]   = { (actionf_p1)T_LightFlash, sizeof(lightflash_t),
		     offsetof(lightflash_t, sector), "light flash" },
    [tc_strobe]  = { (actionf_p1)T_StrobeFlash, sizeof(strobe_t),
		     offsetof(strobe_t, sector), "strobe" },
    [tc_glow]    = { (actionf_p1)T_Glow, sizeof(glow_t),
		     offsetof(glow_t, sector), "glow" },
    [tc_endspecials] = { NULL, 0, 0, NULL },
    [tc_fireflicker] = { (actionf_p1)T_FireFlicker, sizeof(fireflicker_t),
		     offsetof(fireflicker_t, sector), "fire flicker" },
};

static void P_ArchiveSpecial (thinker_t* th, int tclass)
{
    const specialtype_t*	type = &specialtypes[tclass];
    sector_t*			sec;

    P_SaveReserve (1, "special tag");
    *save_p++ = tclass;
    P_SaveReserveAligned (type->size, type->what);
    memcpy (save_p, th, type->size);
    memcpy (&sec, save_p + type->sectoroff, sizeof(sec));
    sec = (sector_t *)(sec - sectors);
    memcpy (save_p + type->sectoroff, &sec, sizeof(sec));
    save_p += type->size;
}


void P_ArchiveSpecials (void)
{
    thinker_t*		th;
    int			i;
	
    // save off the current thinkers
    for (th = thinkercap.next ; th != &thinkercap ; th=th->next)
    {
	// A NULL function is a ceiling or platform in stasis: stopped by
	// EV_CeilingCrushStop or EV_StopPlat until P_ActivateInStasisCeiling or
	// P_ActivatePlatsInStasis gives it back. Only the active lists say which.
	// Both are saved, or a stopped one would never wake after a load.
	if (th->function.acv == (actionf_v)NULL)
	{
	    for (i = 0; i < MAXCEILINGS;i++)
		if (activeceilings[i] == (ceiling_t *)th)
		    break;
	    
	    if (i<MAXCEILINGS)
	    {
		P_ArchiveSpecial (th, tc_ceiling);
		continue;
	    }

	    for (i = 0; i < MAXPLATS; i++)
		if (activeplats[i] == (plat_t *)th)
		    break;

	    if (i<MAXPLATS)
		P_ArchiveSpecial (th, tc_plat);
	    continue;
	}

	for (i = 0; i < tc_numspecials; i++)
	    if (th->function.acp1 == specialtypes[i].func)
	    {
		P_ArchiveSpecial (th, i);
		break;
	    }
    }
	
    // add a terminating marker
    P_SaveReserve (1, "special end marker");
    *save_p++ = tc_endspecials;	

}


//
// P_SectorFromSave
//
// A savegame stores each special's sector as a bare index and the
// loader turns it straight back into a pointer. The file is user data (and may
// have been written by a different level), so range-check before dereferencing.
//
static sector_t* P_SectorFromSave (const void* stored)
{
    int	index = (int)(intptr_t)stored;

    if (index < 0 || index >= numsectors)
	I_Error ("P_UnArchiveSpecials: sector index %d out of range (level has "
		 "%d)", index, numsectors);
    return &sectors[index];
}


//
// P_UnArchiveSpecial
//
// Reads one special saved by P_ArchiveSpecial into a new level-lifetime
// block. The caller turns its stored sector index back into a pointer.
//
static void* P_UnArchiveSpecial (size_t size, const char* what)
{
    void*	special;

    P_SaveNeedAligned (size, what);
    special = Z_Malloc (size, PU_LEVEL, NULL);
    memcpy (special, save_p, size);
    save_p += size;
    return special;
}


//
// P_UnArchiveSpecials
//
void P_UnArchiveSpecials (void)
{
    byte		tclass;
    ceiling_t*		ceiling;
    vldoor_t*		door;
    floormove_t*	floor;
    plat_t*		plat;
    lightflash_t*	flash;
    strobe_t*		strobe;
    glow_t*		glow;
    fireflicker_t*	flick;
	
	
    // read in saved thinkers
    while (1)
    {
	P_SaveNeed (1, "special tag");
	tclass = *save_p++;
	switch (tclass)
	{
	  case tc_endspecials:
	    return;	// end of list

	  // A ceiling or platform saved in stasis has a NULL function (see
	  // P_ArchiveSpecials). It stays NULL, so the stasis wake-up still
	  // finds it on the active list.
	  case tc_ceiling:
	    ceiling = P_UnArchiveSpecial (sizeof(*ceiling), "ceiling");
	    ceiling->sector = P_SectorFromSave (ceiling->sector);
	    ceiling->sector->specialdata = ceiling;

	    if (ceiling->thinker.function.acp1)
		ceiling->thinker.function.acp1 = (actionf_p1)T_MoveCeiling;

	    P_AddThinker (&ceiling->thinker);
	    P_AddActiveCeiling(ceiling);
	    break;
				
	  case tc_door:
	    door = P_UnArchiveSpecial (sizeof(*door), "door");
	    door->sector = P_SectorFromSave (door->sector);
	    door->sector->specialdata = door;
	    door->thinker.function.acp1 = (actionf_p1)T_VerticalDoor;
	    P_AddThinker (&door->thinker);
	    break;
				
	  case tc_floor:
	    floor = P_UnArchiveSpecial (sizeof(*floor), "floor");
	    floor->sector = P_SectorFromSave (floor->sector);
	    // DOOM-0755: T_MoveFloor copies texture into floorpic for these two
	    // types; the others never set it, so it is checked only for them.
	    if (floor->type == donutRaise || floor->type == lowerAndChange)
		floor->texture = P_SaveIndex (floor->texture, numflats,
					      "floor texture");
	    floor->sector->specialdata = floor;
	    floor->thinker.function.acp1 = (actionf_p1)T_MoveFloor;
	    P_AddThinker (&floor->thinker);
	    break;
				
	  case tc_plat:
	    plat = P_UnArchiveSpecial (sizeof(*plat), "platform");
	    plat->sector = P_SectorFromSave (plat->sector);
	    plat->sector->specialdata = plat;

	    if (plat->thinker.function.acp1)
		plat->thinker.function.acp1 = (actionf_p1)T_PlatRaise;

	    P_AddThinker (&plat->thinker);
	    P_AddActivePlat(plat);
	    break;
				
	  case tc_flash:
	    flash = P_UnArchiveSpecial (sizeof(*flash), "light flash");
	    flash->sector = P_SectorFromSave (flash->sector);
	    flash->thinker.function.acp1 = (actionf_p1)T_LightFlash;
	    P_AddThinker (&flash->thinker);
	    break;
				
	  case tc_strobe:
	    strobe = P_UnArchiveSpecial (sizeof(*strobe), "strobe");
	    strobe->sector = P_SectorFromSave (strobe->sector);
	    strobe->thinker.function.acp1 = (actionf_p1)T_StrobeFlash;
	    P_AddThinker (&strobe->thinker);
	    break;
				
	  case tc_glow:
	    glow = P_UnArchiveSpecial (sizeof(*glow), "glow");
	    glow->sector = P_SectorFromSave (glow->sector);
	    glow->thinker.function.acp1 = (actionf_p1)T_Glow;
	    P_AddThinker (&glow->thinker);
	    break;

	  case tc_fireflicker:
	    flick = P_UnArchiveSpecial (sizeof(*flick), "fire flicker");
	    flick->sector = P_SectorFromSave (flick->sector);
	    flick->thinker.function.acp1 = (actionf_p1)T_FireFlicker;
	    P_AddThinker (&flick->thinker);
	    break;
				
	  default:
	    I_Error ("P_UnarchiveSpecials:Unknown tclass %i "
		     "in savegame",tclass);
	}
	
    }

}

