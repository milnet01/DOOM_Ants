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
//  Refresh module, data I/O, caching, retrieval of graphics
//  by name.
//
//-----------------------------------------------------------------------------


#ifndef __R_DATA__
#define __R_DATA__

#include "r_defs.h"
#include "r_state.h"

#ifdef __GNUG__
#pragma interface
#endif

// Retrieve column data for column blitting (walls and sky).
byte*
R_GetColumn
( int		tex,
  int		col );

// DOOM-0432: a column's post chain for the masked wall walk, or NULL when
// the column is not plain lump data.
byte*
R_GetPostColumn
( int		tex,
  int		col );


// I/O, setting up the stuff.
void R_InitData (void);
void R_PrecacheLevel (void);
void R_ReloadTextures (void);


// Retrieval.
// Floor/ceiling opaque texture tiles,
// lookup by name. For animation?
int R_FlatNumForName (char* name);

// DOOM-0665: a flat lump's 64x64 pixels, safe to read in full. Every reader
// indexes up to 4095 bytes; a shorter lump yields a blank flat instead.
byte* R_CacheFlat (int lump, int tag);
void R_UncacheFlat (byte* flat);


// Called by P_Ticker for switches and animations,
// returns the texture number for the texture name.
int R_TextureNumForName (char *name);
int R_CheckTextureNumForName (char *name);

// DOOM-0008: composite a wall texture's patches into the 3D atlas slot at
// (ox,oy), leaving masked textures' gaps untouched (transparent in a calloc'd
// atlas) so two-sided middle textures render see-through. Clamped to tilew x tileh.
// DOOM-0273: `covered` (same layout as dst) is set to 1 where a patch writes, and
// `name` receives the texture's 8-character name; either may be NULL.
void R_RenderTextureToAtlas (int texnum, byte* dst, byte* covered, int dstw,
			     int ox, int oy, int tilew, int tileh, char* name);

#endif
//-----------------------------------------------------------------------------
//
// $Log:$
//
//-----------------------------------------------------------------------------
