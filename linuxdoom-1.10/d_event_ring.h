// d_event_ring.h -- the input event ring that D_PostEvent fills and
// D_ProcessEvents drains (DOOM-0765).

#ifndef __D_EVENT_RING__
#define __D_EVENT_RING__

#include "d_event.h"

// Append *ev at *head, unless the ring is full. One slot always stays empty: the
// readers take head == tail as an empty ring, so filling the last slot would make a
// full ring read as empty. Returns false when *ev was dropped.
static inline boolean D_EventRingPush(event_t* ring, int* head, int tail, const event_t* ev)
{
    const int next = (*head + 1) & (MAXEVENTS - 1);

    if (next == tail)
	return false;
    ring[*head] = *ev;
    *head = next;
    return true;
}

#endif
