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
//	Intermission screens.
//
//-----------------------------------------------------------------------------

static const char
rcsid[] __attribute__((used)) = "$Id: wi_stuff.c,v 1.7 1997/02/03 22:45:13 b1 Exp $";

#include <stdio.h>

#include "z_zone.h"

#include "m_random.h"
#include "m_swap.h"

#include "i_system.h"

#include "w_wad.h"

#include "g_game.h"

#include "r_local.h"
#include "s_sound.h"

#include "doomstat.h"

// Data.
#include "sounds.h"

// Needs access to LFB.
#include "v_video.h"

#include "wi_stuff.h"
#include "wi_tally.h"

//
// Data needed to add patches to full screen intermission pics.
// Patches are statistics messages, and animations.
// Loads of by-pixel layout and placement, offsets etc.
//


//
// NUMEPISODES and NUMMAPS size the DOOM and Ultimate DOOM tables: up to four
// episodes of nine maps. DOOM II (commercial) has one episode of NUMCMAPS
// maps instead.
#define NUMEPISODES	4
#define NUMMAPS		9
#define NUMCMAPS	32


// GLOBAL LOCATIONS
#define WI_TITLEY		2
#define WI_SPACINGY    		33

// SINGPLE-PLAYER STUFF
#define SP_STATSX		50
#define SP_STATSY		50

#define SP_TIMEX		16
#define SP_TIMEY		(ORIGHEIGHT-32)	// logical UI position (DOOM-0027)


// NET GAME STUFF
#define NG_STATSY		50

#define NG_SPACINGX    		64


// DEATHMATCH STUFF
#define DM_MATRIXX		42
#define DM_MATRIXY		68

#define DM_SPACINGX		40

#define DM_TOTALSX		269

#define DM_KILLERSX		10
#define DM_KILLERSY		100
#define DM_VICTIMSX    		5
#define DM_VICTIMSY		50




typedef enum
{
    ANIM_ALWAYS,
    ANIM_RANDOM,
    ANIM_LEVEL

} animenum_t;

typedef struct
{
    int		x;
    int		y;
    
} point_t;


//
// Animation.
// There is another anim_t used in p_spec.
//
typedef struct
{
    animenum_t	type;

    // period in tics between animations
    int		period;

    // number of animation frames
    int		nanims;

    // location of animation
    point_t	loc;

    // ALWAYS: n/a,
    // RANDOM: period deviation (<256),
    // LEVEL: level
    int		data1;

    // ALWAYS: n/a,
    // RANDOM: random base period,
    // LEVEL: n/a
    int		data2; 

    // actual graphics for frames of animations
    patch_t*	p[3]; 

    // following must be initialized to zero before use!

    // next value of bcnt (used in conjunction with period)
    int		nexttic;

    // last drawn animation frame
    int		lastdrawn;

    // next frame number to animate
    int		ctr;
    
    // used by RANDOM and LEVEL when animating
    int		state;  

} anim_t;


// Where each level sits on its episode's world map, indexed by wbs->epsd, which
// counts from 0. In brackets: the episode number the player sees.
static point_t lnodes[NUMEPISODES][NUMMAPS] =
{
    // Episode 0 (1) World Map
    {
	{ 185, 164 },	// location of level 0 (CJ)
	{ 148, 143 },	// location of level 1 (CJ)
	{ 69, 122 },	// location of level 2 (CJ)
	{ 209, 102 },	// location of level 3 (CJ)
	{ 116, 89 },	// location of level 4 (CJ)
	{ 166, 55 },	// location of level 5 (CJ)
	{ 71, 56 },	// location of level 6 (CJ)
	{ 135, 29 },	// location of level 7 (CJ)
	{ 71, 24 }	// location of level 8 (CJ)
    },

    // Episode 1 (2) World Map
    {
	{ 254, 25 },	// location of level 0 (CJ)
	{ 97, 50 },	// location of level 1 (CJ)
	{ 188, 64 },	// location of level 2 (CJ)
	{ 128, 78 },	// location of level 3 (CJ)
	{ 214, 92 },	// location of level 4 (CJ)
	{ 133, 130 },	// location of level 5 (CJ)
	{ 208, 136 },	// location of level 6 (CJ)
	{ 148, 140 },	// location of level 7 (CJ)
	{ 235, 158 }	// location of level 8 (CJ)
    },

    // Episode 2 (3) World Map
    {
	{ 156, 168 },	// location of level 0 (CJ)
	{ 48, 154 },	// location of level 1 (CJ)
	{ 174, 95 },	// location of level 2 (CJ)
	{ 265, 75 },	// location of level 3 (CJ)
	{ 130, 48 },	// location of level 4 (CJ)
	{ 279, 23 },	// location of level 5 (CJ)
	{ 198, 48 },	// location of level 6 (CJ)
	{ 140, 25 },	// location of level 7 (CJ)
	{ 281, 136 }	// location of level 8 (CJ)
    }

};


//
// Animation locations for episode 0 (1).
// Using patches saves a lot of space,
//  as they replace 320x200 full screen frames.
//
static anim_t epsd0animinfo[] =
{
    { ANIM_ALWAYS, TICRATE/3, 3, { 224, 104 } },
    { ANIM_ALWAYS, TICRATE/3, 3, { 184, 160 } },
    { ANIM_ALWAYS, TICRATE/3, 3, { 112, 136 } },
    { ANIM_ALWAYS, TICRATE/3, 3, { 72, 112 } },
    { ANIM_ALWAYS, TICRATE/3, 3, { 88, 96 } },
    { ANIM_ALWAYS, TICRATE/3, 3, { 64, 48 } },
    { ANIM_ALWAYS, TICRATE/3, 3, { 192, 40 } },
    { ANIM_ALWAYS, TICRATE/3, 3, { 136, 16 } },
    { ANIM_ALWAYS, TICRATE/3, 3, { 80, 16 } },
    { ANIM_ALWAYS, TICRATE/3, 3, { 64, 24 } }
};

static anim_t epsd1animinfo[] =
{
    { ANIM_LEVEL, TICRATE/3, 1, { 128, 136 }, 1 },
    { ANIM_LEVEL, TICRATE/3, 1, { 128, 136 }, 2 },
    { ANIM_LEVEL, TICRATE/3, 1, { 128, 136 }, 3 },
    { ANIM_LEVEL, TICRATE/3, 1, { 128, 136 }, 4 },
    { ANIM_LEVEL, TICRATE/3, 1, { 128, 136 }, 5 },
    { ANIM_LEVEL, TICRATE/3, 1, { 128, 136 }, 6 },
    { ANIM_LEVEL, TICRATE/3, 1, { 128, 136 }, 7 },
    { ANIM_LEVEL, TICRATE/3, 3, { 192, 144 }, 8 },
    { ANIM_LEVEL, TICRATE/3, 1, { 128, 136 }, 8 }
};

static anim_t epsd2animinfo[] =
{
    { ANIM_ALWAYS, TICRATE/3, 3, { 104, 168 } },
    { ANIM_ALWAYS, TICRATE/3, 3, { 40, 136 } },
    { ANIM_ALWAYS, TICRATE/3, 3, { 160, 96 } },
    { ANIM_ALWAYS, TICRATE/3, 3, { 104, 80 } },
    { ANIM_ALWAYS, TICRATE/3, 3, { 120, 32 } },
    { ANIM_ALWAYS, TICRATE/4, 3, { 40, 0 } }
};

static int NUMANIMS[NUMEPISODES] =
{
    sizeof(epsd0animinfo)/sizeof(anim_t),
    sizeof(epsd1animinfo)/sizeof(anim_t),
    sizeof(epsd2animinfo)/sizeof(anim_t)
};

static anim_t *anims[NUMEPISODES] =
{
    epsd0animinfo,
    epsd1animinfo,
    epsd2animinfo
};


//
// GENERAL DATA
//

//
// Locally used stuff.
//


// States for single-player
#define SP_KILLS		0
#define SP_ITEMS		2
#define SP_SECRET		4
#define SP_FRAGS		6 
#define SP_TIME			8 
#define SP_PAR			ST_TIME

#define SP_PAUSE		1

// in seconds
#define SHOWNEXTLOCDELAY	4


// used to accelerate or skip a stage
static int		acceleratestage;

// wbs->pnum
static int		me;

// Which screen is up: StatCount (which runs dm_state, ng_state or sp_state,
// below, for the game type), ShowNextLoc or NoState.
static stateenum_t	state;

// contains information passed into intermission
static wbstartstruct_t*	wbs;

static wbplayerstruct_t* plrs;  // wbs->plyr[]

// Countdown for the ShowNextLoc and NoState screens.
static int 		cnt;  

// Tics since the intermission began: paces the background animation and
// the counting sounds.
static int 		bcnt;

// The numbers on screen while they count up to the real totals. cnt_time and
// cnt_par are single-player only; cnt_pause times the pause between stats on
// all three stat screens.
static int		cnt_kills[MAXPLAYERS];
static int		cnt_items[MAXPLAYERS];
static int		cnt_secret[MAXPLAYERS];
static int		cnt_time;
static int		cnt_par;
static int		cnt_pause;


//
//	GRAPHICS
//

// background (map of levels).
static patch_t*		bg;

// You Are Here graphic
static patch_t*		yah[2]; 

// splat
static patch_t*		splat;

// %, : graphics
static patch_t*		percent;
static patch_t*		colon;

// 0-9 graphic
static patch_t*		num[10];

// minus sign
static patch_t*		wiminus;

// "Finished!" graphics
static patch_t*		finished;

// "Entering" graphic
static patch_t*		entering; 

// "secret"
static patch_t*		sp_secret;

 // "Kills", "Scrt", "Items", "Frags"
static patch_t*		kills;
static patch_t*		secret;
static patch_t*		items;
static patch_t*		frags;

// Time sucks.
static patch_t*		timelabel;
static patch_t*		par;
static patch_t*		sucks;

// "killers", "victims"
static patch_t*		killers;
static patch_t*		victims; 

// "Total", your face, your dead face
static patch_t*		total;
static patch_t*		star;
static patch_t*		bstar;

// "red P[1..MAXPLAYERS]"
static patch_t*		p[MAXPLAYERS];

// "gray P[1..MAXPLAYERS]"
static patch_t*		bp[MAXPLAYERS];

 // Name graphics of each level (centered)
static patch_t**	lnames;		// NULL while no intermission's lumps are loaded
static int		loadedEpsd;	// the episode WI_loadData loaded lumps for (DOOM-0676)
void WI_unloadData(void);	// WI_End and WI_loadData call it before its definition

//
// CODE
//

// slam background
void WI_slamBackground(void)
{
    memcpy(screens[0], screens[1], SCREENWIDTH * SCREENHEIGHT);
    V_MarkRect (0, 0, SCREENWIDTH, SCREENHEIGHT);
}

// Draws "<Levelname> Finished!"
void WI_drawLF(void)
{
    int y = WI_TITLEY;

    // draw <LevelName> 
    V_DrawPatch((ORIGWIDTH - SHORT(lnames[wbs->last]->width))/2,
		y, SCREEN_FG, lnames[wbs->last]);

    // draw "Finished!"
    y += (5*SHORT(lnames[wbs->last]->height))/4;

    V_DrawPatch((ORIGWIDTH - SHORT(finished->width))/2,
		y, SCREEN_FG, finished);
}



// Draws "Entering <LevelName>"
void WI_drawEL(void)
{
    int y = WI_TITLEY;

    // draw "Entering"
    V_DrawPatch((ORIGWIDTH - SHORT(entering->width))/2,
		y, SCREEN_FG, entering);

    // draw level
    y += (5*SHORT(lnames[wbs->next]->height))/4;

    V_DrawPatch((ORIGWIDTH - SHORT(lnames[wbs->next]->width))/2,
		y, SCREEN_FG, lnames[wbs->next]);

}

void
WI_drawOnLnode
( int		n,
  patch_t*	c[],
  int		nc )	// how many pictures c holds: try each in turn (DOOM-0676)
{

    int		i;
    int		left;
    int		top;
    int		right;
    int		bottom;
    boolean	fits = false;

    i = 0;
    do
    {
	left = lnodes[wbs->epsd][n].x - SHORT(c[i]->leftoffset);
	top = lnodes[wbs->epsd][n].y - SHORT(c[i]->topoffset);
	right = left + SHORT(c[i]->width);
	bottom = top + SHORT(c[i]->height);

	if (left >= 0
	    && right < ORIGWIDTH
	    && top >= 0
	    && bottom < ORIGHEIGHT)
	{
	    fits = true;
	}
	else
	{
	    i++;
	}
    } while (!fits && i!=nc);

    if (fits && i<nc)
    {
	V_DrawPatch(lnodes[wbs->epsd][n].x, lnodes[wbs->epsd][n].y,
		    SCREEN_FG, c[i]);
    }
    else
    {
	// DEBUG
	printf("Could not place patch on level %d", n+1); 
    }
}



// Only DOOM 1's first three episodes have an animated intermission map.
static boolean WI_hasAnimatedBack(void)
{
    return gamemode != commercial && wbs->epsd <= 2;
}

void WI_initAnimatedBack(void)
{
    int		i;
    anim_t*	a;

    if (!WI_hasAnimatedBack())
	return;

    for (i=0;i<NUMANIMS[wbs->epsd];i++)
    {
	a = &anims[wbs->epsd][i];

	// init variables
	a->ctr = -1;

	// specify the next time to draw it
	if (a->type == ANIM_ALWAYS)
	    a->nexttic = bcnt + 1 + (M_Random()%a->period);
	else if (a->type == ANIM_RANDOM)
	    a->nexttic = bcnt + 1 + a->data2+(M_Random()%a->data1);
	else if (a->type == ANIM_LEVEL)
	    a->nexttic = bcnt + 1;
    }

}

void WI_updateAnimatedBack(void)
{
    int		i;
    anim_t*	a;

    if (!WI_hasAnimatedBack())
	return;

    for (i=0;i<NUMANIMS[wbs->epsd];i++)
    {
	a = &anims[wbs->epsd][i];

	if (bcnt == a->nexttic)
	{
	    switch (a->type)
	    {
	      case ANIM_ALWAYS:
		if (++a->ctr >= a->nanims) a->ctr = 0;
		a->nexttic = bcnt + a->period;
		break;

	      case ANIM_RANDOM:
		a->ctr++;
		if (a->ctr == a->nanims)
		{
		    a->ctr = -1;
		    a->nexttic = bcnt+a->data2+(M_Random()%a->data1);
		}
		else a->nexttic = bcnt + a->period;
		break;
		
	      case ANIM_LEVEL:
		// Episode 2's animation 7 (three frames, shown when the next
		// map is E2M9) does not advance while the stats count, so it
		// first appears, and plays, once the tally is done.
		if (!(state == StatCount && i == 7)
		    && wbs->next == a->data1)
		{
		    a->ctr++;
		    if (a->ctr == a->nanims) a->ctr--;
		    a->nexttic = bcnt + a->period;
		}
		break;
	    }
	}

    }

}

void WI_drawAnimatedBack(void)
{
    int			i;
    anim_t*		a;

    if (!WI_hasAnimatedBack())
	return;

    for (i=0 ; i<NUMANIMS[wbs->epsd] ; i++)
    {
	a = &anims[wbs->epsd][i];

	if (a->ctr >= 0)
	    V_DrawPatch(a->loc.x, a->loc.y, SCREEN_FG, a->p[a->ctr]);
    }

}

//
// Draws a number.
// If digits > 0, then use that many digits minimum,
//  otherwise only use as many as necessary.
// Returns new x position.
//

int
WI_drawNum
( int		x,
  int		y,
  int		n,
  int		digits )
{

    int		fontwidth = SHORT(num[0]->width);
    int		neg;
    int		temp;

    if (digits < 0)
    {
	if (!n)
	{
	    // make variable-length zeros 1 digit long
	    digits = 1;
	}
	else
	{
	    // figure out # of digits in #
	    digits = 0;
	    temp = n;

	    while (temp)
	    {
		temp /= 10;
		digits++;
	    }
	}
    }

    neg = n < 0;
    if (neg)
	n = -n;

    // if non-number, do not draw it
    if (n == NOTANUMBER)
	return 0;

    // draw the new number
    while (digits--)
    {
	x -= fontwidth;
	V_DrawPatch(x, y, SCREEN_FG, num[ n % 10 ]);
	n /= 10;
    }

    // draw a minus sign if necessary
    if (neg)
	V_DrawPatch(x-=8, y, SCREEN_FG, wiminus);

    return x;

}

void
WI_drawPercent
( int		x,
  int		y,
  int		value )
{
    if (value < 0)
	return;

    V_DrawPatch(x, y, SCREEN_FG, percent);
    WI_drawNum(x, y, value, -1);
}



//
// Display level completion time and par,
//  or "sucks" message if overflow.
//
#define WI_MAXSHOWNTIME		(59*60 + 59)	// 59:59, the longest mm:ss

void
WI_drawTime
( int		x,
  int		y,
  int		t )
{

    int		div;
    int		n;

    if (t<0)
	return;

    if (t <= WI_MAXSHOWNTIME)
    {
	div = 1;

	do
	{
	    n = (t / div) % 60;
	    x = WI_drawNum(x, y, n, 2) - SHORT(colon->width);
	    div *= 60;

	    // draw
	    if (div==60 || t / div)
		V_DrawPatch(x, y, SCREEN_FG, colon);
	    
	} while (t / div);
    }
    else
    {
	// "sucks"
	V_DrawPatch(x - SHORT(sucks->width), y, SCREEN_FG, sucks); 
    }
}


void WI_End(void)
{
    WI_unloadData();
}

void WI_initNoState(void)
{
    state = NoState;
    acceleratestage = 0;
    cnt = 10;
}

void WI_updateNoState(void) {

    WI_updateAnimatedBack();

    if (!--cnt)
    {
	WI_End();
	G_WorldDone();
    }

}

static boolean		snl_pointeron = false;


void WI_initShowNextLoc(void)
{
    state = ShowNextLoc;
    acceleratestage = 0;
    cnt = SHOWNEXTLOCDELAY * TICRATE;

    WI_initAnimatedBack();
}

void WI_updateShowNextLoc(void)
{
    WI_updateAnimatedBack();

    if (!--cnt || acceleratestage)
	WI_initNoState();
    else
	snl_pointeron = (cnt & 31) < 20;
}

void WI_drawShowNextLoc(void)
{

    int		i;
    int		last;

    WI_slamBackground();

    // draw animated background
    WI_drawAnimatedBack(); 

    if ( gamemode != commercial)
    {
	// Episode 4 has no world map: no splats and no pointer.
  	if (wbs->epsd > 2)
	{
	    WI_drawEL();
	    return;
	}
	
	// Index 8 is the secret level (ExM9), off the path between maps:
	// coming back from it, splat every map before the one being entered.
	last = (wbs->last == 8) ? wbs->next - 1 : wbs->last;

	// draw a splat on taken cities.
	for (i=0 ; i<=last ; i++)
	    WI_drawOnLnode(i, &splat, 1);

	// splat the secret level?
	if (wbs->didsecret)
	    WI_drawOnLnode(8, &splat, 1);

	// draw flashing ptr
	if (snl_pointeron)
	    WI_drawOnLnode(wbs->next, yah, 2);
    }

    // draws which level you are entering.. DOOM II draws nothing on the way
    // to MAP31 (index 30), its first secret level.
    if ( (gamemode != commercial)
	 || wbs->next != 30)
	WI_drawEL();  

}

void WI_drawNoState(void)
{
    snl_pointeron = true;
    WI_drawShowNextLoc();
}

int WI_fragSum(int playernum)
{
    int		i;
    int		frags = 0;
    
    for (i=0 ; i<MAXPLAYERS ; i++)
    {
	if (playeringame[i]
	    && i!=playernum)
	{
	    frags += plrs[playernum].frags[i];
	}
    }

	
    // JDC hack - negative frags.
    frags -= plrs[playernum].frags[playernum];

    return frags;
}



static int		dm_state;
static int		dm_frags[MAXPLAYERS][MAXPLAYERS];
static int		dm_totals[MAXPLAYERS];



void WI_initDeathmatchStats(void)
{

    int		i;
    int		j;

    state = StatCount;
    acceleratestage = 0;
    dm_state = 1;

    cnt_pause = TICRATE;

    for (i=0 ; i<MAXPLAYERS ; i++)
    {
	if (playeringame[i])
	{
	    for (j=0 ; j<MAXPLAYERS ; j++)
		if (playeringame[j])
		    dm_frags[i][j] = 0;

	    dm_totals[i] = 0;
	}
    }
    
    WI_initAnimatedBack();
}



// The stat screens' odd stages: a pause, then on to the next stage.
static void WI_tickPause(int* stage)
{
    if (!--cnt_pause)
    {
	(*stage)++;
	cnt_pause = TICRATE;
    }
}

// Leaves a finished stat screen: DOOM II goes straight on, DOOM shows the map
// first. The deathmatch screen leaves with its own sound.
static void WI_leaveStats(int sound)
{
    S_StartSound(0, sound);

    if (gamemode == commercial)
	WI_initNoState();
    else
	WI_initShowNextLoc();
}

void WI_updateDeathmatchStats(void)
{

    int		i;
    int		j;
    
    boolean	stillticking;

    WI_updateAnimatedBack();

    if (acceleratestage && dm_state != 4)
    {
	acceleratestage = 0;

	for (i=0 ; i<MAXPLAYERS ; i++)
	{
	    if (playeringame[i])
	    {
		for (j=0 ; j<MAXPLAYERS ; j++)
		    if (playeringame[j])
			dm_frags[i][j] = WI_clampFrags (plrs[i].frags[j]);

		dm_totals[i] = WI_clampFrags (WI_fragSum(i));
	    }
	}
	

	S_StartSound(0, sfx_barexp);
	dm_state = 4;
    }

    
    if (dm_state == 2)
    {
	if (!(bcnt&3))
	    S_StartSound(0, sfx_pistol);
	
	stillticking = false;

	for (i=0 ; i<MAXPLAYERS ; i++)
	{
	    if (playeringame[i])
	    {
		for (j=0 ; j<MAXPLAYERS ; j++)
		{
		    if (playeringame[j]
			&& WI_stepFragTally (&dm_frags[i][j], plrs[i].frags[j],
					     DEMO_KEEPS_1997_RULES))
			stillticking = true;
		}
		dm_totals[i] = WI_fragSum(i);

		if (dm_totals[i] > 99)
		    dm_totals[i] = 99;
		
		if (dm_totals[i] < -99)
		    dm_totals[i] = -99;
	    }
	    
	}
	if (!stillticking)
	{
	    S_StartSound(0, sfx_barexp);
	    dm_state++;
	}

    }
    else if (dm_state == 4)
    {
	if (acceleratestage)
	    WI_leaveStats(sfx_slop);
    }
    else if (dm_state & 1)
	WI_tickPause(&dm_state);
}



// One player's label in the deathmatch table, centred on x, with mark drawn
// over it for the console player.
static void WI_drawDMLabel(int x, int y, int i, patch_t* mark)
{
    V_DrawPatch(x-SHORT(p[i]->width)/2, y, SCREEN_FG, p[i]);

    if (i == me)
	V_DrawPatch(x-SHORT(p[i]->width)/2, y, SCREEN_FG, mark);
}

void WI_drawDeathmatchStats(void)
{

    int		i;
    int		j;
    int		x;
    int		y;
    int		w;
    


    WI_slamBackground();
    
    // draw animated background
    WI_drawAnimatedBack(); 
    WI_drawLF();

    // draw stat titles (top line)
    V_DrawPatch(DM_TOTALSX-SHORT(total->width)/2,
		DM_MATRIXY-WI_SPACINGY+10,
		SCREEN_FG,
		total);
    
    V_DrawPatch(DM_KILLERSX, DM_KILLERSY, SCREEN_FG, killers);
    V_DrawPatch(DM_VICTIMSX, DM_VICTIMSY, SCREEN_FG, victims);

    // draw P?
    x = DM_MATRIXX + DM_SPACINGX;
    y = DM_MATRIXY;

    for (i=0 ; i<MAXPLAYERS ; i++)
    {
	if (playeringame[i])
	{
	    WI_drawDMLabel(x, DM_MATRIXY - WI_SPACINGY, i, bstar);	// column
	    WI_drawDMLabel(DM_MATRIXX, y, i, star);			// row
	}
	else
	{
	    // V_DrawPatch(x-SHORT(bp[i]->width)/2,
	    //   DM_MATRIXY - WI_SPACINGY, SCREEN_FG, bp[i]);
	    // V_DrawPatch(DM_MATRIXX-SHORT(bp[i]->width)/2,
	    //   y, SCREEN_FG, bp[i]);
	}
	x += DM_SPACINGX;
	y += WI_SPACINGY;
    }

    // draw stats
    y = DM_MATRIXY+10;
    w = SHORT(num[0]->width);

    for (i=0 ; i<MAXPLAYERS ; i++)
    {
	x = DM_MATRIXX + DM_SPACINGX;

	if (playeringame[i])
	{
	    for (j=0 ; j<MAXPLAYERS ; j++)
	    {
		if (playeringame[j])
		    WI_drawNum(x+w, y, dm_frags[i][j], 2);

		x += DM_SPACINGX;
	    }
	    WI_drawNum(DM_TOTALSX+w, y, dm_totals[i], 2);
	}
	y += WI_SPACINGY;
    }
}

static int	cnt_frags[MAXPLAYERS];
static int	dofrags;
static int	ng_state;

void WI_initNetgameStats(void)
{

    int i;

    state = StatCount;
    acceleratestage = 0;
    ng_state = 1;

    cnt_pause = TICRATE;

    // dofrags is a static the loop below adds into, so reset it each level:
    // it says whether THIS level has frags (it picks the frags column and
    // where the table starts).
    dofrags = 0;

    for (i=0 ; i<MAXPLAYERS ; i++)
    {
	if (!playeringame[i])
	    continue;

	cnt_kills[i] = cnt_items[i] = cnt_secret[i] = cnt_frags[i] = 0;

	dofrags += WI_fragSum(i);
    }

    dofrags = !!dofrags;

    WI_initAnimatedBack();
}



// The netgame screen's four columns, counted in turn at ng_state 2, 4, 6, 8.
// The single-player screen counts the first three of them.
enum { NG_KILLS, NG_ITEMS, NG_SECRET, NG_FRAGS };

static int* const ng_counts[] = { cnt_kills, cnt_items, cnt_secret, cnt_frags };

// What player i's number in column col counts up to.
static int WI_statTotal(int col, int i)
{
    switch (col)
    {
      case NG_KILLS:	return (plrs[i].skills * 100) / wbs->maxkills;
      case NG_ITEMS:	return (plrs[i].sitems * 100) / wbs->maxitems;
      case NG_SECRET:	return (plrs[i].ssecret * 100) / wbs->maxsecret;
      default:		return WI_fragSum(i);
    }
}

// Steps every player's number in column col by step, stopping each at its
// total. Returns true while any is still counting.
static boolean WI_countNetColumn(int col, int step)
{
    int		i;
    int		total;
    int*	counts = ng_counts[col];
    boolean	stillticking = false;

    for (i=0 ; i<MAXPLAYERS ; i++)
    {
	if (!playeringame[i])
	    continue;

	counts[i] += step;
	total = WI_statTotal(col, i);

	if (counts[i] >= total)
	    counts[i] = total;
	else
	    stillticking = true;
    }
    return stillticking;
}

void WI_updateNetgameStats(void)
{

    int		i;
    int		col;

    WI_updateAnimatedBack();

    if (acceleratestage && ng_state != 10)
    {
	acceleratestage = 0;

	for (i=0 ; i<MAXPLAYERS ; i++)
	{
	    if (!playeringame[i])
		continue;

	    cnt_kills[i] = WI_statTotal(NG_KILLS, i);
	    cnt_items[i] = WI_statTotal(NG_ITEMS, i);
	    cnt_secret[i] = WI_statTotal(NG_SECRET, i);

	    if (dofrags)
		cnt_frags[i] = WI_statTotal(NG_FRAGS, i);
	}
	S_StartSound(0, sfx_barexp);
	ng_state = 10;
    }

    if (ng_state == 2 || ng_state == 4 || ng_state == 6 || ng_state == 8)
    {
	col = ng_state/2 - 1;

	if (!(bcnt&3))
	    S_StartSound(0, sfx_pistol);

	// Percentages count up 2 a tic, frags 1.
	if (!WI_countNetColumn(col, col == NG_FRAGS ? 1 : 2))
	{
	    if (col == NG_FRAGS)
	    {
		S_StartSound(0, sfx_pldeth);
		ng_state++;
	    }
	    else
	    {
		S_StartSound(0, sfx_barexp);
		// After secrets, skip the frags column and its pause when
		// this level has no frags.
		ng_state += (col == NG_SECRET) ? 1 + 2*!dofrags : 1;
	    }
	}
    }
    else if (ng_state == 10)
    {
	if (acceleratestage)
	    WI_leaveStats(sfx_sgcock);
    }
    else if (ng_state & 1)
	WI_tickPause(&ng_state);
}



void WI_drawNetgameStats(void)
{
    int		i;
    int		x;
    int		y;
    int		pwidth = SHORT(percent->width);
    // The table's left edge: further right when there is no frags column.
    const int	statsx = 32 + SHORT(star->width)/2 + 32*!dofrags;

    WI_slamBackground();
    
    // draw animated background
    WI_drawAnimatedBack(); 

    WI_drawLF();

    // draw stat titles (top line)
    V_DrawPatch(statsx+NG_SPACINGX-SHORT(kills->width),
		NG_STATSY, SCREEN_FG, kills);

    V_DrawPatch(statsx+2*NG_SPACINGX-SHORT(items->width),
		NG_STATSY, SCREEN_FG, items);

    V_DrawPatch(statsx+3*NG_SPACINGX-SHORT(secret->width),
		NG_STATSY, SCREEN_FG, secret);
    
    if (dofrags)
	V_DrawPatch(statsx+4*NG_SPACINGX-SHORT(frags->width),
		    NG_STATSY, SCREEN_FG, frags);

    // draw stats
    y = NG_STATSY + SHORT(kills->height);

    for (i=0 ; i<MAXPLAYERS ; i++)
    {
	if (!playeringame[i])
	    continue;

	x = statsx;
	V_DrawPatch(x-SHORT(p[i]->width), y, SCREEN_FG, p[i]);

	if (i == me)
	    V_DrawPatch(x-SHORT(p[i]->width), y, SCREEN_FG, star);

	x += NG_SPACINGX;
	WI_drawPercent(x-pwidth, y+10, cnt_kills[i]);	x += NG_SPACINGX;
	WI_drawPercent(x-pwidth, y+10, cnt_items[i]);	x += NG_SPACINGX;
	WI_drawPercent(x-pwidth, y+10, cnt_secret[i]);	x += NG_SPACINGX;

	if (dofrags)
	    WI_drawNum(x, y+10, cnt_frags[i], -1);

	y += WI_SPACINGY;
    }

}

static int	sp_state;

// The counts start at -1: WI_drawPercent and WI_drawTime draw nothing for a
// negative number, so each stat appears only when its counting starts. The
// netgame screen starts at 0 and shows "0%" at once.
void WI_initStats(void)
{
    state = StatCount;
    acceleratestage = 0;
    sp_state = 1;
    cnt_kills[0] = cnt_items[0] = cnt_secret[0] = -1;
    cnt_time = cnt_par = -1;
    cnt_pause = TICRATE;

    WI_initAnimatedBack();
}

// Counts one of the console player's percentages up 2 and, once it reaches its
// total, moves on to the next stage.
static void WI_countStat(int* count, int col)
{
    const int	total = WI_statTotal(col, me);

    *count += 2;

    if (!(bcnt&3))
	S_StartSound(0, sfx_pistol);

    if (*count >= total)
    {
	*count = total;
	S_StartSound(0, sfx_barexp);
	sp_state++;
    }
}

void WI_updateStats(void)
{

    WI_updateAnimatedBack();

    if (acceleratestage && sp_state != 10)
    {
	acceleratestage = 0;
	cnt_kills[0] = WI_statTotal(NG_KILLS, me);
	cnt_items[0] = WI_statTotal(NG_ITEMS, me);
	cnt_secret[0] = WI_statTotal(NG_SECRET, me);
	cnt_time = plrs[me].stime / TICRATE;
	cnt_par = wbs->partime / TICRATE;
	S_StartSound(0, sfx_barexp);
	sp_state = 10;
    }

    if (sp_state == 2)
	WI_countStat(&cnt_kills[0], NG_KILLS);
    else if (sp_state == 4)
	WI_countStat(&cnt_items[0], NG_ITEMS);
    else if (sp_state == 6)
	WI_countStat(&cnt_secret[0], NG_SECRET);
    else if (sp_state == 8)
    {
	if (!(bcnt&3))
	    S_StartSound(0, sfx_pistol);

	cnt_time += 3;

	if (cnt_time >= plrs[me].stime / TICRATE)
	    cnt_time = plrs[me].stime / TICRATE;

	cnt_par += 3;

	if (cnt_par >= wbs->partime / TICRATE)
	{
	    cnt_par = wbs->partime / TICRATE;

	    if (cnt_time >= plrs[me].stime / TICRATE)
	    {
		S_StartSound(0, sfx_barexp);
		sp_state++;
	    }
	}
    }
    else if (sp_state == 10)
    {
	if (acceleratestage)
	    WI_leaveStats(sfx_sgcock);
    }
    else if (sp_state & 1)
	WI_tickPause(&sp_state);

}

void WI_drawStats(void)
{
    // line height
    int lh;	

    lh = (3*SHORT(num[0]->height))/2;

    WI_slamBackground();

    // draw animated background
    WI_drawAnimatedBack();
    
    WI_drawLF();

    V_DrawPatch(SP_STATSX, SP_STATSY, SCREEN_FG, kills);
    WI_drawPercent(ORIGWIDTH - SP_STATSX, SP_STATSY, cnt_kills[0]);

    V_DrawPatch(SP_STATSX, SP_STATSY+lh, SCREEN_FG, items);
    WI_drawPercent(ORIGWIDTH - SP_STATSX, SP_STATSY+lh, cnt_items[0]);

    V_DrawPatch(SP_STATSX, SP_STATSY+2*lh, SCREEN_FG, sp_secret);
    WI_drawPercent(ORIGWIDTH - SP_STATSX, SP_STATSY+2*lh, cnt_secret[0]);

    V_DrawPatch(SP_TIMEX, SP_TIMEY, SCREEN_FG, timelabel);
    WI_drawTime(ORIGWIDTH/2 - SP_TIMEX, SP_TIMEY, cnt_time);

    // Episode 4 shows no par time.
    if (wbs->epsd < 3)
    {
	V_DrawPatch(ORIGWIDTH/2 + SP_TIMEX, SP_TIMEY, SCREEN_FG, par);
	WI_drawTime(ORIGWIDTH - SP_TIMEX, SP_TIMEY, cnt_par);
    }

}

void WI_checkForAccelerate(void)
{
    int   i;
    player_t  *player;

    // check for button presses to skip delays
    for (i=0, player = players ; i<MAXPLAYERS ; i++, player++)
    {
	if (playeringame[i])
	{
	    if (player->cmd.buttons & BT_ATTACK)
	    {
		if (!player->attackdown)
		    acceleratestage = 1;
		player->attackdown = true;
	    }
	    else
		player->attackdown = false;
	    if (player->cmd.buttons & BT_USE)
	    {
		if (!player->usedown)
		    acceleratestage = 1;
		player->usedown = true;
	    }
	    else
		player->usedown = false;
	}
    }
}



// Updates stuff each tick
void WI_Ticker(void)
{
    // counter for general background animation
    bcnt++;  

    if (bcnt == 1)
    {
	// intermission music
  	if ( gamemode == commercial )
	  S_ChangeMusic(mus_dm2int, true);
	else
	  S_ChangeMusic(mus_inter, true); 
    }

    WI_checkForAccelerate();

    switch (state)
    {
      case StatCount:
	if (deathmatch) WI_updateDeathmatchStats();
	else if (netgame) WI_updateNetgameStats();
	else WI_updateStats();
	break;
	
      case ShowNextLoc:
	WI_updateShowNextLoc();
	break;
	
      case NoState:
	WI_updateNoState();
	break;
    }

}

// Episode 2's animation 8 shows animation 4's picture at the same place (see
// epsd1animinfo) and has no frames of its own in the WAD: it borrows
// animation 4's, so it loads none and releases none.
static boolean WI_animBorrowsFrames(int epsd, int j)
{
    return epsd == 1 && j == 8;
}

// The frames of the episode's map animations.
static void WI_loadAnimFrames(void)
{
    int		i;
    int		j;
    char	name[40];
    anim_t*	a;

    for (j=0;j<NUMANIMS[wbs->epsd];j++)
    {
	a = &anims[wbs->epsd][j];
	for (i=0;i<a->nanims;i++)
	{
	    if (!WI_animBorrowsFrames(wbs->epsd, j))
	    {
		sprintf(name, "WIA%d%.2d%.2d", wbs->epsd, j, i);  
		a->p[i] = W_CacheLumpName(name, PU_STATIC);
	    }
	    else
		a->p[i] = anims[1][4].p[i]; 
	}
    }
}

// The numbers, labels and player marks the stat screens draw.
static void WI_loadStatGraphics(void)
{
    int		i;
    char	name[40];

    // More hacks on minus sign.
    wiminus = W_CacheLumpName("WIMINUS", PU_STATIC); 

    for (i=0;i<10;i++)
    {
	 // numbers 0-9
	sprintf(name, "WINUM%d", i);     
	num[i] = W_CacheLumpName(name, PU_STATIC);
    }

    // percent sign
    percent = W_CacheLumpName("WIPCNT", PU_STATIC);

    // "finished"
    finished = W_CacheLumpName("WIF", PU_STATIC);

    // "entering"
    entering = W_CacheLumpName("WIENTER", PU_STATIC);

    // "kills"
    kills = W_CacheLumpName("WIOSTK", PU_STATIC);   

    // "scrt"
    secret = W_CacheLumpName("WIOSTS", PU_STATIC);

     // "secret"
    sp_secret = W_CacheLumpName("WISCRT2", PU_STATIC);

    // Yuck. 
    if (language == french)
    {
	// "items"
	if (netgame && !deathmatch)
	    items = W_CacheLumpName("WIOBJ", PU_STATIC);    
  	else
	    items = W_CacheLumpName("WIOSTI", PU_STATIC);
    } else
	items = W_CacheLumpName("WIOSTI", PU_STATIC);

    // "frgs"
    frags = W_CacheLumpName("WIFRGS", PU_STATIC);    

    // ":"
    colon = W_CacheLumpName("WICOLON", PU_STATIC); 

    // "time"
    timelabel = W_CacheLumpName("WITIME", PU_STATIC);   

    // "sucks"
    sucks = W_CacheLumpName("WISUCKS", PU_STATIC);  

    // "par"
    par = W_CacheLumpName("WIPAR", PU_STATIC);   

    // "killers" (vertical)
    killers = W_CacheLumpName("WIKILRS", PU_STATIC);

    // "victims" (horiz)
    victims = W_CacheLumpName("WIVCTMS", PU_STATIC);

    // "total"
    total = W_CacheLumpName("WIMSTT", PU_STATIC);   

    // your face
    star = W_CacheLumpName("STFST01", PU_STATIC);

    // dead face
    bstar = W_CacheLumpName("STFDEAD0", PU_STATIC);    

    for (i=0 ; i<MAXPLAYERS ; i++)
    {
	// "1,2,3,4"
	sprintf(name, "STPB%d", i);      
	p[i] = W_CacheLumpName(name, PU_STATIC);

	// "1,2,3,4"
	sprintf(name, "WIBP%d", i+1);     
	bp[i] = W_CacheLumpName(name, PU_STATIC);
    }

}

void WI_loadData(void)
{
    int		i;
    char	name[40];

    // DOOM-0676: an intermission left through the menu (new game, load) never
    // reaches WI_End, so its lumps are still locked; release them first.
    if (lnames)
	WI_unloadData();
    loadedEpsd = wbs->epsd;

    if (gamemode == commercial)
	strcpy(name, "INTERPIC");
    else 
	sprintf(name, "WIMAP%d", wbs->epsd);
    
    if ( gamemode == retail )
    {
      if (wbs->epsd == 3)
	strcpy(name,"INTERPIC");
    }

    // background
    bg = W_CacheLumpName(name, PU_CACHE);
    V_DrawPatch(0, 0, 1, bg);
    // DOOM-0151: the WIMAP is 320-wide and centred; extend its edges to fill the
    // widescreen side strips so the "finished / entering" screens don't show stale
    // pixels beside the map. Baked into screens[1] here, so WI_slamBackground's
    // full-width copy carries it. No-op at 4:3 (WIDESCREENDELTA == 0).
    V_ExtendSides(1);

    if (gamemode == commercial)
    {
	lnames = (patch_t **) Z_Malloc(sizeof(patch_t*) * NUMCMAPS,
				       PU_STATIC, 0);
	for (i=0 ; i<NUMCMAPS ; i++)
	{								
	    sprintf(name, "CWILV%2.2d", i);
	    lnames[i] = W_CacheLumpName(name, PU_STATIC);
	}					
    }
    else
    {
	lnames = (patch_t **) Z_Malloc(sizeof(patch_t*) * NUMMAPS,
				       PU_STATIC, 0);
	for (i=0 ; i<NUMMAPS ; i++)
	{
	    sprintf(name, "WILV%d%d", wbs->epsd, i);
	    lnames[i] = W_CacheLumpName(name, PU_STATIC);
	}

	// you are here
	yah[0] = W_CacheLumpName("WIURH0", PU_STATIC);

	// you are here (alt.)
	yah[1] = W_CacheLumpName("WIURH1", PU_STATIC);

	// splat
	splat = W_CacheLumpName("WISPLAT", PU_STATIC); 
	
	if (wbs->epsd < 3)
	    WI_loadAnimFrames();
    }

    WI_loadStatGraphics();
}


void WI_unloadData(void)
{
    int		i;
    int		j;

    Z_ChangeTag(wiminus, PU_CACHE);

    for (i=0 ; i<10 ; i++)
	Z_ChangeTag(num[i], PU_CACHE);
    
    if (gamemode == commercial)
    {
  	for (i=0 ; i<NUMCMAPS ; i++)
	    Z_ChangeTag(lnames[i], PU_CACHE);
    }
    else
    {
	Z_ChangeTag(yah[0], PU_CACHE);
	Z_ChangeTag(yah[1], PU_CACHE);

	Z_ChangeTag(splat, PU_CACHE);

	for (i=0 ; i<NUMMAPS ; i++)
	    Z_ChangeTag(lnames[i], PU_CACHE);
	
	// The episode loaded, which wbs may no longer name (DOOM-0676).
	if (loadedEpsd < 3)
	{
	    for (j=0;j<NUMANIMS[loadedEpsd];j++)
	    {
		if (!WI_animBorrowsFrames(loadedEpsd, j))
		    for (i=0;i<anims[loadedEpsd][j].nanims;i++)
			Z_ChangeTag(anims[loadedEpsd][j].p[i], PU_CACHE);
	    }
	}
    }
    
    Z_Free(lnames);
    lnames = NULL;

    Z_ChangeTag(percent, PU_CACHE);
    Z_ChangeTag(colon, PU_CACHE);
    Z_ChangeTag(finished, PU_CACHE);
    Z_ChangeTag(entering, PU_CACHE);
    Z_ChangeTag(kills, PU_CACHE);
    Z_ChangeTag(secret, PU_CACHE);
    Z_ChangeTag(sp_secret, PU_CACHE);
    Z_ChangeTag(items, PU_CACHE);
    Z_ChangeTag(frags, PU_CACHE);
    Z_ChangeTag(timelabel, PU_CACHE);
    Z_ChangeTag(sucks, PU_CACHE);
    Z_ChangeTag(par, PU_CACHE);

    Z_ChangeTag(victims, PU_CACHE);
    Z_ChangeTag(killers, PU_CACHE);
    Z_ChangeTag(total, PU_CACHE);
    
    for (i=0 ; i<MAXPLAYERS ; i++)
	Z_ChangeTag(p[i], PU_CACHE);

    for (i=0 ; i<MAXPLAYERS ; i++)
	Z_ChangeTag(bp[i], PU_CACHE);
}

void WI_Drawer (void)
{
    // WI_End unloads the pictures on the intermission's last tic, and the
    // level change G_WorldDone asks for only lands on the next one, so this
    // frame is still drawn. The screen keeps the previous frame, which is the
    // same picture.
    if (!lnames)
	return;

    switch (state)
    {
      case StatCount:
	if (deathmatch)
	    WI_drawDeathmatchStats();
	else if (netgame)
	    WI_drawNetgameStats();
	else
	    WI_drawStats();
	break;
	
      case ShowNextLoc:
	WI_drawShowNextLoc();
	break;
	
      case NoState:
	WI_drawNoState();
	break;
    }
}


void WI_initVariables(wbstartstruct_t* wbstartstruct)
{

    wbs = wbstartstruct;

    // These fields index real arrays -- epsd indexes lnodes[]/anims[], last/next
    // index lnames[] (NUMCMAPS entries in commercial, NUMMAPS otherwise), pnum
    // indexes plyr[] -- and they follow gamemap, so a PWAD with MAP33+ would
    // walk off the end. The intermission is cosmetic, so clamp rather than abort.
    if (gamemode == commercial)
    {
	if (wbs->last < 0)	wbs->last = 0;
	if (wbs->last > NUMCMAPS-1)	wbs->last = NUMCMAPS-1;
	if (wbs->next < 0)	wbs->next = 0;
	if (wbs->next > NUMCMAPS-1)	wbs->next = NUMCMAPS-1;
    }
    else
    {
	int	maxepsd = (gamemode == retail) ? 3 : 2;

	if (wbs->epsd < 0)		wbs->epsd = 0;
	if (wbs->epsd > maxepsd)	wbs->epsd = maxepsd;
	if (wbs->last < 0)	wbs->last = 0;
	if (wbs->last > 8)	wbs->last = 8;
	if (wbs->next < 0)	wbs->next = 0;
	if (wbs->next > 8)	wbs->next = 8;
    }

    if (wbs->pnum < 0)			wbs->pnum = 0;
    if (wbs->pnum >= MAXPLAYERS)	wbs->pnum = MAXPLAYERS - 1;

    acceleratestage = 0;
    cnt = bcnt = 0;
    me = wbs->pnum;
    plrs = wbs->plyr;

    if (!wbs->maxkills)
	wbs->maxkills = 1;

    if (!wbs->maxitems)
	wbs->maxitems = 1;

    if (!wbs->maxsecret)
	wbs->maxsecret = 1;
}

void WI_Start(wbstartstruct_t* wbstartstruct)
{

    WI_initVariables(wbstartstruct);
    WI_loadData();

    if (deathmatch)
	WI_initDeathmatchStats();
    else if (netgame)
	WI_initNetgameStats();
    else
	WI_initStats();
}
