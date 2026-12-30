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
// DESCRIPTION:
//   Duh.
// 
//-----------------------------------------------------------------------------


#ifndef __G_GAME__
#define __G_GAME__

#include <stddef.h>
#include "doomdef.h"
#include "d_event.h"

// The save slots the load and save menus offer. m_menu_save.c checks its menu
// against this, and G_Ticker refuses a net save request naming any other.
#define SAVEGAME_SLOTS	6

//
// GAME
//
void G_DeathMatchSpawnPlayer (int playernum);

void G_InitNew (skill_t skill, int episode, int map);

// DOOM-0268: honour `-warpto X Y [ANGLE]` after a level loads, placing the player
// at an arbitrary map spot so a location-specific bug can be captured headlessly.
void G_WarpToSpot (void);

#ifdef DOOM_DEV
// DOOM-0294 developer view (make DEV=1 only): honour `-inspect` and `-freeze`
// after a level loads, so a headless capture is taken of a world that holds still.
void G_DevInspectFromArgv (void);
void G_DevStateLog (void);			// DEV: -statelog (DOOM-0425)
// DOOM-0501: shot-NNNN.txt beside a just-written dev-shots PNG of w x h pixels.
void G_DevShotInfo (const char* pngpath, int w, int h);
#endif

// Can be called by the startup code or M_Responder.
// A normal game starts at map 1,
// but a warp test can start elsewhere
void G_DeferedInitNew (skill_t skill, int episode, int map);

void G_DeferedPlayDemo (char* demo);

// Can be called by the startup code or M_Responder,
// calls P_SetupLevel or W_EnterWorld.
void G_LoadGame (char* name);

void G_DoLoadGame (void);

// Called by M_Responder.
void G_SaveGame (int slot, char* description);

// The file save slot `slot` ('0' to '9') lives in, honouring -cdrom.
void G_SaveGameName (char* name, size_t size, char slot);

// Only called by startup code.
void G_RecordDemo (char* name);

void G_BeginRecording (void);

void G_TimeDemo (char* name);
boolean G_CheckDemoStatus (void);

void G_ExitLevel (void);
void G_SecretExitLevel (void);

void G_WorldDone (void);

void G_Ticker (void);
boolean G_Responder (event_t*	ev);

void G_ScreenShot (void);


#endif
//-----------------------------------------------------------------------------
//
// $Log:$
//
//-----------------------------------------------------------------------------
