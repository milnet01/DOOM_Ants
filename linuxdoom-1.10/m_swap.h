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
//	Endianness handling, swapping 16bit and 32bit.
//
//-----------------------------------------------------------------------------


#ifndef __M_SWAP__
#define __M_SWAP__


#ifdef __GNUG__
#pragma interface
#endif


// Endianness handling.
// WAD files are stored little endian.
// SwapSHORT and SwapLONG are declared and defined on every host, so
// m_swap_test can test them on a little-endian one. Their types are fixed
// width because `unsigned long` is 64 bits on LP64.
#include <stdint.h>

uint16_t	SwapSHORT(uint16_t);
uint32_t	SwapLONG(uint32_t);

#ifdef __BIG_ENDIAN__
#define SHORT(x)	((short)SwapSHORT((uint16_t) (x)))
#define LONG(x)         ((int)SwapLONG((uint32_t) (x)))
#else
// Identity on little-endian, which is what this fork builds for. Untouched:
// the WAD byte order matches the host, so the macro must not change the value
// or its type.
#define SHORT(x)	(x)
#define LONG(x)         (x)
#endif




#endif
//-----------------------------------------------------------------------------
//
// $Log:$
//
//-----------------------------------------------------------------------------
