// seep_flood.h — the search behind the fog's seep field: how far each opening is from
// outdoor air. liquid_fog.h runs the same search from a pool's edge. Apart from
// RB_BuildSeepField() so a test can run it without the engine.
//
// The distance between two openings is measured between their middles, so a long opening is
// cut into pieces first (DOOM-0555). Whole, a wide roof edge put the room beyond it up to
// half its length too far or too near, and the fog past that doorway came out too thin or
// too thick.
#ifndef SEEP_FLOOD_H
#define SEEP_FLOOD_H

#include <math.h>
#include <stdlib.h>

#include "seep_dist.h"
#include "seep_index.h"

// The longest piece, in world units: the seep grid's own first cell size.
#define RB_SEEP_PIECE 64.0f

// The search costs a sector's openings squared, and a door can start it in play. A sector
// that would pass this many pieces keeps its openings whole.
#define RB_SEEP_SPLIT_MAX 1024

// How many pieces an opening from (x1, y1) to (x2, y2) is cut into.
static inline int RB_SeepPieces(float x1, float y1, float x2, float y2)
{
    const float dx = x2 - x1, dy = y2 - y1;
    const int   n  = (int)ceilf(sqrtf(dx * dx + dy * dy) / RB_SEEP_PIECE);
    return n > 1 ? n : 1;
}

// Writes opening `whole` to out[0 .. n - 1] as n equal pieces, end to end.
static inline void RB_SeepSplit(const rb_portal_t* whole, int n, rb_portal_t* out)
{
    const float dx = (whole->x2 - whole->x1) / n, dy = (whole->y2 - whole->y1) / n;
    int i;
    for (i = 0; i < n; i++)
    {
        out[i]    = *whole;
        out[i].x1 = whole->x1 + dx * i;
        out[i].y1 = whole->y1 + dy * i;
        out[i].x2 = i + 1 < n ? whole->x1 + dx * (i + 1) : whole->x2;
        out[i].y2 = i + 1 < n ? whole->y1 + dy * (i + 1) : whole->y2;
        out[i].x  = 0.5f * (out[i].x1 + out[i].x2);
        out[i].y  = 0.5f * (out[i].y1 + out[i].y2);
    }
}

// Lazy-deletion binary min-heap over portal indices. Lazy because a portal can be
// pushed more than once as shorter routes to it turn up; the pop checks the entry
// against the node's settled distance and drops it if it has been beaten.
typedef struct { float d; int node; } rb_heapent_t;

static inline void RB_HeapPush(rb_heapent_t* h, int* n, float d, int node)
{
    int i = (*n)++;
    h[i].d = d; h[i].node = node;
    while (i > 0)
    {
        int parent = (i - 1) / 2;
        rb_heapent_t t;
        if (h[parent].d <= h[i].d)
            break;
        t = h[parent]; h[parent] = h[i]; h[i] = t;
        i = parent;
    }
}

static inline rb_heapent_t RB_HeapPop(rb_heapent_t* h, int* n)
{
    rb_heapent_t top = h[0];
    int i = 0;
    h[0] = h[--(*n)];
    for (;;)
    {
        int l = 2 * i + 1, r = l + 1, small = i;
        rb_heapent_t t;
        if (l < *n && h[l].d < h[small].d) small = l;
        if (r < *n && h[r].d < h[small].d) small = r;
        if (small == i)
            break;
        t = h[small]; h[small] = h[i]; h[i] = t;
        i = small;
    }
    return top;
}

// Dijkstra from every opening whose d is 0 at once, leaving each opening's d at its
// distance from the nearest of those, or at dmax, which the caller sets, where no route is shorter.
// first and list are RB_SeepIndexSectors' groups.
// Weights are portal-to-portal distances (non-negative) and the graph is finite,
// so this terminates. An empty seed set -- a level with no open sky at all --
// settles nothing. Returns 0 when memory ran out.
static inline int RB_SeepFlood(rb_portal_t* portals, int np, const int* first, const int* list,
                               float dmax)
{
    // DOOM-0406: the heap GROWS rather than capping. np*4+1 was not a bound on
    // anything: with lazy deletion the push count tracks successful RELAXATIONS,
    // which scale with the edge count -- a sector with d portals contributes d^2
    // edges -- not with np. Past the old cap the relaxation still ran while the
    // push was dropped, so a node's distance fell and it was never re-expanded,
    // leaving its neighbours holding distances derived from the larger value.
    // The field then under-reported connectivity and fog failed to reach rooms
    // it should, with nothing reporting the overflow.
    int           cap   = np * 4 + 1;
    int           heapN = 0, i;
    rb_heapent_t* heap  = (rb_heapent_t*)malloc((size_t)cap * sizeof(rb_heapent_t));
    if (!heap)
        return 0;
    for (i = 0; i < np; i++)
        if (portals[i].d == 0.0f)
            RB_HeapPush(heap, &heapN, 0.0f, i);

    while (heapN > 0)
    {
        rb_heapent_t e = RB_HeapPop(heap, &heapN);
        int s;
        if (e.d > portals[e.node].d)
            continue;                       // beaten by a shorter route already
        for (s = 0; s < 2; s++)
        {
            int sec = (s == 0) ? portals[e.node].secA : portals[e.node].secB;
            int k;
            for (k = first[sec]; k < first[sec + 1]; k++)
            {
                int   v  = list[k];
                float dx, dy, nd;
                if (portals[v].d <= e.d)
                    continue;               // no hop can shorten it: most of a pair's visits
                dx = portals[v].x - portals[e.node].x;
                dy = portals[v].y - portals[e.node].y;
                nd = e.d + sqrtf(dx * dx + dy * dy);
                if (nd >= portals[v].d || nd >= dmax)
                    continue;
                portals[v].d = nd;
                if (heapN >= cap)
                {
                    rb_heapent_t* grown;
                    cap  *= 2;
                    grown = (rb_heapent_t*)realloc(heap, (size_t)cap * sizeof(rb_heapent_t));
                    if (!grown)
                    {
                        free(heap);
                        return 0;
                    }
                    heap = grown;
                }
                RB_HeapPush(heap, &heapN, nd, v);
            }
        }
    }
    free(heap);
    return 1;
}

// After the search: how far a point in sector `sec` is from where it started, through the
// nearest of that sector's openings, or dmax where no route is shorter.
static inline float RB_SeepCellDist(const rb_portal_t* portals, const int* first, const int* list,
                                    int sec, float x, float y, float dmax)
{
    float best = dmax;
    int   k;
    for (k = first[sec]; k < first[sec + 1]; k++)
    {
        const rb_portal_t* pt = &portals[list[k]];
        float nd;
        // The distance added is never negative, so an opening already as far as the best
        // cannot beat it: most of a sealed map's openings.
        if (pt->d >= best)
            continue;
        nd = pt->d + RB_SeepPointSegDist(x, y, pt->x1, pt->y1, pt->x2, pt->y2);
        if (nd < best)
            best = nd;
    }
    return best;
}

#endif
