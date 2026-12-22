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
//	System specific interface stuff.
//
//-----------------------------------------------------------------------------


#ifndef __I_SYSTEM__
#define __I_SYSTEM__

#include <stdint.h>	// int64_t (I_GetTimeUS)

#include "d_ticcmd.h"
#include "d_event.h"

#ifdef __GNUG__
#pragma interface
#endif


// Called by DoomMain.
void I_Init (void);

// Called by startup code
// to get the ammount of memory to malloc
// for the zone management.
byte*	I_ZoneBase (int *size);


// Called by D_DoomLoop,
// returns current time in tics.
int I_GetTime (void);

// I_GetTime's clock as a fraction: the tic count plus how far into the next.
double I_GetTimeTics (void);

// Wall-clock milliseconds (finer than I_GetTime).
int I_GetTimeMS (void);

// Wall-clock microseconds; used by the FPS counter.
int64_t I_GetTimeUS (void);

// Give the CPU back for about ms milliseconds (TryRunTics' wait for a tic).
void I_Sleep (int ms);


//
// Called by D_DoomLoop,
// called before processing any tics in a frame
// (just after displaying a frame).
// Time consuming synchronous operations
// are performed here (joystick reading).
// Can call D_PostEvent.
//
void I_StartFrame (void);


//
// Called by D_DoomLoop,
// called before processing each tic in a frame.
// Quick synchronous operations are performed here.
// Can call D_PostEvent.
void I_StartTic (void);

// True once a quit request (SIGTERM, Ctrl-C, a closed window) waits in SDL's
// queue. Works before I_InitGraphics, when I_StartTic reads nothing.
boolean I_QuitRequested (void);

// Asynchronous interrupt functions should maintain private queues
// that are read by the synchronous functions
// to be converted into events.

// Either returns a null ticcmd,
// or calls a loadable driver to build it.
// This ticcmd will then be modified by the gameloop
// for normal input.
ticcmd_t* I_BaseTiccmd (void);


// Called by M_Responder when quit is selected.
// Clean exit, displays sell blurb.
void I_Quit (void);

// Clean shutdown WITHOUT exit() — the shared body of I_Quit, reused by the
// DOOM-0060 game-select relaunch. See i_system.c.
void I_QuitTeardown (void);


// Allocates from low memory under dos,
// just mallocs under unix
byte* I_AllocLow (int length);

void I_Tactile (int on, int off, int total);


// noreturn: I_Error never returns (it prints, shuts down, exits). The GCC
// attribute form is used rather than C11 _Noreturn because cppcheck honours the
// attribute on variadic functions but not the keyword -- without it the static
// analyser imagines every "if (!p) I_Error(...)" guard falling through and
// false-flags the following pointer use (kept the audit signal noisy).
__attribute__((noreturn)) void I_Error (char *error, ...);


#endif
//-----------------------------------------------------------------------------
//
// $Log:$
//
//-----------------------------------------------------------------------------
