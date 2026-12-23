// cheat_param_test.cpp -- DOOM-0676: cht_GetParam copies at most the buffer
// it is given, and a sequence with no parameter marker does not run off its end.
#include "check_util.h"
#include <cstring>
// single-TU: the engine source is built into the test on purpose, so it needs no link.
#include "../m_cheat.c"

int main()
{
    // A completed two-digit parameter: "x", marker 1, '4', '2', end 0xff.
    {
        unsigned char seq[] = { 'x', 1, '4', '2', 0xff };
        cheatseq_t c = { seq, NULL };
        char buf[3] = { 'Z', 'Z', 'Z' };
        cht_GetParam(&c, buf, sizeof buf);
        check(!std::strcmp(buf, "42"), "the two typed digits come back, terminated");
        check(seq[2] == 0 && seq[3] == 0, "the parameter slots are cleared for the next try");
    }
    // More parameter bytes than the buffer holds: stop at size-1, terminate.
    {
        unsigned char seq[] = { 'x', 1, 'a', 'b', 'c', 'd', 0xff };
        cheatseq_t c = { seq, NULL };
        char buf[4] = { 'Z', 'Z', 'Z', 'G' };
        cht_GetParam(&c, buf, 3);
        check(!std::strcmp(buf, "ab"), "a long parameter is cut to the buffer");
        check(buf[3] == 'G', "nothing is written past the buffer");
    }
    // No marker: nothing to copy, and the walk stops at the end marker.
    {
        unsigned char seq[] = { 'x', 'y', 0xff, 1, 'q', 0xff };
        cheatseq_t c = { seq, NULL };
        char buf[3] = { 'Z', 'Z', 'Z' };
        cht_GetParam(&c, buf, sizeof buf);
        check(buf[0] == 0, "a sequence with no parameter gives an empty one");
        check(seq[4] == 'q', "the walk does not pass the end marker");
    }
    return check_summary("cheat_param");
}
