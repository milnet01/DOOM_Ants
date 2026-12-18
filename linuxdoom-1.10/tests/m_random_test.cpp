// m_random_test.cpp — P_Random, M_Random and M_ClearRandom.
//
// Both draw from the one 256-entry table, each with its own index. P_Random is
// the playsim's, so demos and net games stay in step; M_Random serves the
// cosmetic callers and must never move P_Random's index, or a sound or a
// screen wipe would desync a demo. M_ClearRandom (G_InitNew) resets both.
//
// The .c is included rather than linked, as m_swap_test.cpp does.
#include "check_util.h"
#include "../m_random.c"

int main ()
{
    // The first draws of the 1997 table. A demo depends on every entry; these
    // pin its start and end against an accidental edit.
    M_ClearRandom ();
    check_eq_int (P_Random (), 8, "the first P_Random draw is rndtable[1], 8");
    check_eq_int (P_Random (), 109, "the second is 109");
    check_eq_int (P_Random (), 220, "the third is 220");
    check_eq_int (rndtable[0], 0, "rndtable[0] is 0");
    check_eq_int (rndtable[255], 249, "rndtable[255] is 249");

    // Wrap at 256: draw 255 is the last entry, draw 256 is entry 0.
    M_ClearRandom ();
    for (int i = 0; i < 254; i++)
	P_Random ();
    check_eq_int (P_Random (), 249, "the 255th P_Random draw is the last entry");
    check_eq_int (P_Random (), 0, "the 256th wraps to entry 0");
    check_eq_int (prndindex, 0, "the index wraps to 0, not 256");
    check_eq_int (P_Random (), 8, "the 257th starts the table over");

    // M_Random has its own index and leaves P_Random's alone.
    M_ClearRandom ();
    P_Random ();
    P_Random ();
    for (int i = 0; i < 300; i++)
	M_Random ();
    check_eq_int (prndindex, 2, "M_Random does not move P_Random's index");
    check_eq_int (rndindex, 300 & 0xff, "M_Random wraps its own index at 256");
    check_eq_int (P_Random (), 220, "P_Random carries on where it was after M_Random draws");
    M_ClearRandom ();
    check_eq_int (M_Random (), 8, "M_Random draws from the same table");

    // M_ClearRandom resets both.
    P_Random ();
    M_Random ();
    M_ClearRandom ();
    check_eq_int (prndindex, 0, "M_ClearRandom resets P_Random's index");
    check_eq_int (rndindex, 0, "M_ClearRandom resets M_Random's index");

    // P_SubRandom takes the left draw first: 8 - 109.
    M_ClearRandom ();
    check_eq_int (P_SubRandom (), 8 - 109, "P_SubRandom is the first draw minus the second");

    return check_summary ("m_random_test");
}
