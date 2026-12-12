// sprite_cap.h — DOOM-0459: which things the 3D views draw when there are more
// than the sprite buffer holds.
//
// RB_BuildSprites writes one billboard per thing into a buffer of fixed size
// (its size is r_mesh.c's). It walked the sectors in index order
// and dropped whatever did not fit, so on a crowded map a monster in front of
// the player could be the one left out while one far behind was drawn. Past
// the cap it now orders the candidates nearest first and keeps that many.
//
// Factored out of r_mesh.c so tests/sprite_cap_test.cpp can hold the ordering
// with no WAD, GPU or Vulkan link (mirrors sky_seal.h).
#ifndef SPRITE_CAP_H
#define SPRITE_CAP_H

#include <math.h>
#include <stdlib.h>

// One thing that wants a billboard this frame. `order` is its place in the
// sector walk, so equal distances keep the walk's order on every libc.
typedef struct
{
    float d2;       // squared distance from the eye in the map plane
    int   order;
    void* thing;    // the mobj_t; opaque here so this header needs no DOOM types
} rb_sprite_cand_t;

// Nearest first; equal distances keep the walk's order. The sprite and model
// comparators below are this one rule on their own candidate types.
static int RB_NearestFirstCmp(float ad2, int aorder, float bd2, int border)
{
    if (ad2 != bd2)
        return ad2 < bd2 ? -1 : 1;
    return (aorder > border) - (aorder < border);
}

static int RB_SpriteCandCmp(const void* pa, const void* pb)
{
    const rb_sprite_cand_t* a = (const rb_sprite_cand_t*)pa;
    const rb_sprite_cand_t* b = (const rb_sprite_cand_t*)pb;
    return RB_NearestFirstCmp(a->d2, a->order, b->d2, b->order);
}

// Order `n` candidates nearest first.
static void RB_SortSpritesNearest(rb_sprite_cand_t* c, int n)
{
    qsort(c, (size_t)n, sizeof *c, RB_SpriteCandCmp);
}

// DOOM-0539 §4.5: a pickup Thing whose model could draw this frame. `order` is its place
// in the sector walk, as above.
typedef struct
{
    float d2;       // squared distance from the eye in the map plane
    int   order;
    int   tris;     // the model's triangles, its lights not counted
} rb_model_cand_t;

static int RB_ModelCandCmp(const void* pa, const void* pb)
{
    const rb_model_cand_t* a = (const rb_model_cand_t*)pa;
    const rb_model_cand_t* b = (const rb_model_cand_t*)pb;
    return RB_NearestFirstCmp(a->d2, a->order, b->d2, b->order);
}

// The squared distance a Thing must be nearer than for its model to draw: models are
// taken nearest first while their triangles fit `budget`, and none at or past maxD2.
// Returns maxD2 when every candidate nearer than it fits. Things at the same distance as
// the first that does not fit all draw as sprites, so the budget is never passed.
// Sorts c in place.
static float RB_ModelCutoff(rb_model_cand_t* c, int n, int budget, float maxD2)
{
    int i, sum = 0;
    qsort(c, (size_t)n, sizeof *c, RB_ModelCandCmp);
    for (i = 0; i < n && c[i].d2 < maxD2; i++)
    {
        if (sum + c[i].tris > budget)
            return c[i].d2;
        sum += c[i].tris;
    }
    return maxD2;
}

// DOOM-0631: how much of a Thing's model shows at squared distance d2, in sixteenths, so
// the swap to its sprite at the cutoff is a fade and not a pop. 16 is the model alone and
// 0 the sprite alone; between, both are drawn and the shaders' dither shares the pixels.
// The model fades out over the last `band` map units before the cutoff, or over the
// cutoff's last quarter when the triangle budget has pulled it in, so a model close to
// the eye is never half faded.
static int RB_ModelFadeLevel(float d2, float cutD2, float band)
{
    float left, cut;
    int   k;
    if (!(d2 < cutD2))
        return 0;
    cut  = sqrtf(cutD2);
    left = cut - sqrtf(d2);
    if (band > cut * 0.25f)
        band = cut * 0.25f;
    if (left >= band)
        return 16;
    k = (int)ceilf(left / band * 16.0f);
    return k < 1 ? 1 : k > 15 ? 15 : k;
}

#endif
