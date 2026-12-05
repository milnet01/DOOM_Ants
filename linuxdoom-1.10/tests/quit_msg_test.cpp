// quit_msg_test.cpp -- DOOM-0676: every quit message is its own entry, and the
// random pick in M_QuitDOOM never reaches an empty slot or the debug line.
#include "check_util.h"
#include <cstring>
// dstrings.c is C: its string literals initialise char*, which C++ warns about.
#pragma GCC diagnostic ignored "-Wwrite-strings"
#include "../dstrings.c"

int main()
{
    const char* debugLine = "THIS IS NO MESSAGE!\nPage intentionally left blank.";

    for (int i = 0; i <= NUM_QUITMESSAGES; i++)
        check(endmsg[i] != NULL, "every slot of endmsg holds a message");
    check(endmsg[NUM_QUITMESSAGES] && !std::strcmp(endmsg[NUM_QUITMESSAGES], debugLine),
          "the debug line is the last slot, past the messages a player sees");

    // The pick in M_QuitDOOM, English branch.
    for (int gametic = 0; gametic < 200; gametic++)
    {
        const char* m = endmsg[(gametic % (NUM_QUITMESSAGES - 2)) + 1];
        check(m != NULL, "the quit pick never lands on an empty slot");
        check(m && std::strcmp(m, debugLine) != 0, "the quit pick never shows the debug line");
        check(m && !std::strstr(m, "care.you") && !std::strstr(m, "leaving.fuck"),
              "no two messages are glued into one");
    }
    return check_summary("quit_msg");
}
