// am_geom.h — DOOM-0766: the automap's line-clip arithmetic.
//
// AM_clipMline works in frame-buffer pixels. At high zoom a map line far off screen
// maps to pixel coordinates in the hundreds of thousands, so id's 32-bit products
// overflowed. This is done here in 64 bits, with the same results wherever the 32-bit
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

#endif
