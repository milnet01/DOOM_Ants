// button_slots_test.cpp — P_StartButton in p_switch.c when buttonlist[] is full.
//
// buttonlist[] times MAXBUTTONS pressed switches back to their off texture.
// How many switches are pressed at once is up to the map and the players, so
// a full list must not end the game: the extra switch simply keeps its
// flipped texture, and the switches already timing keep their slots.
//
// Single-TU include of p_switch.c; everything else it links against is
// stubbed and not reached.
#include "check_util.h"

#include <cstdio>
#include <cstdlib>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wwrite-strings"
#include "../p_switch.c"
#pragma GCC diagnostic pop

// ---- Stubs for what p_switch.c links against ----
void I_Error (char* error, ...)
{
    std::printf ("  FAIL: I_Error quit the game: %s\n", error);
    std::exit (1);
}
GameMode_t	gamemode;
side_t*		sides;
int R_TextureNumForName (char*) { return 0; }
void S_StartSound (void*, int) {}
void G_ExitLevel (void) {}
void G_SecretExitLevel (void) {}
void EV_VerticalDoor (line_t*, mobj_t*) {}
int EV_DoFloor (line_t*, floor_e) { return 0; }
int EV_DoCeiling (line_t*, ceiling_e) { return 0; }
int EV_DoDoor (line_t*, vldoor_e) { return 0; }
int EV_DoPlat (line_t*, plattype_e, int) { return 0; }
int EV_DoDonut (line_t*) { return 0; }
int EV_BuildStairs (line_t*, stair_e) { return 0; }
int EV_DoLockedDoor (line_t*, vldoor_e, mobj_t*) { return 0; }
void EV_LightTurnOn (line_t*, int) {}

int main ()
{
    static sector_t	sec;
    static line_t	lines[MAXBUTTONS + 1];

    for (int i = 0; i <= MAXBUTTONS; i++)
	lines[i].frontsector = &sec;
    for (int i = 0; i < MAXBUTTONS; i++)
	P_StartButton (&lines[i], top, 100 + i, BUTTONTIME);

    P_StartButton (&lines[MAXBUTTONS], top, 999, BUTTONTIME);

    bool	kept = true;
    for (int i = 0; i < MAXBUTTONS; i++)
	kept = kept && buttonlist[i].line == &lines[i]
		    && buttonlist[i].btexture == 100 + i
		    && buttonlist[i].btimer == BUTTONTIME;
    check (kept, "a switch pressed with every slot taken leaves the timing switches alone");

    return check_summary ("button_slots_test");
}
