// wi_tally.h -- the intermission's deathmatch frag tally (wi_stuff.c).
//
// The frag table draws two digits, so it shows each count clamped to +-99.
// Header-only so tests/wi_tally_test.cpp can call it.
#ifndef __WI_TALLY__
#define __WI_TALLY__

// A frag count as the table draws it: clamped to -99..99.
static inline int WI_clampFrags (int frags)
{
    if (frags > 99)
	return 99;
    if (frags < -99)
	return -99;
    return frags;
}

// One tic of counting *shown toward frags. Returns 1 while it is still
// counting, 0 once it has arrived. The shown value is clamped to +-99, so it
// counts toward the clamped target; keep1997 compares with the unclamped
// target as id did, which never arrives past 99 (kept for demos, where the
// tic the tally ends on decides which key press leaves the screen).
static inline int WI_stepFragTally (int* shown, int frags, int keep1997)
{
    const int target = keep1997 ? frags : WI_clampFrags (frags);

    if (*shown == target)
	return 0;
    if (frags < 0)
	(*shown)--;
    else
	(*shown)++;
    *shown = WI_clampFrags (*shown);
    return 1;
}

#endif
