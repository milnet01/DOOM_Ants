// save_name_test.cpp -- the file each savegame slot lives in (save_name.h).
//
// The writer and every reader share G_SaveGameName, so they cannot disagree with
// each other. What this pins is the name itself: saves already on a player's disk
// are found only while it stays doomsav<slot>.dsg.
#include <cstring>

// d_englsh.h (through dstrings.h) is C: it glues string macros without a space,
// which C++ warns about. The truncation cases below truncate on purpose.
#pragma GCC diagnostic ignored "-Wliteral-suffix"
#pragma GCC diagnostic ignored "-Wformat-truncation"
#include "../save_name.h"
#include "check_util.h"

int main()
{
    char name[256];

    // Every slot the menus offer, '0' to '9'.
    for (char slot = '0'; slot <= '9'; slot++)
    {
        char want[32];
        std::snprintf(want, sizeof want, "doomsav%c.dsg", slot);
        G_FormatSaveGameName(name, sizeof name, slot, 0);
        check(std::strcmp(name, want) == 0, "slot N is saved as doomsavN.dsg");
    }

    // -cdrom moves saves to c:\doomdata, beside the CD install's config.
    G_FormatSaveGameName(name, sizeof name, '3', 1);
    check(std::strcmp(name, "c:\\doomdata\\doomsav3.dsg") == 0,
          "-cdrom saves slot 3 as c:\\doomdata\\doomsav3.dsg");

    // A buffer too small is cut short and still terminated, never overrun.
    char tiny[8];
    std::memset(tiny, 0x7f, sizeof tiny);
    G_FormatSaveGameName(tiny, sizeof tiny, '5', 0);
    check(std::strcmp(tiny, "doomsav") == 0,
          "a short buffer holds the name's start, terminated in its last byte");

    char guarded[6 + 4];
    std::memset(guarded, 0x7f, sizeof guarded);
    G_FormatSaveGameName(guarded, 6, '5', 1);
    check(std::strcmp(guarded, "c:\\do") == 0 && guarded[6] == 0x7f,
          "a -cdrom name into a short buffer writes nothing past its size");

    return check_summary("save_name");
}
