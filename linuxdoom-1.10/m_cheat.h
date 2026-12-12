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
//	Cheat code checking.
//
//-----------------------------------------------------------------------------


#ifndef __M_CHEAT__
#define __M_CHEAT__

//
// CHEAT SEQUENCE PACKAGE
//

#define SCRAMBLE(a) \
((((a)&1)<<7) + (((a)&2)<<5) + ((a)&4) + (((a)&8)<<1) \
 + (((a)&16)>>1) + ((a)&32) + (((a)&64)>>5) + (((a)&128)>>7))

// A cheat's sequence is a byte string, matched one key at a time:
//   - a scrambled byte, SCRAMBLE(key), must match the key typed;
//   - 1 marks where a parameter starts (idclev's map, idmus's track);
//   - 0 is a parameter slot, filled with the key typed, unscrambled;
//   - 0xff ends the sequence, and cht_CheckCheat returns 1 there.
// A wrong key starts the match over. cht_GetParam copies the bytes after the
// 1 marker out and clears them, so the slots are 0 again for the next try.
typedef struct
{
    unsigned char*	sequence;
    unsigned char*	p;	// the next byte to match (NULL until the first key)
    
} cheatseq_t;

int
cht_CheckCheat
( cheatseq_t*		cht,
  char			key );


void
cht_GetParam
( cheatseq_t*		cht,
  char*			buffer,
  int			size );


#endif
//-----------------------------------------------------------------------------
//
// $Log:$
//
//-----------------------------------------------------------------------------
