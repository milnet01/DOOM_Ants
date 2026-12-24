// iwad_pick_test.cpp — which game data loads when a folder holds several IWADs.
//
// IdentifyVersion (d_iwad.c) takes the first IWAD of its search order that is in
// DOOMWADDIR, and the game-select chooser (D_DetectIwads) must give the same
// answer within each family. Every combination of the known names is tried over
// empty stand-in files, spelled in lower case and then in upper case, so no real
// WAD is read.
//
// Single-TU include of d_iwad.c. The order below is written out here on purpose:
// it is what the engine's list is checked against.
#include "check_util.h"

#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wwrite-strings"
#include "../d_iwad.c"
#pragma GCC diagnostic pop

// ---- Stubs for what d_iwad.c links against ----
static std::string	added;		// the last file D_AddFile was given
void D_AddFile (char* file)		{ added = file; }
int		myargc = 1;
static char	arg0[] = "doom";
static char*	args[] = { arg0, NULL };
char**		myargv = args;
int M_CheckParm (char*)			{ return 0; }
GameMode_t	gamemode;
GameMission_t	gamemission;
Language_t	language;
boolean		devparm;
char		basedefault[1024];
void I_Error (char* error, ...)		{ std::printf ("I_Error: %s\n", error); std::exit (1); }

namespace fs = std::filesystem;

struct Iwad { const char* name; int family; GameMode_t mode; };
static const Iwad ORDER[] =
{
    { "doom2.wad",	IWAD_DOOM2, commercial },
    { "doom2f.wad",	IWAD_DOOM2, commercial },
    { "plutonia.wad",	IWAD_DOOM2, commercial },
    { "tnt.wad",	IWAD_DOOM2, commercial },
    { "doomu.wad",	IWAD_DOOM1, retail },
    { "doom.wad",	IWAD_DOOM1, registered },
    { "doom1.wad",	IWAD_DOOM1, shareware },
    { "freedoom2.wad",	IWAD_DOOM2, commercial },
    { "freedoom1.wad",	IWAD_DOOM1, registered },
};
static const int NUM = sizeof ORDER / sizeof ORDER[0];

static std::string spelled (const char* name, bool upper)
{
    std::string	s = name;
    if (upper)
	for (char& c : s)
	    c = (char) std::toupper ((unsigned char) c);
    return s;
}

int main ()
{
    char	root[] = "iwad_pick_XXXXXX";
    std::string	tmpl = (fs::temp_directory_path () / root).string ();
    if (!mkdtemp (tmpl.data ()))
	return 1;
    const fs::path dir = tmpl;
    setenv ("HOME", dir.c_str (), 1);	// no remembered game in it
    setenv ("DOOMWADDIR", dir.c_str (), 1);

    int	wrong_load = 0, wrong_chooser = 0;
    for (int upper = 0; upper < 2; upper++)
	for (int set = 0; set < (1 << NUM); set++)
	{
	    std::string	present;
	    int		first = -1, rep[3] = { -1, -1, -1 };

	    for (int i = 0; i < NUM; i++)
	    {
		fs::remove (dir / spelled (ORDER[i].name, false));
		fs::remove (dir / spelled (ORDER[i].name, true));
		if (!(set & (1 << i)))
		    continue;
		std::ofstream (dir / spelled (ORDER[i].name, upper));
		present += std::string (" ") + ORDER[i].name;
		if (first < 0)
		    first = i;
		if (rep[ORDER[i].family] < 0)
		    rep[ORDER[i].family] = i;
	    }
	    auto path = [&] (int i)
	    { return i < 0 ? std::string () : (dir / spelled (ORDER[i].name, upper)).string (); };

	    added.clear ();
	    language = english;
	    gamemode = indetermined;
	    IdentifyVersion ();
	    const bool wants_french = first >= 0 && std::string (ORDER[first].name) == "doom2f.wad";
	    if (added != path (first)
		|| gamemode != (first < 0 ? indetermined : ORDER[first].mode)
		|| (language == french) != wants_french)
		if (!wrong_load++)
		    std::printf ("  first wrong load:%s -> '%s' want '%s' mode %d lang %d\n", present.c_str (),
				 added.c_str (), path (first).c_str (), (int) gamemode, (int) language);

	    D_DetectIwads ();
	    if (path (rep[IWAD_DOOM1]) != D_IwadPathForFamily (IWAD_DOOM1)
		|| path (rep[IWAD_DOOM2]) != D_IwadPathForFamily (IWAD_DOOM2)
		|| !!D_BothGamesPresent () != (rep[IWAD_DOOM1] >= 0 && rep[IWAD_DOOM2] >= 0))
		if (!wrong_chooser++)
		    std::printf ("  first wrong chooser answer:%s -> %s\n", present.c_str (),
				 D_IwadPathForFamily (IWAD_DOOM2));
	}

    fs::remove_all (dir);
    check_eq_int (wrong_load, 0, "IdentifyVersion loads the first IWAD of its order, in every folder");
    check_eq_int (wrong_chooser, 0, "the chooser offers each family's first IWAD of that same order");
    return check_summary ("iwad_pick_test");
}
