// controls_menu_test.cpp -- DOOM-0803: what the Controls menu draws, and where.
//
// Single TU: m_menu_controls.c draws through menu_text.c's queue, with the real font
// baked as a presenter bakes it, so every quad it queued can be looked at. The frame
// around it is M_DrawCrispMenu's, in short: m_menu.c needs the whole game to link.
//
// Build/run: `make test` (from linuxdoom-1.10/). No WAD or GPU needed.
#define _Static_assert static_assert	// the C file's own checks, in C++'s spelling
#include <algorithm>
#include <string>
#include <vector>

#include "check_util.h"
#include "../rb_text.c"
#include "../menu_text.c"
#include "../controls.c"
#include "../m_menu.h"
#include "../m_menu_local.h"
#define M_StartMessage(text, routine, input) ((void)(routine))	// no game to ask in
#include "../m_menu_controls.c"
#include "../assets/Oxanium-SemiBold.ttf.h"

gamestate_t gamestate = GS_LEVEL;	// the status bar is up
int screenblocks = 10;
float crispScale;
menu_t OptionsDef;
void M_SetupNextMenu(menu_t*) {}
static padstyle_t style;
padstyle_t I_PadStyle(void) { return style; }

struct box { float x0, y0, x1, y1; unsigned rgba; };
static std::vector<box> queued(int from = 0)
{
    int n;
    const mt_vertex_t* v = mt_text_verts(&n);
    std::vector<box> out;
    for (int i = from * 6; i < n; i += 6)
        out.push_back({ v[i].x, v[i].y, v[i + 2].x, v[i + 2].y,
                        (unsigned)v[i].r << 24 | (unsigned)v[i].g << 16 | (unsigned)v[i].b << 8 | v[i].a });
    return out;
}

// Lay the menu out on a w x h display and draw its frame, as M_DrawCrispMenu does.
static crisplayout_t frame(int w, int h)
{
    rb_text_free_font(mt_font());
    mt_reset();
    check(rb_text_bake(oxanium_ttf, (int)oxanium_ttf_len, mt_glyph_px(h), mt_font()) == 1, "the font bakes");
    mt_set_font_ready(1);
    mt_set_display(w, h);
    crispScale = 1.7f;
    if (M_ControlsWidth() > w) crispScale = 1.7f * (float)w / (float)M_ControlsWidth();
    crisplayout_t lay = {};
    lay.dispW = w;
    lay.dispH = h;
    lay.bottom = rb_menu_safe_bottom();
    lay.rowH = lay.rowStride = rb_text_line_height(crispScale);
    lay.rowsTopY = lay.rowH * 3;
    rb_text_begin();
    M_ControlsFrame(&lay);
    return lay;
}

// The quads row i's cells queue, in the pad column.
static std::vector<box> pad_cell(int row, const crisplayout_t& lay)
{
    rb_text_begin();
    M_ControlsCells(row, 0, lay.rowsTopY, &lay);
    std::vector<box> out;
    for (const box& b : queued())
        if (b.x0 >= (float)lay.padX - 1) out.push_back(b);
    return out;
}

// --- a pad with no touchpad --------------------------------------------------------
static void touchpad()
{
    CTL_Reset();
    for (int s = 0; s < NUMPADSTYLES; s++)
    {
        style = (padstyle_t)s;
        const bool has = s == padstyle_ps4 || s == padstyle_ps5;
        const crisplayout_t lay = frame(1920, 1080);
        const std::string at = "style " + std::to_string(s);
        const size_t quads = pad_cell(con_raytracing, lay).size();
        check(has ? quads > 8 : quads == 2,		// "-" and its shadow
              (at + (has ? " draws its touchpad" : " has no touchpad, so the cell reads -")).c_str());
        check_eq_int(ctl_pad[ctl_raytracing][0], pad_touch_right, (at + " keeps the binding").c_str());
    }
}

int main()
{
    touchpad();
    return check_summary("controls_menu");
}
