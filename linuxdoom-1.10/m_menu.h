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
//   Menu widget stuff, episode selection and such.
//    
//-----------------------------------------------------------------------------


#ifndef __M_MENU__
#define __M_MENU__



#include "d_event.h"

//
// MENUS
//
// Called by main loop,
// saves config file and calls I_Quit when user exits.
// Even when the menu is not displayed,
// this can resize the view and change game parameters.
// Does all the real work of the menu interaction.
boolean M_Responder (event_t *ev);


// Called by main loop,
// only used for menu (skull cursor) animation.
void M_Ticker (void);

// Called by main loop,
// draws the menus directly into the screen buffer.
void M_Drawer (void);

// Called by D_DoomMain,
// loads the config file.
void M_Init (void);

// Called by intro code to force menu up upon a keypress,
// does nothing if menu is already up.
void M_StartControlPanel (void);

// Shows `string`, which must stay valid, in a box over the screen until a key
// is pressed. `routine`, or NULL, is called with that key; `input` true
// means only y, n, space, Escape or Enter (which counts as y) close the box.
void M_StartMessage(char *string,void *routine,boolean input);

// DOOM-0060: open the DOOM 1 / DOOM 2 game-select chooser. Called by D_DoomMain
// at boot (when both games are installed) and by the main-menu "Game Select" item.
void M_OpenGameSelect (void);

// DOOM-0456: the render tier just changed from `was` (a rendermode_t). Called by
// D_DoomLoop where RB_ApplyPendingMode lands the switch, so the menu skin follows.
void M_RendererChanged (int was);

#ifdef DOOM_DEV
// DOOM-0318: `-devmenu <name>` opens a named menu as the level loads, so an
// automated capture can photograph one. Called from G_DoLoadLevel beside
// G_DevInspectFromArgv.
void M_DevMenuFromArgv (void);
#endif






#endif    
//-----------------------------------------------------------------------------
//
// $Log:$
//
//-----------------------------------------------------------------------------
