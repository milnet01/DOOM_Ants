// demo_bounds_test.cpp — a demo header must put its own player in the game,
// and its tic stream must end at the marker or the end of the lump.
//
// D_DoAdvanceDemo plays demo1..demo4 from whatever WAD is loaded, with no user
// action. A header whose console player's in-game byte is 0 gave that player no
// body, and the first rendered frame dereferenced the NULL mobj. G_DoPlayDemo
// wants a WAD, the zone and a level, so the decision lives in demo_bounds.h and
// is tested here, exactly as the other *_bounds.h headers are.
#include <cstring>

#include <string>

#include "../demo_bounds.h"
#include "check_util.h"
#include "scrape_util.h"

// MAXPLAYERS and VERSION, named here rather than included, so a change to
// either is a deliberate edit to this test.
static const int kPlayers = 4;
static const int kVersion = 110;

// The whole header: the fixed bytes, then one in-game byte per player.
// g_game.c writes and reads the header byte by byte, so this offset is fixed.
static_assert(DEMO_HEADER_INGAME == 9, "the in-game flags start at byte 9 of a demo");
static const int kHeaderLen = DEMO_HEADER_INGAME + kPlayers;

// A header as G_BeginRecording writes it: single player, slot 0, in game.
// The array is a byte wider than the header, so a broken clamp that reads one
// slot past MAXPLAYERS fails a check instead of reading past the array.
static void header(unsigned char h[kHeaderLen + 1])
{
    std::memset(h, 0, kHeaderLen + 1);
    h[0] = kVersion;
    h[1] = 2;		// skill
    h[2] = 1;		// episode
    h[3] = 1;		// map
    h[DEMO_HEADER_INGAME] = 1;	// playeringame[0]
}

int main()
{
    unsigned char h[kHeaderLen + 1];

    // --- What every recorder writes plays. ---
    header(h);
    check(DemoHeaderPlayable(h, kHeaderLen, kVersion, kPlayers) != 0,
	  "a single-player demo recorded as player 1 plays");
    h[DEMO_HEADER_CONSOLE] = 2;
    h[DEMO_HEADER_INGAME] = h[DEMO_HEADER_INGAME + 1] = h[DEMO_HEADER_INGAME + 2] = 1;
    check(DemoHeaderPlayable(h, kHeaderLen, kVersion, kPlayers) != 0,
	  "a netdemo recorded as player 3, with player 3 in the game, plays");
    check_eq_int(DemoConsolePlayer(h, kPlayers), 2,
	  "an in-range console byte is played as that slot");

    // --- The crash: the console player is not in the game. ---
    header(h);
    h[DEMO_HEADER_INGAME] = 0;
    check(DemoHeaderPlayable(h, kHeaderLen, kVersion, kPlayers) == 0,
	  "a demo putting nobody in the game is refused, not given a NULL body");
    header(h);
    h[DEMO_HEADER_CONSOLE] = 1;		// plays as player 2, but only 1 is in
    check(DemoHeaderPlayable(h, kHeaderLen, kVersion, kPlayers) == 0,
	  "a demo whose console player is absent is refused");

    // DOOM-0371's clamp: an out-of-range byte plays as slot 0, so slot 0 is
    // the one that must be present.
    header(h);
    h[DEMO_HEADER_CONSOLE] = 200;
    check_eq_int(DemoConsolePlayer(h, kPlayers), 0,
	  "a console byte past MAXPLAYERS is clamped to slot 0");
    check(DemoHeaderPlayable(h, kHeaderLen, kVersion, kPlayers) != 0,
	  "a clamped console player with slot 0 in game still plays");
    h[DEMO_HEADER_INGAME] = 0;
    h[DEMO_HEADER_INGAME + 1] = 1;
    check(DemoHeaderPlayable(h, kHeaderLen, kVersion, kPlayers) == 0,
	  "a clamped console player is refused when slot 0 is absent");

    // The clamp's edge: 3 is the last slot and kept, 4 is the first byte past
    // it and clamped. A '>' for '>=' would play a demo as players[4].
    header(h);
    h[DEMO_HEADER_CONSOLE] = 3;
    h[DEMO_HEADER_INGAME + 3] = 1;
    check_eq_int(DemoConsolePlayer(h, kPlayers), 3,
	  "console byte 3, the last slot, is played as slot 3");
    check(DemoHeaderPlayable(h, kHeaderLen, kVersion, kPlayers) != 0,
	  "a demo recorded as player 4, with player 4 in the game, plays");
    h[DEMO_HEADER_INGAME + 3] = 0;
    check(DemoHeaderPlayable(h, kHeaderLen, kVersion, kPlayers) == 0,
	  "a demo recorded as player 4, with player 4 absent, is refused");
    header(h);
    h[DEMO_HEADER_CONSOLE] = 4;
    check_eq_int(DemoConsolePlayer(h, kPlayers), 0,
	  "console byte 4, one past the last slot, is clamped to slot 0");
    check(DemoHeaderPlayable(h, kHeaderLen, kVersion, kPlayers) != 0,
	  "console byte 4 with slot 0 in the game plays as slot 0");
    h[DEMO_HEADER_INGAME] = 0;
    h[DEMO_HEADER_INGAME + 4] = 1;	// the byte past the header a '>' would read
    check(DemoHeaderPlayable(h, kHeaderLen, kVersion, kPlayers) == 0,
	  "console byte 4 is refused when slot 0 is absent");

    // --- The checks that were already there keep their meaning. ---
    header(h);
    check(DemoHeaderPlayable(h, 12, kVersion, kPlayers) == 0,
	  "a header one byte short is refused before its in-game bytes are read");
    check(DemoHeaderPlayable(h, 0, kVersion, kPlayers) == 0,
	  "an empty demo lump is refused");
    h[0] = 109;
    check(DemoHeaderPlayable(h, kHeaderLen, kVersion, kPlayers) == 0,
	  "a demo from DOOM 1.9 is refused by version");

    // --- DOOM-0503: a 1.9 demo plays when asked for by name, and only then. ---
    check(DemoHeaderPlayable(h, kHeaderLen, DemoVersionAccepted(h, kHeaderLen, kVersion, 1), kPlayers) != 0,
	  "a 1.9 demo asked for by name plays");
    check(DemoVersionAccepted(h, kHeaderLen, kVersion, 0) == kVersion,
	  "the title loop still checks a 1.9 demo against this engine's version");
    h[0] = 108;
    check(DemoVersionAccepted(h, kHeaderLen, kVersion, 1) == kVersion,
	  "only 1.9 is let in, not any older version");
    check(DemoVersionAccepted(h, 0, kVersion, 1) == kVersion,
	  "an empty lump is not read for its version");

    // --- DemoReadTic: the tic stream after the header (DOOM-0371). ---
    {
	// Two tics, the marker, then a byte past the end a broken bound would read.
	unsigned char s[] = { 0xFE, 0x80, 0xFF, 0x03,  0x19, 0x00, 0x01, 0x00,
			      DEMOMARKER,  0x11 };
	unsigned char* p = s;
	ticcmd_t cmd;

	std::memset(&cmd, 0, sizeof cmd);
	check(DemoReadTic(&p, s + 9, &cmd) == 1 && p == s + 4,
	      "a tic is read and the cursor steps four bytes");
	check(cmd.forwardmove == -2 && cmd.sidemove == -128 &&
	      cmd.angleturn == (short)(0xFF << 8) && cmd.buttons == 3,
	      "a tic's bytes land in forward, side, angle<<8 and buttons; "
	      "a 0x80 past the tic's first byte is data, not the marker");
	check(DemoReadTic(&p, s + 9, &cmd) == 1 && p == s + 8 &&
	      cmd.forwardmove == 0x19 && cmd.angleturn == 0x100,
	      "the second tic is read");
	check(DemoReadTic(&p, s + 9, &cmd) == 0 && p == s + 8,
	      "the marker ends the stream and the cursor stays on it");

	// The marker truncated away: the lump ends after a tic, or mid-tic.
	p = s;
	check(DemoReadTic(&p, s + 4, &cmd) == 1 && p == s + 4,
	      "a tic ending exactly at the end of the lump is read");
	check(DemoReadTic(&p, s + 4, &cmd) == 0 && p == s + 4,
	      "nothing is read at the end of a lump with no marker");
	p = s + 4;
	std::memset(&cmd, 0x5A, sizeof cmd);
	check(DemoReadTic(&p, s + 7, &cmd) == 0 && p == s + 4 &&
	      cmd.forwardmove == 0x5A,
	      "a tic cut off by the end of the lump is not read");
	p = s + 9;
	check(DemoReadTic(&p, s + 9, &cmd) == 0 && p == s + 9,
	      "an empty stream reads nothing, whatever follows it");
    }

    // G_ReadDemoTiccmd must read through DemoReadTic and end the demo when it
    // refuses, or the checks above guard nothing the engine runs.
    {
	const std::string src = scrape_strip_code(
	    scrape_read(std::string(DOOM_TESTS_ROOT) + "/g_game.c"));
	std::string body;
	check(scrape_body_of(src, "G_ReadDemoTiccmd", &body),
	      "g_game.c defines G_ReadDemoTiccmd");
	const size_t at = scrape_call_pos(body, "DemoReadTic");
	check(at != std::string::npos &&
	      scrape_call_pos(body, "G_CheckDemoStatus", at) != std::string::npos,
	      "G_ReadDemoTiccmd reads through DemoReadTic, then ends the demo");
	check(body.find("demo_p++") == std::string::npos,
	      "G_ReadDemoTiccmd reads no demo byte of its own");
    }

    return check_summary("demo_bounds");
}
