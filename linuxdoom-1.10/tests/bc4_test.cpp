// bc4_test.cpp — DOOM-0632: the baker's BC4 encoder packs a single-channel block faithfully.
//
// Why this exists: every roughness, metal, occlusion and height map in ultra.hdpack goes
// through RB_Bc4Encode. A wrong bit order or endpoint form would ship as subtly wrong art
// that no load-time check can see.
//
// Contract:
//   1. A flat block, a two-value block, and a block of only 0 and 255 decode exactly.
//   2. A wide ramp decodes within half a palette step and a gentle one within 3, and a ramp with exact 0s
//      keeps them exact (the second endpoint form).
//   3. Each pixel's choice lands at that pixel: a block with one odd pixel decodes with the
//      odd value at the same place, for every place.
//   4. Over pseudo-random blocks the encoder's error never exceeds the plain min-max fit's.
//   5. Blocks built by hand from the BC4 layout decode to the values the format defines, and
//      the encoder writes those same bytes for those values: so an error the encoder and
//      decoder share (the 0/255 order, the 3-bit order) still fails.
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <initializer_list>

#include "../rb_bc4.h"
#include "check_util.h"

namespace {

int worst(const uint8_t a[16], const uint8_t b[16])
{
    int w = 0;
    for (int i = 0; i < 16; i++) w = std::max(w, std::abs((int)a[i] - (int)b[i]));
    return w;
}

void roundTrip(const uint8_t px[16], uint8_t out[16])
{
    uint8_t block[8];
    RB_Bc4Encode(px, block);
    RB_Bc4Decode(block, out);
}

// One hand-built block: its bytes and what the format says they decode to. Texel p picks
// choice p % 8; the choices sit 3 bits each from bit 0 of byte 2, texel 0 lowest.
struct SpecBlock { const char* decodes; const char* encodes; uint8_t bytes[8]; uint8_t px[16]; };

// First form (240 > 16): the endpoints, then six steps of 224 / 7 = 32 from 240 down.
// Second form (20 <= 220): the endpoints, four steps of 200 / 5 = 40 from 20 up, then 0, 255.
const SpecBlock kSpec[] = {
    { "a first-form block decodes to the values the format defines",
      "the first-form values encode to the hand-built bytes",
      { 0xF0, 0x10, 0x88, 0xC6, 0xFA, 0x88, 0xC6, 0xFA },
      { 240, 16, 208, 176, 144, 112, 80, 48, 240, 16, 208, 176, 144, 112, 80, 48 } },
    { "a second-form block decodes to the values the format defines, 0 and 255 last",
      "the second-form values encode to the hand-built bytes",
      { 0x14, 0xDC, 0x88, 0xC6, 0xFA, 0x88, 0xC6, 0xFA },
      { 20, 220, 60, 100, 140, 180, 0, 255, 20, 220, 60, 100, 140, 180, 0, 255 } },
};

void specBlocks()
{
    for (const SpecBlock& b : kSpec)
    {
        uint8_t got[16], enc[8];
        RB_Bc4Decode(b.bytes, got);
        check(std::equal(got, got + 16, b.px), b.decodes);
        RB_Bc4Encode(b.px, enc);
        check(std::equal(enc, enc + 8, b.bytes), b.encodes);
    }
    // A flat block: the first legal pair the search meets with no error, every choice 0.
    const uint8_t flat[16] = { 127, 127, 127, 127, 127, 127, 127, 127,
                               127, 127, 127, 127, 127, 127, 127, 127 };
    const uint8_t want[8] = { 127, 125, 0, 0, 0, 0, 0, 0 };
    uint8_t enc[8];
    RB_Bc4Encode(flat, enc);
    check(std::equal(enc, enc + 8, want), "a flat block encodes to its fixed bytes");
}

}  // namespace

int main()
{
    uint8_t px[16], got[16];

    specBlocks();

    for (int v : { 0, 1, 127, 254, 255 })
    {
        for (int i = 0; i < 16; i++) px[i] = (uint8_t)v;
        roundTrip(px, got);
        check_eq_int(worst(px, got), 0, "a flat block decodes exactly");
    }

    for (int i = 0; i < 16; i++) px[i] = (i % 3) ? 40 : 200;
    roundTrip(px, got);
    check_eq_int(worst(px, got), 0, "a two-value block decodes exactly");

    for (int i = 0; i < 16; i++) px[i] = (i & 1) ? 0 : 255;
    roundTrip(px, got);
    check_eq_int(worst(px, got), 0, "a block of only 0 and 255 decodes exactly");

    for (int i = 0; i < 16; i++) px[i] = (uint8_t)(60 + i * 8);   // 60..180
    roundTrip(px, got);
    // The palette steps are (180 - 60) / 7 apart, about 17; 9 is half of one, rounded up.
    check(worst(px, got) <= 9, "a ramp decodes within half a palette step");

    for (int i = 0; i < 16; i++) px[i] = (uint8_t)(100 + i);      // 100..115
    roundTrip(px, got);
    check(worst(px, got) <= 3, "a gentle ramp decodes within 3");

    for (int i = 0; i < 16; i++) px[i] = i < 4 ? 0 : (uint8_t)(120 + i * 2);
    roundTrip(px, got);
    {
        bool zeros = true;
        for (int i = 0; i < 4; i++) zeros = zeros && got[i] == 0;
        check(zeros, "exact zeros beside a ramp stay exact");
        check(worst(px, got) <= 3, "the ramp beside exact zeros decodes within 3");
    }

    for (int at = 0; at < 16; at++)
    {
        for (int i = 0; i < 16; i++) px[i] = i == at ? 220 : 30;
        roundTrip(px, got);
        check_eq_int(worst(px, got), 0, "a single odd pixel decodes at its own place");
    }

    uint32_t seed = 12345;
    bool neverWorse = true;
    for (int n = 0; n < 2000; n++)
    {
        int lo = 255, hi = 0;
        for (int i = 0; i < 16; i++)
        {
            seed = seed * 1664525u + 1013904223u;
            px[i] = (uint8_t)(seed >> 24);
            if (n & 1) px[i] = (uint8_t)(90 + px[i] / 8);   // every other block is low contrast
            lo = std::min(lo, (int)px[i]);
            hi = std::max(hi, (int)px[i]);
        }
        uint8_t block[8];
        RB_Bc4Encode(px, block);
        const long mine = RB_Bc4Fit(px, block[0], block[1], nullptr);
        const long plain = hi > lo ? RB_Bc4Fit(px, hi, lo, nullptr) : 0;
        neverWorse = neverWorse && mine <= plain;
    }
    check(neverWorse, "the search never does worse than the plain min-max fit");

    return check_summary("bc4_test");
}
