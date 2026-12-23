#ifndef MENU_TEXT_H
#define MENU_TEXT_H
#include "rb_text.h"
#ifdef __cplusplus
extern "C" {
#endif

/* DOOM-0211: the crisp menu's draw queue, shared by every presenter (Vulkan
   today; SDL under Classic). m_menu.c queues through the rb_text_* / rb_menu_*
   / rb_display_* entry points defined in menu_text.c; a presenter reads the
   lists back and draws them. Positions are display pixels, top-left origin. */

/* One textured quad vertex. The Vulkan vertex input description reads this
   layout field by field, so it must not change. */
typedef struct { float x, y, u, v; unsigned char r, g, b, a; } mt_vertex_t;

/* List capacities in vertices. A frame queuing more drops the tail. */
#define MT_TEXT_CAP   (4096 * 6)   /* up to ~4096 glyphs a frame, 6 verts each */
#define MT_SPRITE_CAP (64 * 6)     /* the skull and logo queue one quad each, the wheel nine */

/* Set by m_menu.c on a frame it queued crisp draws; the presenter resets it
   after drawing. */
extern int rb_menu_text_active;

/* The font's glyph height for a view `height` pixels tall. Every presenter bakes at this size,
   so the menu is laid out the same under Classic as in the 3D tiers. */
static inline int mt_glyph_px(int height)
{
    return height / 45 < 24 ? 24 : height / 45;
}

/* The presenter's half. mt_font is the module's font: the presenter bakes into
   it, uploads the pixels, frees them, then calls mt_set_font_ready. mt_reset
   clears everything a presenter set, and runs when that presenter shuts down. */
rb_atlas_font_t* mt_font(void);
void mt_set_font_ready(int ready);
int  mt_font_ready(void);
void mt_set_cursor(int ready, int w, int h);
void mt_set_logo(int ready, int w, int h);
void mt_set_wheel(int ready);   /* the weapon wheel's picture sheet */
void mt_set_display(int w, int h);
void mt_reset(void);

/* This frame's queued vertices; *n receives the count. */
const mt_vertex_t* mt_text_verts(int* n);
const mt_vertex_t* mt_cursor_verts(int* n);
const mt_vertex_t* mt_logo_verts(int* n);
const mt_vertex_t* mt_wheel_verts(int* n);

/* m_menu.c's half. */
void rb_text_begin(void);           /* empties the queue; call first, once a frame */
int  rb_text_width(const char* s, float scale);
int  rb_text_line_height(float scale);
void rb_text_draw(const char* s, int x, int y, float scale, unsigned rgba);
int  rb_menu_safe_bottom(void);     /* display-pixel Y nothing may draw below */
int  rb_display_width(void);
int  rb_display_height(void);
void rb_menu_fill(int x, int y, int w, int h, unsigned rgba);   /* solid quad */
int  rb_menu_cursor_ready(void);    /* 1 once the skull is baked; else draw the patch */
int  rb_menu_cursor_width(int h);
void rb_menu_draw_cursor(int x, int y, int h);
int  rb_menu_logo_ready(void);      /* 1 once the M_DOOM logo is baked */
int  rb_menu_logo_width(int h);
void rb_menu_draw_logo(int x, int y, int h);
void rb_menu_draw_icon(rb_icon_t icon, int x, int y, int w, int h, unsigned rgba);  /* a pad-button shape */
void rb_menu_fill4(const float xy[8], const unsigned rgba[4]);  /* four corners, a colour each */
int  rb_menu_wheel_ready(void);     /* 1 once the wheel's pictures are baked */
void rb_menu_draw_wheel(float x, float y, float w, float h,
                        float u0, float v0, float u1, float v1, unsigned rgba);
void rb_menu_dim(void);             /* dims the view down to rb_menu_safe_bottom() */

#ifdef __cplusplus
}
#endif
#endif
