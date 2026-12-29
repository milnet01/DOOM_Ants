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
//	The load and save menus: the slot list, typing a description, and the
//	quicksave and quickload prompts.
//
//-----------------------------------------------------------------------------

#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>

#include "doomdef.h"
#include "doomtype.h"	// O_BINARY (DOOM-0403)
#include "dstrings.h"
#include "doomstat.h"
#include "g_game.h"
#include "hu_stuff.h"
#include "m_argv.h"
#include "s_sound.h"
#include "sounds.h"
#include "v_video.h"
#include "w_wad.h"
#include "z_zone.h"

#include "m_menu.h"
#include "m_menu_local.h"
#include "save_entry.h"
#include "save_writer.h"

#define SAVESTRINGSIZE 	24

// we are going to be entering a savegame string
int			saveStringEnter;              
int             	saveSlot;	// which slot to save in
int			saveCharIndex;	// which char we're editing
// old save description before edit
char			saveOldString[SAVESTRINGSIZE];  
char			savegamestrings[10][SAVESTRINGSIZE];


//
// LOAD GAME MENU
//
enum
{
    load1,
    load2,
    load3,
    load4,
    load5,
    load6,
    load_end
} load_e;

_Static_assert (load_end == SAVEGAME_SLOTS,
		"g_game.h's SAVEGAME_SLOTS must count these menu slots");

menuitem_t LoadMenu[]=
{
    {1,"", M_LoadSelect,'1'},
    {1,"", M_LoadSelect,'2'},
    {1,"", M_LoadSelect,'3'},
    {1,"", M_LoadSelect,'4'},
    {1,"", M_LoadSelect,'5'},
    {1,"", M_LoadSelect,'6'}
};

menu_t  LoadDef =
{
    load_end,
    &MainDef,
    LoadMenu,
    M_DrawLoad,
    80,54,
    0
};

//
// SAVE GAME MENU
//
menuitem_t SaveMenu[]=
{
    {1,"", M_SaveSelect,'1'},
    {1,"", M_SaveSelect,'2'},
    {1,"", M_SaveSelect,'3'},
    {1,"", M_SaveSelect,'4'},
    {1,"", M_SaveSelect,'5'},
    {1,"", M_SaveSelect,'6'}
};

menu_t  SaveDef =
{
    load_end,
    &MainDef,
    SaveMenu,
    M_DrawSave,
    80,54,
    0
};


//
// M_ReadSaveStrings
//  read the strings from the savegame files
//
void M_ReadSaveStrings(void)
{
    int             handle;
    int             i;
    char    name[256];
	
    SaveWriter_Wait ();		// or the slot being saved could show its old name
    for (i = 0;i < load_end;i++)
    {
	G_SaveGameName (name, sizeof(name), '0' + i);

	// DOOM-0403: O_BINARY, not the `| 0` placeholder this has carried since
	// 1997. A savegame is binary and every other open() in the engine says so.
	// Under the Windows CRT a text-mode read stops at the first 0x1A byte, and
	// the DOOM-0254 short-read guard directly below then blanks the slot -- so
	// a perfectly good save shows as an empty one, with nothing said.
	handle = open (name, O_RDONLY | O_BINARY, 0666);
	if (handle == -1)
	{
	    strcpy(&savegamestrings[i][0],EMPTYSTRING);
	    LoadMenu[i].status = 0;
	    continue;
	}
	// DOOM-0254: a savegame is user data. A short read left the previous
	// slot's text in place, and a save string with no terminator ran into
	// the next entry on every strcpy/draw downstream.
	if (read (handle, &savegamestrings[i], SAVESTRINGSIZE) != SAVESTRINGSIZE)
	{
	    close (handle);
	    strcpy(&savegamestrings[i][0],EMPTYSTRING);
	    LoadMenu[i].status = 0;
	    continue;
	}
	close (handle);
	savegamestrings[i][SAVESTRINGSIZE-1] = 0;
	LoadMenu[i].status = 1;
    }
}


//
// M_LoadGame & Cie.
//
// The slot rows Load and Save share, at their own menu's position.
static void M_DrawSaveSlots(const menu_t* def)
{
    int             i;

    for (i = 0;i < load_end; i++)
    {
	M_DrawSaveLoadBorder(def->x,def->y+LINEHEIGHT*i);
	M_WriteText(def->x,def->y+LINEHEIGHT*i,savegamestrings[i]);
    }
}

void M_DrawLoad(void)
{
    V_DrawPatchDirect (72,28,0,W_CacheLumpName("M_LOADG",PU_CACHE));
    M_DrawSaveSlots(&LoadDef);
}



//
// Draw border for the savegame description
//
void M_DrawSaveLoadBorder(int x,int y)
{
    int             i;
    // DOOM-0435: looked up once, not per segment. Drawing a patch allocates
    // nothing, so the PU_CACHE block cannot be purged inside the loop.
    patch_t*        centre = W_CacheLumpName("M_LSCNTR",PU_CACHE);
	
    V_DrawPatchDirect (x-8,y+7,0,W_CacheLumpName("M_LSLEFT",PU_CACHE));
	
    for (i = 0;i < SAVESTRINGSIZE;i++)
    {
	V_DrawPatchDirect (x,y+7,0,centre);
	x += 8;
    }

    V_DrawPatchDirect (x,y+7,0,W_CacheLumpName("M_LSRGHT",PU_CACHE));
}



//
// User wants to load this game
//
void M_LoadSelect(int choice)
{
    char    name[256];
	
    G_SaveGameName (name, sizeof(name), '0' + choice);
    G_LoadGame (name);
    M_ClearMenus ();
}

//
// Selected from DOOM menu
//
void M_LoadGame (int choice)
{
    if (netgame)
    {
	M_StartMessage(LOADNET,NULL,false);
	return;
    }
	
    M_SetupNextMenu(&LoadDef);
    M_ReadSaveStrings();
}


//
//  M_SaveGame & Cie.
//
void M_DrawSave(void)
{
    int             i;
	
    V_DrawPatchDirect (72,28,0,W_CacheLumpName("M_SAVEG",PU_CACHE));
    M_DrawSaveSlots(&SaveDef);

    if (saveStringEnter)
    {
	i = M_StringWidth(savegamestrings[saveSlot]);
	M_WriteText(SaveDef.x + i,SaveDef.y+LINEHEIGHT*saveSlot,"_");
    }
}

//
// Saves to the slot: M_SaveStringKey calls this when the user has typed a
// description, M_QuickSaveResponse when a quick save is confirmed.
//
void M_DoSave(int slot)
{
    G_SaveGame (slot,savegamestrings[slot]);
    M_ClearMenus ();

    // PICK QUICKSAVE SLOT YET?
    if (quickSaveSlot == -2)
	quickSaveSlot = slot;
}

//
// User wants to save. Start string input for M_Responder
//
void M_SaveSelect(int choice)
{
    // we are going to be intercepting all chars
    saveStringEnter = 1;
    
    saveSlot = choice;
    strcpy(saveOldString,savegamestrings[choice]);
    if (!strcmp(savegamestrings[choice],EMPTYSTRING))
	savegamestrings[choice][0] = 0;
    saveCharIndex = strlen(savegamestrings[choice]);
}

//
// Selected from DOOM menu
//
void M_SaveGame (int choice)
{
    if (!usergame)
    {
	M_StartMessage(SAVEDEAD,NULL,false);
	return;
    }
	
    if (gamestate != GS_LEVEL)
	return;
	
    M_SetupNextMenu(&SaveDef);
    M_ReadSaveStrings();
}



//
//      M_QuickSave
//
char    tempstring[128];   // DOOM-0097: hold the longest quicksave/load prompt
                           // (~59 fixed chars + a 24-char savegame name = up to 83)

void M_QuickSaveResponse(int ch)
{
    if (ch == 'y')
    {
	M_DoSave(quickSaveSlot);
	S_StartSound(NULL,sfx_swtchx);
    }
}

void M_QuickSave(void)
{
    if (!usergame)
    {
	S_StartSound(NULL,sfx_oof);
	return;
    }

    if (gamestate != GS_LEVEL)
	return;
	
    if (quickSaveSlot < 0)
    {
	M_StartControlPanel();
	M_ReadSaveStrings();
	M_SetupNextMenu(&SaveDef);
	quickSaveSlot = -2;	// means to pick a slot now
	return;
    }
    snprintf(tempstring,sizeof(tempstring),QSPROMPT,savegamestrings[quickSaveSlot]);
    M_StartMessage(tempstring,M_QuickSaveResponse,true);
}



//
// M_QuickLoad
//
void M_QuickLoadResponse(int ch)
{
    if (ch == 'y')
    {
	M_LoadSelect(quickSaveSlot);
	S_StartSound(NULL,sfx_swtchx);
    }
}


void M_QuickLoad(void)
{
    if (netgame)
    {
	M_StartMessage(QLOADNET,NULL,false);
	return;
    }
	
    if (quickSaveSlot < 0)
    {
	M_StartMessage(QSAVESPOT,NULL,false);
	return;
    }
    snprintf(tempstring,sizeof(tempstring),QLPROMPT,savegamestrings[quickSaveSlot]);
    M_StartMessage(tempstring,M_QuickLoadResponse,true);
}



//
// A key while a save slot's description is being typed (M_SaveSelect).
//
void M_SaveStringKey(int ch)
{
    switch(ch)
    {
      case KEY_BACKSPACE:
	if (saveCharIndex > 0)
	{
	    saveCharIndex--;
	    savegamestrings[saveSlot][saveCharIndex] = 0;
	}
	break;
				
      case KEY_ESCAPE:
	saveStringEnter = 0;
	strcpy(&savegamestrings[saveSlot][0],saveOldString);
	break;
				
      case KEY_ENTER:
	saveStringEnter = 0;
	if (savegamestrings[saveSlot][0])
	    M_DoSave(saveSlot);
	break;
				
      default:
	ch = D_ToUpper(ch);
	if (ch != 32)
	    if (ch-HU_FONTSTART < 0 || ch-HU_FONTSTART >= HU_FONTSIZE)
		break;
	// The width cap is checked with the new glyph in place, so a wide
	// last character cannot run past the slot's border.
	if (ch >= 32 && ch <= 127)
	    SaveNameAppend(savegamestrings[saveSlot], &saveCharIndex,
			   SAVESTRINGSIZE, ch, (SAVESTRINGSIZE-2)*8, M_StringWidth);
	break;
    }
}

