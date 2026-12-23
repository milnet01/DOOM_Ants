// range_limits.h -- DOOM-0796: sums the 1997 code let run past their type.
//
// Header-only, so tests/range_limits_test.cpp can check them with no WAD.
#ifndef __RANGE_LIMITS_H__
#define __RANGE_LIMITS_H__

#include <limits.h>
#include <stdint.h>

// A tic command stores its moves in signed chars. -turbo scales a move past
// that, and a wrapped one runs the player the other way. SCHAR_MIN is left
// out: a demo's first byte of a tic is the forward move, and that value is
// DEMOMARKER, the end of the demo.
static inline int ClampTicMove (int move)
{
    return move > SCHAR_MAX ? SCHAR_MAX : move < -SCHAR_MAX ? -SCHAR_MAX : move;
}

// -timer's minutes as tics, at most what an int holds; 0 for no time limit.
static inline int LevelTimerTics (long minutes, int ticrate)
{
    const long most = INT_MAX / (60 * ticrate);

    return minutes < 1 ? 0 : (int)(minutes > most ? most : minutes) * 60 * ticrate;
}

// Is a thing tx to the side and tz ahead (both fixed_t) too far off to the
// side to draw? Four times tz passes an int 8192 units out.
static inline int SpriteOffSide (int tx, int tz)
{
    const int64_t side = tx;

    return (side < 0 ? -side : side) > (int64_t)tz * 4;
}

// Maps and sprite frames hold flat, texture and sprite numbers in shorts.
#define MAXPICS		(SHRT_MAX + 1)

#endif
