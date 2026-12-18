// hdpack_mip_test.cpp — the baker's mip step (hdpack_mip.h): each level's colour and size.
//
// A wrong average here would bake every smaller mip of every HD picture too dark or the wrong
// hue, and nothing else would notice: the pack still parses and the loader still accepts it.
#include <cstdio>

#include "../hdpack_mip.h"
#include "check_util.h"

namespace {

// The test runs every row in order on this thread; the baker spreads them over threads.
void serialRows(int rows, auto fn) { for (int r = 0; r < rows; r++) fn(r); }

Rgba flat(int w, int h, unsigned char r, unsigned char g, unsigned char b)
{
    Rgba img{ w, h, std::vector<unsigned char>((size_t)w * h * 4) };
    for (size_t i = 0; i < img.px.size(); i += 4)
    {
        img.px[i] = r; img.px[i + 1] = g; img.px[i + 2] = b; img.px[i + 3] = 255;
    }
    return img;
}

Rgba halveSerial(const Rgba& s, bool srgb)
{
    return halve(s, srgb, [](int rows, auto fn) { serialRows(rows, fn); });
}

// Is every texel of img exactly (r, g, b, 255)?
bool allTexels(const Rgba& img, unsigned char r, unsigned char g, unsigned char b)
{
    for (size_t i = 0; i < img.px.size(); i += 4)
        if (img.px[i] != r || img.px[i + 1] != g || img.px[i + 2] != b || img.px[i + 3] != 255)
            return false;
    return true;
}

}  // namespace

int main()
{
    // Every sRGB byte survives the trip to linear light and back, or a flat sRGB picture
    // would drift a step per level.
    int roundTripMisses = 0;
    for (int v = 0; v < 256; v++)
        if (linearToSrgb(srgbToLinear(v)) != v) roundTripMisses++;
    check_eq_int(roundTripMisses, 0, "every sRGB byte round-trips through linear light");

    // A flat colour stays that colour, in both the sRGB and the plain average.
    for (bool srgb : { true, false })
    {
        const Rgba d = halveSerial(flat(8, 8, 200, 90, 17), srgb);
        check(d.w == 4 && d.h == 4, "an 8x8 level halves to 4x4");
        check(allTexels(d, 200, 90, 17), "a flat colour stays flat after halving");
    }

    // Odd sizes: 3x5 halves to 1x2, each edge repeating its last row or column, and 1x1
    // stays 1x1.
    {
        const Rgba d = halveSerial(flat(3, 5, 10, 20, 30), true);
        check(d.w == 1 && d.h == 2, "a 3x5 level halves to 1x2");
        check(allTexels(d, 10, 20, 30), "a flat 3x5 stays flat at its odd edges");
        const Rgba one = halveSerial(flat(1, 1, 10, 20, 30), true);
        check(one.w == 1 && one.h == 1, "a 1x1 level stays 1x1");
        check(allTexels(one, 10, 20, 30), "a 1x1 level keeps its colour");
    }

    // The colour that matters: two black and two white texels. Averaged in linear light the
    // result is half brightness, sRGB 188; averaging the sRGB bytes would give 128, visibly
    // darker. The plain (non-colour) average does give 128.
    {
        Rgba checker = flat(2, 2, 0, 0, 0);
        for (int i : { 0, 3 })
            for (int c = 0; c < 3; c++) checker.px[(size_t)i * 4 + c] = 255;
        const Rgba lin = halveSerial(checker, true);
        check_eq_int(lin.px[0], 188, "black and white average to sRGB 188 in linear light");
        check(allTexels(lin, lin.px[0], lin.px[0], lin.px[0]), "the sRGB average is grey");
        const Rgba plain = halveSerial(checker, false);
        check(allTexels(plain, 128, 128, 128), "black and white average to 128 as plain data");
    }

    // Alpha is not carried: the baker stores colour only, so it is always 255.
    {
        Rgba seeThrough = flat(2, 2, 50, 60, 70);
        for (size_t i = 3; i < seeThrough.px.size(); i += 4) seeThrough.px[i] = 0;
        check(halveSerial(seeThrough, true).px[3] == 255, "alpha is written as 255");
    }

    return check_summary("hdpack_mip");
}
