// check_util.h — the one assertion helper every tests/*_test.cpp uses.
//
// Why not assert()? Two reasons, both found by the 2026-07-26 test audit:
//
//   1. assert() is erased by -DNDEBUG. Where the call under test sat INSIDE the
//      assert -- assert(mus2mid(...) != 0) -- the call itself vanished with it,
//      so the binary still printed "all passed" and exited 0 having verified
//      nothing. Reproduced: building mus2mid_test.cpp with -DNDEBUG passed with
//      zero checks executed.
//   2. assert() aborts on the first failure, hiding every later case in the same
//      binary. rb_materials_test runs ten independent cases; one regression in
//      the first hid the other nine until it was fixed and the suite re-run.
//
// check() has neither problem: it is an ordinary function (no macro, nothing to
// compile away), it records the failure and keeps going, and the process exit
// code comes from check_summary() at the end of main().
//
// Which one to use: check() for a true/false predicate (a "fits/refused" call,
// an ordering, a scrape that finds or misses text). Where two VALUES must agree,
// use the one that prints both when they do not: check_eq_int for integers,
// check_eq_dbl for an exact float/double match, check_near for a float result
// within a tolerance, check_eq_str for std::string.
//
// Usage:
//     #include "check_util.h"
//     int main() { check(x == y, "x equals y"); return check_summary("mytest"); }
#ifndef DOOM_TESTS_CHECK_UTIL_H
#define DOOM_TESTS_CHECK_UTIL_H

#include <cmath>
#include <cstdio>
#include <string>

static int g_failures = 0;

// Record one condition. `what` is the behaviour being claimed, phrased so the
// FAIL line reads as a sentence about the bug.
[[maybe_unused]] static void check(bool ok, const char* what)
{
    if (!ok) { std::printf("  FAIL: %s\n", what); g_failures++; }
}

// Same, but prints the two values that disagreed -- worth it on the handful of
// comparisons where "which value did it actually see?" is the whole diagnosis.
// [[maybe_unused]] on both: a test may use only one of the two forms, and -Wall
// would otherwise warn about the other.
[[maybe_unused]] static void check_eq_int(long got, long want, const char* what)
{
    if (got != want)
    {
        std::printf("  FAIL: %s (got %ld, want %ld)\n", what, got, want);
        g_failures++;
    }
}

// Exact float/double equality (both sides promote to double without loss).
[[maybe_unused]] static void check_eq_dbl(double got, double want, const char* what)
{
    if (!(got == want))
    {
        std::printf("  FAIL: %s (got %.9g, want %.9g)\n", what, got, want);
        g_failures++;
    }
}

// |got - want| <= tol. A NaN on either side fails.
[[maybe_unused]] static void check_near(double got, double want, double tol, const char* what)
{
    if (!(std::fabs(got - want) <= tol))
    {
        std::printf("  FAIL: %s (got %.9g, want %.9g, tol %.9g)\n", what, got, want, tol);
        g_failures++;
    }
}

[[maybe_unused]] static void check_eq_str(const std::string& got, const std::string& want, const char* what)
{
    if (got != want)
    {
        std::printf("  FAIL: %s (got \"%s\", want \"%s\")\n", what, got.c_str(), want.c_str());
        g_failures++;
    }
}

// End-of-main epilogue: print the verdict and return the process exit code.
static int check_summary(const char* label)
{
    if (g_failures == 0)
        std::printf("%s: all passed\n", label);
    else
        std::printf("%s: FAILED -- %d check(s) failed.\n", label, g_failures);
    return g_failures == 0 ? 0 : 1;
}

#endif
