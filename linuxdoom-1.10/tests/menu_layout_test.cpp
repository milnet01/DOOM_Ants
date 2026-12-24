// menu_layout_test.cpp -- where the menus put their parts (menu_layout.h).
//
// DOOM-0488: the Classic bitmap Options menu is slid up to clear the status bar,
// and its OPTIONS banner has to move with the rows or it covers the first one.
// DOOM-0489: a crisp menu's label must not run into its value or slider on a
// narrow picture, and a picture 1280x800 or wider keeps the columns it had.
//
// Build/run: `make test` (from linuxdoom-1.10/). No WAD or GPU needed.
#include <cstdio>
#include <string>

#include "check_util.h"
#include "scrape_util.h"
#include "../rb_text.c"
#include "../menu_text.c"
#include "../menu_layout.h"
#include "../assets/Oxanium-SemiBold.ttf.h"

gamestate_t gamestate = GS_LEVEL;
int screenblocks = 10;

static const float scale = 1.7f;	// CRISP_SCALE

static const int bannerH = 15;	// M_OPTTTL, in both IWADs

// --- DOOM-0488: the banner ends above the first row, or is left out ----------------
static void banner()
{
    check_eq_int(MenuBannerY(OPTIONS_ROWS_Y), OPTIONS_BANNER_Y,
                 "an unshifted menu keeps the banner where it was");
    for (int rowsY = 0; rowsY <= OPTIONS_ROWS_Y; rowsY++)
    {
        const int y = MenuBannerY(rowsY);
        if (y >= 0 && y + bannerH > rowsY)
            check(false, ("rows at " + std::to_string(rowsY) + ": the banner at "
                          + std::to_string(y) + " covers the first row").c_str());
    }
    check(MenuBannerY(22) >= 0, "with one row too many for the band the banner is still drawn");

    const std::string src = scrape_strip_code(scrape_read(DOOM_TESTS_ROOT "/m_menu.c"));
    check(src.find("MenuBannerY(OptionsDef.y)") != std::string::npos,
          "M_DrawOptions places the banner with MenuBannerY");
}

// The widest rows of the crisp value menus. A NULL value is a slider row.
struct row { const char* label; const char* value; };
static const row options[] = { { "Mouse Sensitivity", NULL }, { "Screen Size", NULL },
                               { "Video", "Ultra (no HD art)" }, { "Messages", "Off" } };
static const row video[]   = { { "Traced Corner Shading", "Off" }, { "Traced Frame Pacing", "Even" },
                               { "Renderer", "Ultra (no HD art)" }, { "Brightness", NULL } };
static const row sound[]   = { { "Sound Volume", NULL }, { "Music Volume", NULL } };
static const row developer[] = { { "Capture Screenshot (F12)", "" }, { "Monsters Notice You", "Yes" },
                                 { "RT View", "NEE direct (noisy)" } };

static void bake(int h)
{
    rb_text_free_font(mt_font());
    mt_reset();
    check(rb_text_bake(oxanium_ttf, (int)oxanium_ttf_len, mt_glyph_px(h), mt_font()) == 1, "the font bakes");
    mt_set_font_ready(1);
}

// Place one menu on a w x h picture and check each of its rows. wide: the columns
// must be the ones the picture had before there was anything to fit.
template <int N>
static void place(const char* name, const row (&rows)[N], int w, int h, bool wide)
{
    bake(h);
    int textW = 0, barW = 0, colX, valRightX;
    for (const row& r : rows)
    {
        const int l = rb_text_width(r.label, scale);
        if (!r.value)
            barW = std::max(barW, l);
        else
            textW = std::max(textW, l + rb_text_width(r.value, scale));
    }
    const int rowH = rb_text_line_height(scale);
    const float f = MenuValueColumns(w, textW, barW, MenuColumnGap(rowH), MenuColumnMargin(rowH),
                                     &colX, &valRightX);
    const std::string at = std::string(name) + " at " + std::to_string(w) + "x" + std::to_string(h);

    if (wide)
    {
        check(f == 1.0f, (at + ": the text keeps its size").c_str());
        check_eq_int(colX, w / 4, (at + ": the label column stays").c_str());
        check_eq_int(valRightX, w - w / 4, (at + ": the value column stays").c_str());
    }
    for (const row& r : rows)
    {
        const int end = colX + rb_text_width(r.label, scale * f);
        const int val = valRightX - (r.value ? rb_text_width(r.value, scale * f) : w / 5);
        if (end > val)
            check(false, (at + ": \"" + r.label + "\" ends at " + std::to_string(end)
                          + ", its value starts at " + std::to_string(val)).c_str());
    }
    check(colX >= (int)(MenuColumnMargin(rowH) * f) && valRightX <= w,
          (at + ": the skull and the value stay on the picture").c_str());
}

// --- DOOM-0489: narrow pictures fit, wide ones are untouched -----------------------
static void columns()
{
    static const int narrow[][2] = { { 640, 480 }, { 800, 600 }, { 1024, 768 }, { 1066, 800 } };
    static const int wide[][2]   = { { 1280, 800 }, { 1440, 900 }, { 1920, 1080 },
                                     { 2560, 1440 }, { 3840, 2160 } };

    for (const auto& s : narrow)
    {
        place("Options", options, s[0], s[1], false);
        place("Video", video, s[0], s[1], false);
        place("Sound", sound, s[0], s[1], false);
        place("Developer", developer, s[0], s[1], false);
    }
    for (const auto& s : wide)
    {
        place("Options", options, s[0], s[1], true);
        place("Video", video, s[0], s[1], true);
        place("Sound", sound, s[0], s[1], true);
        place("Developer", developer, s[0], s[1], true);
    }

    const std::string src = scrape_strip_code(scrape_read(DOOM_TESTS_ROOT "/m_menu.c"));
    check(src.find("MenuValueColumns(") != std::string::npos,
          "the crisp menu places its value columns with MenuValueColumns");
}

int main()
{
    banner();
    columns();
    return check_summary("menu_layout");
}
