// sight_divline_test.cpp — P_DivlineSide (p_sight.c) on a horizontal divline.
//
// id compared x with node->y there, so a point on the line counted as "on" it
// (2) only by coincidence. Normal play compares y; a demo, played or recorded,
// keeps id's test (DEMO_KEEPS_1997_RULES) so it plays out as it was made.
//
// Single-TU include of p_sight.c. Everything else it links against is stubbed
// and not reached.
#include "check_util.h"

#include <cstdlib>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wwrite-strings"
#include "../p_sight.c"
#pragma GCC diagnostic pop

// ---- Stubs for what p_sight.c links against ----
boolean		demoplayback, demorecording, netkeeps1997;
int		validcount;
int		numnodes;
node_t*		nodes;
subsector_t*	subsectors;
seg_t*		segs;
sector_t*	sectors;
byte*		rejectmatrix;
size_t		rejectsize;
fixed_t FixedDiv (fixed_t, fixed_t) { return 0; }
fixed_t FixedMul (fixed_t a, fixed_t b) { return (fixed_t)(((long long) a * b) >> FRACBITS); }
void I_Error (char*, ...) { std::abort (); }
fixed_t P_InterceptVector (divline_t*, divline_t*) { return 0; }
int		numsectors;
int		numsubsectors;

// A divline along y = 64, running +x, and a point on it at x = 200: id's test
// compared 200 with 64 and called the point off the line.
static int side_of_point_on_line (bool demo)
{
    divline_t	node = {};

    node.x = 0;
    node.y = 64*FRACUNIT;
    node.dx = 128*FRACUNIT;
    node.dy = 0;
    demoplayback = demo;
    demorecording = false;
    return P_DivlineSide (200*FRACUNIT, 64*FRACUNIT, &node);
}

int main ()
{
    check_eq_int (side_of_point_on_line (false), 2,
		  "in play, a point on a horizontal divline is on it");
    check_eq_int (side_of_point_on_line (true), 0,
		  "in a demo, id's x==node->y test puts the point on the front side");

    // A point whose x happens to equal node->y: id's test calls it on.
    {
	divline_t	node = {};

	node.y = 64*FRACUNIT;
	node.dx = 128*FRACUNIT;
	demoplayback = true;
	check_eq_int (P_DivlineSide (64*FRACUNIT, 10*FRACUNIT, &node), 2,
		      "in a demo, x==node->y still counts as on the line, as in 1997");
	demoplayback = false;
	check_eq_int (P_DivlineSide (64*FRACUNIT, 10*FRACUNIT, &node), 0,
		      "in play, a point below a +x divline is on its front side");
    }

    return check_summary ("sight_divline");
}
