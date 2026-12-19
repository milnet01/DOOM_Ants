// startup_banner_test.cpp — DOOM-0764 (D4): the startup banner names the game
// that loaded.
//
// D_LoadSettingsAndWads promotes a registered doom.wad that carries E4M1 to The
// Ultimate DOOM. A banner printed before it read "DOOM Registered Startup" for
// the four-episode game, so D_DoomMain must print it after the WADs load.
// D_DoomMain cannot run in a unit test (it boots the whole engine), so this reads
// its call order from the source.
//
// Build/run: `make test` (from linuxdoom-1.10/).
#include "scrape_util.h"

int main()
{
    const std::string src = scrape_strip_code(scrape_read(DOOM_TESTS_ROOT "/d_main.c"));
    std::string body;
    if (!scrape_body_of(src, "D_DoomMain", &body))
        check(false, "d_main.c defines D_DoomMain");
    else
    {
        const size_t load = scrape_call_pos(body, "D_LoadSettingsAndWads");
        const size_t banner = scrape_call_pos(body, "D_PrintStartupBanner");
        check(load != std::string::npos && banner != std::string::npos,
              "D_DoomMain loads the WADs and prints the banner");
        check(load != std::string::npos && banner != std::string::npos && load < banner,
              "the banner prints after the WADs load, so it names a promoted Ultimate DOOM");
    }

    // The promotion the banner waits for lives in D_LoadSettingsAndWads.
    std::string loadbody;
    if (scrape_body_of(src, "D_LoadSettingsAndWads", &loadbody))
        check(loadbody.find("gamemode = retail") != std::string::npos,
              "D_LoadSettingsAndWads promotes a registered IWAD with episode 4 to retail");
    else
        check(false, "d_main.c defines D_LoadSettingsAndWads");

    return check_summary("startup_banner_test");
}
