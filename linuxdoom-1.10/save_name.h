// save_name.h -- the file a savegame slot lives in.
//
// The writer (G_DoSaveGame), the menu's slot scan (M_ReadSaveStrings) and load
// (M_LoadSelect), and -loadgame all name a save through G_SaveGameName, so a
// change here moves every one of them together -- and stops this build finding
// the .dsg files already on a player's disk. The format lives
// here, apart from M_CheckParm, so tests/save_name_test.cpp can pin it.
#ifndef SAVE_NAME_H
#define SAVE_NAME_H

#include <stdio.h>

#include "dstrings.h"	// SAVEGAMENAME

// Write the save file name for `slot` ('0' to '9') into `name`, at most
// `size` bytes including the terminator. Nonzero `cdrom` (the -cdrom switch)
// puts it in c:\doomdata, where a CD-ROM install keeps its writable files.
static inline void G_FormatSaveGameName (char* name, size_t size, char slot, int cdrom)
{
    if (cdrom)
	snprintf (name, size, "c:\\doomdata\\" SAVEGAMENAME "%c.dsg", slot);
    else
	snprintf (name, size, SAVEGAMENAME "%c.dsg", slot);
}

#endif
