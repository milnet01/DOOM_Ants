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

// --- the widest pair of buttons fits (the text shrinks to make room) ----------------
static void widest_pair()
{
    int from;
    for (int s = 0; s < NUMPADSTYLES; s++)
        for (int w : { 1066, 1280, 1440, 1920 })
        {
            style = (padstyle_t)s;
            const crisplayout_t lay = frame(w, w * 9 / 16);
            float right = 0;
            for (int a = 1; a < NUMPADINPUTS; a++)
                for (int b = 1; b < NUMPADINPUTS; b++)
                {
                    if (a == b || CTL_PadReserved(a) || CTL_PadReserved(b)) continue;
                    CTL_Reset();
                    CTL_BindPad(ctl_fire, a, &from);
                    CTL_BindPad(ctl_fire, b, &from);
                    for (const box& q : pad_cell(con_fire, lay)) right = std::max(right, q.x1);
                }
            check(right <= (float)w, ("style " + std::to_string(s) + " at " + std::to_string(w)
                                      + " wide: the widest pair ends at " + std::to_string((int)right)).c_str());
        }
    CTL_Reset();
}

// --- INV-11: a short window -----------------------------------------------------------
static void short_window()
{
    style = padstyle_neutral;
    for (int h = 30; h <= 800; h += 7)
    {
        CTL_CancelWait();
        const crisplayout_t lay = frame(1280, h);
        const std::string at = " in a window " + std::to_string(h) + " tall";
        float lowest = 0, headEnd = 0, hintTop = 1e9f;
        for (const box& q : queued())
        {
            lowest = std::max(lowest, q.y1);
            if (q.rgba == crispHeadCol) headEnd = std::max(headEnd, q.y1);
            if (q.rgba == crispLabelCol) hintTop = std::min(hintTop, q.y0);
        }
        check(lowest <= (float)rb_menu_safe_bottom(), ("INV-11: nothing is on the status bar" + at).c_str());
        check(headEnd <= hintTop, ("the headings and the hint line are apart" + at).c_str());

        const bool rows = lay.bottom - lay.rowsTopY >= lay.rowStride;
        M_ControlsChoose(con_fire);
        check((CTL_WaitingFor() >= 0) == rows, ("Enter waits for an input only where a row shows" + at).c_str());
    }
    frame(1280, 800);
    CTL_CancelWait();
    M_ControlsChoose(con_fire);
    frame(1280, 100);
    check(CTL_WaitingFor() < 0, "a window made too short for a row ends the wait");
    frame(1280, 800);
    check(!queued().empty(), "a window tall enough draws both");
}

// --- the D-pad: on a disc, the full row, its lit arm the brightest thing -------------
static double luminance(unsigned rgba)
{
    double sum = 0;
    const double weight[] = { 0.2126, 0.7152, 0.0722 };
    for (int i = 0; i < 3; i++)
    {
        const double v = ((rgba >> (24 - 8 * i)) & 0xFF) / 255.0;
        sum += weight[i] * (v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4));
    }
    return sum;
}
static double contrast(unsigned a, unsigned b)
{
    const double x = luminance(a) + 0.05, y = luminance(b) + 0.05;
    return x > y ? x / y : y / x;
}

static void dpad()
{
    style = padstyle_ps4;
    const crisplayout_t lay = frame(1920, 1080);
    CTL_Reset();
    const std::vector<box> q = pad_cell(con_nextweapon, lay);	// rim, disc, cross, lit arm
    check_eq_int((long)q.size(), 4, "a D-pad button is a rimmed disc, a cross and the lit arm");
    if (q.size() != 4) return;
    check(q[0].y1 - q[0].y0 >= (float)lay.rowH - 2, "it fills the row's height");
    check_eq_int(q[1].rgba, PAD_DISC_COLOUR, "on the other buttons' dark disc");
    check_eq_int(q[3].rgba, 0xFFFFFFFF, "the lit arm is white");
    check(contrast(q[2].rgba, q[1].rgba) >= 3, "the dim arms show on the disc");
    check(contrast(q[3].rgba, q[2].rgba) >= 3, "the lit arm stands out from the dim ones");
}

int main()
{
    touchpad();
    dpad();
    widest_pair();
    short_window();
    return check_summary("controls_menu");
}
