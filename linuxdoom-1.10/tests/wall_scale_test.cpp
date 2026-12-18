// Behaviour test for R_ScaleFromGlobalAngle (r_main.c), the software
// renderer's wall-column scale: projection * sin(angle to the wall's normal),
// over distance * sin(angle off the view centre). Each column of every wall is
// drawn at this scale, so its two clamps decide how tall a wall may get right
// in front of the player (64.0) and how thin it may get far away or edge-on
// (256 raw units), and the den guard keeps a zero distance from dividing.
//
// Single-TU include of r_main.c, with tables.c for the sine table and m_fixed.c
// for the arithmetic. Everything else r_main.c links against is stubbed below:
// the function under test reads only the view and wall globals set here.
#include "check_util.h"

#include <cstdio>
#include <cstdlib>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wwrite-strings"
// Each unit defines its own rcsid; rename all but one apart.
#define rcsid rcsid_m_fixed
#include "../m_fixed.c"
#undef rcsid
#define rcsid rcsid_tables
#include "../tables.c"
#undef rcsid
#include "../r_main.c"
#pragma GCC diagnostic pop

// ---- Stubs for what r_main.c links against (none is reached here) ----
void I_Error (char* error, ...)
{
    std::printf ("  FAIL: unexpected I_Error: %s\n", error);
    std::exit (1);
}
angle_t		rw_normalangle;
fixed_t		rw_distance;
int		viewwidth, scaledviewwidth, viewheight;
int		SCREENWIDTH = 320;
lighttable_t*	colormaps;
lighttable_t**	walllights;
fixed_t		pspritescale, pspriteiscale;
short		screenheightarray[MAXWIDTH];
fixed_t		yslope[SCREENHEIGHT];
fixed_t		distscale[MAXWIDTH];
int		screenblocks, detailLevel;
subsector_t*	subsectors;
int		numnodes;
node_t*		nodes;
int		gametic;
line_t*		lines;
void R_DrawColumn (void) {}
void R_DrawFuzzColumn (void) {}
void R_DrawTranslatedColumn (void) {}
void R_DrawSpan (void) {}
void R_DrawColumnLow (void) {}
void R_DrawSpanLow (void) {}
void R_InitBuffer (int, int) {}
void R_InitData (void) {}
void R_InitSkyMap (void) {}
void R_InitTranslationTables (void) {}
void R_ClearClipSegs (void) {}
void R_ClearDrawSegs (void) {}
void R_ClearPlanes (void) {}
void R_ClearSprites (void) {}
void NetUpdate (void) {}
void R_RenderBSPNode (int) {}
void R_DrawPlanes (void) {}
void R_DrawMasked (void) {}

// The scale of one column: the player looks along view, the column's ray is
// at view + off, and the wall's normal points back along view + off + face.
// face = 0 is a wall square to the ray.
static fixed_t scale_at (fixed_t dist, angle_t off, angle_t face, int shift)
{
    viewangle = ANG45;			// any heading: only the differences count
    projection = 160*FRACUNIT;		// a 320-wide view's centre column
    detailshift = shift;
    rw_distance = dist;
    rw_normalangle = viewangle + off + face;
    return R_ScaleFromGlobalAngle (viewangle + off);
}

int main ()
{
    const fixed_t	top = 64*FRACUNIT;
    const fixed_t	bottom = 256;

    // Square on, at the centre of the view: scale is projection / distance.
    check_near (scale_at (160*FRACUNIT, 0, 0, 0), FRACUNIT, 4, "a wall 160 units ahead draws at scale 1.0");
    check_near (scale_at (320*FRACUNIT, 0, 0, 0), FRACUNIT/2, 4, "twice as far draws half as tall");
    check_near (scale_at (160*FRACUNIT, 0, 0, 1), 2*FRACUNIT, 8, "low detail (detailshift 1) doubles the scale");

    // The near clamp: 2.5 units away would be scale 64.0 exactly; nearer is
    // held there.
    check_near (scale_at (5*FRACUNIT/2, 0, 0, 0), top, 64, "a wall 2.5 units ahead draws at about 64.0");
    check_eq_int (scale_at (2*FRACUNIT, 0, 0, 0), top, "a wall 2 units ahead (scale 80.0) is held at 64.0");
    check_eq_int (scale_at (FRACUNIT, 0, 0, 0), top, "a wall 1 unit ahead is held at 64.0");
    check_eq_int (scale_at (1, 0, 0, 0), top, "a wall one raw unit ahead is held at 64.0");

    // Zero distance: den is 0, so the guard takes the near clamp, no divide.
    check_eq_int (scale_at (0, 0, 0, 0), top, "a wall at zero distance is held at 64.0");

    // Far but square on: 160.0 / 10000 is about 1049 raw units, inside the
    // clamps. With this projection distance alone never reaches the far clamp.
    check_near (scale_at (10000*FRACUNIT, 0, 0, 0), 1049, 2, "a wall 10000 units ahead draws at about 0.016");

    // A wall seen almost edge-on: sin(angle to its normal) is near 0, so the
    // column would be thinner than the far clamp.
    check_eq_int (scale_at (160*FRACUNIT, 0, ANG90 - (ANG45/512), 0), bottom,
		  "a wall seen edge-on is held at the far clamp");
    // Past edge-on the sine turns negative (the angle crosses ANG180 here, as
    // a WAD seg angle may); the result stays at the far clamp, never negative.
    check_eq_int (scale_at (160*FRACUNIT, 0, ANG90 + ANG45, 0), bottom,
		  "a wall facing away is held at the far clamp, not negative");

    // A ray at the very edge of the view: sin(angle off centre) is near 0,
    // so den is near 0 and the guard takes the near clamp.
    check_eq_int (scale_at (160*FRACUNIT, ANG90 - 1, 0, 0), top,
		  "a ray 90 degrees off the view centre is held at 64.0");

    // Every result lies between the clamps, for any distance and angle.
    {
	bool	inside = true;
	for (int d = 0; d < 4096; d += 37)
	    for (unsigned a = 0; a < 64; a++)
	    {
		const fixed_t	s = scale_at (d*FRACUNIT, (angle_t)(a << 26), (angle_t)(a * 0x0b000000u), a & 1);
		if (s < bottom || s > top)
		    inside = false;
	    }
	check (inside, "every scale lies between 256 and 64.0");
    }

    return check_summary ("wall_scale_test");
}
