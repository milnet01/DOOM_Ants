// quit_msg.h -- which endmsg[] entry M_QuitDOOM shows.
//
// endmsg[0] is the language-sensitive message, used whenever the game is not in
// English. In English the pick cycles with gametic through endmsg[1] to
// endmsg[NUM_QUITMESSAGES - 2]; endmsg[NUM_QUITMESSAGES] is a debug line no
// player should see. Kept here, rather than inline in m_menu_game.c, so
// tests/quit_msg_test.cpp checks the engine's own pick instead of a copy of it.
#ifndef QUIT_MSG_H
#define QUIT_MSG_H

#include "dstrings.h"	// NUM_QUITMESSAGES

// The endmsg[] index to show. `english` is nonzero when language == english;
// `gametic` is never negative.
static inline int M_QuitMessageIndex (int english, int gametic)
{
    return english ? (gametic % (NUM_QUITMESSAGES - 2)) + 1 : 0;
}

#endif
