// grow_list.h -- makes room in a list whose length comes from map data.
//
// Header-only, so a test that includes one playsim file needs no other.
#ifndef __GROW_LIST_H__
#define __GROW_LIST_H__

#include <stdlib.h>
#include <string.h>

#include "i_system.h"

// Returns list with room for more than *max entries, moved if need be, and
// updates *max. The new entries are zeroed. A NULL list with *max 0 starts one.
static inline void* GrowList (void* list, int* max, size_t entrysize)
{
    int		newmax = *max ? *max * 2 : 32;
    void*	grown = realloc (list, newmax * entrysize);

    if (!grown)
	I_Error ("GrowList: no memory for %d entries", newmax);
    memset ((char *)grown + *max * entrysize, 0, (newmax - *max) * entrysize);
    *max = newmax;
    return grown;
}

#endif
