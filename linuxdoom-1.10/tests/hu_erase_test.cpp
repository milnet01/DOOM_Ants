// hu_erase_test.cpp — what HU_DrawFPS and the secret popup draw on the border of
// a reduced view is erased on the next frame.
//
// Classic keeps screens[0] between frames and redraws the border only for a few
// frames after a change, so HU_Erase has to clear what the HUD puts there. The
// counter sits in the frame's corner and the popup is wider than a small view.
//
// Single-TU include of hu_stuff.c and hu_lib.c; everything else they link
// against is stubbed. R_VideoErase records the rows it is asked to restore.
#include "check_util.h"

#include <cstdio>
#include <cstdlib>
#include <set>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wwrite-strings"
#pragma GCC diagnostic ignored "-Wliteral-suffix"
#define rcsid hu_lib_rcsid	// each file has its own rcsid string
#include "../hu_lib.c"
#undef rcsid
#include "../hu_stuff.c"
#include "../r_backend.h"	// RB_CLASSIC
#pragma GCC diagnostic pop

// ---- Stubs for what they link against ----
boolean		automapactive;
boolean		netgame;
boolean		playeringame[MAXPLAYERS];
player_t	players[MAXPLAYERS];
int		consoleplayer;
int		gameepisode = 1;
int		gamemap = 1;
int		SCREENWIDTH = ORIGWIDTH * HIRES;
int		viewwidth, viewheight, viewwindowx, viewwindowy;
int		showMessages;
int		fpsCorner;
int		rendermode = RB_CLASSIC;
GameMode_t	gamemode = commercial;
GameMission_t	gamemission;
Language_t	language;
static std::set<int>	erased;		// physical rows restored from the back screen
int64_t I_GetTimeUS (void) { return 0; }
void R_VideoErase (unsigned ofs, int) { erased.insert (ofs / SCREENWIDTH); }
void S_StartSound (void*, int) {}
void V_DrawPatchAbs (int, int, int, patch_t*) {}
void V_DrawPatchDirect (int, int, int, patch_t*) {}
void V_DrawPatchTranslated (int, int, int, patch_t*, const byte*) {}
void* W_CacheLumpName (char*, int)
{
    static unsigned char	lump[768];	// also each font patch's header
    lump[0] = 8;				// width
    lump[2] = 7;				// height
    return lump;
}

// One frame's erase, after the text widgets' own first erases have run out.
static void erase (void)
{
    erased.clear ();
    HU_Erase ();
}

int main ()
{
    // The smallest view: a border on every side of the popup's row.
    viewheight = 48 * HIRES;
    viewwindowx = 112 * HIRES;
    viewwindowy = 60 * HIRES;
    viewwidth = SCREENWIDTH - 2*viewwindowx;

    HU_Init ();
    HU_Start ();
    for (int i = 0; i < 8; i++)
	erase ();
    check (erased.empty (), "with nothing drawn, nothing is erased");

    fpsCorner = 1;
    HU_DrawFPS ();
    erase ();
    check (erased.count (2 * HIRES) && erased.count (9 * HIRES - 1),
	   "the counter's rows are erased before the next frame");

    fpsCorner = 0;
    HU_DrawFPS ();
    erase ();
    check (erased.empty (), "and left alone once the counter is off");

    const int popup = (ORIGHEIGHT - 7) / 2;
    HU_TriggerSecret ();
    HU_Drawer ();
    erase ();
    check (erased.count (popup * HIRES) && erased.count ((popup + 7) * HIRES - 1),
	   "the secret popup's rows are erased before the next frame");

    // The 3D views rebuild screens[0] each frame, so a border strip copied
    // into it would show over the picture.
    rendermode = RB_CLASSIC + 1;
    fpsCorner = 1;
    HU_DrawFPS ();
    erase ();
    check (erased.empty (), "no erase outside Classic");

    return check_summary ("hu_erase_test");
}
