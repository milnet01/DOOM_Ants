// hu_chat_test.cpp — chat typing through HU_Responder with French DOOM II.
//
// i_video.c's xlatekey sends SDL's key symbol, which already follows the
// player's keyboard layout. So each letter and punctuation key must reach the
// chat line as the player typed it, whatever the game's language is; with
// Shift, french_shiftxform gives the AZERTY punctuation.
//
// Single-TU include of hu_stuff.c and hu_lib.c; everything else they link
// against is stubbed.
#include "check_util.h"

#include <cstdio>
#include <cstdlib>
#include <string>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wwrite-strings"
#pragma GCC diagnostic ignored "-Wliteral-suffix"
#define rcsid hu_lib_rcsid	// each file has its own rcsid string
#include "../hu_lib.c"
#undef rcsid
#include "../hu_stuff.c"
#include "../r_backend.h"
#pragma GCC diagnostic pop

// ---- Stubs for what they link against ----
boolean		automapactive;
boolean		netgame;
boolean		playeringame[MAXPLAYERS];
player_t	players[MAXPLAYERS];
int		consoleplayer;
int		gameepisode;
int		gamemap;
int		SCREENWIDTH;
int		viewwidth, viewheight, viewwindowx, viewwindowy;
int		showMessages;
int		fpsCorner;
int		rendermode;
GameMode_t	gamemode;
GameMission_t	gamemission;
Language_t	language;
int64_t I_GetTimeUS (void) { return 0; }
void R_VideoErase (unsigned, int) {}
void S_StartSound (void*, int) {}
void V_DrawPatchAbs (int, int, int, patch_t*) {}
void V_DrawPatchDirect (int, int, int, patch_t*) {}
void V_DrawPatchTranslated (int, int, int, patch_t*, const byte*) {}
void* W_CacheLumpName (char*, int)
{
    static unsigned char	lump[768];
    return lump;
}

static std::string type (const char* keys, bool shift)
{
    event_t	ev = {};

    HUlib_resetIText (&w_chat);
    chat_on = true;
    ev.type = shift ? ev_keydown : ev_keyup;
    ev.data1 = KEY_RSHIFT;
    HU_Responder (&ev);
    ev.type = ev_keydown;
    for (const char* k = keys; *k; k++)
    {
	ev.data1 = (unsigned char) *k;
	HU_Responder (&ev);
    }
    return std::string (w_chat.l.l, w_chat.l.len);
}

int main ()
{
    language = french;
    HU_Init ();
    plr = &players[consoleplayer];

    check_eq_str (type ("aqzwm,;:=", false), "AQZWM,;:=",
		  "each key reaches the chat line as the layout sent it");
    check_eq_str (type (",;:=a", true), "?./+A",
		  "Shift gives the AZERTY punctuation");

    return check_summary ("hu_chat_test");
}
