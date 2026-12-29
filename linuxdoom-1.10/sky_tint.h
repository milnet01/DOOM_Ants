// sky_tint.h — DOOM-0509: the colour a level's sky gives its air and its light.
//
// The traced view's fog, the light a surface gets from the sky, and the mist below the
// horizon all take one colour per level, worked out here from the level's own sky art: a
// red hell sky gives red air, and an overcast one leaves the air white.
//
// Apart from the engine so a test can reach it; RB_BuildLevelMesh (r_mesh.c) calls it.
#ifndef SKY_TINT_H
#define SKY_TINT_H

#include <math.h>

// The rows that show above the horizon: the sky pins its row 100 there (sky_panorama.glsl).
#define RB_SKY_TINT_ROWS     100
// How far the tint goes from white to the sky's own hue. At 1 a pure red sky would take all
// green and blue out of the air, and everything seen through it would read as one colour.
// 0.70 gives id's red skies about the red the hell levels' fog already had.
#define RB_SKY_TINT_STRENGTH 0.70f
// Red with equal green and blue left in it reads as pink, so a sky whose strongest colour is
// red also loses this share of its blue, in step with how strongly coloured it is.
#define RB_SKY_TINT_WARMTH   0.12f

static inline float RB_SkyTintLinear(unsigned char srgb)
{
    const float c = (float)srgb / 255.0f;
    return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f);
}

// out = the tint, linear, its largest channel exactly 1. pix holds w*h palette indices, rows
// top down. A sky with no colour of its own, or no texels, or all black, gives white.
static inline void RB_SkyTint(const unsigned char* pix, int w, int h,
                              const unsigned char* playpal, float out[3])
{
    float lin[256][3], sum[3] = { 0.0f, 0.0f, 0.0f }, top;
    int   i, c;
    const int rows = h < RB_SKY_TINT_ROWS ? h : RB_SKY_TINT_ROWS;

    for (i = 0; i < 256; i++)
        for (c = 0; c < 3; c++)
            lin[i][c] = RB_SkyTintLinear(playpal[i * 3 + c]);
    for (i = 0; i < w * rows; i++)
        for (c = 0; c < 3; c++)
            sum[c] += lin[pix[i]][c];

    top = sum[0] > sum[1] ? sum[0] : sum[1];
    top = top > sum[2] ? top : sum[2];
    for (c = 0; c < 3; c++)
        out[c] = top > 0.0f ? 1.0f - RB_SKY_TINT_STRENGTH * (1.0f - sum[c] / top) : 1.0f;
    if (top > 0.0f && sum[0] >= top)
        out[2] *= 1.0f - RB_SKY_TINT_WARMTH * (1.0f - sum[2] / top);
}

#endif // SKY_TINT_H
