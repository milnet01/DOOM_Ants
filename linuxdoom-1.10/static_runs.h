// static_runs.h — DOOM-0612: the mesh vertices the per-tic scan can check once
// per run instead of once each.
//
// RB_UpdateMeshHeights visits every vertex each game tic. Two kinds of
// neighbouring vertices give one answer between them, so the scan checks a run of
// them once and writes the result to all of them:
//   - still wall vertices, whose z follows no plane (vplane NONE): one sidedef
//     slot gives their texture and the sidedef's sector their light (DOOM-0629).
//     DOOM-0610's relief walls are made of these, many to a wall.
//   - floor and ceiling cap vertices: one sector plane gives their picture, light
//     and height (DOOM-0807).
// A run's vertices hold the same texture id, light and height at build time; only
// the scan writes those afterwards, and it writes a run whole, so they keep
// holding them.
//
// Factored out of r_mesh.c so tests/static_runs_test.cpp can hold the rule with
// no WAD, GPU or Vulkan link (mirrors step_wall.h). The user lifted DOOM-0569's
// "do not narrow the scan" for these two cases.
#ifndef STATIC_RUNS_H
#define STATIC_RUNS_H

#include "r_mesh.h"

// A wall vertex the scan touches only for its texture id.
static int RB_IsStaticWallVert(const rb_vertex_t* v)
{
    return !(v->flags & RB_MESH_FLAT) && v->vtexside >= 0 && v->vplane == RB_PLANE_NONE;
}

// A corner of a floor or ceiling cap. A filled step is flat too, but it names a
// sidedef and follows the step's edge, so it is not one.
static int RB_IsCapVert(const rb_vertex_t* v)
{
    return (v->flags & RB_MESH_FLAT) && v->vtexside < 0 && v->vtexplane == RB_PLANE_NONE
           && (v->vplane == RB_PLANE_FLOOR || v->vplane == RB_PLANE_CEIL);
}

// Whether b may join a run that a started.
static int RB_SameRun(const rb_vertex_t* a, const rb_vertex_t* b)
{
    if (a->texnum != b->texnum)
        return 0;
    if (RB_IsStaticWallVert(a))
        return RB_IsStaticWallVert(b) && b->vtexside == a->vtexside && b->vtexslot == a->vtexslot;
    return RB_IsCapVert(a) && RB_IsCapVert(b) && b->vsector == a->vsector && b->vplane == a->vplane;
}

// Fills out[] (when not NULL) with each run of at least minlen such vertices in
// v[0..n), in order, and returns how many there are. Call once with out NULL to
// size the array.
static int RB_FindStaticRuns(const rb_vertex_t* v, int n, int minlen, rb_vrun_t* out)
{
    int count = 0;
    int i = 0;
    while (i < n)
    {
        const int kind = RB_IsStaticWallVert(&v[i]) || RB_IsCapVert(&v[i]);
        int j = i + 1;
        if (kind)
            while (j < n && RB_SameRun(&v[i], &v[j]))
                j++;
        if (kind && j - i >= minlen)
        {
            if (out)
            {
                out[count].first = i;
                out[count].count = j - i;
            }
            count++;
        }
        i = j;
    }
    return count;
}

#endif
