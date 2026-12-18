// quit_msg_test.cpp -- DOOM-0676: every quit message is its own entry, and the
// random pick in M_QuitDOOM never reaches an empty slot or the debug line.
#include "check_util.h"
#include <cstring>
// dstrings.c is C: its string literals initialise char*, which C++ warns about.
#pragma GCC diagnostic ignored "-Wwrite-strings"
#include "../dstrings.c"
#include "../quit_msg.h"

int main()
{
    const char* debugLine = "THIS IS NO MESSAGE!\nPage intentionally left blank.";

    for (int i = 0; i <= NUM_QUITMESSAGES; i++)
        check(endmsg[i] != NULL, "every slot of endmsg holds a message");
    check(endmsg[NUM_QUITMESSAGES] && !std::strcmp(endmsg[NUM_QUITMESSAGES], debugLine),
          "the debug line is the last slot, past the messages a player sees");

    // The pick in M_QuitDOOM, English branch: it must reach every player-facing
    // message from endmsg[1] up, and nothing past endmsg[NUM_QUITMESSAGES - 2].
    bool seen[NUM_QUITMESSAGES + 1] = {};
    for (int gametic = 0; gametic < 200; gametic++)
    {
        const int i = M_QuitMessageIndex(1, gametic);
        check(i >= 1 && i <= NUM_QUITMESSAGES - 2, "the English pick stays in endmsg[1..N-2]");
        if (i < 0 || i > NUM_QUITMESSAGES)
            continue;
        seen[i] = true;
        const char* m = endmsg[i];
        check(m != NULL, "the quit pick never lands on an empty slot");
        check(m && std::strcmp(m, debugLine) != 0, "the quit pick never shows the debug line");
        check(m && !std::strstr(m, "care.you") && !std::strstr(m, "leaving.fuck"),
              "no two messages are glued into one");
    }
    for (int i = 1; i <= NUM_QUITMESSAGES - 2; i++)
        check(seen[i], "the English pick reaches every message in its range");

    // Any other language shows endmsg[0], the language-sensitive message.
    check_eq_int(M_QuitMessageIndex(0, 0), 0, "a non-English game shows endmsg[0]");
    check_eq_int(M_QuitMessageIndex(0, 137), 0, "a non-English game ignores gametic");
    return check_summary("quit_msg");
}
