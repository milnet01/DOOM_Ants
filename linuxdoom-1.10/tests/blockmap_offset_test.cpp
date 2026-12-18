// blockmap_offset_test.cpp — P_BlockLinesIterator (p_maputl.c) on a BLOCKMAP
// lump past 32767 entries.
//
// The lump holds unsigned 16-bit values: each block's offset into the lump,
// then that block's line numbers, ended by 0xffff. Read as signed short, an
// offset or a line number above 32767 turned negative, and the block's lines
// were skipped: things walked through them. Maps that big could not be
// loaded by the 1997 game, so no demo depends on how they read.
//
// Single-TU include of p_maputl.c, as line_opening_test.cpp does. Everything
// else p_maputl.c links against is stubbed and not reached.
#include "check_util.h"

#include <cstdlib>
#include <vector>

// p_maputl.c is C: realloc's void* converts silently there, not in C++.
struct VoidPtr { void* p; template<class T> operator T*() const { return (T*)p; } };
#define realloc(p, n) (VoidPtr{std::realloc (p, n)})

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wwrite-strings"
#include "../p_maputl.c"
#pragma GCC diagnostic pop
#undef realloc

// ---- Stubs for what p_maputl.c links against ----
fixed_t FixedMul (fixed_t a, fixed_t b) { return (fixed_t)(((long long) a * b) >> FRACBITS); }
fixed_t FixedDiv (fixed_t, fixed_t) { return 0; }
fixed_t		bmaporgx, bmaporgy;
int		bmapwidth, bmapheight;
mobj_t**	blocklinks;
short*		blockmap;
int		blockmapsize;
short*		blockmaplump;
int		numlines;
line_t*		lines;
int		validcount;
subsector_t* R_PointInSubsector (fixed_t, fixed_t) { return NULL; }

static std::vector<line_t*>	seen;

static boolean note_line (line_t* ld)
{
    seen.push_back (ld);
    return true;
}

int main ()
{
    // A 1x1 blockmap whose only block's list starts at entry 40000 and holds
    // line 40000, then the 0xffff end marker.
    const int		far = 40000;
    std::vector<unsigned short>	lump (far + 2);
    std::vector<line_t>		map_lines (far + 1);

    lump[4] = far;			// the one block's offset
    lump[far] = far;			// its one line
    lump[far + 1] = 0xffff;		// end of the list

    blockmaplump = (short*) lump.data ();
    blockmap = blockmaplump + 4;
    blockmapsize = (int) lump.size ();
    bmapwidth = bmapheight = 1;
    lines = map_lines.data ();
    numlines = (int) map_lines.size ();
    validcount = 1;

    P_BlockLinesIterator (0, 0, note_line);
    check_eq_int ((long) seen.size (), 1,
		  "a block whose list sits past entry 32767 has its one line visited");
    check (seen.size () == 1 && seen[0] == &lines[far],
	   "the line visited is line 40000, past 32767");

    // The same line, listed from an offset under 32768.
    lump[4] = 5;
    lump[5] = far;
    lump[6] = 0xffff;
    seen.clear ();
    validcount++;
    P_BlockLinesIterator (0, 0, note_line);
    check (seen.size () == 1 && seen[0] == &lines[far],
	   "line 40000 is visited from a list under entry 32768 too");

    return check_summary ("blockmap_offset_test");
}
