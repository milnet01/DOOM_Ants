// rt_verdict.h -- what -rtverify's direct-light figures prove (DOOM-0419, DOOM-0566).
//
// Header-only, so tests/rt_verdict_test.cpp can check it with no GPU.
#ifndef __RT_VERDICT_H__
#define __RT_VERDICT_H__

typedef enum
{
    RTDIRECT_PASS,
    RTDIRECT_FAIL,
    RTDIRECT_UNLIT,	// too little of the view gets direct light to judge by
    RTDIRECT_NOISY	// over the bar, but by no more than noise could explain
} rtdirect_t;

// A view needs direct light on at least a twentieth of its pixels. Measured 2026-12-29: E1M1's start
// lights 99% of them, E2M1's 59%, MAP01's 49%, and E1M8's 204 pixels, 0.3%.
static inline int RtMinLitPixels (int pixels)
{
    return pixels / 20;
}

// error is the light picking's rel-MSE against the reference. shift is how far the two
// pictures still moved over the last half of their samples, over the same light. Noise alone
// gives the two the same size, so an error of up to four times the shift may be only noise.
// A wrong estimator settles, and leaves an error its shift cannot explain.
static inline rtdirect_t RtDirectVerdict (double error, double shift, int litPixels, int pixels,
					  double bar)
{
    if (error < 0.0 || litPixels < RtMinLitPixels (pixels))
	return RTDIRECT_UNLIT;
    if (error <= bar)
	return RTDIRECT_PASS;
    return error <= 4.0 * shift ? RTDIRECT_NOISY : RTDIRECT_FAIL;
}

#endif
