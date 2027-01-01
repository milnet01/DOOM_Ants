// fog_light.h -- how a baked fog light's glow is softened by its own size (DOOM-0321), which
// lamps make one light, and where that light stands (DOOM-0478). Spec DOOM-0316 section 4.3.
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

#include <cmath>

static const float RB_FOG_LIGHT_SOFT_MIN = 32.0f * 32.0f;

// Square world units, added to the squared distance in the falloff.
static inline float FogLightSoftR2(float area)
{
    const float own = 0.25f * area;
    return own > RB_FOG_LIGHT_SOFT_MIN ? own : RB_FOG_LIGHT_SOFT_MIN;
}

// The way a surface mostly faces: 0..5 for +x -x +y -y +z -z. Lamps that face apart, as on
// the two sides of a thin wall, never make one light: its centre would be in the wall.
static inline int FogLightFacing(float nx, float ny, float nz)
{
    const float ax = std::fabs(nx), ay = std::fabs(ny), az = std::fabs(nz);
    if (az >= ax && az >= ay) return nz > 0.0f ? 4 : 5;
    if (ax >= ay)             return nx > 0.0f ? 0 : 1;
    return ny > 0.0f ? 2 : 3;
}

// How far off its surface a fog light stands, and the furthest it looks for air. The map's
// sight test calls a point ON a wall's line blocked, so a light left on its panel lit no
// air. Ultra's relief (relief.csv) sinks a panel up to 12 units behind its line, so the
// first step is not always enough.
static const float RB_FOG_LIGHT_STEP     = 4.0f;
static const float RB_FOG_LIGHT_STEP_MAX = 20.0f;

// Where the light of a surface centred at c and facing n stands: the first step along n that
// air(point) says is in a room, or one step when none is.
template <class Air>
static inline void FogLightStand(const float c[3], const float n[3], Air air, float out[3])
{
    const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    const float k   = len > 0.0f ? 1.0f / len : 0.0f;
    auto at = [&](float off) { for (int i = 0; i < 3; i++) out[i] = c[i] + n[i] * k * off; };
    for (float off = RB_FOG_LIGHT_STEP; off <= RB_FOG_LIGHT_STEP_MAX; off += RB_FOG_LIGHT_STEP)
    {
        at(off);
        if (air(out))
            return;
    }
    at(RB_FOG_LIGHT_STEP);
}

#endif
