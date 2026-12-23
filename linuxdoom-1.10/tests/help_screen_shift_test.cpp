// help_screen_shift_test.cpp -- C164 (2026-12-17 review): the help screens are
// not lifted by the HUD-safe menu shift.
//
// M_ClassicMenuShift (m_menu.c) slides a classic menu up out of the status-bar
// band (DOOM-0206 INV-2). ReadDef1/ReadDef2 draw a fullscreen picture over that
// band, so there is no bar to keep clear, and shifting them lifted the help
// screen's skull up to 35 px off its place in a level. The function is static
// and reads currentMenu and gamestate, so this scrapes its body for the
// exemption, as classic_menu_test.cpp does for the menu tables.
//
// Build/run: `make test` (from linuxdoom-1.10/). No WAD, no GPU.
#include <regex>
#include <string>

#include "check_util.h"
#include "scrape_util.h"

#ifndef DOOM_TESTS_ROOT
#define DOOM_TESTS_ROOT "."
#endif

int main()
{
    const std::string src =
        scrape_strip_code(scrape_read(std::string(DOOM_TESTS_ROOT) + "/m_menu.c"));
    std::string body;
    check(scrape_body_of(src, "M_ClassicMenuShift", &body), "m_menu.c defines M_ClassicMenuShift");

    const std::regex exempt(
        "if\\s*\\(\\s*currentMenu\\s*==\\s*&\\s*ReadDef1\\s*\\|\\|"
        "\\s*currentMenu\\s*==\\s*&\\s*ReadDef2\\s*\\)\\s*return\\s+0\\s*;");
    std::smatch m;
    const bool found = std::regex_search(body, m, exempt);
    check(found, "M_ClassicMenuShift returns 0 for the help screens ReadDef1 and ReadDef2");

    // The exemption must come before the shift is worked out, or it is dead.
    check(found && (size_t)m.position(0) < body.find("bottom ="),
          "the help-screen exemption runs before the shift is computed");

    // DOOM-0826: F1 opens the first help page in every game. ReadDef2 shows the
    // credits in The Ultimate DOOM, so F1 must not start there.
    std::string responder;
    check(scrape_body_of(src, "M_Responder", &responder), "m_menu.c defines M_Responder");
    const size_t f1 = responder.find("case KEY_F1:");
    const size_t f2 = responder.find("case KEY_F2:");
    check(f1 != std::string::npos && f2 != std::string::npos && f1 < f2,
          "M_Responder handles KEY_F1 before KEY_F2");
    if (f1 != std::string::npos && f2 != std::string::npos && f1 < f2)
    {
        const std::string help = responder.substr(f1, f2 - f1);
        check(help.find("ReadDef1") != std::string::npos
              && help.find("ReadDef2") == std::string::npos,
              "F1 opens ReadDef1, the help page, in every game");
    }

    return check_summary("help_screen_shift");
}
