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
//	Here is a core component: drawing the floors and ceilings,
//	 while maintaining a per column clipping list only.
//	Moreover, the sky areas have to be determined.
//
//-----------------------------------------------------------------------------


static const char
rcsid[] __attribute__((used)) = "$Id: r_plane.c,v 1.4 1997/02/03 16:47:55 b1 Exp $";

#include <stdlib.h>

#include "i_system.h"
#include "z_zone.h"
#include "w_wad.h"

#include "doomdef.h"
#include "doomstat.h"

#include "r_local.h"
#include "r_sky.h"

#include "render_bounds.h"




//
// opening
//

// Here comes the obnoxious "visplane".
// Vanilla held 128 and quit the game on the 129th, which large PWAD maps reach.
// At MAXWIDTH 1280 one visplane_t is about 10 KB, so 384 cost about 3.9 MB.
#define MAXVISPLANES	384
visplane_t		visplanes[MAXVISPLANES];
visplane_t*		lastvisplane;

// Handed out once visplanes[] is full. It lies outside visplanes..lastvisplane,
// so R_DrawPlanes never draws it: the extra floor or ceiling is dropped for the
// frame, as drawsegs and vissprites drop theirs, and its writers stay in bounds.
static visplane_t	overflowplane;

// The next free visplane, or overflowplane when none is left.
static visplane_t* R_NewPlane (void)
{
    if (lastvisplane - visplanes == MAXVISPLANES)
	return &overflowplane;

    return lastvisplane++;
}

visplane_t*		floorplane;
visplane_t*		ceilingplane;

// The exact worst case, at the compile-time MAXWIDTH cap. R_StoreWallRange
// (r_segs.c) is the only writer; it claims at most RENDER_OPENINGS_SPANS_PER_SEG
// spans of up to viewwidth shorts and returns early once ds_p reaches
// &drawsegs[MAXDRAWSEGS], so the array cannot be overrun.
#define MAXOPENINGS	RENDER_OPENINGS_NEEDED(MAXDRAWSEGS, MAXWIDTH)
short			openings[MAXOPENINGS];
short*			lastopening;


//
// Clip values are the solid pixel bounding the range.
//  floorclip starts out SCREENHEIGHT
//  ceilingclip starts out -1
//
short			floorclip[MAXWIDTH];
short			ceilingclip[MAXWIDTH];

//
// spanstart holds the start of a plane span: R_MakeSpans writes a row's
// entry when the span opens and reads it when the span closes, so it
// never needs clearing.
//
int			spanstart[SCREENHEIGHT];

//
// texture mapping
//
lighttable_t**		planezlight;
fixed_t			planeheight;

fixed_t			yslope[SCREENHEIGHT];
fixed_t			distscale[MAXWIDTH];
fixed_t			basexscale;
fixed_t			baseyscale;

// Per-row cache for R_MapPlane. R_ClearPlanes clears only cachedheight;
// the other three hold a row's values only while cachedheight[y] equals
// the plane height being drawn.
fixed_t			cachedheight[SCREENHEIGHT];
fixed_t			cacheddistance[SCREENHEIGHT];
fixed_t			cachedxstep[SCREENHEIGHT];
fixed_t			cachedystep[SCREENHEIGHT];



//
// R_InitPlanes
// Only at game startup.
//
void R_InitPlanes (void)
{
  // Doh!
}


//
// R_MapPlane
//
// Uses global vars:
//  planeheight
//  ds_source
//  basexscale
//  baseyscale
//  viewx
//  viewy
//
// BASIC PRIMITIVE
//
void
R_MapPlane
( int		y,
  int		x1,
  int		x2 )
{
    angle_t	angle;
    fixed_t	distance;
    fixed_t	length;
    unsigned	index;
	
    // A view-size / visplane inconsistency at hi-res windowed screen sizes can
    // hand this an inverted or out-of-range span (DOOM-0055). The RANGECHECK
    // build aborts on it (I_Error -> the "game just closed" crash); a release
    // build would index screens[0] out of bounds. Skip the bad span instead:
    // no crash, no out-of-bounds write. A skipped span is the existing floor
    // smear, not a new symptom. Root cause (the visplane span open/close logic)
    // is tracked under DOOM-0055 and fixed separately; this is the safety guard.
    //
    // DOOM-0382: the test moved to render_bounds.h, which has its own tests and
    // corrects the row bound from > to >= -- the old form admitted
    // y == viewheight, one row past the last valid one.
    if (!RenderSpanValid (x1, x2, y, viewwidth, viewheight))
    {
	return;
    }

    if (planeheight != cachedheight[y])
    {
	cachedheight[y] = planeheight;
	distance = cacheddistance[y] = FixedMul (planeheight, yslope[y]);
	ds_xstep = cachedxstep[y] = FixedMul (distance,basexscale);
	ds_ystep = cachedystep[y] = FixedMul (distance,baseyscale);
    }
    else
    {
	distance = cacheddistance[y];
	ds_xstep = cachedxstep[y];
	ds_ystep = cachedystep[y];
    }
	
    length = FixedMul (distance,distscale[x1]);
    angle = (viewangle + xtoviewangle[x1])>>ANGLETOFINESHIFT;
    ds_xfrac = viewx + FixedMul(finecosine[angle], length);
    ds_yfrac = -viewy - FixedMul(finesine[angle], length);

    if (fixedcolormap)
	ds_colormap = fixedcolormap;
    else
    {
	index = distance >> LIGHTZSHIFT;
	
	if (index >= MAXLIGHTZ )
	    index = MAXLIGHTZ-1;

	ds_colormap = planezlight[index];
    }
	
    ds_y = y;
    ds_x1 = x1;
    ds_x2 = x2;

    // high or low detail
    spanfunc ();	
}


//
// R_ClearPlanes
// At begining of frame.
//
void R_ClearPlanes (void)
{
    int		i;
    angle_t	angle;
    
    // opening / clipping determination
    for (i=0 ; i<viewwidth ; i++)
    {
	floorclip[i] = viewheight;
	ceilingclip[i] = -1;
    }

    lastvisplane = visplanes;
    lastopening = openings;
    
    // texture calculation
    memset (cachedheight, 0, sizeof(cachedheight));

    // left to right mapping
    angle = (viewangle-ANG90)>>ANGLETOFINESHIFT;
	
    // DOOM-0147 (Hor+): the flat texture step per screen column must match the
    // horizontal projection, whose focal length references the *non-wide* 4:3
    // half-width (centerxfrac_nonwide) -- not the wide geometric centre. Using the
    // wide centerxfrac here scaled the floor/ceiling texels wrong, so flats swam
    // relative to the walls on a widescreen view. At 4:3 the two are equal (zero-diff).
    basexscale = FixedDiv (finecosine[angle],centerxfrac_nonwide);
    baseyscale = -FixedDiv (finesine[angle],centerxfrac_nonwide);
}




//
// R_FindPlane
//
visplane_t*
R_FindPlane
( fixed_t	height,
  int		picnum,
  int		lightlevel )
{
    visplane_t*	check;
	
    if (picnum == skyflatnum)
    {
	height = 0;			// all skys map together
	lightlevel = 0;
    }
	
    for (check=visplanes; check<lastvisplane; check++)
    {
	if (height == check->height
	    && picnum == check->picnum
	    && lightlevel == check->lightlevel)
	{
	    break;
	}
    }
    
			
    if (check < lastvisplane)
	return check;

    check = R_NewPlane ();
    check->height = height;
    check->picnum = picnum;
    check->lightlevel = lightlevel;
    check->minx = SCREENWIDTH;
    check->maxx = -1;
    
    // DOOM-0445: only [0, viewwidth) is ever read as a column; the edge
    // sentinels at minx-1 and maxx+1 are written by R_DrawPlanes before it
    // reads them. top[] is MAXWIDTH wide, so clearing all of it was wasted.
    memset (check->top,0xff,viewwidth*sizeof(check->top[0]));
		
    return check;
}


//
// R_CheckPlane
//
visplane_t*
R_CheckPlane
( visplane_t*	pl,
  int		start,
  int		stop )
{
    int		intrl;
    int		intrh;
    int		unionl;
    int		unionh;
    int		x;
    visplane_t*	newpl;
	
    if (start < pl->minx)
    {
	intrl = pl->minx;
	unionl = start;
    }
    else
    {
	unionl = pl->minx;
	intrl = start;
    }
	
    if (stop > pl->maxx)
    {
	intrh = pl->maxx;
	unionh = stop;
    }
    else
    {
	unionh = pl->maxx;
	intrh = stop;
    }

    for (x=intrl ; x<= intrh ; x++)
	if (pl->top[x] != 0xffffffffu)   // unfilled-column sentinel (DOOM-0055)
	    break;

    if (x > intrh)
    {
	pl->minx = unionl;
	pl->maxx = unionh;

	// use the same one
	return pl;		
    }
	
    // make a new visplane (pl itself when pl is overflowplane)
    newpl = R_NewPlane ();
    newpl->height = pl->height;
    newpl->picnum = pl->picnum;
    newpl->lightlevel = pl->lightlevel;

    pl = newpl;
    pl->minx = start;
    pl->maxx = stop;

    memset (pl->top,0xff,viewwidth*sizeof(pl->top[0]));   // DOOM-0445: see R_FindPlane
		
    return pl;
}


//
// R_MakeSpans
//
// t1/b1/t2/b2 are UNSIGNED so the 0xffffffffu unfilled-column sentinel reads as
// the largest value (a signed int would read it as -1 and invert the span
// open/close logic, under-filling the floor). Crispy Doom hi-res fix (DOOM-0055).
void
R_MakeSpans
( int		x,
  unsigned int	t1,
  unsigned int	b1,
  unsigned int	t2,
  unsigned int	b2 )
{
    while (t1 < t2 && t1<=b1)
    {
	R_MapPlane (t1,spanstart[t1],x-1);
	t1++;
    }
    while (b1 > b2 && b1>=t1)
    {
	R_MapPlane (b1,spanstart[b1],x-1);
	b1--;
    }
	
    while (t2 < t1 && t2<=b2)
    {
	spanstart[t2] = x;
	t2++;
    }
    while (b2 > b1 && b2>=t2)
    {
	spanstart[b2] = x;
	b2--;
    }
}



//
// R_DrawPlanes
// At the end of each frame.
//
void R_DrawPlanes (void)
{
    visplane_t*		pl;
    int			light;
    int			x;
    int			stop;
    int			angle;
				
#ifdef RANGECHECK
    if (ds_p - drawsegs > MAXDRAWSEGS)
	I_Error ("R_DrawPlanes: drawsegs overflow (%i)",
		 ds_p - drawsegs);
    
    if (lastvisplane - visplanes > MAXVISPLANES)
	I_Error ("R_DrawPlanes: visplane overflow (%i)",
		 lastvisplane - visplanes);
    
    // DOOM-0382: this one can no longer fire -- openings[] is now sized at the
    // exact worst case R_StoreWallRange can claim, so the array cannot be
    // overrun. Kept as the assertion that says so: if a later change to
    // MAXDRAWSEGS, MAXWIDTH or the number of spans per seg breaks the
    // derivation, this is what reports it. It is not the guard, and it never
    // was -- it runs after the write.
    if (lastopening - openings > MAXOPENINGS)
	I_Error ("R_DrawPlanes: opening overflow (%i)",
		 lastopening - openings);
#endif

    for (pl = visplanes ; pl < lastvisplane ; pl++)
    {
	if (pl->minx > pl->maxx)
	    continue;

	
	// sky flat
	if (pl->picnum == skyflatnum)
	{
	    dc_iscale = pspriteiscale>>detailshift;
	    
	    // Sky is allways drawn full bright,
	    //  i.e. colormaps[0] is used.
	    // Because of this hack, sky is not affected
	    //  by INVUL inverse mapping.
	    dc_colormap = colormaps;
	    dc_texturemid = skytexturemid;
	    dc_texheight = textureheight[skytexture]>>FRACBITS;   // DOOM-0481
	    for (x=pl->minx ; x <= pl->maxx ; x++)
	    {
		if (pl->top[x] == 0xffffffffu)
		    continue;   // unfilled column: skip (DOOM-0055 sentinel)
		dc_yl = pl->top[x];
		dc_yh = pl->bottom[x];

		if (dc_yl <= dc_yh)
		{
		    angle = (viewangle + xtoviewangle[x])>>ANGLETOSKYSHIFT;
		    dc_x = x;
		    dc_source = R_GetColumn(skytexture, angle);
		    colfunc ();
		}
	    }
	    continue;
	}
	
	// regular flat
	ds_source = R_CacheFlat(firstflat +
				flattranslation[pl->picnum],
				PU_STATIC);
	
	planeheight = abs(pl->height-viewz);
	light = (pl->lightlevel >> LIGHTSEGSHIFT)+extralight;

	if (light >= LIGHTLEVELS)
	    light = LIGHTLEVELS-1;

	if (light < 0)
	    light = 0;

	planezlight = zlight[light];

	// Edge sentinels (DOOM-0055). minx-1 can be -1 and maxx+1 can be
	// MAXWIDTH: those writes land in visplane_t's pad1 / pad2.
	pl->top[pl->maxx+1] = 0xffffffffu;
	pl->top[pl->minx-1] = 0xffffffffu;
		
	stop = pl->maxx + 1;

	for (x=pl->minx ; x<= stop ; x++)
	{
	    R_MakeSpans(x,pl->top[x-1],
			pl->bottom[x-1],
			pl->top[x],
			pl->bottom[x]);
	}
	
	R_UncacheFlat (ds_source);	// DOOM-0755: not Z_ChangeTag, which I_Errors on the blank
    }
}
