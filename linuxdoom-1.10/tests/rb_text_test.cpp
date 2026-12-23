// rb_text_test.cpp — glyph-atlas bake + text measurement (DOOM-0206).
//
// Bakes the BUNDLED Oxanium-SemiBold (assets/Oxanium-SemiBold.ttf, OFL, embedded
// as a C byte array by the Makefile's xxd rule -- the same array r_vulkan.cpp
// bakes at init), so the test exercises the real shipping font and needs nothing
// installed on the host.
//
// A system font is not used because a host without it could only skip, and a
// skip reads as a pass though nothing below ran (DOOM-0243).
//
// Build/run: `make test` (from linuxdoom-1.10/). No WAD or GPU needed.
#include "check_util.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <sys/mman.h>
#include <unistd.h>
#include "../rb_text.c"                     // single-TU: pulls in the stb impl + wrappers.
                                            // (rb_text.h self-guards its decls with extern "C".)
#include "../assets/Oxanium-SemiBold.ttf.h" // generated: oxanium_ttf[] / oxanium_ttf_len

// True when boxes a and b share a texel, or touch: the atlas is sampled with linear
// filtering, so a clear texel must part them.
static bool meet(const rb_glyph_t& a, const rb_glyph_t& b)
{
    return a.x0 <= b.x1 && b.x0 <= a.x1 && a.y0 <= b.y1 && b.y0 <= a.y1;
}

// At one glyph height: every shape's box is inside the atlas, clear of texel (0,0), of
// every letter and of every other shape; it is drawn; and the letters' texels are the
// ones stb_truetype alone bakes.
static void icons_clear(int px)
{
    const std::string at = " at " + std::to_string(px) + " px";
    rb_atlas_font_t f;
    check(rb_text_bake(oxanium_ttf, (int)oxanium_ttf_len, px, &f) == 1, ("bakes" + at).c_str());
    const rb_glyph_t corner = { 0, 0, 0, 0, 0, 0, 0 };
    for (int i = 0; i < RB_ICON_COUNT; i++)
    {
        const rb_glyph_t& box = f.icons[i];
        const std::string what = "shape " + std::to_string(i) + at;
        const bool inside = box.x1 > box.x0 && box.y1 > box.y0 && box.x1 < f.w && box.y1 < f.h;
        check(inside, (what + " is inside the atlas").c_str());
        if (!inside) continue;
        check_eq_int(box.y1 - box.y0, px * 2, (what + " is twice the glyph height").c_str());
        check(!meet(box, corner), (what + " is clear of the solid corner texel").c_str());
        for (int g = 0; g < RB_TEXT_GLYPHS; g++)
            if (f.glyphs[g].x1 > f.glyphs[g].x0)	// a space has no box
                check(!meet(box, f.glyphs[g]), (what + " is clear of glyph " + std::to_string(g)).c_str());
        for (int j = 0; j < i; j++)
            check(!meet(box, f.icons[j]), (what + " is clear of shape " + std::to_string(j)).c_str());
        long sum = 0, solid = 0;
        for (int y = box.y0; y < box.y1; y++)
            for (int x = box.x0; x < box.x1; x++)
            {
                sum += f.pixels[y * f.w + x];
                solid += f.pixels[y * f.w + x] == 255;
            }
        check(sum > 0 && solid > 0, (what + " is drawn").c_str());
    }

    // The lit D-pad arm is clearly bigger than a dim one: the share of the box the two
    // shapes cover, the cross's four arms being alike.
    auto covered = [&](int i) {
        const rb_glyph_t& box = f.icons[i];
        long sum = 0;
        for (int y = box.y0; y < box.y1; y++)
            for (int x = box.x0; x < box.x1; x++) sum += f.pixels[y * f.w + x];
        return (double)sum / (255.0 * (box.x1 - box.x0) * (box.y1 - box.y0));
    };
    for (int arm : { RB_ICON_DPAD_UP, RB_ICON_DPAD_DOWN, RB_ICON_DPAD_LEFT, RB_ICON_DPAD_RIGHT })
        check(covered(arm) > 1.5 * covered(RB_ICON_DPAD) / 4, ("a lit D-pad arm outweighs a dim one" + at).c_str());

    std::vector<unsigned char> plain((size_t)f.w * f.h);
    stbtt_bakedchar chars[RB_TEXT_GLYPHS];
    stbtt_BakeFontBitmap(oxanium_ttf, stbtt_GetFontOffsetForIndex(oxanium_ttf, 0), (float)px, plain.data(),
                         f.w, f.h, RB_TEXT_FIRST_CHAR, RB_TEXT_GLYPHS, chars);
    bool same = true;
    for (const rb_glyph_t& g : f.glyphs)
        for (int y = g.y0; y < g.y1; y++)
            for (int x = g.x0; x < g.x1; x++)
                same = same && plain[(size_t)y * f.w + x] == f.pixels[y * f.w + x];
    check(same, ("INV-10: the letters are unchanged by the shapes" + at).c_str());
    std::printf("  [%dpx]  shapes in a %dx%d atlas\n", px, f.w, f.h);
    rb_text_free_font(&f);
}

int main()
{
    // Null input must fail cleanly rather than crash.
    rb_atlas_font_t bad;
    int badrc = rb_text_bake(NULL, 0, 48, &bad);
    check(badrc == 0, "bake with a NULL font buffer fails cleanly");

    // DOOM-0410: the length is honoured. A font cut short keeps a valid header and
    // table directory, so only the length can tell the bake that its tables run off
    // the end -- stbtt itself would read past it.
    rb_atlas_font_t cut;
    check(rb_text_bake(oxanium_ttf, 1000, 48, &cut) == 0,
          "a truncated font is refused, not read past its end");
    check(rb_text_bake(oxanium_ttf, 8, 48, &cut) == 0,
          "a buffer shorter than an sfnt header is refused");

    // A font COLLECTION header ("ttcf") keeps font 0's offset in bytes 12..15, which
    // stbtt_GetFontOffsetForIndex reads with no length, so a 12-byte one is 4 short.
    // The 12 bytes end exactly at a PROT_NONE page: reading past them faults, which
    // is what makes the over-read visible here without a sanitizer.
    {
        const long pg = sysconf(_SC_PAGESIZE);
        unsigned char* m = (unsigned char*)mmap(NULL, (size_t)pg * 2, PROT_READ | PROT_WRITE,
                                                MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        check(m != MAP_FAILED && mprotect(m + pg, (size_t)pg, PROT_NONE) == 0,
              "guard page for the collection-header case is set up");
        if (m != MAP_FAILED)
        {
            static const unsigned char ttc[12] = { 't','t','c','f', 0,1,0,0, 0,0,0,1 };
            unsigned char* p = m + pg - sizeof ttc;
            memcpy(p, ttc, sizeof ttc);
            check(rb_text_bake(p, (int)sizeof ttc, 48, &cut) == 0,
                  "a 12-byte font-collection header is refused, not read past its end");
            munmap(m, (size_t)pg * 2);
        }
    }

    // --- the real bake, at the menu's working size ---------------------------------
    rb_atlas_font_t font;
    int rc = rb_text_bake(oxanium_ttf, (int)oxanium_ttf_len, 48, &font);
    check(rc == 1, "bundled Oxanium bakes at 48px");
    if (rc != 1)
        return check_summary("rb_text");   // nothing below is meaningful without a font

    check(font.w > 0 && font.h > 0, "atlas has a non-zero size");
    check_eq_int(font.px_height, 48, "baked px_height is the requested size");

    bool boundsOk = true;
    for (int i = 0; i < RB_TEXT_GLYPHS; i++)
        if (font.glyphs[i].x1 < font.glyphs[i].x0 || font.glyphs[i].y1 < font.glyphs[i].y0)
            boundsOk = false;
    check(boundsOk, "every glyph rect is well-formed (x1>=x0, y1>=y0)");

    // Vertical metrics drive menu baseline placement. Untested before the audit: a
    // sign or scale error here misplaces every line of text and only shows up by eye.
    check(font.ascent > 0, "ascent is above the baseline (positive)");
    check(font.descent < 0, "descent is below the baseline (negative)");
    check(font.ascent - font.descent > 0, "ascent-to-descent is a positive line height");
    check(font.line_gap >= 0, "line gap is non-negative");

    // rb_text_measure sums the same xadvance floats in the same order, so this is
    // exact -- no tolerance. A tolerance here would mask an off-by-one glyph index
    // whose neighbour happens to be a similar width.
    float measured = rb_text_measure(&font, "AB");
    float expect   = font.glyphs['A' - 32].xadvance + font.glyphs['B' - 32].xadvance;
    check(measured == expect, "measure(\"AB\") is exactly the sum of both advances");
    check(rb_text_measure(NULL, "AB") == 0.0f, "measure with a NULL font returns 0");
    check(rb_text_measure(&font, NULL) == 0.0f, "measure with a NULL string returns 0");

    // Bytes outside the baked range index no glyph: below 32 the index is negative,
    // from 0x80 up it runs past glyphs[]. Each must add nothing. 0x7F (DEL) is the
    // last baked glyph, so it counts.
    check(rb_text_measure(&font, "\x01\x1F\x80\xFF") == 0.0f,
          "bytes below 32 and from 0x80 up measure 0");
    check(rb_text_measure(&font, "A\x01\x80\xFF" "B") == expect,
          "out-of-range bytes between glyphs add nothing");
    check(rb_text_measure(&font, "\x7F") == font.glyphs[RB_TEXT_GLYPHS - 1].xadvance,
          "0x7F, the last baked glyph, adds its advance");

    std::printf("  [48px]  atlas=%dx%d ascent=%d descent=%d line_gap=%d\n",
                font.w, font.h, font.ascent, font.descent, font.line_gap);
    rb_text_free_font(&font);
    check(font.pixels == NULL, "freeing the font clears its pixel pointer");

    // --- the pad-button shapes (DOOM-0803 INV-10) ------------------------------------
    for (int px : { 24, 48, 96 })	// the menu's smallest glyph, 4K's, and 8K's
        icons_clear(px);

    // --- the atlas-doubling retry ---------------------------------------------------
    // 96 glyphs at 48px fit the initial RB_ATLAS_START (512) square. At 96px they do
    // not, so the bake must double to 1024 and retry rather than fail. That retry loop
    // had no coverage before the audit.
    rb_atlas_font_t big;
    int bigrc = rb_text_bake(oxanium_ttf, (int)oxanium_ttf_len, 96, &big);
    check(bigrc == 1, "a size that overflows the first atlas still bakes");
    if (bigrc == 1)
    {
        check(big.w > RB_ATLAS_START, "atlas doubled past RB_ATLAS_START to fit 96px glyphs");
        std::printf("  [96px]  atlas=%dx%d (started at %d)\n", big.w, big.h, RB_ATLAS_START);
        rb_text_free_font(&big);
    }

    return check_summary("rb_text");
}
