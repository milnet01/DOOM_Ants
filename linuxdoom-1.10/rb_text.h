#ifndef RB_TEXT_H
#define RB_TEXT_H
#ifdef __cplusplus
extern "C" {
#endif

/* Atlas uv rect (pixels) + placement for one baked glyph. Field-for-field the
   same shape as stb_truetype's stbtt_bakedchar, kept as our own type so callers
   (and the later GPU text pipeline) never need to see stb_truetype.h. */
typedef struct { unsigned short x0,y0,x1,y1; float xoff,yoff,xadvance; } rb_glyph_t;

/* The baked range: printable ASCII from RB_TEXT_FIRST_CHAR, RB_TEXT_GLYPHS of them (32..127). */
#define RB_TEXT_FIRST_CHAR 32
#define RB_TEXT_GLYPHS     96

/* DOOM-0803: the pad-button shapes baked beside the letters, white like them, so a quad's
   colour tints them. Each is a square twice the glyph height, but a pill end is half as wide.
   They are our own drawings of plain geometry. */
typedef enum {
    RB_ICON_DISC,                               /* what a face button is drawn on */
    RB_ICON_PILL_LEFT, RB_ICON_PILL_RIGHT,      /* half discs: a pill's two ends */
    RB_ICON_CROSS, RB_ICON_CIRCLE, RB_ICON_SQUARE, RB_ICON_TRIANGLE,
    RB_ICON_DPAD,                               /* the whole D-pad */
    RB_ICON_DPAD_UP, RB_ICON_DPAD_DOWN, RB_ICON_DPAD_LEFT, RB_ICON_DPAD_RIGHT,  /* one arm, lit: bigger than the cross's */
    RB_ICON_COUNT
} rb_icon_t;

/* R8 (single-channel) atlas bitmap + metrics for that range. */
typedef struct {
    unsigned char* pixels;   /* w*h bytes, R8; caller frees via rb_text_free_font */
    int w, h;
    rb_glyph_t glyphs[RB_TEXT_GLYPHS];
    rb_glyph_t icons[RB_ICON_COUNT];    /* only x0..y1 are set */
    int px_height;
    int ascent, descent, line_gap;
} rb_atlas_font_t;

/* Bakes 'ttf' (raw .ttf/.otf bytes, ttf_len long) at px_height into out. 1 ok / 0 fail
   (bad font data, zero/negative px_height, or OOM -- never crashes). On success,
   out->pixels is heap-allocated; free it with rb_text_free_font. */
int  rb_text_bake(const unsigned char* ttf, int ttf_len, int px_height, rb_atlas_font_t* out);
void rb_text_free_font(rb_atlas_font_t* f);

/* Pixel width of 's' at f's baked size (sum of each character's xadvance). */
float rb_text_measure(const rb_atlas_font_t* f, const char* s);

#ifdef __cplusplus
}
#endif
#endif
