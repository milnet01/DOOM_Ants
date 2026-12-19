// cdrom_flag_test.cpp — DOOM-0764 (C127): -cdrom moves the config only on
// Windows.
//
// -cdrom points the config at c:/doomdata/default.cfg, the DOS CD install's
// folder. Off Windows the engine made a directory literally named
// "c:\\doomdata" with mode 0 and then read and saved a config under "c:/",
// which does not exist, so every setting was lost without a word. The switch
// is read during startup, which a unit test cannot run, so this reads
// D_ParseCdromAndTurbo and checks that the move sits in its Windows branch.
//
// Build/run: `make test` (from linuxdoom-1.10/).
#include "scrape_util.h"

int main()
{
    const std::string src = scrape_strip_comments(scrape_read(DOOM_TESTS_ROOT "/d_main.c"));
    std::string body;
    if (!scrape_body_of(src, "D_ParseCdromAndTurbo", &body))
    {
        check(false, "d_main.c defines D_ParseCdromAndTurbo");
        return check_summary("cdrom_flag_test");
    }

    const size_t win = body.find("#ifdef _WIN32");
    const size_t other = body.find("#else", win == std::string::npos ? 0 : win);
    const size_t endif = body.find("#endif", other == std::string::npos ? 0 : other);
    check(win != std::string::npos && other != std::string::npos && endif != std::string::npos,
          "the -cdrom block has a Windows branch and an other-platform branch");

    const size_t move = body.find("strcpy (basedefault,\"c:/doomdata/default.cfg\")");
    check(move != std::string::npos && move > win && move < other,
          "the config moves to c:/doomdata only in the Windows branch");
    check(body.find("strcpy (basedefault", move == std::string::npos ? 0 : move + 1) == std::string::npos,
          "no other branch moves the config");
    check(body.find("mkdir(\"c:\\\\doomdata\",0)") == std::string::npos,
          "no platform makes a mode-0 directory named c:\\doomdata");
    if (other != std::string::npos && endif != std::string::npos)
        check(body.substr(other, endif - other).find("printf") != std::string::npos,
              "off Windows, -cdrom says the config stays where it is");

    return check_summary("cdrom_flag_test");
}
