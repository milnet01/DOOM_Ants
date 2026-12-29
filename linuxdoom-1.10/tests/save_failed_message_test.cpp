// save_failed_message_test.cpp — DOOM-0765 (C106): a save that could not be
// written says so, instead of "game saved." DOOM-0719: the write runs on its own
// thread, so whatever reads a save, or ends the game, waits for it first.
//
// These functions need a loaded level, a menu or a window, so they are read here;
// tests/save_writer_test.cpp runs the writer itself.
#include <string>

#include "wiring_util.h"

int main()
{
    std::string s;
    if (body_nows("g_game.c", "G_Ticker", &s))
    {
	check(s.find("if(gamestate==GS_LEVEL&&gameaction==ga_nothing)switch(SaveWriter_Poll()){caseSAVEWRITE_DONE:"
		     "players[consoleplayer].message=GGSAVED;break;caseSAVEWRITE_FAILED:"
		     "players[consoleplayer].message=GGSAVEFAILED;break;") != std::string::npos,
	      "a level in play shows GGSAVED for a written save and GGSAVEFAILED for a failed one");
    }
    if (body_nows("g_game.c", "G_DoSaveGame", &s))
    {
	check(s.find("SaveWriter_Start(name,savebuffer,length);savebuffer=NULL;") != std::string::npos,
	      "G_DoSaveGame hands the buffer to the writer and lets go of it");
	check(s.find("GGSAVED") == std::string::npos, "G_DoSaveGame does not say saved before it is");
    }
    in_order("g_game.c", "G_DoLoadGame", "SaveWriter_Wait();", "access(savename,R_OK)",
	     "a load waits for the save still being written");
    in_order("m_menu_save.c", "M_ReadSaveStrings", "SaveWriter_Wait();", "G_SaveGameName(",
	     "the slot list waits for the save still being written");
    in_order("i_system.c", "I_QuitTeardown", "SaveWriter_Wait();", "I_ShutdownGraphics();",
	     "a quit waits for the save still being written");
    return check_summary("save_failed_message");
}
