// Emacs style mode select   -*- C++ -*-
//-----------------------------------------------------------------------------
//
// window_fit.h -- DOOM-0831: keep the game's window inside the screen.
//
// Plain ints, no SDL, so tests/window_fit_test.cpp can call it.
//
//-----------------------------------------------------------------------------

#ifndef WINDOW_FIT_H
#define WINDOW_FIT_H

// Shrinks w x h to fit inside maxw x maxh, keeping its shape. A window that fits, or a
// screen whose size is not known (0 or less), leaves it alone.
static inline void FitWindow (int* w, int* h, int maxw, int maxh)
{
    int		ow = *w;
    int		oh = *h;

    if (maxw <= 0 || maxh <= 0 || (ow <= maxw && oh <= maxh))
	return;
    if ((long long)ow * maxh > (long long)oh * maxw)
    {
	*w = maxw;
	*h = (int)((long long)oh * maxw / ow);
    }
    else
    {
	*h = maxh;
	*w = (int)((long long)ow * maxh / oh);
    }
    if (*w < 1)		*w = 1;
    if (*h < 1)		*h = 1;
}

#endif
