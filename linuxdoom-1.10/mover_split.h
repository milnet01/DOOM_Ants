// mover_split.h — DOOM-0808: puts the level mesh's still triangles first and the ones a
// door, lift or other mover can carry last.
//
// The ray-traced view keeps the still ones in one acceleration structure, which is faster to
// trace for never having to update, and each moving sector's in a small one of its own.
// (One for all the movers spans the map, so every ray pays to search it: 1 ms on MAP24.) Header-only so tests/mover_split_test.cpp can hold it with no WAD or GPU.
#ifndef MOVER_SPLIT_H
#define MOVER_SPLIT_H

#include <stdlib.h>
#include <string.h>

#include "r_mesh.h"

// The sector whose plane carries triangle t (three vertices): the first corner's on one that
// moves[] marks, or -1 for a still triangle.
static int RB_TriMover(const rb_vertex_t* t, const unsigned char* moves)
{
    int k;
    for (k = 0; k < 3; k++)
        if (t[k].vplane != RB_PLANE_NONE && moves[t[k].vsector])
            return t[k].vsector;
    return -1;
}

typedef struct
{
    int         sector, ss, order;
    rb_vertex_t v[3];
} rb_mover_t;

static int RB_MoverCmp(const void* a, const void* b)
{
    const rb_mover_t* x = (const rb_mover_t*)a;
    const rb_mover_t* y = (const rb_mover_t*)b;
    return x->sector != y->sector ? (x->sector < y->sector ? -1 : 1)
                                  : (x->order > y->order) - (x->order < y->order);
}

// Reorders the ntris triangles of v, and their ids in ss: still ones first, then the moving
// ones a sector at a time, each lot in its own order. Returns how many are still. *starts
// (the caller frees it) gets the first triangle of each moving sector's lot, *nstarts of them.
// With no moves table or no memory it changes nothing and returns 0 with no lots, which the
// caller reads as "any of them may move".
static int RB_SplitMovers(rb_vertex_t* v, int* ss, int ntris, const unsigned char* moves,
                          int** starts, int* nstarts)
{
    int         t, still = 0, n = 0;
    rb_mover_t* mv;
    *starts  = NULL;
    *nstarts = 0;
    if (!moves)
        return 0;
    for (t = 0; t < ntris; t++)
        n += RB_TriMover(&v[t * 3], moves) >= 0;
    if (!n)
        return ntris;
    mv      = (rb_mover_t*)malloc((size_t)n * sizeof *mv);
    *starts = (int*)malloc((size_t)n * sizeof **starts);
    if (!mv || !*starts)
    {
        free(mv);
        free(*starts);
        *starts = NULL;
        return 0;
    }
    n = 0;
    for (t = 0; t < ntris; t++)
    {
        const int sector = RB_TriMover(&v[t * 3], moves);
        if (sector >= 0)
        {
            mv[n].sector = sector;
            mv[n].ss     = ss[t];
            mv[n].order  = n;
            memcpy(mv[n].v, &v[t * 3], sizeof mv[n].v);
            n++;
            continue;
        }
        if (still != t)
        {
            memcpy(&v[still * 3], &v[t * 3], 3 * sizeof *v);
            ss[still] = ss[t];
        }
        still++;
    }
    qsort(mv, (size_t)n, sizeof *mv, RB_MoverCmp);
    for (t = 0; t < n; t++)
    {
        if (!t || mv[t].sector != mv[t - 1].sector)
            (*starts)[(*nstarts)++] = still + t;
        memcpy(&v[(still + t) * 3], mv[t].v, sizeof mv[t].v);
        ss[still + t] = mv[t].ss;
    }
    free(mv);
    return still;
}

#endif
