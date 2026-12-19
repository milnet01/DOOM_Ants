// automap_geom_test.cpp — DOOM-0766: the automap's line-clip arithmetic
// (am_geom.h) give id's answers on ordinary input and do not overflow on extreme input.
//
// C173: AM_clipMline's intercept multiplied two frame-buffer distances in 32 bits. At
// high zoom a line far off screen is hundreds of thousands of pixels long, so the
// product overflowed and the clipped end landed in the wrong place.
#include <climits>
#include <cstdint>

#include "check_util.h"
#include "../am_geom.h"

// id's four clip formulas, word for word, for inputs where they do not overflow.
static int id_top(int ax, int ay, int bx, int by) { int dy = ay - by, dx = bx - ax; return ax + (dx*(ay))/dy; }
static int id_bottom(int ax, int ay, int bx, int by, int f_h) { int dy = ay - by, dx = bx - ax; return ax + (dx*(ay-f_h))/dy; }
static int id_right(int ax, int ay, int bx, int by, int f_w) { int dy = by - ay, dx = bx - ax; return ay + (dy*(f_w-1 - ax))/dx; }
static int id_left(int ax, int ay, int bx, int by) { int dy = by - ay, dx = bx - ax; return ay + (dy*(-ax))/dx; }

static void clip_matches_id()
{
    const int f_w = 320, f_h = 168;
    // Lines from on screen to off each edge, with slopes that make id's
    // truncating division round both ways.
    const int pts[][4] = {
        { 37, 50, 301, -23 }, { 290, 5, -7, -199 }, { 10, 160, 333, 171 },
        { 100, 100, -45, 400 }, { 319, 0, 512, 77 }, { 3, 167, -1, 13 },
    };
    for (const auto& p : pts)
    {
        const int ax = p[0], ay = p[1], bx = p[2], by = p[3];
        if ((ay < 0) != (by < 0))
            check_eq_int(AM_ClipIntercept(ax, ay, bx, by, 0), id_top(ax, ay, bx, by), "top-edge intercept matches id");
        if ((ay >= f_h) != (by >= f_h))
            check_eq_int(AM_ClipIntercept(ax, ay, bx, by, f_h), id_bottom(ax, ay, bx, by, f_h), "bottom-edge intercept matches id");
        if ((ax >= f_w) != (bx >= f_w))
            check_eq_int(AM_ClipIntercept(ay, ax, by, bx, f_w-1), id_right(ax, ay, bx, by, f_w), "right-edge intercept matches id");
        if ((ax < 0) != (bx < 0))
            check_eq_int(AM_ClipIntercept(ay, ax, by, bx, 0), id_left(ax, ay, bx, by), "left-edge intercept matches id");
    }
}

static void clip_does_not_overflow()
{
    // (0, 300000) to (400000, -100000) crosses y = 0 at x = 300000. The 32-bit
    // product 400000 * 300000 does not fit an int.
    check_eq_int(AM_ClipIntercept(0, 300000, 400000, -100000, 0), 300000,
                 "a long off-screen line clips to the top edge at the right x");
    // (-300000, 0) to (100000, 400000) crosses x = 0 at y = 300000.
    check_eq_int(AM_ClipIntercept(0, -300000, 400000, 100000, 0), 300000,
                 "a long off-screen line clips to the left edge at the right y");
    // Endpoints near both ends of int: the difference itself does not fit an int.
    check_eq_int(AM_ClipIntercept(INT_MAX - 1, -2000000000, INT_MIN + 1, 2000000000, 0), 0,
                 "a line spanning the whole int range clips through its middle");
}

int main()
{
    clip_matches_id();
    clip_does_not_overflow();
    return check_summary("automap_geom");
}
