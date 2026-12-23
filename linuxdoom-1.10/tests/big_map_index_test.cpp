// big_map_index_test.cpp — a map with more than 32767 vertexes, sidedefs, lines
// or segs. The format stores those numbers in 16 bits, and p_setup.c reads them
// unsigned, with 0xFFFF as a linedef's "no side". Read signed, a number past
// 32767 is negative and the map is refused.
//
// Single-TU include of p_setup.c: its loaders read crafted lumps. Only what
// they reach is stubbed; the link drops the rest of the file.
#include "check_util.h"

#include <cstdlib>
#include <cstring>
#include <vector>

#include "../z_zone.h"
#include "../doomtype.h"
#include "../w_wad.h"

// p_setup.c is C: void* converts silently there, not in C++.
struct VoidPtr { void* p; template<class T> operator T*() const { return (T*)p; } };
#define Z_Malloc(size, tag, user) (VoidPtr{(Z_Malloc) (size, tag, user)})
#define W_CacheLumpNum(lump, tag) (VoidPtr{(W_CacheLumpNum) (lump, tag)})
#define malloc(n) (VoidPtr{std::malloc (n)})
#define calloc(n, s) (VoidPtr{std::calloc (n, s)})

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wwrite-strings"
#include "../p_setup.c"
#pragma GCC diagnostic pop
#undef Z_Malloc
#undef W_CacheLumpNum
#undef malloc
#undef calloc

// ---- Stubs for what the loaders link against ----
static std::vector<std::vector<short> >	lumps;
void I_Error (char* error, ...)
{
    std::printf ("  FAIL: the map was refused: %s\n", error);
    std::exit (1);
}
void* (Z_Malloc) (int size, int, void*) { return std::malloc (size); }
void Z_Free (void*) {}
int W_LumpLength (int lump) { return (int) (lumps[lump].size () * sizeof (short)); }
void* (W_CacheLumpNum) (int lump, int) { return lumps[lump].data (); }
int R_TextureNumForName (char*) { return 0; }
fixed_t FixedDiv (fixed_t a, fixed_t b) { return b ? (a > 0) == (b > 0) ? 1 : -1 : 0; }

// Past the signed limit: each list's last entry is number LAST.
#define COUNT	40000
#define LAST	(COUNT-1)

enum { L_VERTEXES, L_SIDEDEFS, L_LINEDEFS, L_SSECTORS, L_SEGS, NUMLUMPS };

template<class T> static T* lump (int which, int count)
{
    lumps[which].assign (count * sizeof (T) / sizeof (short), 0);
    return (T*) lumps[which].data ();
}

int main ()
{
    static sector_t	sector;

    lumps.resize (NUMLUMPS);
    lump<mapvertex_t> (L_VERTEXES, COUNT);
    lump<mapsidedef_t> (L_SIDEDEFS, COUNT);

    maplinedef_t*	ml = lump<maplinedef_t> (L_LINEDEFS, COUNT);
    for (int i = 0; i < COUNT; i++)
	ml[i].sidenum[1] = -1;
    ml[LAST].v1 = ml[LAST].v2 = (short) LAST;
    ml[LAST].flags = ML_TWOSIDED;
    ml[LAST].sidenum[0] = (short) LAST;
    ml[LAST].sidenum[1] = (short) (LAST-1);

    mapseg_t*		mseg = lump<mapseg_t> (L_SEGS, COUNT);
    mseg[LAST].v1 = mseg[LAST].v2 = (short) LAST;
    mseg[LAST].linedef = (short) LAST;

    mapsubsector_t*	mss = lump<mapsubsector_t> (L_SSECTORS, 2);
    mss[0].numsegs = (short) LAST;
    mss[1].firstseg = (short) LAST;
    mss[1].numsegs = 1;

    sectors = &sector;
    numsectors = 1;

    P_LoadVertexes (L_VERTEXES);
    P_LoadSideDefs (L_SIDEDEFS);
    P_LoadLineDefs (L_LINEDEFS);
    P_LoadSubsectors (L_SSECTORS);
    P_LoadSegs (L_SEGS);

    check (lines[LAST].v1 == &vertexes[LAST] && lines[LAST].v2 == &vertexes[LAST],
	   "a linedef reaches its vertexes past 32767");
    check_eq_int (lines[LAST].sidenum[0], LAST, "a linedef's front sidedef number past 32767");
    check_eq_int (lines[LAST].sidenum[1], LAST-1, "a linedef's back sidedef number past 32767");
    check_eq_int (lines[0].sidenum[1], -1, "0xFFFF stays \"no side\"");
    check (segs[LAST].v1 == &vertexes[LAST] && segs[LAST].v2 == &vertexes[LAST],
	   "a seg reaches its vertexes past 32767");
    check (segs[LAST].linedef == &lines[LAST], "a seg reaches its linedef past 32767");
    check (segs[LAST].sidedef == &sides[LAST] && segs[LAST].backsector == &sector,
	   "a seg reaches its sidedefs past 32767");
    check_eq_int (subsectors[0].numlines, LAST, "a subsector's seg count past 32767");
    check_eq_int (subsectors[1].firstline, LAST, "a subsector's first seg past 32767");

    return check_summary ("big_map_index_test");
}
