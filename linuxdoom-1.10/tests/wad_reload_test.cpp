// wad_reload_test.cpp — DOOM-0765: the `~` reload file (-file ~name.wad),
// whose lumps W_Reload reads again at each level load.
//
//   R45: W_Reload checks the file still carries an IWAD or PWAD id, as
//        W_AddFile does, and fails with the same message when it does not.
//
// W_AddFile and W_Reload need the zone, the system layer and the real lump
// table, so this reads w_wad.c, whitespace ignored. Method as
// review_wiring_test.cpp.
//
// Build/run: `make test` (from linuxdoom-1.10/). No WAD, no GPU.
#include "wiring_util.h"

#include <string>

int main()
{
    const std::string wad = scrape_strip_comments(slurp("w_wad.c"));
    std::string b;

    if (get_body("w_wad.c", wad, "W_Reload", &b))
    {
        const std::string n = nows(b);
        const size_t id = n.find("if(strncmp(header.identification,\"IWAD\",4)&&strncmp(header.identification,\"PWAD\",4))I_Error(\"Wadfile%sdoesn'thaveIWAD\"\"orPWADid\\n\",reloadname);");
        check(id != std::string::npos,
              "DOOM-0765 R45: W_Reload refuses a file with no IWAD or PWAD id, as W_AddFile does");
        check(id == std::string::npos || id < n.find("W_ReadDirectory("),
              "DOOM-0765 R45: the id is checked before the directory is read");
    }

    return check_summary("wad_reload_test");
}
