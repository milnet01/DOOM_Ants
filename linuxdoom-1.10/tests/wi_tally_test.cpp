// wi_tally_test.cpp -- the intermission's deathmatch frag tally (wi_tally.h).
//
// The table shows frags clamped to +-99, but the count compared the clamped
// value with the unclamped total, so past 99 frags it never finished on its
// own. Normal play now counts to the clamped total; a demo keeps id's rule.
#include "check_util.h"
#include "../wi_tally.h"

// Ticks until the tally arrives, or -1 if it is still counting after limit.
static int ticks_to_finish (int frags, int keep1997, int* shown)
{
    *shown = 0;
    for (int t = 0; t < 1000; t++)
	if (!WI_stepFragTally (shown, frags, keep1997))
	    return t;
    return -1;
}

int main ()
{
    int shown;

    check_eq_int (WI_clampFrags (150), 99, "150 frags draw as 99");
    check_eq_int (WI_clampFrags (-150), -99, "-150 frags draw as -99");
    check_eq_int (WI_clampFrags (42), 42, "42 frags draw as 42");

    check_eq_int (ticks_to_finish (5, 0, &shown), 5, "5 frags count up in 5 tics");
    check_eq_int (shown, 5, "and show 5");
    check_eq_int (ticks_to_finish (-3, 0, &shown), 3, "-3 frags count down in 3 tics");
    check_eq_int (shown, -3, "and show -3");
    check_eq_int (ticks_to_finish (5, 1, &shown), 5, "a demo counts 5 frags the same way");

    check_eq_int (ticks_to_finish (150, 0, &shown), 99, "150 frags finish counting at 99");
    check_eq_int (shown, 99, "and show 99");
    check_eq_int (ticks_to_finish (-150, 0, &shown), 99, "-150 frags finish counting at -99");
    check_eq_int (shown, -99, "and show -99");

    check_eq_int (ticks_to_finish (150, 1, &shown), -1,
		  "a demo keeps id's tally, which never finishes past 99");
    check_eq_int (shown, 99, "while it shows 99");

    return check_summary ("wi_tally_test");
}
