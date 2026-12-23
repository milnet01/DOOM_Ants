// map_thing_angle_test.cpp -- DOOM-0825: P_MapThingAngle (p_local.h) must give
// an unsigned angle.
//
// G_CheckSpot shifts the result down to an index into finesine and finecosine
// for the respawn fog. As a signed int, a thing facing 180 degrees or more gave
// a negative number there, and the lookup read far outside the table. The map's
// degrees are WAD data, so every value a short can hold is checked.
//
// Build/run: `make test` (from linuxdoom-1.10/). No WAD, no GPU.
#include "check_util.h"

#include "../info.h"
#define statenum_t int
#include "../p_local.h"

int main()
{
    int outside = 0;
    for (int d = -32768; d <= 32767; d++)
    {
        // As G_CheckSpot indexes: the shift in the helper's own type, then unsigned.
        const unsigned fine = P_MapThingAngle((short)d) >> ANGLETOFINESHIFT;
        if (fine >= (unsigned)FINEANGLES)
            outside++;
    }
    check(outside == 0, "every map-thing angle shifts to an index inside one turn of the sine table");

    check((angle_t)P_MapThingAngle(0) == 0, "0 degrees is angle 0");
    check((angle_t)P_MapThingAngle(90) == ANG90, "90 degrees is ANG90");
    check((angle_t)P_MapThingAngle(180) == ANG180, "180 degrees is ANG180");
    check((angle_t)P_MapThingAngle(270) == ANG270, "270 degrees is ANG270");
    check((angle_t)P_MapThingAngle(100) == ANG90, "an odd angle rounds down to the last eighth of a turn");

    return check_summary("map_thing_angle_test");
}
