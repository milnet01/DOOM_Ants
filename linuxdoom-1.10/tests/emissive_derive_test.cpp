// emissive_derive_test.cpp — DOOM-0082 / DOOM-0009 build step 3b.
//
// Proves the per-material emitter derivation (emis::derive_material_le, the exact
// logic r_vulkan.cpp's ComputeMaterialEmissive runs at level load) has the
// STRUCTURAL properties the "switch/button glow" feature needs — without a GPU or a
// running game:
//
//   1. A switch: a small near-fullbright indicator on a big dark plate QUALIFIES as
//      an emitter, in the indicator's colour, with a FAINT radiance. (The reported
//      bug: the old area-average gate drowned the small bright region and the switch
//      cast no light.)
//   2. A uniformly TINTED wall (coloured, but no fullbright texel) is REJECTED, so it
//      cannot flood the room with colour. (The other half of the same root cause.)
//   3. A lamp (large fullbright region) QUALIFIES strongly — regression guard that the
//      new peak gate did not dim the lights that already worked.
//   4. A fully dark tile, and a lone bright speck below the region floor, are REJECTED.
//   5. DOOM-0157: with allowFaint (a sprite_glows collectible), a few-texel glow that
//      the strict gate rejects self-illuminates FAINTLY in its own colour — but a
//      genuinely dark tile still stays dark.
//   6. DOOM-0323: a glowing pickup whose glow stays under kBrightValue in every frame
//      (the armour bonus) lights in its brighter frames and not its dimmest, so the
//      pulse in its artwork survives.
//   7. DOOM-0642: a candle-sized tile casts nothing under the strict gate and casts
//      light through the faint path.
//   8. DOOM-0646: a listed wall the faint path leaves dark casts light when named dim;
//      one that passes the usual test keeps its light.
//   9. Colour is hue-agnostic: a green switch emits green.
//  10. A sub-rect of an atlas is read through its stride and origin.
//  11. A null pixel pointer or a zero-sized tile is REJECTED.
//  12. scripts/pbr_derive.py's four _EMIT_ constants equal the header's, so Ultra's
//      derived glow maps light the same tiles the engine does.
//
// Intensity/threshold *tuning* (how faint is "faint", the exact peak level) is an
// on-HW dial; this test locks the STRUCTURE (who qualifies, and in what colour) that
// tuning must not break.
//
// Build/run: `make test` (from linuxdoom-1.10/). No WAD or GPU needed.
#include "../emissive_derive.h"
#include "check_util.h"
#include "scrape_util.h"

#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

#ifndef DOOM_TESTS_ROOT
#error "DOOM_TESTS_ROOT must be defined (the Makefile passes it)"
#endif

// A 256-entry linear-RGB palette with the handful of indices the tiles below use.
// (derive_material_le takes an already-decoded palette, so no sRGB step here.)
enum { PAL_BLACK = 0, PAL_RED = 1, PAL_GREEN = 2, PAL_WHITE = 3, PAL_MIDRED = 4, PAL_DIMBLUE = 5,
       PAL_BON2A = 6, PAL_BON2D = 7 };
static void build_palette(float pal[256][3])
{
    for (int i = 0; i < 256; i++) { pal[i][0] = pal[i][1] = pal[i][2] = 0.0f; }
    pal[PAL_RED][0]   = 1.0f;                                   // fullbright red  (value 1.0)
    pal[PAL_GREEN][1] = 1.0f;                                   // fullbright green
    pal[PAL_WHITE][0] = pal[PAL_WHITE][1] = pal[PAL_WHITE][2] = 1.0f; // fullbright white
    pal[PAL_MIDRED][0] = 0.6f;                                  // mid red (value 0.6): bright-ish, NOT fullbright
    pal[PAL_DIMBLUE][2] = 0.45f;                                // DOORBLU's brightest blue: under kBrightValue
    pal[PAL_BON2A][1] = 0.227f;                                 // armour bonus eyes, dimmest frame (BON2A0)
    pal[PAL_BON2D][1] = 0.429f;                                 // armour bonus eyes, brightest frame (BON2D0)
}

// Build a contiguous w*h tile filled with `bg`, then paint a `count`-texel block of
// `fg` into the top-left. Returns the palette-index buffer.
static std::vector<uint8_t> make_tile(int w, int h, uint8_t bg, uint8_t fg, int count)
{
    std::vector<uint8_t> t((size_t)w * h, bg);
    for (int i = 0; i < count && i < w * h; i++) t[i] = fg;
    return t;
}

int main()
{
    std::printf("emissive_derive_test (DOOM-0082): peak-region emitter gate\n");

    float pal[256][3];
    build_palette(pal);

    // --- 1. Switch: 64x128 dark plate with a 40-texel fullbright-red indicator ------
    {
        const int w = 64, h = 128;
        auto tile = make_tile(w, h, PAL_BLACK, PAL_RED, 40);
        float le[3] = { -1, -1, -1 };
        bool emitter = emis::derive_material_le(tile.data(), w, 0, 0, w, h, pal, le);
        check(emitter, "switch: small fullbright indicator QUALIFIES as an emitter");
        check(le[0] > 0.0f && le[1] == 0.0f && le[2] == 0.0f,
              "switch: emitted colour is red (hue-correct, no green/blue leak)");
        // Faint: the indicator is 40/8192 of the plate, so Le is a soft glow, well
        // below a full lamp's radiance (checked against the lamp case below).
        check(le[0] < 1.0f, "switch: red radiance is faint (a soft glow, not a lamp)");
        std::printf("  [switch]  Le=(%.3f, %.3f, %.3f)\n", le[0], le[1], le[2]);
    }

    // --- 2. Tinted wall: 64x64 uniformly mid-red, NO fullbright texel ----------------
    {
        const int w = 64, h = 64;
        std::vector<uint8_t> tile((size_t)w * h, PAL_MIDRED);   // every texel mid-red
        float le[3] = { -1, -1, -1 };
        bool emitter = emis::derive_material_le(tile.data(), w, 0, 0, w, h, pal, le);
        check(!emitter, "tinted wall: no near-fullbright region -> REJECTED (no flood)");
        check(le[0] == 0.0f && le[1] == 0.0f && le[2] == 0.0f,
              "tinted wall: Le left at zero");
        std::printf("  [wall]    emitter=%d Le=(%.3f, %.3f, %.3f)\n",
                    (int)emitter, le[0], le[1], le[2]);
    }

    // --- 3. Lamp: 64x64 fully fullbright-white --------------------------------------
    float lampR = 0.0f;
    {
        const int w = 64, h = 64;
        std::vector<uint8_t> tile((size_t)w * h, PAL_WHITE);
        float le[3] = { -1, -1, -1 };
        bool emitter = emis::derive_material_le(tile.data(), w, 0, 0, w, h, pal, le);
        check(emitter, "lamp: large fullbright region QUALIFIES");
        check(le[0] > 1.0f && le[1] > 1.0f && le[2] > 1.0f,
              "lamp: emitted radiance is strong (regression guard: not dimmed)");
        lampR = le[0];
        std::printf("  [lamp]    Le=(%.3f, %.3f, %.3f)\n", le[0], le[1], le[2]);
    }

    // The switch must be strictly fainter than the lamp — the "faint glow" property.
    {
        const int w = 64, h = 128;
        auto tile = make_tile(w, h, PAL_BLACK, PAL_RED, 40);
        float le[3] = { 0, 0, 0 };
        emis::derive_material_le(tile.data(), w, 0, 0, w, h, pal, le);
        check(le[0] < lampR, "switch glow is fainter than a full lamp");
    }

    // --- 4a. Fully dark tile is not a light -----------------------------------------
    {
        const int w = 32, h = 32;
        std::vector<uint8_t> tile((size_t)w * h, PAL_BLACK);
        float le[3] = { -1, -1, -1 };
        bool emitter = emis::derive_material_le(tile.data(), w, 0, 0, w, h, pal, le);
        check(!emitter, "dark tile: REJECTED");
    }

    // --- 4b. A lone speck (below the region floor) is not a light -------------------
    {
        const int w = 64, h = 64;
        auto tile = make_tile(w, h, PAL_BLACK, PAL_RED, 3);   // 3 < kEmitterMinBrightTexels
        float le[3] = { -1, -1, -1 };
        bool emitter = emis::derive_material_le(tile.data(), w, 0, 0, w, h, pal, le);
        check(!emitter, "lone speck (< min bright texels): REJECTED, not an emitter");
    }

    // --- DOOM-0157: glowing collectible (skull eyes) with allowFaint --------------
    // A key skull's green eyes are a few bright texels on an otherwise dark sprite —
    // below the peak gate, so a plain derive yields Le=0 and it stays dark. With
    // allowFaint set (the sprite_glows allow-list), the same speck must self-illuminate
    // faintly, in its own colour, so it reads in a pitch-black room.
    {
        const int w = 40, h = 48;
        auto tile = make_tile(w, h, PAL_BLACK, PAL_GREEN, 4);   // 4 bright green "eye" texels
        float strict[3] = { -1, -1, -1 };
        bool e0 = emis::derive_material_le(tile.data(), w, 0, 0, w, h, pal, strict);
        check(!e0 && strict[1] == 0.0f,
              "skull eyes (strict gate): REJECTED, Le=0 (would stay dark)");

        float faint[3] = { -1, -1, -1 };
        bool e1 = emis::derive_material_le(tile.data(), w, 0, 0, w, h, pal, faint,
                                           /*allowFaint=*/true);
        check(e1, "skull eyes (allowFaint): QUALIFIES so the eyes self-illuminate");
        check(faint[1] > 0.0f && faint[0] == 0.0f && faint[2] == 0.0f,
              "skull eyes (allowFaint): glow is green (hue-correct)");
        check(faint[1] < lampR, "skull eyes (allowFaint): glow is faint, not a lamp");
        std::printf("  [skull]   Le=(%.3f, %.3f, %.3f)\n", faint[0], faint[1], faint[2]);
    }

    // allowFaint must NOT rescue a genuinely dark tile — no bright speck, no glow.
    {
        const int w = 40, h = 48;
        std::vector<uint8_t> tile((size_t)w * h, PAL_BLACK);
        float le[3] = { -1, -1, -1 };
        bool emitter = emis::derive_material_le(tile.data(), w, 0, 0, w, h, pal, le,
                                                /*allowFaint=*/true);
        check(!emitter && le[1] == 0.0f,
              "allowFaint + fully dark: still REJECTED (nothing bright to emit)");
    }

    // --- DOOM-0323: the armour bonus's eyes peak under kBrightValue in every frame --------
    // Measured against PLAYPAL: the four BON2 frames peak at 0.227 to 0.429, so even the
    // faint path summed nothing and the sprite cast no light. A glowing pickup is read
    // again at kDimLightBrightValue. Each frame is its own lump, so the dimmest frame must
    // stay dark and the brightest must light: the pulse is the point.
    {
        const int w = 14, h = 12;
        auto dimF   = make_tile(w, h, PAL_BLACK, PAL_BON2A, 6);
        auto brightF = make_tile(w, h, PAL_BLACK, PAL_BON2D, 6);
        float a[3] = { -1, -1, -1 }, d[3] = { -1, -1, -1 }, s[3] = { -1, -1, -1 };
        const bool ea = emis::derive_glow_sprite_le(dimF.data(), w, 0, 0, w, h, pal, a);
        const bool ed = emis::derive_glow_sprite_le(brightF.data(), w, 0, 0, w, h, pal, d);
        const bool es = emis::derive_material_le(brightF.data(), w, 0, 0, w, h, pal, s, true);
        check(!es, "armour bonus, brightest frame, faint path alone: casts nothing (the defect)");
        check(ed && d[1] > 0.0f && d[0] == 0.0f && d[2] == 0.0f,
              "armour bonus, brightest frame: lights, in green");
        check(!ea && a[1] == 0.0f, "armour bonus, dimmest frame: stays dark, so the eyes pulse");
        std::printf("  [bon2 D]  Le=(%.3f, %.3f, %.3f)\n", d[0], d[1], d[2]);
    }

    // A glowing pickup bright enough for the faint path keeps the Le it had.
    {
        const int w = 40, h = 48;
        auto tile = make_tile(w, h, PAL_BLACK, PAL_GREEN, 4);
        float f[3] = { -1, -1, -1 }, g2[3] = { -1, -1, -1 };
        emis::derive_material_le(tile.data(), w, 0, 0, w, h, pal, f, true);
        emis::derive_glow_sprite_le(tile.data(), w, 0, 0, w, h, pal, g2);
        check(f[0] == g2[0] && f[1] == g2[1] && f[2] == g2[2],
              "skull eyes: the glow-sprite read gives the faint path's Le unchanged");
    }

    // --- DOOM-0642 INV-2: a candle's flame is too small for the peak gate ------------
    // CANDA0 is 16x15 with two near-fullbright texels, so the strict gate gives it no
    // light and a room lit only by candles is black. Through the faint path (r_mesh.c
    // sprite_glows lists the candle and the candelabra) the flame sets its light.
    {
        const int w = 16, h = 15;
        auto tile = make_tile(w, h, PAL_BLACK, PAL_WHITE, 2);
        float strict[3] = { -1, -1, -1 };
        bool e0 = emis::derive_material_le(tile.data(), w, 0, 0, w, h, pal, strict);
        check(!e0 && strict[0] == 0.0f, "candle (strict gate): REJECTED, casts no light");

        float faint[3] = { -1, -1, -1 };
        bool e1 = emis::derive_material_le(tile.data(), w, 0, 0, w, h, pal, faint,
                                           /*allowFaint=*/true);
        check(e1 && faint[0] > 0.0f && faint[1] > 0.0f && faint[2] > 0.0f,
              "candle (allowFaint): the flame casts light");
        std::printf("  [candle]  Le=(%.3f, %.3f, %.3f)\n", faint[0], faint[1], faint[2]);
    }

    // --- DOOM-0646: a listed light too dark for the bright test still casts ----------
    // DOORBLU is 8x128 and its brightest texels have value 0.45. Even the faint path
    // gave it no light. A listed wall is read again at the lower test.
    {
        const int w = 8, h = 128;
        auto tile = make_tile(w, h, PAL_BLACK, PAL_DIMBLUE, 56);
        float faint[3] = { -1, -1, -1 };
        bool e0 = emis::derive_material_le(tile.data(), w, 0, 0, w, h, pal, faint,
                                           /*allowFaint=*/true);
        check(!e0 && faint[2] == 0.0f, "blue key strip (faint path alone): casts no light");

        float le[3] = { -1, -1, -1 };
        bool e1 = emis::derive_listed_wall_le(tile.data(), w, 0, 0, w, h, pal, le, /*dim=*/true);
        check(e1 && le[2] > 0.0f && le[0] == 0.0f && le[1] == 0.0f,
              "blue key strip (listed wall): casts blue light");
        std::printf("  [doorblu] Le=(%.3f, %.3f, %.3f)\n", le[0], le[1], le[2]);

        // A listed wall that passes the usual test is not read again: same light as before.
        auto bright = make_tile(w, h, PAL_BLACK, PAL_MIDRED, 56);
        float a[3], b[3];
        emis::derive_material_le(bright.data(), w, 0, 0, w, h, pal, a, /*allowFaint=*/true);
        emis::derive_listed_wall_le(bright.data(), w, 0, 0, w, h, pal, b, /*dim=*/true);
        check(a[0] == b[0] && a[0] > 0.0f, "listed wall over the usual test: light unchanged");

        // A listed wall not named dim stays dark, as COMPUTE2 does.
        float c[3] = { -1, -1, -1 };
        bool e2 = emis::derive_listed_wall_le(tile.data(), w, 0, 0, w, h, pal, c, /*dim=*/false);
        check(!e2 && c[2] == 0.0f, "dark listed wall not named dim: casts no light");
    }

    // --- Green switch: colour derivation is hue-agnostic -----------------------------
    {
        const int w = 64, h = 128;
        auto tile = make_tile(w, h, PAL_BLACK, PAL_GREEN, 40);
        float le[3] = { -1, -1, -1 };
        bool emitter = emis::derive_material_le(tile.data(), w, 0, 0, w, h, pal, le);
        check(emitter && le[1] > 0.0f && le[0] == 0.0f && le[2] == 0.0f,
              "green switch: emits green (a green button glows green)");
    }

    // --- Sub-rect: derivation respects stride/origin (atlas tile is a sub-rect) ------
    {
        // A 128-wide atlas holding a 16x16 fullbright-white tile at origin (32,8);
        // everything else black. Deriving the sub-rect must see only the tile.
        const int stride = 128, ox = 32, oy = 8, tw = 16, th = 16;
        std::vector<uint8_t> atlas((size_t)stride * 64, PAL_BLACK);
        for (int r = 0; r < th; r++)
            for (int c = 0; c < tw; c++)
                atlas[(size_t)(oy + r) * stride + ox + c] = PAL_WHITE;
        float le[3] = { -1, -1, -1 };
        bool emitter = emis::derive_material_le(atlas.data(), stride, ox, oy, tw, th, pal, le);
        check(emitter && le[0] > 1.0f, "sub-rect tile: stride/origin honoured, tile qualifies");
    }

    // --- Degenerate input: the early-out guard (test audit 2026-07-26) --------------
    // A null pixel pointer or a zero-area tile must return false with Le cleared,
    // not read memory. Reached in production when a material's atlas entry is
    // missing or a patch has a zero dimension.
    {
        float le[3] = { -1, -1, -1 };
        bool emitter = emis::derive_material_le(nullptr, 64, 0, 0, 64, 64, pal, le);
        check(!emitter, "null pixel pointer: REJECTED, no read");
        check(le[0] == 0.0f && le[1] == 0.0f && le[2] == 0.0f, "null pixel pointer: Le cleared");

        std::vector<uint8_t> tile(64, PAL_WHITE);
        float le2[3] = { -1, -1, -1 };
        bool e2 = emis::derive_material_le(tile.data(), 64, 0, 0, 0, 64, pal, le2);
        check(!e2, "zero-width tile: REJECTED");
        float le3[3] = { -1, -1, -1 };
        bool e3 = emis::derive_material_le(tile.data(), 64, 0, 0, 64, 0, pal, le3);
        check(!e3, "zero-height tile: REJECTED");
    }

    // --- 12. The offline derive's copy of the gate ----------------------------------
    {
        const std::string py = scrape_read(DOOM_TESTS_ROOT "/../scripts/pbr_derive.py");
        const struct { const char* name; float want; } mirrored[] = {
            { "_EMIT_PEAK",       emis::kEmitterPeakValue },
            { "_EMIT_MIN_FRAC",   emis::kEmitterMinBrightFrac },
            { "_EMIT_MIN_TEXELS", (float)emis::kEmitterMinBrightTexels },
            { "_EMIT_BRIGHT",     emis::kBrightValue },
        };
        for (const auto& m : mirrored) {
            const std::string head = std::string("\n") + m.name + " = ";
            const size_t at = py.find(head);
            const float got = at == std::string::npos ? -1.0f
                                                      : std::strtof(py.c_str() + at + head.size(), nullptr);
            char what[96];
            std::snprintf(what, sizeof what, "pbr_derive.py's %s equals emissive_derive.h's value", m.name);
            check(std::fabs(got - m.want) < 1e-6f, what);
        }
    }

    return check_summary("emissive_derive");
}
