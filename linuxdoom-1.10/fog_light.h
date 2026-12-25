// fog_light.h -- DOOM-0321: how a baked fog light's glow is softened by its own size.
// Spec DOOM-0011 section 4.4.
//
// The bake sums a glowing surface into one point light whose intensity is Le x area, so
// it grows with the surface. Under a fixed softening radius a lava sheet's peak grew with
// it too, and lit the air far brighter than the lava itself: white fog. A light spread
// over an area cannot do that. Softened by area / 4 the peak is 4 x Le at any size. The
// floor is a 64 x 64 panel's own area / 4, so a light no bigger than that keeps the fixed
// radius.
//
// The renderer and the tests reach this header, which needs no GPU.

#ifndef FOG_LIGHT_H
#define FOG_LIGHT_H

static const float RB_FOG_LIGHT_SOFT_MIN = 32.0f * 32.0f;

// Square world units, added to the squared distance in the falloff.
static inline float FogLightSoftR2(float area)
{
    const float own = 0.25f * area;
    return own > RB_FOG_LIGHT_SOFT_MIN ? own : RB_FOG_LIGHT_SOFT_MIN;
}

#endif
