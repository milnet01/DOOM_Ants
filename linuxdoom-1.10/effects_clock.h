// effects_clock.h -- the wrap on the seconds clock the moving surface effects ride
// (r_vulkan.cpp's EffectsSeconds: the ripples, the fog wisps and the bubbles).
//
// The shaders read the clock as a float. A float second count coarsens as it grows, to
// a step of about 4 ms after 18 hours, so the effects would stutter on a long session.
// Wrapped to an hour, one step stays under 0.25 ms. The effects share no period (each
// bubble column rises at its own random rate), so the wrap shows as one jump an hour.
//
// The renderer and the tests reach the wrap through this header, which needs no GPU.

#ifndef EFFECTS_CLOCK_H
#define EFFECTS_CLOCK_H

#include <cmath>

static const double EFFECTS_CLOCK_PERIOD_SEC = 3600.0;

// Seconds since the clock started, as the float the shaders read.
static inline float EffectsClockWrap(double seconds)
{
    return (float)std::fmod(seconds, EFFECTS_CLOCK_PERIOD_SEC);
}

#endif // EFFECTS_CLOCK_H
