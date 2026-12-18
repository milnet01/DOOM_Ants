// line_opening_test.cpp — P_LineOpening in p_maputl.c.
//
// Movement, sight and use checks ask it for the window through a two-sided
// line: opentop is the lower ceiling, openbottom the higher floor, lowfloor the
// lower floor, and openrange the gap between top and bottom. A one-sided line
// sets only openrange, to 0, and leaves the other three as they were.
//
// Single-TU include of p_maputl.c, as intercept_list_test.cpp does. Everything
// else p_maputl.c links against is stubbed and not reached.
#include "check_util.h"

#include <cstdlib>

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

// Run P_LineOpening between two sectors and check all four results.
static void expect_opening (fixed_t frontfloor, fixed_t frontceil,
			    fixed_t backfloor, fixed_t backceil,
			    fixed_t top, fixed_t bottom, fixed_t low,
			    const char* what)
{
    sector_t	front = {};
    sector_t	back = {};
    line_t	line = {};
    char	msg[200];

    front.floorheight = frontfloor * FRACUNIT;
    front.ceilingheight = frontceil * FRACUNIT;
    back.floorheight = backfloor * FRACUNIT;
    back.ceilingheight = backceil * FRACUNIT;
    line.sidenum[0] = 0;
    line.sidenum[1] = 1;
    line.frontsector = &front;
    line.backsector = &back;

    P_LineOpening (&line);

    std::snprintf (msg, sizeof msg, "%s: opentop", what);
    check_eq_int (opentop, top * FRACUNIT, msg);
    std::snprintf (msg, sizeof msg, "%s: openbottom", what);
    check_eq_int (openbottom, bottom * FRACUNIT, msg);
    std::snprintf (msg, sizeof msg, "%s: lowfloor", what);
    check_eq_int (lowfloor, low * FRACUNIT, msg);
    std::snprintf (msg, sizeof msg, "%s: openrange", what);
    check_eq_int (openrange, (top - bottom) * FRACUNIT, msg);
}

int main ()
{
    // Floors and ceilings: front, then back.
    expect_opening (0, 128, 0, 128, 128, 0, 0, "level floors and ceilings");
    expect_opening (24, 128, 0, 128, 128, 24, 0, "a front step up: the front floor is the bottom");
    expect_opening (0, 128, 24, 128, 128, 24, 0, "a back step up: the back floor is the bottom");
    expect_opening (0, 96, 0, 128, 96, 0, 0, "a lower front ceiling is the top");
    expect_opening (0, 128, 0, 96, 96, 0, 0, "a lower back ceiling is the top");
    expect_opening (16, 100, 40, 120, 100, 40, 16,
		    "each side lower in one place: the lower ceiling over the higher floor");
    expect_opening (-64, 0, -32, 64, 0, -32, -64, "floors below zero");

    // A closed door: the back ceiling is down on its floor, so no gap.
    expect_opening (0, 128, 0, 0, 0, 0, 0, "a closed door leaves no gap");

    // A floor above the far ceiling gives a negative range, which callers read
    // as closed.
    expect_opening (64, 128, 0, 32, 32, 64, 0, "a floor above the other ceiling");

    // One-sided: openrange is 0, and the others are left as they were.
    {
	line_t	line = {};

	opentop = 11;
	openbottom = 22;
	lowfloor = 33;
	openrange = 44;
	line.sidenum[0] = 0;
	line.sidenum[1] = -1;
	P_LineOpening (&line);	// frontsector and backsector NULL: must not be read
	check_eq_int (openrange, 0, "a one-sided line gives openrange 0");
	check (opentop == 11 && openbottom == 22 && lowfloor == 33,
	       "a one-sided line leaves opentop, openbottom and lowfloor alone");
    }

    return check_summary ("line_opening_test");
}
