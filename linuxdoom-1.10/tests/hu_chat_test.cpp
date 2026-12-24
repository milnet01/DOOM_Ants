// hu_chat_test.cpp — DOOM-0828: chat lines typed on any keyboard layout.
//
//   1. chat_text.h turns SDL's typed text into characters the chat font has.
//   2. HU_Responder takes characters from ev_text only. A key press edits, ends or
//      opens the line, and the letter that opened chat is not part of it.
//   3. Alt with a digit still sends a macro; Windows' AltGr (Ctrl and Alt) does not.
//   4. i_video.c posts the text in a net game only, and not on a -noinput run.
//
// Single-TU include of hu_stuff.c and hu_lib.c; everything else they link
// against is stubbed.
#include "wiring_util.h"
#include "../chat_text.h"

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

static bool key (evtype_t type, int data1)
{
    event_t	ev = {};

    ev.type = type;
    ev.data1 = data1;
    return HU_Responder (&ev);
}

// What the chat line gets from `utf8`, by the calls i_video.c makes.
static std::string shown (const char* utf8)
{
    std::string	s;

    while (unsigned c = ChatNextCodePoint (&utf8))
	if (int ch = ChatCharFor (c))
	    s += (char) ch;
    return s;
}

static void text (const char* utf8)
{
    for (char c : shown (utf8))
	key (ev_text, c);
}

static std::string line () { return std::string (w_chat.l.l, w_chat.l.len); }

int main ()
{
    HU_Init ();
    plr = &players[consoleplayer];
    netgame = true;
    playeringame[0] = playeringame[1] = true;

    // 1. the characters
    check_eq_str (shown ("az 09 @[]_"), "AZ 09 @[]_", "the font's own characters are kept");
    check_eq_str (shown ("éàçñüßÅÿ"), "EACNUSAY", "Latin-1 accents give plain letters");
    check_eq_str (shown ("ąŁőřšżſ"), "ALORSZS", "Latin Extended-A gives plain letters, to its last one");
    check_eq_str (shown ("’“–"), "'\"-", "typographic marks give the plain ones");
    check_eq_str (shown ("aЖ€~{b"), "AB", "a character with no stand-in is left out");
    const char	cut[] = { 'a', (char)0xC3, 0 };
    const char	stray[] = { (char)0x80, (char)0xFF, 'z', 0 };
    check_eq_str (shown (cut), "A", "text cut inside a character ends there");
    check_eq_str (shown (stray), "Z", "stray bytes are skipped");

    // 2. the line. The opening key's own letter arrives as text after the press.
    key (ev_keydown, HU_INPUTTOGGLE);
    key (ev_text, 'T');
    key (ev_keyup, HU_INPUTTOGGLE);
    check (chat_on && line ().empty (), "the letter that opens chat is not typed");
    check (key (ev_keydown, 'a'), "a letter's key press is kept from the game");
    check_eq_str (line (), "", "a key press alone types nothing");
    text ("é1!");
    check_eq_str (line (), "E1!", "typed text reaches the line whatever keys made it");
    key (ev_keydown, KEY_BACKSPACE);
    check_eq_str (line (), "E1", "Backspace removes one character");
    check (!key (ev_keydown, KEY_LEFTARROW), "an arrow key still reaches the game");
    key (ev_keydown, KEY_ENTER);
    check (!chat_on, "Enter ends the line");
    check (!key (ev_text, 'X') && line () == "E1", "text with chat closed is not taken");

    // A fast second key, pressed before the opening key is up.
    key (ev_keydown, HU_INPUTTOGGLE);
    key (ev_text, 'T');
    key (ev_text, 'T');			// it repeats while held
    key (ev_keydown, 'h');
    key (ev_text, 'H');
    check_eq_str (line (), "H", "the next key types even while the opening one is held");

    // 3. macros
    key (ev_keydown, KEY_RCTRL);
    key (ev_keydown, KEY_RALT);
    key (ev_keydown, '0');
    key (ev_text, '@');
    check (chat_on && line () == "H@", "AltGr with a digit key types its character");
    key (ev_keyup, KEY_RCTRL);
    key (ev_keydown, '0');
    check (!chat_on, "Alt with a digit sends the macro and closes chat");
    key (ev_keyup, KEY_RALT);

    // 4. where the text comes from
    const std::string	iv = scrape_strip_comments (slurp ("i_video.c"));
    std::string		b;
    if (get_body ("i_video.c", iv, "I_GetEvent", &b))
    {
	const std::string n = nows (b);
	const size_t off = n.find ("if(I_InputDisabled())");
	const size_t at = n.find ("caseSDL_TEXTINPUT:");
	check (off != std::string::npos && at < n.find ("return;", off), "a -noinput run drops typed text");
	check (n.find ("caseSDL_TEXTINPUT:if(netgame)", at + 1) != std::string::npos
	       && n.find ("while((c=ChatNextCodePoint(&text)))if((event.data1=ChatCharFor(c)))D_PostEvent(&event);") != std::string::npos,
	       "in a net game each typed character is posted");
    }

    return check_summary ("hu_chat_test");
}
