// input_tap.h -- keys and mouse buttons that go down and up between two tics (DOOM-0835).
//
// G_Responder keeps only whether each one is down, and G_BuildTiccmd looks once a tic.
// A release that comes before the press was looked at therefore waits for that look.

#ifndef __INPUT_TAP__
#define __INPUT_TAP__

#include "doomtype.h"

#define TAP_NEW		1	// went down since the last tic was built
#define TAP_UP		2	// and has come up since: release it once that tic is built

static inline void TapSet (boolean* down, unsigned char* tap, boolean held)
{
    if (held)
    {
	if (!*down)
	    *tap = TAP_NEW;
	*tap &= ~TAP_UP;
	*down = true;
    }
    else if (*down && (*tap & TAP_NEW))
	*tap |= TAP_UP;
    else
	*down = false;
}

// A tic has been built from all count of them.
static inline void TapsSeen (boolean* down, unsigned char* tap, int count)
{
    int		i;

    for (i=0 ; i<count ; i++)
    {
	if (tap[i] & TAP_UP)
	    down[i] = false;
	tap[i] = 0;
    }
}

#endif
