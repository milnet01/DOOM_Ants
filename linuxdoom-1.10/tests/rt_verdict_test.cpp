// rt_verdict_test.cpp -- DOOM-0419, DOOM-0566: -rtverify passes only on a view with enough
// lit pixels, and tells noise from a wrong estimator.
#include "check_util.h"
#include "../rt_verdict.h"

int main ()
{
    const int px = 320 * 200;
    const double bar = 0.005;

    check_eq_int (RtMinLitPixels (px), 3200, "a twentieth of the view must be lit");

    // -rtverify's figures at the two maps' starts, 2026-12-29.
    check_eq_int (RtDirectVerdict (0.000097, 0.0001, 63160, px, bar), RTDIRECT_PASS, "E1M1 passes");
    check_eq_int (RtDirectVerdict (0.001252, 0.0012, 204, px, bar), RTDIRECT_UNLIT,
		  "E1M8 lights 204 pixels, too few to pass");
    check_eq_int (RtDirectVerdict (-1.0, -1.0, px, px, bar), RTDIRECT_UNLIT, "no measured error proves nothing");
    check_eq_int (RtDirectVerdict (0.326, 0.0, 204, px, bar), RTDIRECT_UNLIT,
		  "a big error on too few lit pixels proves nothing");

    check_eq_int (RtDirectVerdict (0.0, 0.0, RtMinLitPixels (px), px, bar), RTDIRECT_PASS,
		  "the least lit view that counts");
    check_eq_int (RtDirectVerdict (0.0, 0.0, RtMinLitPixels (px) - 1, px, bar), RTDIRECT_UNLIT,
		  "one lit pixel fewer does not");
    check_eq_int (RtDirectVerdict (bar, 0.0, px, px, bar), RTDIRECT_PASS, "an error at the bar passes");
    check_eq_int (RtDirectVerdict (bar * 1.01, 0.0, px, px, bar), RTDIRECT_FAIL, "one just over it does not");

    check_eq_int (RtDirectVerdict (0.5, 0.125, px, px, bar), RTDIRECT_NOISY,
		  "an error of four times the shift may be noise");
    check_eq_int (RtDirectVerdict (0.51, 0.125, px, px, bar), RTDIRECT_FAIL, "a bigger one is a failure");
    return check_summary ("rt_verdict");
}
