#include "rb_text.h"
#include <math.h>
#include <stdlib.h>

/* DOOM-0206: vendored single-header TrueType glyph rasterizer (menu text). Same
   vendored-stb pattern as rb_image.c/stb_image.h (ADR docs/decisions/0002): the
   IMPLEMENTATION macro + #include live in this one small C TU, so the ~5k-line
   library body is compiled exactly once. stb_truetype.h ships far more internal
   static helpers than the bake-only subset we call (BakeFontBitmap/InitFont/
   GetFontOffsetForIndex/ScaleForPixelHeight/GetFontVMetrics), so the unused rest
   trips -Wunused-function under -Wall; scope-silence just this header, not the
   project's. */
#define STB_TRUETYPE_IMPLEMENTATION
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "stb_truetype.h"
#pragma GCC diagnostic pop

#define RB_FIRST_CHAR RB_TEXT_FIRST_CHAR
#define RB_NUM_CHARS  RB_TEXT_GLYPHS

/* Atlas square size to try, doubling until stbtt_BakeFontBitmap's "crappy packing"
   fits every glyph (it returns <=0 on partial/no fit) and the pad-button icons fit
   under them. 512 comfortably fits both at typical menu px_heights; doubling covers
   unusually large px_height without a per-call size argument in the public API. */
#define RB_ATLAS_START 512
#define RB_ATLAS_MAX   4096

/* Big-endian reads for the sfnt table directory. */
static unsigned rb_be16(const unsigned char* p) { return (unsigned)p[0] << 8 | p[1]; }
static unsigned long rb_be32(const unsigned char* p) {
    return (unsigned long)p[0] << 24 | (unsigned long)p[1] << 16 | (unsigned long)p[2] << 8 | p[3];
}

/* stbtt takes no length and trusts the font's own offsets, so a truncated font is
   read past its end (DOOM-0410). Check that the table directory and every table it
   lists lie inside ttf_len. It bounds the tables, not every offset inside them;
   stbtt is not built for hostile fonts, and the one it bakes is compiled in. */
static int rb_ttf_tables_fit(const unsigned char* ttf, int ttf_len, int offset) {
    if (ttf_len < 12 || offset < 0 || offset > ttf_len - 12) return 0;
    unsigned n = rb_be16(ttf + offset + 4);
    unsigned long dir = (unsigned long)offset + 12, end = dir + 16ul * n;
    if (end > (unsigned long)ttf_len) return 0;
    for (unsigned i = 0; i < n; i++) {
        const unsigned char* rec = ttf + dir + 16ul * i;
        unsigned long toff = rb_be32(rec + 8), tlen = rb_be32(rec + 12);
        if (toff > (unsigned long)ttf_len || tlen > (unsigned long)ttf_len - toff) return 0;
    }
    return 1;
}

/* Distance from (x,y) to the segment (ax,ay)-(bx,by). */
static float rb_seg_dist(float x, float y, float ax, float ay, float bx, float by) {
    float dx = bx - ax, dy = by - ay;
    float t = ((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy);
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    return hypotf(x - (ax + t * dx), y - (ay + t * dy));
}

/* Whether (x,y) is inside an icon. The icon's square runs -1..1 both ways, y down. */
static int rb_icon_covers(int icon, float x, float y) {
    const float pen = 0.10f;           /* half the stroke of the four shapes */
    const float dim = 0.17f, dimtip = 0.72f;               /* the D-pad's cross */
    const float lit = 0.38f, littip = 0.82f, hub = 0.10f;  /* and the lit arm over it */
    float ax = fabsf(x), ay = fabsf(y);

    switch (icon) {
    case RB_ICON_DISC:
    case RB_ICON_PILL_LEFT:
    case RB_ICON_PILL_RIGHT:
        return hypotf(x, y) <= 0.98f;
    case RB_ICON_CROSS:
        return rb_seg_dist(ax, ay, 0.0f, 0.0f, 0.48f, 0.48f) <= pen;
    case RB_ICON_CIRCLE:
        return fabsf(hypotf(x, y) - 0.54f) <= pen;
    case RB_ICON_SQUARE:
        return fabsf((ax > ay ? ax : ay) - 0.47f) <= pen;
    case RB_ICON_TRIANGLE:
        return rb_seg_dist(ax, y, 0.0f, -0.60f, 0.58f, 0.38f) <= pen
            || rb_seg_dist(ax, y, 0.0f, 0.38f, 0.58f, 0.38f) <= pen;
    case RB_ICON_DPAD:
        return (ax <= dim && ay <= dimtip) || (ay <= dim && ax <= dimtip);
    case RB_ICON_DPAD_UP:    return ax <= lit && y <= -hub && y >= -littip;
    case RB_ICON_DPAD_DOWN:  return ax <= lit && y >= hub && y <= littip;
    case RB_ICON_DPAD_LEFT:  return ay <= lit && x <= -hub && x >= -littip;
    case RB_ICON_DPAD_RIGHT: return ay <= lit && x >= hub && x <= littip;
    }
    return 0;
}

/* Draw one icon into its box in the atlas: each texel's coverage, from a 4x4 grid. */
static void rb_icon_draw(unsigned char* pixels, int atlas_w, const rb_glyph_t* box, int icon) {
    const int side = box->y1 - box->y0;
    const int from = icon == RB_ICON_PILL_RIGHT ? side / 2 : 0;     /* its column of the disc */

    for (int py = box->y0; py < box->y1; py++)
        for (int px = box->x0; px < box->x1; px++) {
            int hits = 0;
            for (int s = 0; s < 16; s++) {
                float x = (float)(px - box->x0 + from) + ((float)(s % 4) + 0.5f) / 4.0f;
                float y = (float)(py - box->y0) + ((float)(s / 4) + 0.5f) / 4.0f;
                hits += rb_icon_covers(icon, x * 2.0f / (float)side - 1.0f, y * 2.0f / (float)side - 1.0f);
            }
            pixels[(size_t)py * (size_t)atlas_w + (size_t)px] = (unsigned char)(hits * 255 / 16);
        }
}

/* Place the icons in the rows from 'top' down, one clear texel round each. Returns 0 when they
   do not fit an atlas 'size' square. */
static int rb_icons_place(rb_glyph_t* icons, int px_height, int size, int top) {
    const int side = px_height * 2;
    int x = 1, y = top + 1;

    for (int i = 0; i < RB_ICON_COUNT; i++) {
        const int w = i == RB_ICON_PILL_LEFT || i == RB_ICON_PILL_RIGHT ? px_height : side;
        if (x + w + 1 > size) { x = 1; y += side + 1; }
        if (x + w + 1 > size || y + side + 1 > size) return 0;
        icons[i].x0 = (unsigned short)x;
        icons[i].y0 = (unsigned short)y;
        icons[i].x1 = (unsigned short)(x + w);
        icons[i].y1 = (unsigned short)(y + side);
        x += w + 1;
    }
    return 1;
}

int rb_text_bake(const unsigned char* ttf, int ttf_len, int px_height, rb_atlas_font_t* out) {
    if (!ttf || ttf_len < 12 || px_height <= 0 || !out) return 0;   /* < an sfnt header */
    /* A collection ("ttcf") header keeps font 0's offset in bytes 12..15, and
       stbtt_GetFontOffsetForIndex reads it with no length to check against. */
    if (ttf_len < 16 && ttf[0] == 't' && ttf[1] == 't' && ttf[2] == 'c' && ttf[3] == 'f')
        return 0;

    int offset = stbtt_GetFontOffsetForIndex(ttf, 0);
    if (offset < 0) return 0;
    if (!rb_ttf_tables_fit(ttf, ttf_len, offset)) return 0;

    stbtt_fontinfo info;
    if (!stbtt_InitFont(&info, ttf, offset)) return 0;

    stbtt_bakedchar chardata[RB_NUM_CHARS];
    rb_glyph_t icons[RB_ICON_COUNT] = {{0}};
    unsigned char* pixels = NULL;
    int size = 0;
    for (size = RB_ATLAS_START; size <= RB_ATLAS_MAX; size *= 2) {
        pixels = (unsigned char*)malloc((size_t)size * (size_t)size);
        if (!pixels) return 0;                                       /* OOM: never crash */
        int r = stbtt_BakeFontBitmap(ttf, offset, (float)px_height, pixels, size, size,
                                      RB_FIRST_CHAR, RB_NUM_CHARS, chardata);
        /* r is the first row under the glyphs */
        if (r > 0 && rb_icons_place(icons, px_height, size, r)) break;
        free(pixels);
        pixels = NULL;
    }
    if (!pixels) return 0;   /* didn't fit even at RB_ATLAS_MAX */

    out->pixels = pixels;
    out->w = size;
    out->h = size;
    out->px_height = px_height;
    for (int i = 0; i < RB_ICON_COUNT; i++) {
        out->icons[i] = icons[i];
        rb_icon_draw(pixels, size, &icons[i], i);
    }
    for (int i = 0; i < RB_NUM_CHARS; i++) {
        out->glyphs[i].x0 = chardata[i].x0;
        out->glyphs[i].y0 = chardata[i].y0;
        out->glyphs[i].x1 = chardata[i].x1;
        out->glyphs[i].y1 = chardata[i].y1;
        out->glyphs[i].xoff = chardata[i].xoff;
        out->glyphs[i].yoff = chardata[i].yoff;
        out->glyphs[i].xadvance = chardata[i].xadvance;
    }

    float scale = stbtt_ScaleForPixelHeight(&info, (float)px_height);
    int ascent, descent, line_gap;
    stbtt_GetFontVMetrics(&info, &ascent, &descent, &line_gap);
    out->ascent   = (int)(ascent   * scale);
    out->descent  = (int)(descent  * scale);
    out->line_gap = (int)(line_gap * scale);
    return 1;
}

void rb_text_free_font(rb_atlas_font_t* f) {
    if (f && f->pixels) { free(f->pixels); f->pixels = NULL; }
}

float rb_text_measure(const rb_atlas_font_t* f, const char* s) {
    if (!f || !s) return 0.0f;
    float w = 0.0f;
    for (const unsigned char* p = (const unsigned char*)s; *p; p++) {
        int idx = (int)*p - RB_FIRST_CHAR;
        if (idx >= 0 && idx < RB_NUM_CHARS) w += f->glyphs[idx].xadvance;
    }
    return w;
}
