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
//	Mission begin melt/wipe screen special effect.
//
//-----------------------------------------------------------------------------


static const char rcsid[] __attribute__((used)) = "$Id: f_wipe.c,v 1.2 1997/02/03 22:45:09 b1 Exp $";



#include "z_zone.h"
#include "i_video.h"
#include "v_video.h"
#include "m_random.h"

#include "doomdef.h"

#include "f_wipe.h"

//
//                       SCREEN WIPE PACKAGE
//

// when zero, stop the wipe
static boolean	go = 0;

static byte*	wipe_scr_start;
static byte*	wipe_scr_end;
static byte*	wipe_scr;


// Transposes a height x width array of 16-bit pixel pairs from rows to
// columns, so each two-pixel column the melt moves is one contiguous run.
void
wipe_toColumnMajor
( short*	array,
  int		width,
  int		height )
{
    int		x;
    int		y;
    short*	dest;

    dest = (short*) Z_Malloc(width*height*2, PU_STATIC, 0);

    for(y=0;y<height;y++)
	for(x=0;x<width;x++)
	    dest[x*height+y] = array[y*width+x];

    memcpy(array, dest, width*height*2);

    Z_Free(dest);

}

// How far the melt has moved each column down, in rows. Below zero: the column
// waits that many more tics before it starts. Every column starts 0 to 15 tics
// back and one tic at most from its neighbour (wipe_initMelt); it then moves
// one row more than it already has, and 8 rows a tic once it has moved 16
// (wipe_doMelt).
static int*	melt_offsets;
static int	meltcols;	// DOOM-0379: two-pixel columns the melt moves

int
wipe_initMelt
( int	width,
  int	height,
  int	ticks )
{
    int i, r;
    
    // copy start screen to main screen
    memcpy(wipe_scr, wipe_scr_start, width*height);
    
    // makes this wipe faster (in theory)
    // to have stuff in column-major format
    wipe_toColumnMajor((short*)wipe_scr_start, width/2, height);
    wipe_toColumnMajor((short*)wipe_scr_end, width/2, height);
    
    // setup initial column positions
    // (below zero => not ready to scroll yet)
    // One entry per moving column: the melt moves two-pixel columns.
    meltcols = width/2;
    melt_offsets = (int *) Z_Malloc(meltcols*sizeof(int), PU_STATIC, 0);
    melt_offsets[0] = -(M_Random()%16);
    for (i=1;i<meltcols;i++)
    {
	r = (M_Random()%3) - 1;
	melt_offsets[i] = melt_offsets[i-1] + r;
	if (melt_offsets[i] > 0) melt_offsets[i] = 0;
	else if (melt_offsets[i] == -16) melt_offsets[i] = -15;
    }

    return 0;
}

int
wipe_doMelt
( int	width,
  int	height,
  int	ticks )
{
    int		i;
    int		j;
    int		dy;
    int		idx;
    
    short*	s;
    short*	d;
    boolean	done = true;

    width/=2;

    // `> 0`, not a bare post-decrement: a negative tick count would otherwise
    // run ~2 billion full-screen melt passes, a freeze. Zero ticks moves no
    // column and ends the wipe.
    while (ticks-- > 0)
    {
	for (i=0;i<width;i++)
	{
	    if (melt_offsets[i]<0)
	    {
		melt_offsets[i]++; done = false;
	    }
	    else if (melt_offsets[i] < height)
	    {
		dy = (melt_offsets[i] < 16) ? melt_offsets[i]+1 : 8;
		if (melt_offsets[i]+dy >= height) dy = height - melt_offsets[i];
		s = &((short *)wipe_scr_end)[i*height+melt_offsets[i]];
		d = &((short *)wipe_scr)[melt_offsets[i]*width+i];
		idx = 0;
		for (j=dy;j;j--)
		{
		    d[idx] = *(s++);
		    idx += width;
		}
		melt_offsets[i] += dy;
		s = &((short *)wipe_scr_start)[i*height];
		d = &((short *)wipe_scr)[melt_offsets[i]*width+i];
		idx = 0;
		for (j=height-melt_offsets[i];j;j--)
		{
		    d[idx] = *(s++);
		    idx += width;
		}
		done = false;
	    }
	}
    }

    return done;

}

int
wipe_exitMelt
( int	width,
  int	height,
  int	ticks )
{
    Z_Free(melt_offsets);
    return 0;
}

// DOOM-0379: the 3D tiers draw their old world under the same melt. Returns
// the number of two-pixel columns and points *cols at how far each has moved
// down, in rows of the full screen (below zero: not moving yet). Zero when no
// melt is running.
int wipe_MeltColumns(const int** cols)
{
    if (!go)
	return 0;
    *cols = melt_offsets;
    return meltcols;
}

int
wipe_StartScreen
( int	x,
  int	y,
  int	width,
  int	height )
{
    wipe_scr_start = screens[2];
    I_ReadScreen(wipe_scr_start);
    return 0;
}

int
wipe_EndScreen
( int	x,
  int	y,
  int	width,
  int	height )
{
    wipe_scr_end = screens[3];
    I_ReadScreen(wipe_scr_end);
    V_DrawBlock(x, y, 0, width, height, wipe_scr_start); // restore start scr.
    return 0;
}

int
wipe_ScreenWipe
( int	wipeno,
  int	x,
  int	y,
  int	width,
  int	height,
  int	ticks )
{
    int rc;
    static int (*wipes[])(int, int, int) =
    {
	wipe_initMelt, wipe_doMelt, wipe_exitMelt
    };

    void V_MarkRect(int, int, int, int);

    // initial stuff
    if (!go)
    {
	go = 1;
	// wipe_scr = (byte *) Z_Malloc(width*height, PU_STATIC, 0); // DEBUG
	wipe_scr = screens[0];
	(*wipes[wipeno*3])(width, height, ticks);
    }

    // do a piece of wipe-in
    V_MarkRect(0, 0, width, height);
    rc = (*wipes[wipeno*3+1])(width, height, ticks);
    //  V_DrawBlock(x, y, 0, width, height, wipe_scr); // DEBUG

    // final stuff
    if (rc)
    {
	go = 0;
	(*wipes[wipeno*3+2])(width, height, ticks);
    }

    return !go;

}
