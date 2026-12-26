// wall_flow.h - DOOM-0851: carries one picture round a run of joined walls.
//
// A wall's picture normally starts from its own linedef's offset, so a curved wall built of short
// lines cuts it at every bend. That suits panels and shows on flesh. RB_FlowWalls instead gives each
// wall the position where the wall before it stopped.
//
// Header-only and free of engine types, so a test reaches it without the engine.
#ifndef WALL_FLOW_H
#define WALL_FLOW_H

#include <stdlib.h>

typedef struct
{
    int   v1, v2;   // vertex numbers, v1->v2 the way the picture runs
    float len;      // map units
    int   tex;      // only walls with the same picture join
    int   sector;   // the sector the wall faces
    int   slot;     // upper, middle or lower part of the side
    float u;        // out: where the picture starts at v1
} rb_flow_edge_t;

// Fills every edge's u. Where several walls meet at a vertex, the one facing the same sector is
// followed first, then the one in the same slot. A closed ring keeps one cut, at its first edge.
// Returns 0, with every u left alone, when there is no memory.
static inline int RB_FlowWalls(rb_flow_edge_t* e, int n, int numvertexes)
{
    // Four int tables in one block: the last edge ending at each vertex, the next one ending
    // there, and each edge's neighbours before and after it.
    int* ends = (int*)malloc(((size_t)numvertexes + 3 * (size_t)n + 1) * sizeof(int));
    int *chain, *prev, *next, i, j, want, rings;
    if (!ends)
        return 0;
    chain = ends + numvertexes;
    prev  = chain + n;
    next  = prev + n;
    for (i = 0; i < numvertexes; i++)
        ends[i] = -1;
    for (i = 0; i < n; i++)
    {
        prev[i] = next[i] = -1;
        chain[i] = ends[e[i].v2];
        ends[e[i].v2] = i;
    }
    for (want = 3; want >= 0; want--)
        for (i = 0; i < n; i++)
            for (j = ends[e[i].v1]; j >= 0 && prev[i] < 0; j = chain[j])
                if (next[j] < 0 && e[j].tex == e[i].tex
                    && 2 * (e[j].sector == e[i].sector) + (e[j].slot == e[i].slot) == want)
                {
                    prev[i] = j;
                    next[j] = i;
                }
    // Runs with a start, then the rings, each cut open at its first edge.
    for (rings = 0; rings < 2; rings++)
        for (i = 0; i < n; i++)
        {
            float u = 0.0f;
            if (rings ? prev[i] < 0 : prev[i] != -1)
                continue;
            for (j = i; j >= 0 && prev[j] != -2; j = next[j])
            {
                prev[j] = -2;   // placed
                e[j].u  = u;
                u += e[j].len;
            }
        }
    free(ends);
    return 1;
}

#endif
