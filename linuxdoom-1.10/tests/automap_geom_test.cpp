// automap_geom_test.cpp — DOOM-0766: the automap's line-clip and grid arithmetic
// (am_geom.h) give id's answers on ordinary input and do not overflow on extreme input.
//
// C173: AM_clipMline's intercept multiplied two frame-buffer distances in 32 bits. At
// high zoom a line far off screen is hundreds of thousands of pixels long, so the
// product overflowed and the clipped end landed in the wrong place.
//
// C172: AM_drawGrid walked a fixed_t from the window's edge to its far edge. When
// the far edge passed INT_MAX the end wrapped negative, or the walk wrapped past it,
// and the loop drew nothing or never ended.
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

static const int GRID_STEP = 128 << 16;    // MAPBLOCKUNITS<<FRACBITS

// id's grid walk, word for word, for inputs where it does not overflow.
static int id_grid(int lo, int len, int origin, int64_t* first)
{
    int start = lo, n = 0;
    if ((start-origin)%GRID_STEP)
        start += GRID_STEP - ((start-origin)%GRID_STEP);
    *first = start;
    for (int x = start; x < lo + len; x += GRID_STEP)
        n++;
    return n;
}

static void grid_matches_id()
{
    // A window over E1M1-sized coordinates, below, on and above the blockmap origin.
    const int cases[][3] = {
        { -50 << 16, 900 << 16, -776 << 16 }, { -776 << 16, 640 << 16, -776 << 16 },
        { -1400 << 16, 2000 << 16, -776 << 16 }, { 3000 << 16, 300 << 16, -4864 << 16 },
        { 0, 100 << 16, 0 },
    };
    for (const auto& c : cases)
    {
        int64_t want_first, got_first;
        const int want = id_grid(c[0], c[1], c[2], &want_first);
        const int got = AM_GridLines(c[0], c[1], c[2], GRID_STEP, &got_first);
        check_eq_int(got, want, "grid line count matches id");
        if (want)
            check_eq_int((long)got_first, (long)want_first, "first grid line matches id");
    }
}

static void grid_does_not_wrap()
{
    int64_t first;

    // The far edge passes INT_MAX: the one line below INT_MAX is drawn, the rest are left out.
    const int lo = INT_MAX - GRID_STEP;
    check_eq_int(AM_GridLines(lo, 2 * GRID_STEP, 0, GRID_STEP, &first), 1,
                 "a window past INT_MAX draws the grid line below INT_MAX");
    check_eq_int((long)first, (long)INT_MAX + 1 - GRID_STEP, "that line is on the grid");

    // Window edge and grid origin at opposite ends of int: their difference does not fit an int.
    check_eq_int(AM_GridLines(INT_MIN + 5, 3 * GRID_STEP, INT_MAX - 3, GRID_STEP, &first), 2,
                 "a far grid origin still gives one line per step");
    check_eq_int((long)first, -2130706436L, "the first line is aligned with the far origin");
}

int main()
{
    clip_matches_id();
    clip_does_not_overflow();
    grid_matches_id();
    grid_does_not_wrap();
    return check_summary("automap_geom");
}
