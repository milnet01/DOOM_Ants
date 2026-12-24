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
//	Thinker, Ticker.
//
//-----------------------------------------------------------------------------

static const char
rcsid[] __attribute__((used)) = "$Id: p_tick.c,v 1.4 1997/02/03 16:47:55 b1 Exp $";

#include "z_zone.h"
#include "p_local.h"

#include "doomstat.h"
#include "r_state.h"		// sectors


int	leveltime;

//
// THINKERS
// All thinkers should be allocated by Z_Malloc
// so they can be operated on uniformly.
// The actual structures will vary in size,
// but the first element must be thinker_t.
//



// Both the head and tail of the thinker list.
thinker_t	thinkercap;


// Removed thinkers, unlinked from the list and chained through next, that a
// mobj pointer may still name. P_FreeRemoved frees them.
static thinker_t*	unfreed;

// P_FreeRemoved runs at the end of this many more tics.
static int		sweepsdue;


//
// P_InitThinkers
//
void P_InitThinkers (void)
{
    int		i;

    thinkercap.prev = thinkercap.next  = &thinkercap;

    // The things of the old list are gone, and a player may still name one.
    unfreed = NULL;
    sweepsdue = 0;
    for (i = 0; i < MAXPLAYERS; i++)
	players[i].attacker = NULL;

    // DOOM-0682: what is kept beside the list starts again with it.
    p_skullcount = 0;
    P_TeleportMenChanged ();
}




//
// P_NextMobj
//
mobj_t* P_NextMobj (mobj_t* mo)
{
    thinker_t*	th;

    for (th = mo ? mo->thinker.next : thinkercap.next ;
	 th != &thinkercap ;
	 th = th->next)
	if (th->function.acp1 == (actionf_p1)P_MobjThinker)
	    return (mobj_t *)th;
    return NULL;
}


//
// P_AddThinker
// Adds a new thinker at the end of the list.
//
void P_AddThinker (thinker_t* thinker)
{
    thinkercap.prev->next = thinker;
    thinker->next = &thinkercap;
    thinker->prev = thinkercap.prev;
    thinkercap.prev = thinker;
}



//
// P_RemoveThinker
// Deallocation is lazy -- it will not actually be freed
// until its thinking turn comes up.
//
void P_RemoveThinker (thinker_t* thinker)
{
  // -1 marks it removed; P_RunThinkers unlinks and frees it.
  thinker->function.acv = (actionf_v)(-1);
}


//
// P_SweepRemovedMobj
// A thing that something may name was removed. It is unlinked this tic, or the
// next when its turn in P_RunThinkers has passed, so both tics are swept.
//
void P_SweepRemovedMobj (void)
{
    sweepsdue = 2;
}


//
// P_SweepName
// Play forgets a removed thing. A demo goes on reading it, as id's game did,
// so there its block is marked, prev naming itself, to be kept.
//
static void P_SweepName (mobj_t** name)
{
    thinker_t*	th = (thinker_t *)*name;

    if (!th || th->function.acv != (actionf_v)(-1))
	return;
    if (!DEMO_KEEPS_1997_RULES)
	*name = NULL;
    else if (th->prev == NULL)	// unlinked, so prev is spare
	th->prev = th;
}


//
// P_FreeRemoved
// Sweeps every pointer that names a thing for longer than one call, then
// frees the unlinked blocks that no pointer needs.
//
static void P_FreeRemoved (void)
{
    mobj_t*	mo;
    thinker_t**	link;
    thinker_t*	th;
    int		i;

    for (mo = P_NextMobj (NULL); mo; mo = P_NextMobj (mo))
    {
	P_SweepName (&mo->target);
	P_SweepName (&mo->tracer);
    }
    for (i = 0; i < numsectors; i++)
	P_SweepName (&sectors[i].soundtarget);
    for (i = 0; i < MAXPLAYERS; i++)
	P_SweepName (&players[i].attacker);

    link = &unfreed;
    while ((th = *link) != NULL)
    {
	if (th->prev == th)
	{
	    th->prev = NULL;	// unmarked, for the next sweep
	    link = &th->next;
	}
	else
	{
	    *link = th->next;
	    Z_Free (th);
	}
    }
}






//
// P_RunThinkers
//
#ifdef DOOM_DEV
// DOOM-0294 developer view: hold the monsters still so a moving thing can be
// looked at from several angles. MONSTERS AND THEIR MISSILES ONLY -- doors,
// lifts, platforms, animated textures and every other special keep running,
// because freezing those would strand you behind whatever door happened to be
// shut at the time. Developer builds only (make DEV=1).
int	dev_freezemonsters;

static boolean P_DevFrozen (thinker_t* th)
{
    mobj_t* mo;

    if (!dev_freezemonsters || th->function.acp1 != (actionf_p1)P_MobjThinker)
	return false;
    mo = (mobj_t *)th;
    return (mo->flags & (MF_COUNTKILL | MF_MISSILE)) != 0;
}
#endif

void P_RunThinkers (void)
{
    thinker_t*	currentthinker;

    currentthinker = thinkercap.next;
    while (currentthinker != &thinkercap)
    {
	if ( currentthinker->function.acv == (actionf_v)(-1) )
	{
	    // DOOM-0398: the advance below used to read this thinker's next
	    // link AFTER the Z_Free, which works only because Z_Free does not
	    // scrub the block. Read it while it is still ours. Only this
	    // branch is hoisted: on the other one the link must be read AFTER
	    // the thinker runs, because P_AddThinker appends to the list and a
	    // thinker spawned by the last one is meant to run this same tic.
	    thinker_t*	nextthinker = currentthinker->next;

	    // time to remove it
	    currentthinker->next->prev = currentthinker->prev;
	    currentthinker->prev->next = currentthinker->next;
	    if (sweepsdue)
	    {
		// Something may name it: P_FreeRemoved decides.
		currentthinker->prev = NULL;
		currentthinker->next = unfreed;
		unfreed = currentthinker;
	    }
	    else
		Z_Free (currentthinker);
	    currentthinker = nextthinker;
	}
	else
	{
	    if (currentthinker->function.acp1
#ifdef DOOM_DEV
		&& !P_DevFrozen (currentthinker)
#endif
		)
		currentthinker->function.acp1 (currentthinker);

	    currentthinker = currentthinker->next;
	}
    }

    if (sweepsdue)
    {
	sweepsdue--;
	P_FreeRemoved ();
    }
}



//
// P_Ticker
//

void P_Ticker (void)
{
    int		i;
    
    // run the tic
    if (paused)
	return;
		
    // pause if in menu and at least one tic has been run. viewz == 1 is the
    // "no tic yet" mark P_SetupLevel leaves; the first P_PlayerThink sets
    // the real eye height over it.
    if ( !netgame
	 && menuactive
	 && !demoplayback
	 && players[consoleplayer].viewz != 1)
    {
	return;
    }
    
		
    for (i=0 ; i<MAXPLAYERS ; i++)
	if (playeringame[i])
	    P_PlayerThink (&players[i]);
			
    P_RunThinkers ();
    P_UpdateSpecials ();
    P_RespawnSpecials ();

    // for par times
    leveltime++;	
}

