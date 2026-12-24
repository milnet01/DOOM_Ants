// wad_reload_test.cpp — DOOM-0765: the `~` reload file (-file ~name.wad),
// whose lumps W_Reload reads again at each level load.
//
//   R45: W_Reload checks the file still carries an IWAD or PWAD id, as
//        W_AddFile does, and fails with the same message when it does not.
//   C111: a second ~ file is refused. It would take over reloadname, and the
//        first file's lumps (handle -1) would be read out of the second.
//   DOOM-0838: a level load that reread the file rebuilds the wall textures'
//        column offsets, freeing each composite first.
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

    if (get_body("w_wad.c", wad, "W_AddFile", &b))
    {
        const std::string n = nows(b);
        const size_t refuse = n.find("W_RefuseSecondReload(filename);");
        check(refuse != std::string::npos && refuse < n.find("reloadname=filename;"),
              "DOOM-0765 C111: W_AddFile refuses a second ~ file before registering it");
    }
    if (get_body("w_wad.c", wad, "W_RefuseSecondReload", &b))
        check(nows(b).find("if(reloadname)I_Error(") != std::string::npos,
              "DOOM-0765 C111: a ~ file when one is already registered is an I_Error");

    if (get_body("p_setup.c", scrape_strip_comments(slurp("p_setup.c")), "P_SetupLevel", &b))
        check(nows(b).find("if(W_Reload())R_ReloadTextures();") != std::string::npos,
              "DOOM-0838: a level load that reread the ~ file rebuilds the textures");
    if (get_body("r_data.c", scrape_strip_comments(slurp("r_data.c")), "R_ReloadTextures", &b))
        check(nows(b).find("for(i=0;i<numtextures;i++){if(texturecomposite[i])Z_Free(texturecomposite[i]);R_GenerateLookup(i);}") != std::string::npos,
              "DOOM-0838: every texture's composite is freed, then its columns are looked up again");

    return check_summary("wad_reload_test");
}
