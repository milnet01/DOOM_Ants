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
//
//-----------------------------------------------------------------------------

static const char
rcsid[] __attribute__((used)) = "$Id: m_bbox.c,v 1.1 1997/02/03 22:45:10 b1 Exp $";


#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include <stdarg.h>
#include <sys/time.h>
#include <time.h>	// clock_gettime / CLOCK_MONOTONIC (I_GetTime)
#include <unistd.h>

#include "doomdef.h"
#include "tic_time.h"	// DOOM-0350: I_TicsFrom (the I_GetTime arithmetic)
#include "m_misc.h"
#include "i_video.h"
#include "i_sound.h"

#include "d_net.h"
#include "g_game.h"
#include "save_writer.h"

#ifdef __GNUG__
#pragma implementation "i_system.h"
#endif
#include "i_system.h"
#include "d_ledger.h"




int	mb_used = 6;


void
I_Tactile
( int	on,
  int	off,
  int	total )
{
  (void) on;		// unused
  (void) off;
  (void) total;
}

ticcmd_t	emptycmd;
ticcmd_t*	I_BaseTiccmd(void)
{
    return &emptycmd;
}


byte* I_ZoneBase (int*	size)
{
    byte*	base;

    *size = mb_used*1024*1024;
    base = (byte *) malloc (*size);
    if (!base)
	I_Error ("I_ZoneBase: failed to allocate %d bytes for the zone heap",
		 *size);
    return base;
}



// I_GetTime and I_GetTimeTics share this base, so a tic number from one and a
// fraction from the other describe the same clock (DOOM-0359). I_GetTimeMS and
// I_GetTimeUS each keep their own.
static time_t	ticbasetime = 0;

// The monotonic clock, with tv_sec counted from *base, which the first good
// read sets. False, and *tp is not to be used, if the clock cannot be read.
static boolean I_ReadClock (struct timespec* tp, time_t* base)
{
    if (clock_gettime(CLOCK_MONOTONIC, tp) != 0)
	return false;
    if (!*base)
	*base = tp->tv_sec;
    tp->tv_sec -= *base;
    return true;
}

//
// I_GetTime
// returns time in 1/TICRATE (35 Hz) tics
//
int  I_GetTime (void)
{
    // DOOM-0254: CLOCK_MONOTONIC, not gettimeofday. Game pacing is driven by
    // the delta between successive calls, so an NTP step or a manual clock
    // change used to jump or stall the tic counter.
    struct timespec	tp;
    int			newtics;

    // DOOM-0404: tp is an uninitialised local, so an unchecked failure here feeds
    // whatever was on the stack into the tic counter -- and the tic counter is
    // what paces the whole game. CLOCK_MONOTONIC is mandatory on every platform
    // this builds for, so a failure is not a case to recover from; stop instead
    // of running on a garbage clock.
    if (!I_ReadClock (&tp, &ticbasetime))
	I_Error ("I_GetTime: CLOCK_MONOTONIC is unavailable");
    // DOOM-0350: the arithmetic lives in tic_time.h so it can be unit tested,
    // and is 64-bit there because `long` is 32 bits on Windows -- the overflow
    // that made this function step backwards, and hang a launch in the melt.
    newtics = I_TicsFrom (tp.tv_sec, tp.tv_nsec, TICRATE);
    return newtics;
}


//
// I_GetTimeTics
// I_GetTime's clock without the rounding down: 12.4 is 40% of the way from tic
// 12 to tic 13. The render blend reads its sub-tic fraction from this (DOOM-0359).
//
double I_GetTimeTics (void)
{
    struct timespec	tp;

    if (!I_ReadClock (&tp, &ticbasetime))
	I_Error ("I_GetTimeTics: CLOCK_MONOTONIC is unavailable");
    return (double)tp.tv_sec * TICRATE
	   + (double)tp.tv_nsec * TICRATE / 1e9;
}


//
// I_GetTimeMS
// Wall-clock time in milliseconds. Finer than I_GetTime's 35Hz tics, which is
// too coarse to measure a frame rate that can run well above TICRATE.
//
int  I_GetTimeMS (void)
{
    // Monotonic for the same reason as I_GetTime: this feeds the FPS counter's
    // rolling average, which a backward clock step turned into a negative delta.
    struct timespec	tp;
    static time_t	basetime=0;

    // DOOM-0404: this one only drives the FPS counter's rolling average, so a
    // failure need not be fatal -- but it must not return the uninitialised tp
    // either. Report 0; the average absorbs it.
    if (!I_ReadClock (&tp, &basetime))
	return 0;
    return (int)(tp.tv_sec*1000 + tp.tv_nsec/1000000L);
}

//
// I_GetTimeUS
// Wall-clock time in microseconds, for the FPS counter (DOOM-0507). Whole
// milliseconds read a 16.67 ms frame as 16 or 17, so 60 Hz showed a low of 58.
// 64-bit throughout, for tic_time.h's reason: `long` is 32 bits on Windows.
//
int64_t I_GetTimeUS (void)
{
    struct timespec	tp;
    static time_t	basetime=0;

    // A failed read reports 0, as I_GetTimeMS does. The counter then sees one
    // gap of a whole window and starts a fresh one.
    if (!I_ReadClock (&tp, &basetime))
	return 0;
    return (int64_t)tp.tv_sec * 1000000 + tp.tv_nsec / 1000;
}



//
// I_Init
//
void I_Init (void)
{
    I_InitSound();
    //  I_InitGraphics();
}

//
// I_Quit
//
// Shut everything down cleanly WITHOUT exiting: net, audio, config save, video.
// Factored out of I_Quit (DOOM-0060) so the game-select relaunch can reuse the
// exact same teardown before it re-execs the engine (on Windows, where the old
// process lingers and must release the window + audio device before the child
// grabs them).
void I_QuitTeardown (void)
{
    SaveWriter_Wait ();		// DOOM-0719: finish a save still being written
    D_LedgerFinish ();		// DOOM-0502: a quit ends the run with its close line
    D_QuitNetGame ();
    I_ShutdownSound();
    I_ShutdownMusic();
    M_SaveDefaults ();
    I_ShutdownGraphics();
}

void I_Quit (void)
{
    I_QuitTeardown ();
    exit(0);
}

// DOOM-0675: usleep may refuse a second or more (POSIX allows EINVAL), so
// whole seconds go to sleep() and only the remainder to usleep.
void I_Sleep (int ms)
{
    if (ms <= 0)
	return;
    if (ms >= 1000)
	sleep (ms / 1000);
    usleep ((ms % 1000) * 1000);
}

void I_WaitVBL(int count)
{
#ifdef SGI
    sginap(1);                                           
#else
#ifdef SUN
    sleep(0);
#else
    I_Sleep (count * 1000 / 70);	// DOOM-0675: count is in 1/70 s, so 105 is 1.5 s
#endif
#endif
}

byte*	I_AllocLow(int length)
{
    byte*	mem;
        
    mem = (byte *)malloc (length);
    if (!mem)
	I_Error ("I_AllocLow: failed to allocate %d bytes", length);
    memset (mem,0,length);
    return mem;
}


//
// I_Error
//
extern boolean demorecording;

__attribute__((noreturn)) void I_Error (char *error, ...)
{
    va_list	argptr;

    // Message first.
    va_start (argptr,error);
    fprintf (stderr, "Error: ");
    vfprintf (stderr,error,argptr);
    fprintf (stderr, "\n");
    va_end (argptr);

    fflush( stderr );

    // Shutdown. Here might be other errors.
    if (demorecording)
	G_CheckDemoStatus();

    D_QuitNetGame ();
    I_ShutdownGraphics();
    
    exit(-1);
}
