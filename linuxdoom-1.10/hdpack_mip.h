// hdpack_mip.h — DOOM-0632: how the baker (hdpack.cpp) makes each mip level from the one
// above it. A host-tool header, C++ only; kept apart from hdpack.cpp so
// tests/hdpack_mip_test.cpp can check the colour it produces.
#ifndef HDPACK_MIP_H
#define HDPACK_MIP_H

#include <algorithm>
#include <cmath>
#include <vector>

// An RGBA8 picture, rows top to bottom, four bytes a texel.
struct Rgba { int w, h; std::vector<unsigned char> px; };

// One sRGB byte as linear light, 0 to 1.
inline float srgbToLinear(int v)
{
    const float c = (float)v / 255.0f;
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

// Linear light back to the nearest sRGB byte, clamped to 0..255.
inline unsigned char linearToSrgb(float c)
{
    c = c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
    return (unsigned char)std::lround(std::clamp(c, 0.0f, 1.0f) * 255.0f);
}

// The next mip level: each texel the mean of the 2x2 above it (an odd edge repeats its last
// row or column). sRGB colour is averaged in linear light. Alpha is not used and stays 255.
// runRows(rows, fn) must call fn(row) once for every row in [0, rows), in any order or on any
// thread: rows are independent.
template <typename RunRows> Rgba halve(const Rgba& s, bool srgb, RunRows runRows)
{
    static const std::vector<float> toLin = [] {
        std::vector<float> t(256);
        for (int i = 0; i < 256; i++) t[i] = srgbToLinear(i);
        return t;
    }();

    Rgba d{ std::max(s.w / 2, 1), std::max(s.h / 2, 1), {} };
    d.px.resize((size_t)d.w * d.h * 4);
    runRows(d.h, [&](int y) {
        const int y0 = std::min(y * 2, s.h - 1), y1 = std::min(y * 2 + 1, s.h - 1);
        for (int x = 0; x < d.w; x++)
        {
            const int x0 = std::min(x * 2, s.w - 1), x1 = std::min(x * 2 + 1, s.w - 1);
            const unsigned char* t[4] = { &s.px[((size_t)y0 * s.w + x0) * 4], &s.px[((size_t)y0 * s.w + x1) * 4],
                                          &s.px[((size_t)y1 * s.w + x0) * 4], &s.px[((size_t)y1 * s.w + x1) * 4] };
            unsigned char* o = &d.px[((size_t)y * d.w + x) * 4];
            for (int c = 0; c < 3; c++)
                o[c] = srgb ? linearToSrgb((toLin[t[0][c]] + toLin[t[1][c]] + toLin[t[2][c]] + toLin[t[3][c]]) * 0.25f)
                            : (unsigned char)((t[0][c] + t[1][c] + t[2][c] + t[3][c] + 2) / 4);
            o[3] = 255;
        }
    });
    return d;
}

#endif
