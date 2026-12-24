// start_args.h — DOOM-0839: reading start-up input that needs a rule of its own,
// kept apart so tests/start_args_test.cpp can drive it.
#ifndef START_ARGS_H
#define START_ARGS_H

#include <stdlib.h>
#include <string.h>

// The length of the UTF-8 byte-order mark opening the `size` bytes of `text`, or
// 0. Some editors write one, and it would read as part of the first argument.
static inline int StartBomLength (const char* text, int size)
{
    return size >= 3 && !memcmp (text, "\xEF\xBB\xBF", 3) ? 3 : 0;
}

// -turbo's speed in percent, from the argument after it (NULL at the end of the
// line). The number is optional, so only a word starting with a digit is one.
static inline int StartTurboScale (const char* next)
{
    int		scale = 200;

    if (next && next[0] >= '0' && next[0] <= '9')
	scale = atoi (next);
    if (scale < 10)
	scale = 10;
    if (scale > 400)
	scale = 400;
    return scale;
}

#endif
