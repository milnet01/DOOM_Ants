// m_bbox_test.cpp — M_ClearBox and M_AddToBox, the fixed-point bounding box.
//
// P_SetSectorBoxes builds each sector's box from its lines' vertices (the box sets
// the sector's sound origin and the blockmap cells P_ChangeSector checks), and
// V_MarkRect builds the screen's dirty box from two corners.
//
// M_AddToBox is the 1997 code: `if (x < left) ... else if (x > right) ...`.
// A point that becomes the new left edge is never also tested against the
// right, so the first point added to a cleared box sets only left and bottom,
// and right and top stay at MININT until a later point exceeds them. This is
// intended and pinned: the sector boxes feed the playsim, so changing it would
// break demo playback. P_SetSectorBoxes adds both ends of every line round a closed
// sector, so each vertex arrives twice and the box comes out whole there.
//
// The .c is included rather than linked, as m_swap_test.cpp does.
#include "check_util.h"
#include "../m_bbox.c"

static void expect_box (const fixed_t* box, fixed_t top, fixed_t bottom,
			fixed_t left, fixed_t right, const char* what)
{
    char	line[200];

    std::snprintf (line, sizeof line, "%s: top", what);
    check_eq_int (box[BOXTOP], top, line);
    std::snprintf (line, sizeof line, "%s: bottom", what);
    check_eq_int (box[BOXBOTTOM], bottom, line);
    std::snprintf (line, sizeof line, "%s: left", what);
    check_eq_int (box[BOXLEFT], left, line);
    std::snprintf (line, sizeof line, "%s: right", what);
    check_eq_int (box[BOXRIGHT], right, line);
}

int main ()
{
    fixed_t	box[4] = { 1, 2, 3, 4 };

    // A cleared box is inside out, so any point is outside it.
    M_ClearBox (box);
    expect_box (box, MININT, MAXINT, MAXINT, MININT, "a cleared box");

    // One point: the else-if leaves right and top unset (see the header).
    M_ClearBox (box);
    M_AddToBox (box, 5, 7);
    expect_box (box, MININT, 7, 5, MININT,
		"the first point sets only left and bottom");

    // Adding the same point again finishes the box.
    M_AddToBox (box, 5, 7);
    expect_box (box, 7, 7, 5, 5, "the same point added twice gives a one-point box");

    // Two points, the second up and to the right: a whole box.
    M_ClearBox (box);
    M_AddToBox (box, 10, 20);
    M_AddToBox (box, 30, 40);
    expect_box (box, 40, 20, 10, 30, "a rising second point sets right and top");

    // Two points, the second down and to the left: the second becomes the new
    // left and bottom, and right and top are still unset.
    M_ClearBox (box);
    M_AddToBox (box, 30, 40);
    M_AddToBox (box, 10, 20);
    expect_box (box, MININT, 20, 10, MININT,
		"a falling second point moves left and bottom only");
    M_AddToBox (box, 30, 40);
    expect_box (box, 40, 20, 10, 30, "re-adding the first point then sets right and top");

    // Negative coordinates, as map units below the origin are.
    M_ClearBox (box);
    M_AddToBox (box, -100*FRACUNIT, -50*FRACUNIT);
    M_AddToBox (box, -20*FRACUNIT, -70*FRACUNIT);
    M_AddToBox (box, -100*FRACUNIT, -50*FRACUNIT);
    expect_box (box, -50*FRACUNIT, -70*FRACUNIT, -100*FRACUNIT, -20*FRACUNIT,
		"a box wholly below and left of the origin");

    // A point inside the box changes nothing.
    M_AddToBox (box, -60*FRACUNIT, -60*FRACUNIT);
    expect_box (box, -50*FRACUNIT, -70*FRACUNIT, -100*FRACUNIT, -20*FRACUNIT,
		"a point inside the box leaves it alone");

    return check_summary ("m_bbox_test");
}
