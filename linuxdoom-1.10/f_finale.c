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
//	Game completion, final screen animation.
//
//-----------------------------------------------------------------------------


static const char
rcsid[] __attribute__((used)) = "$Id: f_finale.c,v 1.5 1997/02/03 21:26:34 b1 Exp $";

#include <ctype.h>

// Functions.
#include "doomtype.h"	// D_ToUpper (DOOM-0403)
#include "i_system.h"
#include "m_swap.h"
#include "z_zone.h"
#include "v_video.h"
#include "w_wad.h"
#include "s_sound.h"

// Data.
#include "dstrings.h"
#include "sounds.h"

#include "doomstat.h"
#include "r_state.h"
#include "r_data.h"	// R_CacheFlat (DOOM-0665)
#include "patch_bounds.h"	// FLAT_SIZE

// Stage of animation:
//  0 = text, 1 = art screen, 2 = character cast
int		finalestage;

int		finalecount;

#define	TEXTSPEED	3
#define	TEXTWAIT	250

char*	e1text = E1TEXT;
char*	e2text = E2TEXT;
char*	e3text = E3TEXT;
char*	e4text = E4TEXT;

char*	c1text = C1TEXT;
char*	c2text = C2TEXT;
char*	c3text = C3TEXT;
char*	c4text = C4TEXT;
char*	c5text = C5TEXT;
char*	c6text = C6TEXT;

char*	p1text = P1TEXT;
char*	p2text = P2TEXT;
char*	p3text = P3TEXT;
char*	p4text = P4TEXT;
char*	p5text = P5TEXT;
char*	p6text = P6TEXT;

char*	t1text = T1TEXT;
char*	t2text = T2TEXT;
char*	t3text = T3TEXT;
char*	t4text = T4TEXT;
char*	t5text = T5TEXT;
char*	t6text = T6TEXT;

char*	finaletext;
char*	finaleflat;

void	F_StartCast (void);
void	F_CastTicker (void);
boolean F_CastResponder (event_t *ev);
void	F_CastDrawer (void);

// DOOM-0463: the story text for this mission -- DOOM 2's, Plutonia's or TNT's.
static char* F_MissionText (char* c, char* p, char* t)
{
    if (gamemission == pack_plut)
	return p;
    if (gamemission == pack_tnt)
	return t;
    return c;
}

//
// F_StartFinale
//
void F_StartFinale (void)
{
    gameaction = ga_nothing;
    gamestate = GS_FINALE;
    viewactive = false;
    automapactive = false;

    // Okay - IWAD dependent stuff: the music, background flat and story text.
    switch ( gamemode )
    {

      // DOOM 1 (shareware, registered, retail): one ending text per episode
      case shareware:
      case registered:
      case retail:
      {
	S_ChangeMusic(mus_victor, true);
	
	switch (gameepisode)
	{
	  case 1:
	    finaleflat = "FLOOR4_8";
	    finaletext = e1text;
	    break;
	  case 2:
	    finaleflat = "SFLR6_1";
	    finaletext = e2text;
	    break;
	  case 3:
	    finaleflat = "MFLR8_4";
	    finaletext = e3text;
	    break;
	  case 4:
	    finaleflat = "MFLR8_3";
	    finaletext = e4text;
	    break;
	  default:
	    // DOOM-0403: "Ouch." left both at whatever the last finale set them
	    // to -- NULL on the first one, which F_Ticker then strlen's. An
	    // episode outside 1-4 is a PWAD's doing, not the engine's, so fall
	    // back to episode 1 rather than refuse to finish the game. Same
	    // posture as the gamemode default below, which already does this.
	    finaleflat = "FLOOR4_8";
	    finaletext = e1text;
	    break;
	}
	break;
      }
      
      // DOOM II, Plutonia and TNT: a story text after certain maps
      case commercial:
      {
	  S_ChangeMusic(mus_read_m, true);

	  switch (gamemap)
	  {
	    case 6:
	      finaleflat = "SLIME16";
	      finaletext = F_MissionText (c1text, p1text, t1text);
	      break;
	    case 11:
	      finaleflat = "RROCK14";
	      finaletext = F_MissionText (c2text, p2text, t2text);
	      break;
	    case 20:
	      finaleflat = "RROCK07";
	      finaletext = F_MissionText (c3text, p3text, t3text);
	      break;
	    case 30:
	      finaleflat = "RROCK17";
	      finaletext = F_MissionText (c4text, p4text, t4text);
	      break;
	    case 15:
	      finaleflat = "RROCK13";
	      finaletext = F_MissionText (c5text, p5text, t5text);
	      break;
	    case 31:
	      finaleflat = "RROCK19";
	      finaletext = F_MissionText (c6text, p6text, t6text);
	      break;
	    default:
	      // DOOM-0403: as the episode switch above -- never leave these at a
	      // previous finale's values, which are NULL before the first one.
	      finaleflat = "SLIME16";
	      finaletext = F_MissionText (c1text, p1text, t1text);
	      break;
	  }
	  break;
      }	

   
      // Indeterminate.
      default:
	S_ChangeMusic(mus_read_m, true);
	finaleflat = "F_SKY1";
	finaletext = c1text;  // FIXME - other text, music?
	break;
    }
    
    finalestage = 0;
    finalecount = 0;
	
}



boolean F_Responder (event_t *event)
{
    if (finalestage == 2)
	return F_CastResponder (event);
	
    return false;
}


//
// F_Ticker
//
void F_Ticker (void)
{
    int		i;
    
    // check for skipping; once the cast call is up (finalestage 2) a held
    // button would restart it every tic, so the check stops there
    if ( (gamemode == commercial)
      && ( finalecount > 50)
      && finalestage != 2 )
    {
      // go on to the next level
      for (i=0 ; i<MAXPLAYERS ; i++)
	if (players[i].cmd.buttons)
	  break;
				
      if (i < MAXPLAYERS)
      {	
	if (gamemap == 30)
	  F_StartCast ();
	else
	  gameaction = ga_worlddone;
      }
    }
    
    // advance animation
    finalecount++;
	
    if (finalestage == 2)
    {
	F_CastTicker ();
	return;
    }
	
    if ( gamemode == commercial)
	return;
		
    if (!finalestage && finalecount>strlen (finaletext)*TEXTSPEED + TEXTWAIT)
    {
	finalecount = 0;
	finalestage = 1;
	wipegamestate = GS_FORCEWIPE;
	if (gameepisode == 3)
	    S_StartMusic (mus_bunny);
    }
}



//
// F_TextWrite
//

#include "hu_stuff.h"


void F_TextWrite (void)
{
    byte*	src;
    byte*	dest;
    
    int		x,y,w;
    int		count;
    char*	ch;
    int		c;
    int		cx;
    int		cy;
    
    // erase the entire screen to a tiled background
    // DOOM-0457: the flat is 64x64 LOGICAL, like the text drawn over it, so each
    // physical pixel samples texel (x/HIRES, y/HIRES); tiling physical pixels
    // repeated it HIRES times as often in each axis.
    src = R_CacheFlat (W_GetNumForName (finaleflat), PU_CACHE);	// DOOM-0665
    dest = screens[0];

    for (y=0 ; y<SCREENHEIGHT ; y++)
    {
	const byte* row = src + (((y/HIRES)&FLAT_MASK)<<FLAT_SHIFT);
	for (x=0 ; x<SCREENWIDTH ; x++)
	    *dest++ = row[(x/HIRES)&FLAT_MASK];
    }

    V_MarkRect (0, 0, SCREENWIDTH, SCREENHEIGHT);
    
    // draw some of the text onto the screen
    cx = 10;
    cy = 10;
    ch = finaletext;
	
    count = (finalecount - 10)/TEXTSPEED;
    if (count < 0)
	count = 0;
    for ( ; count ; count-- )
    {
	c = *ch++;
	if (!c)
	    break;
	if (c == '\n')
	{
	    cx = 10;
	    cy += 11;
	    continue;
	}
		
	c = D_ToUpper(c) - HU_FONTSTART;
	if (c < 0 || c >= HU_FONTSIZE)
	{
	    cx += HU_SPACEWIDTH;
	    continue;
	}
		
	w = SHORT (hu_font[c]->width);
	if (cx+w > ORIGWIDTH)
	    break;
	V_DrawPatch(cx, cy, 0, hu_font[c]);
	cx+=w;
    }
	
}

//
// Final DOOM 2 animation
// Casting by id Software.
//   in order of appearance
//
typedef struct
{
    char		*name;
    mobjtype_t	type;
} castinfo_t;

castinfo_t	castorder[] = {
    {CC_ZOMBIE, MT_POSSESSED},
    {CC_SHOTGUN, MT_SHOTGUY},
    {CC_HEAVY, MT_CHAINGUY},
    {CC_IMP, MT_TROOP},
    {CC_DEMON, MT_SERGEANT},
    {CC_LOST, MT_SKULL},
    {CC_CACO, MT_HEAD},
    {CC_HELL, MT_KNIGHT},
    {CC_BARON, MT_BRUISER},
    {CC_ARACH, MT_BABY},
    {CC_PAIN, MT_PAIN},
    {CC_REVEN, MT_UNDEAD},
    {CC_MANCU, MT_FATSO},
    {CC_ARCH, MT_VILE},
    {CC_SPIDER, MT_SPIDER},
    {CC_CYBER, MT_CYBORG},
    {CC_HERO, MT_PLAYER},

    {NULL,0}
};

int		castnum;
int		casttics;
state_t*	caststate;
boolean		castdeath;
int		castframes;
int		castonmelee;
boolean		castattacking;


//
// F_StartCast
//
void F_StartCast (void)
{
    wipegamestate = GS_FORCEWIPE;
    castnum = 0;
    caststate = &states[mobjinfo[castorder[castnum].type].seestate];
    casttics = caststate->tics;
    castdeath = false;
    finalestage = 2;	
    castframes = 0;
    castonmelee = 0;
    castattacking = false;
    S_ChangeMusic(mus_evil, true);
}


//
// F_CastTicker
//
#define CAST_WALKFRAMES	12	// frames a cast member walks before it attacks
#define CAST_ATTACKEND	24	// castframes at which an attack ends, if not sooner
#define CAST_HOLDTICS	15	// tics to hold a frame whose state never ends

void F_CastTicker (void)
{
    int		st;
    int		sfx;
    boolean	stopattack = false;
	
    if (--casttics > 0)
	return;			// not time to change state yet
		
    if (caststate->tics == -1 || caststate->nextstate == S_NULL)
    {
	// switch from deathstate to next monster
	castnum++;
	castdeath = false;
	if (castorder[castnum].name == NULL)
	    castnum = 0;
	if (mobjinfo[castorder[castnum].type].seesound)
	    S_StartSound (NULL, mobjinfo[castorder[castnum].type].seesound);
	caststate = &states[mobjinfo[castorder[castnum].type].seestate];
	castframes = 0;
    }
    else if (caststate == &states[S_PLAY_ATK1])
    {
	// The player's attack frame leads to S_PLAY, which never ends
	// (tics -1); the branch above would read that as the end of a death
	// and move on to the next cast member. Go back to walking instead.
	stopattack = true;
    }
    else
    {
	// just advance to next state in animation
	st = caststate->nextstate;
	caststate = &states[st];
	castframes++;
	
	// sound hacks....
	switch (st)
	{
	  case S_PLAY_ATK1:	sfx = sfx_dshtgn; break;
	  case S_POSS_ATK2:	sfx = sfx_pistol; break;
	  case S_SPOS_ATK2:	sfx = sfx_shotgn; break;
	  case S_VILE_ATK2:	sfx = sfx_vilatk; break;
	  case S_SKEL_FIST2:	sfx = sfx_skeswg; break;
	  case S_SKEL_FIST4:	sfx = sfx_skepch; break;
	  case S_SKEL_MISS2:	sfx = sfx_skeatk; break;
	  case S_FATT_ATK8:
	  case S_FATT_ATK5:
	  case S_FATT_ATK2:	sfx = sfx_firsht; break;
	  case S_CPOS_ATK2:
	  case S_CPOS_ATK3:
	  case S_CPOS_ATK4:	sfx = sfx_shotgn; break;
	  case S_TROO_ATK3:	sfx = sfx_claw; break;
	  case S_SARG_ATK2:	sfx = sfx_sgtatk; break;
	  case S_BOSS_ATK2:
	  case S_BOS2_ATK2:
	  case S_HEAD_ATK2:	sfx = sfx_firsht; break;
	  case S_SKULL_ATK2:	sfx = sfx_sklatk; break;
	  case S_SPID_ATK2:
	  case S_SPID_ATK3:	sfx = sfx_shotgn; break;
	  case S_BSPI_ATK2:	sfx = sfx_plasma; break;
	  case S_CYBER_ATK2:
	  case S_CYBER_ATK4:
	  case S_CYBER_ATK6:	sfx = sfx_rlaunc; break;
	  case S_PAIN_ATK3:	sfx = sfx_sklatk; break;
	  default: sfx = 0; break;
	}
		
	if (sfx)
	    S_StartSound (NULL, sfx);
    }
	
    if (!stopattack && castframes == CAST_WALKFRAMES)
    {
	// go into attack frame
	castattacking = true;
	if (castonmelee)
	    caststate=&states[mobjinfo[castorder[castnum].type].meleestate];
	else
	    caststate=&states[mobjinfo[castorder[castnum].type].missilestate];
	castonmelee ^= 1;
	// No such attack: use the other one. castonmelee has just been flipped,
	// so it now names the attack that was not tried above.
	if (caststate == &states[S_NULL])
	{
	    if (castonmelee)
		caststate=
		    &states[mobjinfo[castorder[castnum].type].meleestate];
	    else
		caststate=
		    &states[mobjinfo[castorder[castnum].type].missilestate];
	}
    }
	
    // Go back to walking once the attack's states have run back to the see
    // state, or at CAST_ATTACKEND if they have not by then.
    if (stopattack
	|| (castattacking
	    && (castframes == CAST_ATTACKEND
		|| caststate == &states[mobjinfo[castorder[castnum].type].seestate])))
    {
	castattacking = false;
	castframes = 0;
	caststate = &states[mobjinfo[castorder[castnum].type].seestate];
    }
	
    casttics = caststate->tics;
    if (casttics == -1)
	casttics = CAST_HOLDTICS;
}


//
// F_CastResponder
//

boolean F_CastResponder (event_t* ev)
{
    if (ev->type != ev_keydown && ev->type != ev_action)
	return false;
		
    if (castdeath)
	return true;			// already in dying frames
		
    // go into death frame
    castdeath = true;
    caststate = &states[mobjinfo[castorder[castnum].type].deathstate];
    casttics = caststate->tics;
    castframes = 0;
    castattacking = false;
    if (mobjinfo[castorder[castnum].type].deathsound)
	S_StartSound (NULL, mobjinfo[castorder[castnum].type].deathsound);
	
    return true;
}


// Walks text in the HU font from cx, drawing it when draw is set, and returns
// the x just past it. A character the font lacks is a HU_SPACEWIDTH gap.
static int F_CastText (char* text, int cx, boolean draw)
{
    char*	ch;
    int		c;
    int		w;

    ch = text;
    while (*ch)
    {
	c = *ch++;
	c = D_ToUpper(c) - HU_FONTSTART;
	if (c < 0 || c >= HU_FONTSIZE)
	{
	    cx += HU_SPACEWIDTH;
	    continue;
	}
		
	w = SHORT (hu_font[c]->width);
	if (draw)
	    V_DrawPatch(cx, 180, 0, hu_font[c]);
	cx+=w;
    }
    return cx;
}

void F_CastPrint (char* text)
{
    // centred: measure it, then draw it
    F_CastText (text, 160 - F_CastText (text, 0, false)/2, true);
}


//
// F_CastDrawer
//
void F_CastDrawer (void)
{
    spritedef_t*	sprdef;
    spriteframe_t*	sprframe;
    int			lump;
    boolean		flip;
    patch_t*		patch;
    
    // erase the entire screen to a background
    V_DrawPatch (0,0,0, W_CacheLumpName ("BOSSBACK", PU_CACHE));

    F_CastPrint (castorder[castnum].name);
    
    // draw the current frame in the middle of the screen
    sprdef = &sprites[caststate->sprite];
    sprframe = &sprdef->spriteframes[ caststate->frame & FF_FRAMEMASK];
    lump = sprframe->lump[0];
    flip = (boolean)sprframe->flip[0];
			
    patch = W_CacheLumpNum (lump+firstspritelump, PU_CACHE);
    if (flip)
	V_DrawPatchFlipped (160,170,0,patch);
    else
	V_DrawPatch (160,170,0,patch);
}


// Private 320x200 logical scratch for the bunny-scroll scene.  F_DrawPatchCol
// renders into this in native 320 space; F_BunnyScroll then scales it by HIRES onto
// the physical screen, keeping the fiddly scroll math out of the scaler (DOOM-0027).
static byte	bunnyscreen[ORIGWIDTH*ORIGHEIGHT];

//
// F_DrawPatchCol
//
void
F_DrawPatchCol
( int		x,
  patch_t*	patch,
  int		col )
{
    column_t*	column;
    byte*	source;
    byte*	dest;
    byte*	desttop;
    int		count;

    // DOOM-0432: the verdict covers the columns the patch declares. The
    // caller passes a screen column, so a replacement picture narrower than
    // the screen must be bounded here as well.
    if (!W_PatchOk (patch) || col < 0 || col >= SHORT(patch->width))
	return;

    column = (column_t *)((byte *)patch + LONG(patch->columnofs[col]));
    desttop = bunnyscreen+x;

    // step through the posts in a column
    while (column->topdelta != 0xff )
    {
	// A post past the patch's own height, or past bunnyscreen's (a PWAD
	// PFUB can be taller than 200, DOOM-0755), would write past its end.
	if (!V_PostInBounds (column, SHORT(patch->height) < ORIGHEIGHT
				     ? SHORT(patch->height) : ORIGHEIGHT))
	    break;

	source = (byte *)column + 3;
	dest = desttop + column->topdelta*ORIGWIDTH;
	count = column->length;

	while (count--)
	{
	    *dest = *source++;
	    dest += ORIGWIDTH;
	}
	column = R_NextPost (column);
    }
}


//
// F_BunnyScroll
//
#define PFUBWIDTH	320	// width of the PFUB1 and PFUB2 patches

// The bunny scroll's timeline, in tics of finalecount: the scroll starts, "THE
// END" appears, then its bullet holes are shot into it one card at a time.
#define BUNNY_SCROLLSTART	230
#define BUNNY_ENDSTART		1130
#define BUNNY_SHOTSTART		1180
#define BUNNY_SHOTTICS		5	// tics per card
#define BUNNY_LASTSHOT		6	// the cards are END0 to END6

// Where the "THE END" cards are drawn: centred as a 13x8 block of 8px tiles.
#define THEEND_X	((ORIGWIDTH-13*8)/2)
#define THEEND_Y	((ORIGHEIGHT-8*8)/2)

void F_BunnyScroll (void)
{
    int		scrolled;
    int		x;
    patch_t*	leftpic;
    patch_t*	rightpic;
    char	name[16];
    int		stage;
    static int	laststage;
		
    leftpic = W_CacheLumpName ("PFUB2", PU_LEVEL);
    rightpic = W_CacheLumpName ("PFUB1", PU_LEVEL);

    V_MarkRect (0, 0, SCREENWIDTH, SCREENHEIGHT);

    scrolled = PFUBWIDTH - (finalecount-BUNNY_SCROLLSTART)/2;
    if (scrolled > PFUBWIDTH)
	scrolled = PFUBWIDTH;
    if (scrolled < 0)
	scrolled = 0;

    // PFUB2 and PFUB1 sit side by side, each PFUBWIDTH wide; render the visible
    // ORIGWIDTH of them into the logical scratch.
    for ( x=0 ; x<ORIGWIDTH ; x++)
    {
	if (x+scrolled < PFUBWIDTH)
	    F_DrawPatchCol (x, leftpic, x+scrolled);
	else
	    F_DrawPatchCol (x, rightpic, x+scrolled - PFUBWIDTH);
    }

    // Scale the scratch onto the physical screen (each pixel -> a HIRES x HIRES
    // block), centred in a widescreen frame.
    {
	int	sx, sy, rx, ry;
	for (sy=0 ; sy<ORIGHEIGHT ; sy++)
	    for (sx=0 ; sx<ORIGWIDTH ; sx++)
	    {
		byte px = bunnyscreen[sy*ORIGWIDTH+sx];
		byte* d = screens[0] + (sy*HIRES)*SCREENWIDTH + (sx+WIDESCREENDELTA)*HIRES;
		for (ry=0 ; ry<HIRES ; ry++, d+=SCREENWIDTH)
		    for (rx=0 ; rx<HIRES ; rx++)
			d[rx] = px;
	    }
    }

    // The "THE END" cards draw on top, AFTER the scene-blit, via the standard
    // scaling V_DrawPatch in logical coords (DOOM-0027).
    if (finalecount < BUNNY_ENDSTART)
	return;
    if (finalecount < BUNNY_SHOTSTART)
    {
	V_DrawPatch (THEEND_X, THEEND_Y,0, W_CacheLumpName ("END0",PU_CACHE));
	laststage = 0;
	return;
    }

    stage = (finalecount-BUNNY_SHOTSTART) / BUNNY_SHOTTICS;
    if (stage > BUNNY_LASTSHOT)
	stage = BUNNY_LASTSHOT;
    if (stage > laststage)
    {
	S_StartSound (NULL, sfx_pistol);
	laststage = stage;
    }

    sprintf (name,"END%i",stage);
    V_DrawPatch (THEEND_X, THEEND_Y,0, W_CacheLumpName (name,PU_CACHE));
}


//
// F_Drawer
//
void F_Drawer (void)
{
    if (finalestage == 2)
    {
	F_CastDrawer ();
	V_ExtendSides (0);	// an ending picture is narrower than a wide frame
	return;
    }

    if (!finalestage)
	F_TextWrite ();
    else
    {
	switch (gameepisode)
	{
	  case 1:
	    if ( gamemode == retail )
	      V_DrawPatch (0,0,0,
			 W_CacheLumpName("CREDIT",PU_CACHE));
	    else
	      V_DrawPatch (0,0,0,
			 W_CacheLumpName("HELP2",PU_CACHE));
	    break;
	  case 2:
	    V_DrawPatch(0,0,0,
			W_CacheLumpName("VICTORY2",PU_CACHE));
	    break;
	  case 3:
	    F_BunnyScroll ();
	    break;
	  case 4:
	    V_DrawPatch (0,0,0,
			 W_CacheLumpName("ENDPIC",PU_CACHE));
	    break;
	}
	V_ExtendSides (0);
    }
			
}


