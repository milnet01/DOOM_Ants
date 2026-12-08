#ifndef RB_ARGPARSE_H
#define RB_ARGPARSE_H
/* Parsing for the renderer's own -rtview / -rippletime command-line arguments.
 *
 * The contract: a value that is not WHOLLY a number is refused (return 0) and the
 * caller keeps its default. atoi()/atof() would instead turn "hgh" into 0 and "3abc"
 * into 3 -- plausible wrong values inside each flag's valid range, with nothing
 * printed. These helpers never exit: DOOM-0026 INV-3 requires an unusable setting to
 * resolve to a working one. Range is each caller's business, except for two cases a
 * caller's range test cannot catch, because the wrong value lands inside the range:
 *
 * Overflow (DOOM-0405). BOTH the errno test and the int-bounds comparison in
 * RB_ParseIntArg are load-bearing; neither may replace the other. On LP64 (Linux) a
 * value between INT_MAX and LONG_MAX fits a long, so only the comparison catches it;
 * on LLP64 (Windows) it saturates to LONG_MAX, so only errno does. The bounds are
 * INT_MIN/INT_MAX and must not be "tightened" to -2147483647: INT_MIN is a legal int
 * and the stricter form would refuse it.
 *
 * Non-finite (DOOM-0405). strtod consumes "inf", "nan" and an overflowing "1e999"
 * WHOLLY, and every comparison against a NaN is false, so RB_ParseFloatArg refuses
 * anything outside float's finite range itself. -rippletime feeds a shader push
 * constant.
 *
 * Contract and cases, including "3000000000" and an accepted "-2147483648":
 * tests/rb_argparse_test.cpp (INV-1..INV-4). */

#include <stdlib.h>
#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <float.h>
#include <limits.h>

/* Parse a whole string as an int. Returns 1 and writes *out on success; returns
 * 0 and leaves *out untouched for an empty, blank, non-numeric, trailing-garbage
 * or out-of-int-range value. Trailing ASCII space is tolerated so a quoted " 3 "
 * from a shell still works. */
static inline int RB_ParseIntArg(const char* s, int* out)
{
    char* end;
    long  v;

    if (!s || !*s)
        return 0;

    errno = 0;
    v = strtol(s, &end, 10);
    if (end == s)                        /* no digits consumed at all */
        return 0;
    while (*end && isspace((unsigned char)*end))
        end++;
    if (*end)                            /* trailing non-space garbage */
        return 0;
    if (errno == ERANGE)                 /* saturated -- the value is not `v` */
        return 0;
    if (v < INT_MIN || v > INT_MAX)      /* would not survive the cast */
        return 0;

    *out = (int)v;
    return 1;
}

/* The float twin, same contract, plus: a value that is not FINITE is refused.
 * See the non-finite paragraph at the top -- no caller range test can catch one. */
static inline int RB_ParseFloatArg(const char* s, float* out)
{
    char*  end;
    double v;

    if (!s || !*s)
        return 0;

    v = strtod(s, &end);
    if (end == s)
        return 0;
    while (*end && isspace((unsigned char)*end))
        end++;
    if (*end)
        return 0;

    /* Test the MAGNITUDE, and BEFORE converting: one check covers "inf"/"nan",
     * "1e999", and "1e300" (a finite double no float can hold). Not
     * isfinite((float)v): converting an out-of-range double to float is undefined
     * behaviour, and -ffast-math may fold that check away.
     *
     * Written negated so NaN is refused: !(fabs(v) <= FLT_MAX) is true for one. It
     * refuses a hair more than it must (a double just above FLT_MAX would round to
     * FLT_MAX), which costs a caller nothing.
     *
     * errno is NOT read: strtod may report UNDERFLOW there, and "1e-999" is wholly a
     * number whose right answer is 0.0. The int twin reads errno because saturation
     * there loses the value outright. */
    if (!(fabs(v) <= (double)FLT_MAX))
        return 0;

    *out = (float)v;
    return 1;
}

#endif
