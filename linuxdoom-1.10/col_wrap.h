// col_wrap.h — DOOM-0481: which texel row the classic column drawers read.
//
// id's R_DrawColumn read dc_source[(frac>>FRACBITS)&127]. The mask assumes
// every column is 128 rows tall, so a shorter wall column was read past its
// end: into the next composite column, or past the patch's post in the lump.
// A wall or sky column now repeats at its texture's real height, the way
// Solid and Ultra already tile it. For a power-of-two height this is exactly
// id's mask, so 128-row textures and masked posts draw as before.
//
// Factored out of r_draw.c so tests/col_wrap_test.cpp can hold the
// arithmetic with no WAD or video (mirrors sprite_cap.h).
#ifndef COL_WRAP_H
#define COL_WRAP_H

#include <stdint.h>

// The texture position of a column's first row, in 16.16, before wrapping.
// iscale is taken unsigned: r_segs.c divides 0xffffffffu by the scale.
static inline int64_t
R_ColumnStartFrac (int texturemid, int yl, int centery, int iscale)
{
    return texturemid + (int64_t)(yl - centery) * (uint32_t)iscale;
}

// f reduced into [0,hf). hf is the column height in 16.16 fixed point.
static inline unsigned R_WrapFrac(int64_t f, unsigned hf)
{
    f %= hf;
    return (unsigned)(f < 0 ? f + hf : f);
}

// One pixel down the column. frac and step are both already in [0,hf), so one
// subtraction keeps frac there; unsigned, because 2*hf can pass INT_MAX.
static inline unsigned R_StepFrac(unsigned frac, unsigned step, unsigned hf)
{
    frac += step;
    return frac >= hf ? frac - hf : frac;
}

// DOOM-0682: the same step for a power-of-two height, where one AND does the
// compare and subtract above. mask is hf-1. Gives R_StepFrac's answer for
// every frac and step in [0,hf), so a drawer may take it whenever hf is a
// power of two.
static inline unsigned R_StepFracPow2(unsigned frac, unsigned step, unsigned mask)
{
    return (frac + step) & mask;
}

static inline int R_FracIsPow2(unsigned hf)
{
    return hf != 0 && (hf & (hf - 1)) == 0;
}

#endif
