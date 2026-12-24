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
//	Do all the WAD I/O, get map description,
//	set up initial state and misc. LUTs.
//
//-----------------------------------------------------------------------------

static const char
rcsid[] __attribute__((used)) = "$Id: p_setup.c,v 1.5 1997/02/03 22:45:12 b1 Exp $";


#include <math.h>
#include <stdlib.h>	// malloc/calloc/free (the BSP tree check's scratch)

#include "z_zone.h"

#include "m_swap.h"
#include "m_bbox.h"

#include "g_game.h"

#include "i_system.h"
#include "w_wad.h"

#include "doomdef.h"
#include "blockmap_build.h"
#include "level_bounds.h"
#include "p_local.h"

#include "s_sound.h"

#include "doomstat.h"

#include "r_backend.h"	// DOOM-0008: per-level 3D scene build hook


void	P_SpawnMapThing (mapthing_t*	mthing);


//
// MAP related Lookup tables.
// Store VERTEXES, LINEDEFS, SIDEDEFS, etc.
//
int		numvertexes;
vertex_t*	vertexes;

int		numsegs;
seg_t*		segs;

int		numsectors;
sector_t*	sectors;

int		numsubsectors;
subsector_t*	subsectors;

int		numnodes;
node_t*		nodes;

int		numlines;
line_t*		lines;

int		numsides;
side_t*		sides;


// BLOCKMAP
// Created from axis aligned bounding box
// of the map, a rectangular array of
// blocks of size ...
// Used to speed up collision detection
// by spatial subdivision in 2D.
//
// Blockmap size.
int		bmapwidth;
int		bmapheight;	// size in mapblocks
int*		blockmap;
// offsets in blockmap are from here
int*		blockmaplump;		
// DOOM-0370: entries in blockmaplump, so the iterator can bound its walk
int		blockmapsize;
// origin of block map
fixed_t		bmaporgx;
fixed_t		bmaporgy;
// for thing chains
mobj_t**	blocklinks;		


// REJECT
// For fast sight rejection.
// Speeds up enemy AI by skipping detailed
//  LineOf Sight calculation.
// Without special effect, this could be
//  used as a PVS lookup as well.
//
byte*		rejectmatrix;


// Maintain single and multi player starting spots.
mapthing_t	deathmatchstarts[MAX_DM_STARTS];
mapthing_t*	deathmatch_p;
mapthing_t	playerstarts[MAXPLAYERS];
boolean		playerstartplaced[MAXPLAYERS];
// DOOM-0399: allocate one per-level array, refusing a count whose byte size
// Z_Malloc's int parameter cannot hold. The product is computed in size_t and
// does not overflow -- it is the CALL that truncates, returning a small block
// for a huge request, after which the loop that fills the array writes past it
// using the count. level_bounds.h owns the arithmetic and its own test.
static void* P_LevelAlloc (int count, size_t elemsize, const char* what)
{
    if (!LevelAllocFits (count, elemsize))
	I_Error ("P_SetupLevel: %s count %d is too large to allocate",
		 what, count);

    return Z_Malloc (count*(int)elemsize, PU_LEVEL, 0);
}

// P_LevelAlloc, zeroed.
static void* P_LevelAllocZeroed (int count, size_t elemsize, const char* what)
{
    void*	p = P_LevelAlloc (count, elemsize, what);

    memset (p, 0, count*elemsize);
    return p;
}







//
// P_LoadVertexes
//
void P_LoadVertexes (int lump)
{
    byte*		data;
    int			i;
    mapvertex_t*	ml;
    vertex_t*		li;

    // Determine number of lumps:
    //  total lump length / vertex record length.
    numvertexes = W_LumpLength (lump) / sizeof(mapvertex_t);

    // Allocate zone memory for buffer.
    vertexes = P_LevelAlloc (numvertexes, sizeof(vertex_t), "vertexes");	

    // Load data into cache.
    data = W_CacheLumpNum (lump,PU_STATIC);
	
    ml = (mapvertex_t *)data;
    li = vertexes;

    // Copy and convert vertex coordinates,
    // internal representation as fixed.
    for (i=0 ; i<numvertexes ; i++, li++, ml++)
    {
	li->x = SHORT(ml->x)<<FRACBITS;
	li->y = SHORT(ml->y)<<FRACBITS;
    }

    // Free buffer memory.
    Z_Free (data);
}



//
// DOOM-0254: every index below is read straight out of the WAD and is therefore
// attacker-controlled — a crafted PWAD can name any vertex/line/side/sector/seg.
// Vanilla dereferenced them unchecked; refuse the map instead of reading (or
// writing) past the array. Same posture as the W_ / P_ hardening already in
// place for lump directories.
//
static int P_WadIndex (int value, int count, const char* what)
{
    if (value < 0 || value >= count)
	I_Error ("P_SetupLevel: bad %s index %d (level has %d)",
		 what, value, count);
    return value;
}

// A map's vertex, line, sidedef and seg numbers and counts are the format's 16
// bits read unsigned, so a map can pass 32767 of each. Every index made from
// one is still range-checked.
static int P_MapNumber (short value)
{
    return (unsigned short) SHORT(value);
}

// A linedef's sidedef number, where 0xFFFF means "no side" (-1).
static int P_SideNumber (short value)
{
    const int	n = P_MapNumber (value);

    return n == 0xFFFF ? -1 : n;
}

//
// P_LoadSegs
//
void P_LoadSegs (int lump)
{
    byte*		data;
    int			i;
    mapseg_t*		ml;
    seg_t*		li;
    line_t*		ldef;
    int			linedef;
    int			side;
	
    numsegs = W_LumpLength (lump) / sizeof(mapseg_t);
    segs = P_LevelAllocZeroed (numsegs, sizeof(seg_t), "segs");
    data = W_CacheLumpNum (lump,PU_STATIC);
	
    ml = (mapseg_t *)data;
    li = segs;
    for (i=0 ; i<numsegs ; i++, li++, ml++)
    {
	li->v1 = &vertexes[P_WadIndex (P_MapNumber (ml->v1), numvertexes,
				       "seg vertex")];
	li->v2 = &vertexes[P_WadIndex (P_MapNumber (ml->v2), numvertexes,
				       "seg vertex")];

	li->angle = (SHORT(ml->angle))<<16;
	li->offset = (SHORT(ml->offset))<<16;
	linedef = P_WadIndex (P_MapNumber (ml->linedef), numlines, "seg linedef");
	ldef = &lines[linedef];
	li->linedef = ldef;
	// A seg's side selector is 0 or 1; any other value would read past
	// sidenum[]'s two elements.
	side = SHORT(ml->side) ? 1 : 0;
	li->sidedef =
	    &sides[P_WadIndex (ldef->sidenum[side], numsides, "seg sidedef")];
	li->frontsector = li->sidedef->sector;
	// DOOM-0399: ML_TWOSIDED with no back sidedef is something the format
	// lets a map say, and vanilla read sides[-1] and carried on. P_WadIndex
	// refuses -1, so DOOM-0254 turned that into a refusal to LOAD a map the
	// engine used to play. Take the answer the else branch already gives --
	// and the one twoSided() and EV_VerticalDoor's DOOM-0372 guards reach
	// for the same shape at runtime. The FRONT sidedef keeps its refusal
	// (DOOM-0422): that one has no fallback, this one does.
	if ((ldef-> flags & ML_TWOSIDED) && ldef->sidenum[side^1] != -1)
	    li->backsector =
		sides[P_WadIndex (ldef->sidenum[side^1], numsides,
				  "seg back sidedef")].sector;
	else
	    li->backsector = 0;
    }
	
    Z_Free (data);

    // Subsectors load before segs, so their seg ranges can only be validated
    // here, once numsegs is known. Both the software renderer and r_mesh.c walk
    // segs[firstline .. firstline+numlines).
    for (i=0 ; i<numsubsectors ; i++)
    {
	// DOOM-0373: firstline is dereferenced in P_GroupLines whatever
	// numlines says, so it must be a real seg. Without the second clause
	// numlines == 0 with firstline == numsegs passes and reads one past
	// the end.
	if (subsectors[i].numlines < 0
	    || subsectors[i].firstline < 0
	    || subsectors[i].firstline >= numsegs
	    || subsectors[i].firstline > numsegs - subsectors[i].numlines)
	    I_Error ("P_SetupLevel: subsector %d spans segs %d..%d "
		     "(level has %d)", i, subsectors[i].firstline,
		     subsectors[i].firstline + subsectors[i].numlines,
		     numsegs);
    }
}


//
// P_LoadSubsectors
//
void P_LoadSubsectors (int lump)
{
    byte*		data;
    int			i;
    mapsubsector_t*	ms;
    subsector_t*	ss;
	
    numsubsectors = W_LumpLength (lump) / sizeof(mapsubsector_t);
    // DOOM-0093: a map with no nodes uses subsector 0 as its whole BSP, and
    // R_PointInSubsector hands back subsectors[0] for it, so an empty SSECTORS
    // lump was a read of an element that does not exist. No playable map has
    // none; refuse here, the posture P_WadIndex takes for a bad index.
    if (numsubsectors < 1)
	I_Error ("P_SetupLevel: the map has no subsectors");
    subsectors = P_LevelAllocZeroed (numsubsectors, sizeof(subsector_t), "subsectors");
    data = W_CacheLumpNum (lump,PU_STATIC);
	
    ms = (mapsubsector_t *)data;
    ss = subsectors;
    
    for (i=0 ; i<numsubsectors ; i++, ss++, ms++)
    {
	ss->numlines = P_MapNumber (ms->numsegs);
	ss->firstline = P_MapNumber (ms->firstseg);
    }
	
    Z_Free (data);
}



//
// P_LoadSectors
//
void P_LoadSectors (int lump)
{
    byte*		data;
    int			i;
    mapsector_t*	ms;
    sector_t*		ss;
	
    numsectors = W_LumpLength (lump) / sizeof(mapsector_t);
    sectors = P_LevelAllocZeroed (numsectors, sizeof(sector_t), "sectors");
    data = W_CacheLumpNum (lump,PU_STATIC);
	
    ms = (mapsector_t *)data;
    ss = sectors;
    for (i=0 ; i<numsectors ; i++, ss++, ms++)
    {
	ss->floorheight = SHORT(ms->floorheight)<<FRACBITS;
	ss->ceilingheight = SHORT(ms->ceilingheight)<<FRACBITS;
	ss->floorpic = R_FlatNumForName(ms->floorpic);
	ss->ceilingpic = R_FlatNumForName(ms->ceilingpic);
	ss->lightlevel = SHORT(ms->lightlevel);
	ss->special = SHORT(ms->special);
	ss->tag = SHORT(ms->tag);
	ss->thinglist = NULL;
    }
	
    Z_Free (data);
}


//
// P_CheckNodeTree
// DOOM-0093: every child is in range once P_LoadNodes has read them, but a
// child in range can still name its own node or an ancestor, and then no BSP
// walk ever finishes -- the renderer and the sight check loop, the mesh
// builder recurses until the stack is gone. level_bounds.h owns the walk and
// its own test.
//
static void P_CheckNodeTree (void)
{
    int		i;

    if (numnodes > 0)
    {
	unsigned short*	kids = malloc (numnodes * 2 * sizeof(*kids));
	unsigned char*	seen = calloc (numnodes, 1);
	int*		stack = malloc (numnodes * sizeof(*stack));
	int		tree;

	if (!kids || !seen || !stack)
	    I_Error ("P_LoadNodes: out of memory checking %d nodes", numnodes);

	for (i=0 ; i<numnodes ; i++)
	{
	    kids[i*2] = nodes[i].children[0];
	    kids[i*2+1] = nodes[i].children[1];
	}

	tree = LevelBspIsTree (numnodes, kids, seen, stack);
	free (kids);
	free (seen);
	free (stack);

	if (!tree)
	    I_Error ("P_SetupLevel: the map's BSP nodes do not form a tree");
    }
}


//
// P_LoadNodes
//
void P_LoadNodes (int lump)
{
    byte*	data;
    int		i;
    int		j;
    int		k;
    mapnode_t*	mn;
    node_t*	no;
	
    numnodes = W_LumpLength (lump) / sizeof(mapnode_t);
    nodes = P_LevelAlloc (numnodes, sizeof(node_t), "nodes");	
    data = W_CacheLumpNum (lump,PU_STATIC);
	
    mn = (mapnode_t *)data;
    no = nodes;
    
    for (i=0 ; i<numnodes ; i++, no++, mn++)
    {
	no->x = SHORT(mn->x)<<FRACBITS;
	no->y = SHORT(mn->y)<<FRACBITS;
	no->dx = SHORT(mn->dx)<<FRACBITS;
	no->dy = SHORT(mn->dy)<<FRACBITS;
	for (j=0 ; j<2 ; j++)
	{
	    no->children[j] = SHORT(mn->children[j]);
	    // A child is either a subsector (NF_SUBSECTOR flagged) or another
	    // node; both are WAD-supplied and drive the BSP descent in
	    // r_bsp.c / r_mesh.c, so both must be in range.
	    if (no->children[j] & NF_SUBSECTOR)
		P_WadIndex (no->children[j] & ~NF_SUBSECTOR, numsubsectors,
			    "node subsector child");
	    else
		P_WadIndex (no->children[j], numnodes, "node child");
	    for (k=0 ; k<4 ; k++)
		no->bbox[j][k] = SHORT(mn->bbox[j][k])<<FRACBITS;
	}
    }
	
    Z_Free (data);

    P_CheckNodeTree ();
}


//
// P_LoadThings
//
void P_LoadThings (int lump)
{
    byte*		data;
    int			i;
    mapthing_t*		mt;
    int			numthings;
    boolean		spawn;
	
    data = W_CacheLumpNum (lump,PU_STATIC);
    numthings = W_LumpLength (lump) / sizeof(mapthing_t);
	
    mt = (mapthing_t *)data;
    for (i=0 ; i<numthings ; i++, mt++)
    {
	spawn = true;

	// Do not spawn cool, new monsters if !commercial
	if ( gamemode != commercial)
	{
	    switch(SHORT(mt->type))	// still in WAD byte order: the swap is below
	    {
	      case 68:	// Arachnotron
	      case 64:	// Archvile
	      case 88:	// Boss Brain
	      case 89:	// Boss Shooter
	      case 69:	// Hell Knight
	      case 67:	// Mancubus
	      case 71:	// Pain Elemental
	      case 65:	// Former Human Commando
	      case 66:	// Revenant
	      case 84:	// Wolf SS
		spawn = false;
		break;
	    }
	}
	// Skip only this thing. id's code broke out of the loop here, so the
	// first DOOM II monster stopped every thing after it loading (DOOM-0738).
	if (spawn == false)
	    continue;

	// Do spawn all other stuff. 
	mt->x = SHORT(mt->x);
	mt->y = SHORT(mt->y);
	mt->angle = SHORT(mt->angle);
	mt->type = SHORT(mt->type);
	mt->options = SHORT(mt->options);
	
	P_SpawnMapThing (mt);
    }
	
    Z_Free (data);
}


//
// P_LoadLineDefs
//
void P_LoadLineDefs (int lump)
{
    byte*		data;
    int			i;
    maplinedef_t*	mld;
    line_t*		ld;
    vertex_t*		v1;
    vertex_t*		v2;
	
    numlines = W_LumpLength (lump) / sizeof(maplinedef_t);
    lines = P_LevelAllocZeroed (numlines, sizeof(line_t), "lines");
    data = W_CacheLumpNum (lump,PU_STATIC);
	
    mld = (maplinedef_t *)data;
    ld = lines;
    for (i=0 ; i<numlines ; i++, mld++, ld++)
    {
	ld->flags = SHORT(mld->flags);
	ld->special = SHORT(mld->special);
	ld->tag = SHORT(mld->tag);
	// DOOM-0254 completion: these two were the one pair of WAD-supplied indices
	// the original hardening pass missed. P_LoadSegs already guards its vertex
	// indices the same way (see above); a linedef's are no more trustworthy.
	v1 = ld->v1 = &vertexes[P_WadIndex (P_MapNumber (mld->v1), numvertexes,
					    "linedef vertex")];
	v2 = ld->v2 = &vertexes[P_WadIndex (P_MapNumber (mld->v2), numvertexes,
					    "linedef vertex")];
	ld->dx = v2->x - v1->x;
	ld->dy = v2->y - v1->y;
	
	if (!ld->dx)
	    ld->slopetype = ST_VERTICAL;
	else if (!ld->dy)
	    ld->slopetype = ST_HORIZONTAL;
	else
	{
	    if (FixedDiv (ld->dy , ld->dx) > 0)
		ld->slopetype = ST_POSITIVE;
	    else
		ld->slopetype = ST_NEGATIVE;
	}
		
	if (v1->x < v2->x)
	{
	    ld->bbox[BOXLEFT] = v1->x;
	    ld->bbox[BOXRIGHT] = v2->x;
	}
	else
	{
	    ld->bbox[BOXLEFT] = v2->x;
	    ld->bbox[BOXRIGHT] = v1->x;
	}

	if (v1->y < v2->y)
	{
	    ld->bbox[BOXBOTTOM] = v1->y;
	    ld->bbox[BOXTOP] = v2->y;
	}
	else
	{
	    ld->bbox[BOXBOTTOM] = v2->y;
	    ld->bbox[BOXTOP] = v1->y;
	}

	ld->sidenum[0] = P_SideNumber (mld->sidenum[0]);
	ld->sidenum[1] = P_SideNumber (mld->sidenum[1]);

	// -1 means "no side"; anything else must name a real sidedef.
	// DOOM-0422: the index is bounds-checked below, but -1 -- "no sidedef at
	// all" -- is what the format lets a linedef say, and vanilla turned it
	// into a null frontsector that P_GroupLines then dereferences. Refuse the
	// map here instead, the posture P_WadIndex and the seg check already take:
	// every use of a front sidedef runs after P_GroupLines, so the crash beats
	// every guard downstream of it. No shipped map relies on this -- neither
	// IWAD has a linedef without a front sidedef.
	if (ld->sidenum[0] == -1)
	    I_Error ("P_SetupLevel: linedef %d has no front sidedef", i);

	ld->frontsector =
	    sides[P_WadIndex (ld->sidenum[0], numsides,
			      "linedef front sidedef")].sector;

	if (ld->sidenum[1] != -1)
	    ld->backsector =
		sides[P_WadIndex (ld->sidenum[1], numsides,
				  "linedef back sidedef")].sector;
	else
	{
	    // DOOM-0523: a line flagged two-sided with no back sidedef is
	    // one-sided. Clearing the flag here makes ML_TWOSIDED imply a back
	    // sector for every reader, instead of each one guarding a NULL.
	    ld->backsector = 0;
	    ld->flags &= ~ML_TWOSIDED;
	}
    }
	
    Z_Free (data);
}


//
// P_LoadSideDefs
//
void P_LoadSideDefs (int lump)
{
    byte*		data;
    int			i;
    mapsidedef_t*	msd;
    side_t*		sd;
	
    numsides = W_LumpLength (lump) / sizeof(mapsidedef_t);
    sides = P_LevelAllocZeroed (numsides, sizeof(side_t), "sides");
    data = W_CacheLumpNum (lump,PU_STATIC);
	
    msd = (mapsidedef_t *)data;
    sd = sides;
    for (i=0 ; i<numsides ; i++, msd++, sd++)
    {
	sd->textureoffset = SHORT(msd->textureoffset)<<FRACBITS;
	sd->rowoffset = SHORT(msd->rowoffset)<<FRACBITS;
	sd->toptexture = R_TextureNumForName(msd->toptexture);
	sd->bottomtexture = R_TextureNumForName(msd->bottomtexture);
	sd->midtexture = R_TextureNumForName(msd->midtexture);
	sd->sector =
	    &sectors[P_WadIndex (SHORT(msd->sector), numsectors,
				 "sidedef sector")];
    }
	
    Z_Free (data);
}


//
// P_BuildBlockMap
// Makes blockmaplump from the map's lines, for a map with no usable BLOCKMAP
// lump. Returns its length in entries.
//
static int P_BuildBlockMap (void)
{
    blockline_t*	bl;
    blockgrid_t		grid;
    int*		count;
    int64_t		size;
    int			i;

    bl = P_LevelAlloc (numlines, sizeof(*bl), "blockmap lines");
    for (i=0 ; i<numlines ; i++)
    {
	bl[i].x1 = lines[i].v1->x >> FRACBITS;
	bl[i].y1 = lines[i].v1->y >> FRACBITS;
	bl[i].x2 = lines[i].v2->x >> FRACBITS;
	bl[i].y2 = lines[i].v2->y >> FRACBITS;
    }

    grid = BlockGrid (bl, numlines);
    count = P_LevelAlloc (grid.width*grid.height, sizeof(*count), "blockmap counts");
    size = BlockTableSize (bl, numlines, &grid, count);
    if (size > MAXINT)
	I_Error ("P_SetupLevel: the map needs too large a blockmap");
    blockmaplump = P_LevelAlloc ((int)size, sizeof(*blockmaplump), "blockmap");
    BlockTableFill (bl, numlines, &grid, count, blockmaplump);

    Z_Free (count);
    Z_Free (bl);
    printf ("P_LoadBlockMap: built a %dx%d blockmap\n", grid.width, grid.height);
    return (int)size;
}


//
// P_LoadBlockMap
//
void P_LoadBlockMap (int lump)
{
    int			i;
    int			count;
    const short*	data;

    // DOOM-0838: a lump too short for its four-short header, or too long for
    // its own 16-bit offsets to reach the end of, gives no usable table.
    count = W_LumpLength (lump)/2;
    if (count < 4 || count > 0x10000)
	count = P_BuildBlockMap ();
    else
    {
	blockmaplump = P_LevelAlloc (count, sizeof(*blockmaplump), "blockmap");
	data = W_CacheLumpNum (lump,PU_CACHE);
	// The header is signed. Offsets and line numbers are not, so those above
	// 32767 in a big map read right; 0xffff ends a list.
	for (i=0 ; i<count ; i++)
	{
	    const short	value = SHORT(data[i]);

	    blockmaplump[i] = i < 4 || value == -1 ? value : (unsigned short)value;
	}
    }

    blockmap = blockmaplump+4;
    bmaporgx = blockmaplump[0]<<FRACBITS;
    bmaporgy = blockmaplump[1]<<FRACBITS;
    bmapwidth = blockmaplump[2];
    bmapheight = blockmaplump[3];

    // Both dimensions come from the WAD; the product below sizes an allocation
    // and bounds every P_BlockLinesIterator walk, so a negative or absurd pair
    // must not reach it (bmapwidth*bmapheight would overflow int).
    if (bmapwidth < 0 || bmapheight < 0
	|| (bmapheight != 0
	    && bmapwidth > (int)(MAXINT / sizeof(*blocklinks)) / bmapheight))
	I_Error ("P_SetupLevel: bad BLOCKMAP dimensions %dx%d",
		 bmapwidth, bmapheight);

    // DOOM-0370: the bmapwidth*bmapheight offset table follows the four-short
    // header. A lump too short to hold it is read past its end by the block
    // iterator, which trusts both the offset and the -1 terminator.
    if (count < 4 + bmapwidth*bmapheight)
	I_Error ("P_SetupLevel: BLOCKMAP lump is %d shorts, need %d for %dx%d",
		 count, 4 + bmapwidth*bmapheight, bmapwidth, bmapheight);

    blockmapsize = count;

    // clear out mobj chains
    blocklinks = P_LevelAllocZeroed (bmapwidth*bmapheight, sizeof(*blocklinks),
				     "blocklinks");
}



//
// P_LoadReject
// DOOM-0370: P_CheckSight indexes the matrix to (numsectors^2-1)>>3, and a
// short or zero-length REJECT is ordinary node-builder output rather than
// an attack. Allocate the size every reader assumes, copy what the lump
// actually has, and zero-fill the rest -- a zero bit means "visible", the
// conservative default. Byte-identical for a full-length REJECT.
//
static void P_LoadReject (int lump)
{
    long long	need = ((long long)numsectors*numsectors + 7) / 8;
    int		rejectsize;
    int		lumpsize;
    byte*	data;

    if (need > (long long)MAXINT)
	I_Error ("P_SetupLevel: REJECT matrix for %d sectors is too large",
		 numsectors);

    rejectsize = (int)need;
    if (rejectsize < 1)
	rejectsize = 1;	// never ask the zone for a zero-byte block

    rejectmatrix = Z_Malloc (rejectsize, PU_LEVEL, 0);
    memset (rejectmatrix, 0, rejectsize);

    lumpsize = W_LumpLength (lump);
    if (lumpsize > 0)
    {
	data = W_CacheLumpNum (lump, PU_CACHE);
	memcpy (rejectmatrix, data,
		lumpsize < rejectsize ? lumpsize : rejectsize);
    }
}


//
// P_SetSectorBoxes
// Sets each sector's sound origin and map-block box from its lines.
//
static void P_SetSectorBoxes (void)
{
    int			i;
    int			j;
    line_t*		li;
    sector_t*		sector;
    fixed_t		bbox[4];
    int			block;

    sector = sectors;
    for (i=0 ; i<numsectors ; i++, sector++)
    {
	M_ClearBox (bbox);
	for (j=0 ; j<sector->linecount ; j++)
	{
	    li = sector->lines[j];
	    M_AddToBox (bbox, li->v1->x, li->v1->y);
	    M_AddToBox (bbox, li->v2->x, li->v2->y);
	}

	// set the degenmobj_t to the middle of the bounding box
	// (64-bit: the sum of two coordinates past 16384 does not fit an int)
	sector->soundorg.x = (fixed_t)(((int64_t)bbox[BOXRIGHT]+bbox[BOXLEFT])/2);
	sector->soundorg.y = (fixed_t)(((int64_t)bbox[BOXTOP]+bbox[BOXBOTTOM])/2);
		
	// adjust bounding box to map blocks
	block = (bbox[BOXTOP]-bmaporgy+MAXRADIUS)>>MAPBLOCKSHIFT;
	block = block >= bmapheight ? bmapheight-1 : block;
	sector->blockbox[BOXTOP]=block;

	block = (bbox[BOXBOTTOM]-bmaporgy-MAXRADIUS)>>MAPBLOCKSHIFT;
	block = block < 0 ? 0 : block;
	sector->blockbox[BOXBOTTOM]=block;

	block = (bbox[BOXRIGHT]-bmaporgx+MAXRADIUS)>>MAPBLOCKSHIFT;
	block = block >= bmapwidth ? bmapwidth-1 : block;
	sector->blockbox[BOXRIGHT]=block;

	block = (bbox[BOXLEFT]-bmaporgx-MAXRADIUS)>>MAPBLOCKSHIFT;
	block = block < 0 ? 0 : block;
	sector->blockbox[BOXLEFT]=block;
    }
}


//
// P_GroupLines
// Builds sector line lists and subsector sector numbers, then the sector boxes.
//
void P_GroupLines (void)
{
    line_t**		linebuffer;
    int			i;
    int			total;
    line_t*		li;
    sector_t*		sector;
    subsector_t*	ss;
    seg_t*		seg;
	
    // look up sector number for each subsector
    ss = subsectors;
    for (i=0 ; i<numsubsectors ; i++, ss++)
    {
	seg = &segs[ss->firstline];
	ss->sector = seg->sidedef->sector;
    }

    // count number of lines in each sector
    li = lines;
    total = 0;
    for (i=0 ; i<numlines ; i++, li++)
    {
	total++;
	li->frontsector->linecount++;

	if (li->backsector && li->backsector != li->frontsector)
	{
	    li->backsector->linecount++;
	    total++;
	}
    }
	
    // build line tables for each sector
    // sizeof(*linebuffer): line_t* is 8 bytes on 64-bit, not the original 4.
    linebuffer = P_LevelAlloc (total, sizeof(*linebuffer), "sector line list");

    // DOOM-0399: this used to scan every linedef once per sector, which is
    // numsectors * numlines and reaches hundreds of millions of iterations on a
    // large modern PWAD -- paid on every level load. Hand each sector its slice
    // of the buffer first, then fill them all in ONE walk of the linedefs.
    //
    // linecount is borrowed as the per-sector fill cursor: it is correct after
    // the counting loop above, is used here to size each slice, is zeroed, and
    // is counted back up to exactly the same value by the walk. So it needs no
    // second array and ends as it began.
    //
    // Order is preserved exactly. The old code appended in linedef order within
    // each sector, and walking the linedefs once in the same order appends in
    // the same order -- which matters, because the playsim iterates
    // sector->lines and takes the first match.
    sector = sectors;
    for (i=0 ; i<numsectors ; i++, sector++)
    {
	sector->lines = linebuffer;
	linebuffer += sector->linecount;
	sector->linecount = 0;
    }

    li = lines;
    for (i=0 ; i<numlines ; i++, li++)
    {
	li->frontsector->lines[li->frontsector->linecount++] = li;

	if (li->backsector && li->backsector != li->frontsector)
	    li->backsector->lines[li->backsector->linecount++] = li;
    }

    P_SetSectorBoxes ();
}


//
// P_SetupLevel
//
void
P_SetupLevel
( int		episode,
  int		map,
  int		playermask,
  skill_t	skill)
{
    int		i;
    char	lumpname[16];
    int		lumpnum;
	
    totalkills = totalitems = totalsecret = wminfo.maxfrags = 0;
    wminfo.partime = 180;
    for (i=0 ; i<MAXPLAYERS ; i++)
    {
	players[i].killcount = players[i].secretcount 
	    = players[i].itemcount = 0;
	// DOOM-0397: every mobj is about to be freed by the Z_FreeTags below,
	// so this pointer is dangling from here on. Clearing it is what lets
	// the post-spawn check at the end of this function tell "no start on
	// this map" from "start found", instead of reading last level's mobj.
	players[i].mo = NULL;
    }

    // Initial height of PointOfView
    // will be set by player think. Until then 1 tells P_Ticker no tic has
    // run, so an open menu does not freeze a level before its first tic. A
    // new game loses the mark: spawning its player zeroes viewz (G_PlayerReborn).
    players[consoleplayer].viewz = 1; 

    // Make sure all sounds are stopped before Z_FreeTags.
    S_Start ();			

    
	Z_FreeTags (PU_LEVEL, PU_PURGELEVEL-1);


    P_InitThinkers ();
    P_FindBrainTargets ();	// DOOM-0665: empty list, no stale pointers

    // if working with a devlopment map, reload it
    if (W_Reload ())
	R_ReloadTextures ();
	   
    // find map name
    if ( gamemode == commercial)
    {
	if (map<10)
	    sprintf (lumpname,"map0%i", map);
	else
	    sprintf (lumpname,"map%i", map);
    }
    else
    {
	lumpname[0] = 'E';
	lumpname[1] = '0' + episode;
	lumpname[2] = 'M';
	lumpname[3] = '0' + map;
	lumpname[4] = 0;
    }

    lumpnum = W_GetNumForName (lumpname);
	
    leveltime = 0;
	
    // Each load reads what an earlier one built: vertexes and sidedefs
    // before linedefs, sectors before sidedefs and the tag lists, linedefs
    // before segs and the blockmap. REJECT is sized by numsectors, and
    // P_GroupLines needs all of them plus the blockmap origin.
    P_LoadVertexes (lumpnum+ML_VERTEXES);
    P_LoadSectors (lumpnum+ML_SECTORS);
    P_InitTagLists ();
    P_LoadSideDefs (lumpnum+ML_SIDEDEFS);

    P_LoadLineDefs (lumpnum+ML_LINEDEFS);
    P_LoadBlockMap (lumpnum+ML_BLOCKMAP);
    P_LoadSubsectors (lumpnum+ML_SSECTORS);
    P_LoadNodes (lumpnum+ML_NODES);
    P_LoadSegs (lumpnum+ML_SEGS);
	
    P_LoadReject (lumpnum+ML_REJECT);
    P_GroupLines ();

    bodyqueslot = 0;
    deathmatch_p = deathmatchstarts;
    // playerstarts[] keeps the last map's entries: only the flags are cleared.
    memset (playerstartplaced, 0, sizeof playerstartplaced);
    P_LoadThings (lumpnum+ML_THINGS);
    
    // if deathmatch, randomly spawn the active players
    if (deathmatch)
    {
	for (i=0 ; i<MAXPLAYERS ; i++)
	    if (playeringame[i])
	    {
		players[i].mo = NULL;
		G_DeathMatchSpawnPlayer (i);
	    }
			
    }

    // DOOM-0397: a map with no start for an active player leaves players[i].mo
    // NULL, and P_PlayerThink dereferences it on the very first tic. There is
    // nowhere to put that player, so refuse the map here by name rather than
    // crashing a tic later.
    for (i=0 ; i<MAXPLAYERS ; i++)
	if (playeringame[i] && !players[i].mo)
	    I_Error ("P_SetupLevel: map has no player %d start", i+1);

    // clear special respawning que
    iquehead = iquetail = 0;		
	
    // set up world state
    P_SpawnSpecials ();
	
    // build subsector connect matrix
    //	UNUSED P_ConnectSubsectors ();

    // preload graphics
    if (precache)
	R_PrecacheLevel ();

    // DOOM-0008: hand the freshly-loaded map to the active renderer back-end so
    // a 3D back-end can rebuild its scene geometry. No-op under Classic.
    RB_BuildLevel ();

    //printf ("free memory: 0x%x\n", Z_FreeMemory());

}



//
// P_Init
//
void P_Init (void)
{
    P_InitSwitchList ();
    P_InitPicAnims ();
    R_InitSprites (sprnames);
}



