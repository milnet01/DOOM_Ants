// input_tap_test.cpp -- DOOM-0835: a click or key that goes down and up between two
// tics still reaches one tic. input_tap.h holds the rule; the engine files are searched
// for its use.
#include <string>

#include "../input_tap.h"
#include "wiring_util.h"

int main()
{
    boolean down[2] = { false, false };
    unsigned char tap[2] = { 0, 0 };

    TapSet(&down[0], &tap[0], true);
    TapSet(&down[0], &tap[0], false);
    check(down[0], "a press and release before the tic is still down for it");
    TapsSeen(down, tap, 2);
    check(!down[0] && !tap[0], "and up for the next");

    TapSet(&down[1], &tap[1], true);
    TapsSeen(down, tap, 2);
    check(down[1], "a held one stays down");
    TapSet(&down[1], &tap[1], true);	// a key repeat
    TapSet(&down[1], &tap[1], false);
    check(!down[1], "and comes up at once when a tic has seen it");

    TapSet(&down[0], &tap[0], true);
    TapSet(&down[0], &tap[0], false);
    TapSet(&down[0], &tap[0], true);
    TapsSeen(down, tap, 2);
    check(down[0], "pressed again before the tic, it stays down");

    body_has("i_video.c", "I_GetEvent", "mouse_held|=SDL_BUTTON(sdlevent->button.button);",
             "a button press is read from its own event");
    body_lacks("i_video.c", "I_GetEvent", "SDL_GetMouseState", "and not from what is held by now");
    in_order("g_game.c", "G_BuildTiccmd", "G_DoubleClicked(bstrafe", "TapsSeen(gamekeydown,keytaps,NUMKEYS);",
             "the keys are let go after the tic has read them");
    in_order("g_game.c", "G_BuildTiccmd", "G_DoubleClicked(bstrafe", "TapsSeen(mousebuttons,mousetaps,3);",
             "and so are the mouse buttons");
    body_has("g_game.c", "G_DoLoadLevel", "memset(keytaps,0,sizeof(keytaps));", "a level starts with no tap waiting");
    return check_summary("input_tap");
}
