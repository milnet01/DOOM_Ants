// iwad_language_test.cpp — DOOM-0764 (R38, C122): French DOOM II sets the
// language however the IWAD was chosen.
//
// IdentifyVersion finds the IWAD three ways: -iwad, the remembered last game,
// and the DOOMWADDIR search. Only the search set language = french, so
// "-iwad doom2f.wad", or a game-select relaunch into it, ran French DOOM II
// with English text and chat keys. D_IwadIsFrench (iwad_detect.h) now decides
// it, and IdentifyVersion calls D_SetLanguageFromIwad on each path; that part
// boots the engine, so it is read from the source.
//
// Build/run: `make test` (from linuxdoom-1.10/).
#include "../iwad_detect.h"
#include "scrape_util.h"

int main()
{
    check(D_IwadIsFrench("doom2f.wad"), "doom2f.wad is French DOOM II");
    check(D_IwadIsFrench("/games/DOOM2F.WAD"), "the test ignores case and the directory");
    check(D_IwadIsFrench("C:\\Games\\doom2f.wad"), "a Windows path is read by its filename");
    check(!D_IwadIsFrench("doom2.wad"), "English DOOM II is not French");
    check(!D_IwadIsFrench("doom2f.wad.bak"), "only the whole filename counts");
    check(!D_IwadIsFrench("/doom2f.wad/doom.wad"), "a directory named doom2f.wad does not count");
    check(!D_IwadIsFrench(nullptr), "no path is not French");

    // D_IwadFamily now shares the filename helper; it still reads the filename.
    check_eq_int(D_IwadFamily("/x/doom2f.wad"), IWAD_DOOM2, "doom2f.wad is still DOOM 2");
    check_eq_int(D_IwadFamily("C:\\x\\DOOM.WAD"), IWAD_DOOM1, "DOOM.WAD is still DOOM 1");

    const std::string src = scrape_strip_code(scrape_read(DOOM_TESTS_ROOT "/d_iwad.c"));
    std::string body;
    if (scrape_body_of(src, "IdentifyVersion", &body))
    {
        const std::string n = [&] { std::string s; for (char c : body) if (!std::isspace((unsigned char)c)) s += c; return s; }();
        check(n.find("D_SetLanguageFromIwad(iwad)") != std::string::npos,
              "the -iwad path sets the language from its IWAD");
        check(n.find("D_SetLanguageFromIwad(last)") != std::string::npos,
              "the remembered-game path sets the language from its IWAD");
        check(n.find("D_SetLanguageFromIwad(iwadpath)") != std::string::npos,
              "the DOOMWADDIR search sets the language from its IWAD");
        check(n.find("language=") == std::string::npos,
              "IdentifyVersion sets the language only through D_SetLanguageFromIwad");
    }
    else
        check(false, "d_iwad.c defines IdentifyVersion");

    std::string helper;
    if (scrape_body_of(src, "D_SetLanguageFromIwad", &helper))
        check(helper.find("D_IwadIsFrench") != std::string::npos && helper.find("french") != std::string::npos,
              "D_SetLanguageFromIwad sets French from D_IwadIsFrench");
    else
        check(false, "d_iwad.c defines D_SetLanguageFromIwad");

    return check_summary("iwad_language_test");
}
