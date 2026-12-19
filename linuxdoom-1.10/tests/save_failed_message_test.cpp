// save_failed_message_test.cpp — DOOM-0765 (C106): a save that could not be
// written says so, instead of "game saved."
//
// G_DoSaveGame printed its write failure to stderr only and then showed GGSAVED
// anyway, so a player whose disk was full or read-only believed the game was
// kept. G_DoSaveGame needs a loaded level and a writable save path, so it is
// read here: the message must follow M_WriteFileAtomic's result.
#include <string>

#include "wiring_util.h"

int main()
{
    std::string b;
    if (get_body("g_game.c", scrape_strip_code(slurp("g_game.c")), "G_DoSaveGame", &b))
    {
	const std::string s = nows(b);
	const size_t fail = s.find("if(!M_WriteFileAtomic(name,savebuffer,length)){");
	check(fail != std::string::npos,
	      "G_DoSaveGame branches on M_WriteFileAtomic's result");
	const size_t failmsg = s.find("players[consoleplayer].message=GGSAVEFAILED;", fail);
	const size_t ok = s.find("}elseplayers[consoleplayer].message=GGSAVED;", fail);
	check(fail != std::string::npos && failmsg != std::string::npos && ok != std::string::npos
		  && failmsg < ok,
	      "a failed write shows GGSAVEFAILED and only a written save shows GGSAVED");
	check(s.find("message=GGSAVED") == s.rfind("message=GGSAVED"),
	      "GGSAVED is set in one place only");
    }
    return check_summary("save_failed_message");
}
