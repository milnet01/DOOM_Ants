// blockmap_build.h -- which lines touch which map block, worked out from the lines
// (DOOM-0838).
//
// The BLOCKMAP lump holds 16-bit offsets, so a map with too many blocks and lines does
// not fit one: its node builder writes an empty lump, or one whose offsets wrapped.
// P_LoadBlockMap then builds the table here. No WAD and no zone, so
// tests/blockmap_build_test.cpp includes it as is.
#ifndef __BLOCKMAP_BUILD_H__
#define __BLOCKMAP_BUILD_H__

#include <stdint.h>
#include <string.h>

#define BLOCKUNITS	128	// one map block, in map units

// A line's ends, in whole map units.
typedef struct { int x1, y1, x2, y2; } blockline_t;

typedef struct
{
    int		orgx, orgy;		// the lower left corner, in map units
    int		width, height;		// in blocks
} blockgrid_t;

static inline blockgrid_t BlockGrid (const blockline_t* lines, int count)
{
    blockgrid_t	grid = { 0, 0, 1, 1 };
    int		minx = 0, miny = 0, maxx = 0, maxy = 0;
    int		i;

    for (i=0 ; i<count*2 ; i++)
    {
	const blockline_t*	l = &lines[i/2];
	const int		x = i & 1 ? l->x2 : l->x1;
	const int		y = i & 1 ? l->y2 : l->y1;

	if (!i || x < minx) minx = x;
	if (!i || x > maxx) maxx = x;
	if (!i || y < miny) miny = y;
	if (!i || y > maxy) maxy = y;
    }
    // 8 units clear of the lowest vertex, as id's own maps are, but never past the
    // lowest coordinate a fixed_t holds.
    grid.orgx = minx - 8 < -32768 ? -32768 : minx - 8;
    grid.orgy = miny - 8 < -32768 ? -32768 : miny - 8;
    grid.width = (maxx - grid.orgx) / BLOCKUNITS + 1;
    grid.height = (maxy - grid.orgy) / BLOCKUNITS + 1;
    return grid;
}

// Does the line touch the block whose lower left corner is x,y? Asked only of blocks
// that the line's own box reaches, so it is enough that the block's corners are not
// all on one side of it.
static inline int BlockTouched (const blockline_t* l, int x, int y)
{
    int		left = 0, right = 0;
    int		i;

    for (i=0 ; i<4 ; i++)
    {
	const int64_t	cx = x + (i & 1 ? BLOCKUNITS : 0);
	const int64_t	cy = y + (i & 2 ? BLOCKUNITS : 0);
	const int64_t	side = (int64_t)(l->x2 - l->x1) * (cy - l->y1)
			       - (int64_t)(l->y2 - l->y1) * (cx - l->x1);

	left += side > 0;
	right += side < 0;
    }
    return left < 4 && right < 4;
}

// Adds each line to count[] of every block it touches; or, when table is not NULL, to
// those blocks' lists, whose first free entry count[] then steps down to.
static inline void BlockLines (const blockline_t* lines, int numlines, const blockgrid_t* grid,
			       int* count, int* table)
{
    int		i, bx, by;

    // Last line first: a list fills from its end, so it reads in line order.
    for (i=numlines-1 ; i>=0 ; i--)
    {
	const blockline_t*	l = &lines[i];
	const int		x0 = ((l->x1 < l->x2 ? l->x1 : l->x2) - grid->orgx) / BLOCKUNITS;
	const int		x1 = ((l->x1 > l->x2 ? l->x1 : l->x2) - grid->orgx) / BLOCKUNITS;
	const int		y0 = ((l->y1 < l->y2 ? l->y1 : l->y2) - grid->orgy) / BLOCKUNITS;
	const int		y1 = ((l->y1 > l->y2 ? l->y1 : l->y2) - grid->orgy) / BLOCKUNITS;

	for (by=y0 ; by<=y1 ; by++)
	    for (bx=x0 ; bx<=x1 ; bx++)
	    {
		const int	block = by*grid->width + bx;

		if (!BlockTouched (l, grid->orgx + bx*BLOCKUNITS, grid->orgy + by*BLOCKUNITS))
		    continue;
		if (table)
		    table[--count[block]] = i;
		else
		    count[block]++;
	    }
    }
}

// The table's length in entries: count[], one int a block, gets each block's line
// count. The table has a BLOCKMAP lump's shape: 4 header entries, each block's offset,
// then each block's lines, ended by -1.
static inline int64_t BlockTableSize (const blockline_t* lines, int numlines,
				      const blockgrid_t* grid, int* count)
{
    const int	blocks = grid->width * grid->height;
    int64_t	size = 4 + (int64_t)blocks;
    int		i;

    memset (count, 0, blocks * sizeof(*count));
    BlockLines (lines, numlines, grid, count, NULL);
    for (i=0 ; i<blocks ; i++)
	size += count[i] + 1;
    return size;
}

// Fills the table. count[] is BlockTableSize's, and is used up.
static inline void BlockTableFill (const blockline_t* lines, int numlines,
				   const blockgrid_t* grid, int* count, int* table)
{
    const int	blocks = grid->width * grid->height;
    int		at = 4 + blocks;
    int		i;

    table[0] = grid->orgx;
    table[1] = grid->orgy;
    table[2] = grid->width;
    table[3] = grid->height;
    for (i=0 ; i<blocks ; i++)
    {
	table[4 + i] = at;
	at += count[i];
	count[i] = at;
	table[at++] = -1;
    }
    BlockLines (lines, numlines, grid, count, table);
}

#endif
