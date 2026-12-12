// Emacs style mode select   -*- C++ -*- 
//-----------------------------------------------------------------------------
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
//	The game menus: new game, episode and skill, end game, quit, about,
//	and the DOOM / DOOM II chooser (DOOM-0060).
//
//-----------------------------------------------------------------------------

#include <stdio.h>

#include "doomdef.h"
#include "doomstat.h"
#include "dstrings.h"
#include "d_main.h"
#include "iwad_detect.h"   // DOOM-0060 game-select: IWAD_DOOM1/DOOM2 family codes
#include "i_system.h"
#include "i_video.h"
#include "g_game.h"
#include "s_sound.h"
#include "sounds.h"
#include "v_video.h"
#include "w_wad.h"
#include "z_zone.h"

#include "m_menu.h"
#include "m_menu_local.h"

char	endstring[160];

//
// EPISODE SELECT
//
enum
{
    ep1,
    ep2,
    ep3,
    ep4,
    ep_end
} episodes_e;

menuitem_t EpisodeMenu[]=
{
    {1,"M_EPI1", M_Episode,'k'},
    {1,"M_EPI2", M_Episode,'t'},
    {1,"M_EPI3", M_Episode,'i'},
    {1,"M_EPI4", M_Episode,'t'}
};

menu_t  EpiDef =
{
    ep_end,		// # of menu items
    &MainDef,		// previous menu
    EpisodeMenu,	// menuitem_t ->
    M_DrawEpisode,	// drawing routine ->
    48,63,              // x,y
    ep1			// lastOn
};

//
// NEW GAME
//
enum
{
    killthings,
    toorough,
    hurtme,
    violence,
    nightmare,
    newg_end
} newgame_e;

menuitem_t NewGameMenu[]=
{
    {1,"M_JKILL",	M_ChooseSkill, 'i'},
    {1,"M_ROUGH",	M_ChooseSkill, 'h'},
    {1,"M_HURT",	M_ChooseSkill, 'h'},
    {1,"M_ULTRA",	M_ChooseSkill, 'u'},
    {1,"M_NMARE",	M_ChooseSkill, 'n'}
};

menu_t  NewDef =
{
    newg_end,		// # of menu items
    &EpiDef,		// previous menu
    NewGameMenu,	// menuitem_t ->
    M_DrawNewGame,	// drawing routine ->
    48,63,              // x,y
    hurtme		// lastOn
};

//
// GAME SELECT (DOOM-0060): choose DOOM 1 or DOOM 2 when both are installed.
// Shown at boot over the title screen, and re-entered via the main-menu "Game
// Select" item. The two rows have no menu-art lumps, so M_DrawGameSelect writes
// them as text. See docs/specs/DOOM-0060-game-select.md.
//
enum
{
    gs_doom,        // DOOM 1
    gs_doom2,       // DOOM 2
    gs_end
} gameselect_e;

menuitem_t GameSelectMenu[]=
{
    {1,"",M_GameSelectChoose,'d'},
    {1,"",M_GameSelectChoose,'i'}
};

menu_t  GameSelectDef =
{
    gs_end,
    &MainDef,           // Back/Esc falls out to the main menu (or closes at boot)
    GameSelectMenu,
    M_DrawGameSelect,
    100,80,
    gs_doom
};
//
// M_NewGame
//
void M_DrawNewGame(void)
{
    V_DrawPatchDirect (96,14,0,W_CacheLumpName("M_NEWG",PU_CACHE));
    V_DrawPatchDirect (54,38,0,W_CacheLumpName("M_SKILL",PU_CACHE));
}

void M_NewGame(int choice)
{
    if (netgame && !demoplayback)
    {
	M_StartMessage(NEWGAME,NULL,false);
	return;
    }
	
    if ( gamemode == commercial )
	M_SetupNextMenu(&NewDef);
    else
	M_SetupNextMenu(&EpiDef);
}


//
//      M_Episode
//
int     epi;

void M_DrawEpisode(void)
{
    V_DrawPatchDirect (54,38,0,W_CacheLumpName("M_EPISOD",PU_CACHE));
}

void M_VerifyNightmare(int ch)
{
    if (ch != 'y')
	return;
		
    G_DeferedInitNew(nightmare,epi+1,1);
    M_ClearMenus ();
}

void M_ChooseSkill(int choice)
{
    if (choice == nightmare)
    {
	M_StartMessage(NIGHTMARE,M_VerifyNightmare,true);
	return;
    }
	
    G_DeferedInitNew(choice,epi+1,1);
    M_ClearMenus ();
}

void M_Episode(int choice)
{
    if ( (gamemode == shareware)
	 && choice)
    {
	M_StartMessage(SWSTRING,NULL,false);
	M_SetupNextMenu(&ReadDef1);
	return;
    }

    // Yet another hack...
    if ( (gamemode == registered)
	 && (choice > 2))
    {
      fprintf( stderr,
	       "M_Episode: 4th episode requires UltimateDOOM\n");
      choice = 0;
    }
	 
    epi = choice;
    M_SetupNextMenu(&NewDef);
}



// DOOM-0206 (v2 §4.6): the episode and skill rows as display strings, for the
// crisp renderer (m_menu.c's crispMenus[]). menuitem_t.name holds a graphic-lump
// name, not a display string. Sized to their menu's item count.
const char* episodeLabels[ep_end] =
{
    "Knee-Deep in the Dead", "The Shores of Hell", "Inferno", "Thy Flesh Consumed"
};
const char* skillLabels[newg_end] =
{
    "I'm too young to die.", "Hey, not too rough.", "Hurt me plenty.",
    "Ultra-Violence.", "Nightmare!"
};
_Static_assert (ep_end <= MAXCRISPROWS, "EpiDef exceeds MAXCRISPROWS");
_Static_assert (newg_end <= MAXCRISPROWS, "NewDef exceeds MAXCRISPROWS");
//
// M_EndGame
//
void M_EndGameResponse(int ch)
{
    if (ch != 'y')
	return;
		
    currentMenu->lastOn = itemOn;
    M_ClearMenus ();
    D_StartTitle ();
}

void M_EndGame(int choice)
{
    if (!usergame)
    {
	S_StartSound(NULL,sfx_oof);
	return;
    }
	
    if (netgame)
    {
	M_StartMessage(NETEND,NULL,false);
	return;
    }
	
    M_StartMessage(ENDGAME,M_EndGameResponse,true);
}


//
// M_GameSelect (DOOM-0060)
//
// GAMESWITCHPROMPT is only shown mid-game, where switching abandons progress
// (like End Game). PRESSYN comes from dstrings.h.
#define GAMESWITCHPROMPT	"end this game and switch\nto the other game?\n\n"PRESSYN

// The IWAD path to relaunch into once a mid-game switch is confirmed.
static const char*	gameSelectSwitchPath;

void M_GameSelectResponse(int ch)
{
    if (ch != 'y')
	return;
    D_RelaunchWithIwad(gameSelectSwitchPath);   // never returns (re-execs)
}

// choice: gs_doom (DOOM 1) or gs_doom2 (DOOM 2).
void M_GameSelectChoose(int choice)
{
    int	want   = (choice == gs_doom2) ? IWAD_DOOM2 : IWAD_DOOM1;
    int	loaded = (gamemode == commercial) ? IWAD_DOOM2 : IWAD_DOOM1;

    if (want == loaded)
    {
	// Already playing this game -> just dismiss the chooser and carry on.
	M_ClearMenus();
	return;
    }

    // Switching to the other game means a relaunch. Confirm only when a game is
    // in progress (there is progress to abandon); at boot / on the title screen
    // the pick itself is the confirmation.
    if (usergame)
    {
	gameSelectSwitchPath = D_IwadPathForFamily(want);
	M_StartMessage(GAMESWITCHPROMPT, M_GameSelectResponse, true);
    }
    else
    {
	D_RelaunchWithIwad(D_IwadPathForFamily(want));   // never returns
    }
}

void M_DrawGameSelect(void)
{
    M_WriteText(GameSelectDef.x - 28, GameSelectDef.y - 24, "SELECT GAME");
    M_WriteText(GameSelectDef.x, GameSelectDef.y + LINEHEIGHT*gs_doom,  "DOOM");
    M_WriteText(GameSelectDef.x, GameSelectDef.y + LINEHEIGHT*gs_doom2, "DOOM II");
}

// Open the chooser. Called at boot (menuactive still 0) and from the main-menu
// "Game Select" item (menuactive already 1); setting it again is harmless.
void M_OpenGameSelect(void)
{
    // DOOM-0060 remember-last-game: start the cursor on the currently-loaded game
    // (which is the last one played, since the engine defaults to it), so a single
    // select press just continues it.
    GameSelectDef.lastOn = (gamemode == commercial) ? gs_doom2 : gs_doom;
    menuactive = 1;
    M_SetupNextMenu(&GameSelectDef);
}

void M_ReturnToGameSelect(int choice)
{
    M_OpenGameSelect();
}


//
// M_QuitDOOM
//
int     quitsounds[8] =
{
    sfx_pldeth,
    sfx_dmpain,
    sfx_popain,
    sfx_slop,
    sfx_telept,
    sfx_posit1,
    sfx_posit3,
    sfx_sgtatk
};

int     quitsounds2[8] =
{
    sfx_vilact,
    sfx_getpow,
    sfx_boscub,
    sfx_slop,
    sfx_skeswg,
    sfx_kntdth,
    sfx_bspact,
    sfx_sgtatk
};



void M_QuitResponse(int ch)
{
    if (ch != 'y')
	return;
    if (!netgame)
    {
	if (gamemode == commercial)
	    S_StartSound(NULL,quitsounds2[(gametic>>2)&7]);
	else
	    S_StartSound(NULL,quitsounds[(gametic>>2)&7]);
	I_WaitVBL(105);
    }
    I_Quit ();
}




// DOOM-0493: the no-piracy and trademark notice, in DOOM's own message box.
// Wording is the Ants Projects Hub house text; README.md carries the same.
// M_Drawer copies each line into a 40-byte buffer, so keep lines under 40.
static char aboutMsg[] =
    "We do not condone piracy.\n"
    "DOOM Ants includes no DOOM game data.\n"
    "Use Freedoom, or the doom.wad or\n"
    "doom2.wad from a copy you own.\n"
    "\n"
    "DOOM is a trademark of id Software LLC,\n"
    "a ZeniMax Media company. DOOM Ants is\n"
    "not affiliated with or endorsed by\n"
    "id Software, ZeniMax or Bethesda.\n"
    "\n"
    "(press a key)";

void M_About(int choice)
{
    M_StartMessage(aboutMsg, NULL, false);
}

void M_QuitDOOM(int choice)
{
  // We pick index 0 which is language sensitive,
  //  or one at random, between 1 and maximum number.
  char* msg = (language != english)
      ? endmsg[0]
      : endmsg[ (gametic%(NUM_QUITMESSAGES-2))+1 ];

  // DOOM-0161: when a gamepad is connected, add a second prompt line naming its
  // confirm button (A on Xbox, CROSS on PlayStation, ...), so a controller
  // player sees the button they should press -- not just the keyboard Y. The
  // label follows the controller family (I_ControllerConfirmLabel); NULL means
  // keyboard only, so we keep the classic single-line prompt.
  const char* pad = I_ControllerConfirmLabel();
  if (pad)
    sprintf(endstring,"%s\n\n"DOSY"\n(or the %s button)", msg, pad);
  else
    sprintf(endstring,"%s\n\n"DOSY, msg);

  M_StartMessage(endstring,M_QuitResponse,true);
}




