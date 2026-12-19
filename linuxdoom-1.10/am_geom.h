// am_geom.h — DOOM-0766: the automap's line-clip and grid arithmetic.
//
// AM_clipMline works in frame-buffer pixels. At high zoom a map line far off screen
// maps to pixel coordinates in the hundreds of thousands, so id's 32-bit products
// overflowed. AM_drawGrid's loop could wrap past INT_MAX on a map whose edge sits
// near it. Both are done here in 64 bits, with the same results wherever the 32-bit
// arithmetic did not overflow.
//
// Factored out of am_map.c so tests/automap_geom_test.cpp can hold the arithmetic
// with no WAD or video.
#ifndef AM_GEOM_H
#define AM_GEOM_H

#include <stdint.h>

// Where the line from a to b crosses the edge across == edge, as a coordinate
// along that edge. Each point is given as (along, across): for a top or bottom
// edge, along is x and across is y; for a left or right edge, the reverse.
// The caller passes a line that crosses the edge, so a_across != b_across and the
// result lies between a_along and b_along.
static inline int AM_ClipIntercept(int a_along, int a_across, int b_along, int b_across, int edge)
{
    const int64_t d_along = (int64_t)b_along - a_along;
    const int64_t d_across = (int64_t)b_across - a_across;

    return (int)(a_along + d_along * ((int64_t)edge - a_across) / d_across);
}

// The grid lines AM_drawGrid draws across [lo, lo+len), step apart and lined up
// with origin: the first goes in *first, and the count is returned. id's rounding is
// kept, including its skip of one line when lo is below origin. Lines past INT_MAX
// are left out, since no fixed_t coordinate can hold them.
static inline int AM_GridLines(int lo, int len, int origin, int step, int64_t* first)
{
    int64_t start = lo;
    int64_t end = (int64_t)lo + len;
    const int64_t off = (start - origin) % step;

    if (off)
        start += step - off;
    if (end > (int64_t)INT32_MAX + 1)
        end = (int64_t)INT32_MAX + 1;

    *first = start;
    return start < end ? (int)((end - start + step - 1) / step) : 0;
}

#endif
