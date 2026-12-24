// menu_layout_test.cpp -- where the menus put their parts (menu_layout.h).
//
// DOOM-0488: the Classic bitmap Options menu is slid up to clear the status bar,
// and its OPTIONS banner has to move with the rows or it covers the first one.
//
// Build/run: `make test` (from linuxdoom-1.10/). No WAD or GPU needed.
#include <string>

#include "../menu_layout.h"
#include "check_util.h"
#include "scrape_util.h"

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

int main()
{
    banner();
    return check_summary("menu_layout");
}
