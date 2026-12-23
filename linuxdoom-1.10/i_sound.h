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
//
// DESCRIPTION:
//	System interface, sound.
//
//-----------------------------------------------------------------------------

#ifndef __I_SOUND__
#define __I_SOUND__

#include "doomdef.h"

// UNIX hack, to be removed.
#ifdef SNDSERV
#include <stdio.h>
extern FILE* sndserver;
extern char* sndserver_filename;
#endif

#include "doomstat.h"
#include "sounds.h"


// DOOM's sound pitch: 0..255, where NORM_PITCH plays the sample as recorded.
// I_StartSound builds one chunk per bucket of (1 << SFX_PITCH_SHIFT) pitches.
#define NORM_PITCH		128
#define SFX_PITCH_SHIFT		4

// Init at program start...
void I_InitSound();

// ... called at runtime; both do nothing, as SDL2_mixer mixes on its own thread.
void I_UpdateSound(void);
void I_SubmitSound(void);

// ... shut down and relase at program termination.
void I_ShutdownSound(void);


//
//  SFX I/O
//

// Gives the mixer enough channels for every sound S_StartSound may play.
void I_SetChannels();

// Get raw data lump index for sound descriptor.
int I_GetSfxLumpNum (sfxinfo_t* sfxinfo );


// Starts a sound on a free mixer channel. Returns a handle that names this
// use of the channel (snd_handle.h), or -1 if nothing was started.
int
I_StartSound
( int		id,
  int		vol,
  int		sep,
  int		pitch,
  int		priority );


// Stops the sound the handle names; does nothing once that sound has ended.
void I_StopSound(int handle);

// Called by S_*() functions
//  to see if the handle's sound is still playing.
// Returns 0 if no longer playing, 1 if playing.
int I_SoundIsPlaying(int handle);

// Updates the volume and separation of the handle's sound.
//  pitch is ignored.
void
I_UpdateSoundParams
( int		handle,
  int		vol,
  int		sep,
  int		pitch );


//
//  MUSIC I/O
//
void I_InitMusic(void);
void I_ShutdownMusic(void);
// Volume.
void I_SetMusicVolume(int volume);
// PAUSE game handling.
void I_PauseSong(int handle);
void I_ResumeSong(int handle);
// Registers a song handle to song data.
int I_RegisterSong(void *data, int length);
// Called by anything that wishes to start music.
//  plays a registered song, over and over if
//  looping is non-zero, else once.
void
I_PlaySong
( int		handle,
  int		looping );
// Stops the music at once, whatever the handle.
void I_StopSong(int handle);
// Frees the song I_RegisterSong loaded for the handle.
void I_UnRegisterSong(int handle);
// Non-zero if the given song is actually playing; S_StartMusicInfo uses it to
// confirm a start took hold.
int I_QrySongPlaying(int handle);



#endif
//-----------------------------------------------------------------------------
//
// $Log:$
//
//-----------------------------------------------------------------------------
