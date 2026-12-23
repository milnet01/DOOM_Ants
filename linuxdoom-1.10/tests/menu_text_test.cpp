// menu_text_test.cpp — the crisp menu's vertex lists (DOOM-0211, DOOM-0757 T26).
//
// PushQuad's capacity check is the only thing that keeps the menu from writing
// past textVerts, cursorVerts or logoVerts. A quad goes in whole or not at all:
// six vertices, two triangles a0 a1 a2 and a0 a2 a3.
//
// Single TU: PushQuad is static in menu_text.c, so the test calls it directly on
// a buffer of its own, with sentinels past the capacity to catch an overrun.
//
// Build/run: `make test` (from linuxdoom-1.10/). No WAD or GPU needed.
#include "check_util.h"

#include "../rb_text.c"     // rb_text_measure / rb_text_free_font, which menu_text.c calls
#include "../menu_text.c"

// menu_text.c reads these engine globals in rb_menu_safe_bottom.
gamestate_t gamestate = GS_DEMOSCREEN;
int screenblocks = 10;

static bool same_vertex(const mt_vertex_t& v, float x, float y, float u, float w,
                        unsigned char r, unsigned char g, unsigned char b, unsigned char a)
{
    return v.x == x && v.y == y && v.u == u && v.v == w
        && v.r == r && v.g == g && v.b == b && v.a == a;
}

static bool untouched(const mt_vertex_t* list, int from, int to)
{
    for (int i = from; i < to; i++)
        if (!same_vertex(list[i], -1.f, -1.f, -1.f, -1.f, 0xEE, 0xEE, 0xEE, 0xEE))
            return false;
    return true;
}

int main()
{
    // --- mt_glyph_px: a 45th of the view's height, never under 24 --------------------
    check_eq_int(mt_glyph_px(480), 24, "a small view keeps the 24 px floor");
    check_eq_int(mt_glyph_px(1124), 24, "24 px holds up to the last height below 25 * 45");
    check_eq_int(mt_glyph_px(1125), 25, "above the floor the size is height / 45");
    check_eq_int(mt_glyph_px(2160), 48, "4K bakes at 48 px");

    // --- PushQuad at its capacity edge, on a buffer with room past cap ---------------
    const int cap = 12;
    mt_vertex_t buf[cap + 6];
    const mt_vertex_t sentinel = { -1.f, -1.f, -1.f, -1.f, 0xEE, 0xEE, 0xEE, 0xEE };
    for (mt_vertex_t& v : buf) v = sentinel;

    int n = cap - 5;   // five free slots: one short of a quad
    PushQuad(buf, &n, cap, 0, 0, 1, 1, 0, 0, 1, 1, 1, 2, 3, 4);
    check_eq_int(n, cap - 5, "a quad that does not fit (cap-5) leaves the count");
    check(untouched(buf, 0, cap + 6), "a quad that does not fit (cap-5) writes nothing");

    for (mt_vertex_t& v : buf) v = sentinel;
    n = cap;           // full
    PushQuad(buf, &n, cap, 0, 0, 1, 1, 0, 0, 1, 1, 1, 2, 3, 4);
    check_eq_int(n, cap, "a full list keeps its count");
    check(untouched(buf, 0, cap + 6), "a full list writes nothing");

    for (mt_vertex_t& v : buf) v = sentinel;
    n = cap - 6;       // exactly one quad of room
    PushQuad(buf, &n, cap, 10, 20, 40, 60, 0.25f, 0.5f, 0.75f, 1.0f, 0x11, 0x22, 0x33, 0x44);
    check_eq_int(n, cap, "a quad that fits exactly (cap-6) fills the list");
    check(untouched(buf, 0, cap - 6), "the fitting quad writes nothing before its slot");
    check(untouched(buf, cap, cap + 6), "the fitting quad writes nothing past cap");

    // Triangles a0 a1 a2 and a0 a2 a3: a0 top-left, a1 top-right, a2 bottom-right,
    // a3 bottom-left. The presenters draw the list as a plain triangle list.
    const mt_vertex_t* q = buf + cap - 6;
    check(same_vertex(q[0], 10, 20, 0.25f, 0.5f, 0x11, 0x22, 0x33, 0x44), "vertex 0 is a0 (x0,y0)");
    check(same_vertex(q[1], 40, 20, 0.75f, 0.5f, 0x11, 0x22, 0x33, 0x44), "vertex 1 is a1 (x1,y0)");
    check(same_vertex(q[2], 40, 60, 0.75f, 1.0f, 0x11, 0x22, 0x33, 0x44), "vertex 2 is a2 (x1,y1)");
    check(same_vertex(q[3], 10, 20, 0.25f, 0.5f, 0x11, 0x22, 0x33, 0x44), "vertex 3 is a0 again");
    check(same_vertex(q[4], 40, 60, 0.75f, 1.0f, 0x11, 0x22, 0x33, 0x44), "vertex 4 is a2 again");
    check(same_vertex(q[5], 10, 60, 0.25f, 1.0f, 0x11, 0x22, 0x33, 0x44), "vertex 5 is a3 (x0,y1)");

    // --- the real text list fills to MT_TEXT_CAP and then stops ----------------------
    mt_font()->w = mt_font()->h = 64;   // rb_menu_fill reads only the atlas size
    mt_set_font_ready(1);
    rb_text_begin();
    for (int i = 0; i < MT_TEXT_CAP / 6; i++)
        rb_menu_fill(i, 0, 1, 1, 0xFFFFFFFFu);
    int count = 0;
    const mt_vertex_t* text = mt_text_verts(&count);
    check_eq_int(count, MT_TEXT_CAP, "MT_TEXT_CAP/6 fills fill the text list");
    const mt_vertex_t last = text[MT_TEXT_CAP - 1];
    rb_menu_fill(999, 999, 1, 1, 0x00000000u);
    mt_text_verts(&count);
    check_eq_int(count, MT_TEXT_CAP, "a fill on a full text list adds nothing");
    check(same_vertex(text[MT_TEXT_CAP - 1], last.x, last.y, last.u, last.v,
                      last.r, last.g, last.b, last.a),
          "a fill on a full text list leaves its last vertex");
    rb_text_begin();
    mt_text_verts(&count);
    check_eq_int(count, 0, "rb_text_begin empties the text list");

    // --- a pad-button shape (DOOM-0803) queues one quad over its own atlas box ---------
    mt_font()->icons[RB_ICON_CROSS] = { 16, 32, 48, 64, 0, 0, 0 };
    rb_menu_draw_icon(RB_ICON_CROSS, 10, 20, 30, 40, 0x11223344u);
    text = mt_text_verts(&count);
    check_eq_int(count, 6, "a shape queues one quad");
    check(same_vertex(text[0], 10, 20, 0.25f, 0.5f, 0x11, 0x22, 0x33, 0x44)
              && same_vertex(text[2], 40, 60, 0.75f, 1.0f, 0x11, 0x22, 0x33, 0x44),
          "it covers x..x+w, y..y+h, from the shape's box, in the colour asked for");

    return check_summary("menu_text");
}
