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
//	LineOfSight/Visibility checks, uses REJECT Lookup Table.
//
//-----------------------------------------------------------------------------

static const char
rcsid[] __attribute__((used)) = "$Id: p_sight.c,v 1.3 1997/01/28 22:08:28 b1 Exp $";


#include "doomdef.h"

#include "i_system.h"
#include "p_local.h"

// State.
#include "r_state.h"
#include "doomstat.h"

//
// P_CheckSight
//
fixed_t		sightzstart;		// eye z of looker
// Slopes from the eye to the top and bottom of the target, narrowed by each
// opening the trace passes. PTR_AimTraverse (p_map.c) has its own pair.
static fixed_t	sighttopslope;
static fixed_t	sightbottomslope;

divline_t	strace;			// from t1 to t2
fixed_t		t2x;
fixed_t		t2y;



//
// P_DivlineSide
// Returns side 0 (front), 1 (back), or 2 (on).
//
int
P_DivlineSide
( fixed_t	x,
  fixed_t	y,
  divline_t*	node )
{
    fixed_t	dx;
    fixed_t	dy;
    fixed_t	left;
    fixed_t	right;

    if (!node->dx)
    {
	if (x==node->x)
	    return 2;
	
	if (x <= node->x)
	    return node->dy > 0;

	return node->dy < 0;
    }
    
    if (!node->dy)
    {
	// A point on a horizontal divline has y == node->y. id's test compared
	// x; that can change a sight check, so a demo keeps it.
	if (DEMO_KEEPS_1997_RULES)
	{
	    if (x==node->y)
		return 2;
	}
	else if (y==node->y)
	    return 2;

	if (y <= node->y)
	    return node->dx < 0;

	return node->dx > 0;
    }
	
    dx = (x - node->x);
    dy = (y - node->y);

    left =  (node->dy>>FRACBITS) * (dx>>FRACBITS);
    right = (dy>>FRACBITS) * (node->dx>>FRACBITS);
	
    if (right < left)
	return 0;	// front side
    
    if (left == right)
	return 2;
    return 1;		// back side
}


//
// P_CrossSubsector
// Returns true
//  if strace crosses the given subsector successfully.
//
boolean P_CrossSubsector (int num)
{
    seg_t*		seg;
    line_t*		line;
    int			s1;
    int			s2;
    int			count;
    subsector_t*	sub;
    sector_t*		front;
    sector_t*		back;
    fixed_t		top;		// the opening through this line
    fixed_t		bottom;
    divline_t		divl;
    vertex_t*		v1;
    vertex_t*		v2;
    fixed_t		frac;
    fixed_t		slope;
	
#ifdef RANGECHECK
    if (num>=numsubsectors)
	I_Error ("P_CrossSubsector: ss %i with numss = %i",
		 num,
		 numsubsectors);
#endif

    sub = &subsectors[num];
    
    // check lines
    count = sub->numlines;
    seg = &segs[sub->firstline];

    for ( ; count ; seg++, count--)
    {
	line = seg->linedef;

	// already checked other side?
	if (line->validcount == validcount)
	    continue;
	
	line->validcount = validcount;
		
	v1 = line->v1;
	v2 = line->v2;
	s1 = P_DivlineSide (v1->x,v1->y, &strace);
	s2 = P_DivlineSide (v2->x, v2->y, &strace);

	// line isn't crossed?
	if (s1 == s2)
	    continue;
	
	divl.x = v1->x;
	divl.y = v1->y;
	divl.dx = v2->x - v1->x;
	divl.dy = v2->y - v1->y;
	s1 = P_DivlineSide (strace.x, strace.y, &divl);
	s2 = P_DivlineSide (t2x, t2y, &divl);

	// line isn't crossed?
	if (s1 == s2)
	    continue;	

	// stop because it is not two sided anyway
	// might do this after updating validcount?
	if ( !(line->flags & ML_TWOSIDED) )
	    return false;
	
	// crosses a two sided line
	front = seg->frontsector;
	back = seg->backsector;

	// A seg of a line with no back sidedef has a null backsector (DOOM-0399).
	// Block sight, as the renderer's R_AddLine already treats it as a solid
	// wall.
	if (!back)
	    return false;

	// no wall to block sight with?
	if (front->floorheight == back->floorheight
	    && front->ceilingheight == back->ceilingheight)
	    continue;	

	// The same window P_LineOpening (p_maputl.c) measures: change both.
	// This one reads the seg's sectors and leaves the opening globals alone.

	// possible occluder
	// because of ceiling height differences
	if (front->ceilingheight < back->ceilingheight)
	    top = front->ceilingheight;
	else
	    top = back->ceilingheight;

	// because of floor height differences
	if (front->floorheight > back->floorheight)
	    bottom = front->floorheight;
	else
	    bottom = back->floorheight;
		
	// quick test for totally closed doors
	if (bottom >= top)	
	    return false;		// stop
	
	frac = P_InterceptVector (&strace, &divl);
		
	// PTR_AimTraverse (p_map.c) narrows by the same openings, and
	// PTR_ShootTraverse tests its one slope against them: check all three
	// on a slope bug. They differ on purpose; here the slope is over frac,
	// not over distance.
	if (front->floorheight != back->floorheight)
	{
	    slope = FixedDiv (bottom - sightzstart , frac);
	    if (slope > sightbottomslope)
		sightbottomslope = slope;
	}
		
	if (front->ceilingheight != back->ceilingheight)
	{
	    slope = FixedDiv (top - sightzstart , frac);
	    if (slope < sighttopslope)
		sighttopslope = slope;
	}
		
	if (sighttopslope <= sightbottomslope)
	    return false;		// stop				
    }
    // passed the subsector ok
    return true;		
}



//
// P_CrossBSPNode
// Returns true
//  if strace crosses the given node successfully.
//
boolean P_CrossBSPNode (int bspnum)
{
    node_t*	bsp;
    int		side;

    if (bspnum & NF_SUBSECTOR)
    {
	// -1 is P_CheckSightTrace's numnodes-1 on a map with no nodes: its one
	// subsector is the whole map.
	if (bspnum == -1)
	    return P_CrossSubsector (0);
	else
	    return P_CrossSubsector (bspnum&(~NF_SUBSECTOR));
    }
		
    bsp = &nodes[bspnum];
    
    // decide which side the start point is on
    side = P_DivlineSide (strace.x, strace.y, (divline_t *)bsp);
    if (side == 2)
	side = 0;	// an "on" should cross both sides

    // cross the starting side
    if (!P_CrossBSPNode (bsp->children[side]) )
	return false;
	
    // the partition plane is crossed here
    if (side == P_DivlineSide (t2x, t2y,(divline_t *)bsp))
    {
	// the line doesn't touch the other side
	return true;
    }
    
    // cross the ending side		
    return P_CrossBSPNode (bsp->children[side^1]);
}


//
// P_CheckSightTrace
// DOOM-0011 L3. The half of P_CheckSight that walks the BSP, with both ends given as
// plain world coordinates instead of as mobjs. The fog-light bake asks "can this cell of
// air see that torch?" and neither end of that question is an object, so this exists to
// be called without inventing one. `zBot`/`zTop` are the TARGET's world-z extent -- the
// band the trace must reach some part of -- which is what lets P_CheckSight hand over its
// own (t2->z, t2->z + t2->height) unchanged.
//
// Deliberately NOT doing the REJECT check: that needs a subsector at each end to index
// the matrix with, and the caller here has a grid cell rather than a leaf. Callers that
// have both subsectors (P_CheckSight) still do it first, as the cheap rejection it is.
//
boolean
P_CheckSightTrace
( fixed_t	x1,
  fixed_t	y1,
  fixed_t	z1,
  fixed_t	x2,
  fixed_t	y2,
  fixed_t	zBot,
  fixed_t	zTop )
{
    validcount++;

    sightzstart = z1;
    sighttopslope    = zTop - sightzstart;
    sightbottomslope = zBot - sightzstart;

    strace.x  = x1;
    strace.y  = y1;
    t2x       = x2;
    t2y       = y2;
    strace.dx = x2 - x1;
    strace.dy = y2 - y1;

    // the head node is the last node output
    return P_CrossBSPNode (numnodes-1);
}


//
// P_CheckSight
// Returns true
//  if a straight line between t1 and t2 is unobstructed.
// Uses REJECT.
//
boolean
P_CheckSight
( mobj_t*	t1,
  mobj_t*	t2 )
{
    int		s1;
    int		s2;
    long long	pnum;	// DOOM-0755: s1*numsectors overflows int past 46340 sectors
    int		bytenum;
    int		bitnum;
    
    // First check for trivial rejection.

    // Determine sector entries in REJECT table.
    s1 = (t1->subsector->sector - sectors);
    s2 = (t2->subsector->sector - sectors);
    pnum = (long long)s1*numsectors + s2;
    bytenum = (int)(pnum>>3);
    bitnum = 1 << (pnum&7);

    // Check in REJECT table.
    if (rejectmatrix[bytenum]&bitnum)
    {

	// can't possibly be connected
	return false;	
    }

    // Look from the eyes of t1 to any part of t2. The eye height and the target band are
    // unchanged from the original; only the trace itself moved out (P_CheckSightTrace).
    return P_CheckSightTrace (t1->x, t1->y,
			      t1->z + t1->height - (t1->height>>2),
			      t2->x, t2->y,
			      t2->z, t2->z + t2->height);
}


