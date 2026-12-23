// Emacs style mode select   -*- C++ -*- 
//-----------------------------------------------------------------------------
//
// Copyright (C) 1993-1996 by id Software, Inc.
//
// This source is available for distribution and/or modification
// only under the terms of the DOOM Source Code License as
// published by id Software. All rights reserved.
//
// The source is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// FITNESS FOR A PARTICULAR PURPOSE. See the DOOM Source Code License
// for more details.
//
// DESCRIPTION:
//	Which game runs: choosing the IWAD, remembering it for the next launch,
//	and relaunching into the other installed game.
//
//-----------------------------------------------------------------------------

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <limits.h>		// PATH_MAX
#include <errno.h>		// DOOM-0060 relaunch error reporting

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN	// exclude <rpcndr.h>, which typedefs `boolean`
				// (unsigned char) and clashes with doomtype.h's
				// `typedef enum {false,true} boolean`
#include <windows.h>		// GetModuleFileNameA (DOOM-0060 relaunch)
#include <process.h>		// _spawnv / _P_NOWAIT
#include "win_argv_quote.h"	// WinQuoteArg, for the _spawnv command line
#endif

#include "doomdef.h"
#include "doomstat.h"
#include "dstrings.h"
#include "iwad_detect.h"	// DOOM-0060 game-select: pure IWAD-family classifier
#include "lastgame_policy.h"	// DOOM-0483: test runs do not change the remembered game

#include "m_argv.h"
#include "m_misc.h"
#include "i_system.h"
#include "d_net.h"
#include "d_ledger.h"

#include "d_main.h"


// DOOM-0495: the IWAD's basename, lower-cased, so the filename tests below see
// Steam's DOOM2.WAD as doom2.wad. Either separator ends the directory part.
static void D_IwadBaseLower (const char* iwadpath, char* out, size_t n)
{
    const char* base = iwadpath;
    const char* p;
    size_t	i;

    for (p = iwadpath; *p; p++)
	if (*p == '/' || *p == '\\')
	    base = p + 1;
    for (i = 0; base[i] && i + 1 < n; i++)
	out[i] = tolower ((unsigned char) base[i]);
    out[i] = '\0';
}

// DOOM-0060: infer gamemode from an IWAD filename. Shared by the -iwad path and
// the remembered-last-game path.
static GameMode_t D_InferGamemode (const char* iwadpath)
{
    char	base[PATH_MAX];

    D_IwadBaseLower (iwadpath, base, sizeof(base));
    if (strstr(base,"doom2") || strstr(base,"tnt") || strstr(base,"plutonia"))
	return commercial;
    // DOOM-0494: freedoom1.wad is the full four-episode game, not shareware,
    // though its name contains "doom1". Registered here; the lump check after
    // load promotes it to retail.
    if (strstr(base,"freedoom1"))
	return registered;
    if (strstr(base,"doom1"))
	return shareware;
    if (strstr(base,"doomu"))
	return retail;
    return registered;
}

// French DOOM II sets the language, whichever way IdentifyVersion found it:
// -iwad, the remembered last game or the DOOMWADDIR search.
static void D_SetLanguageFromIwad (const char* iwadpath)
{
    if (!D_IwadIsFrench(iwadpath))
	return;
    // C'est ridicule!
    // Let's handle languages in config files, okay?
    language = french;
    printf("French version\n");
}

// DOOM-0463: Plutonia and TNT are DOOM 2 to the engine; only gamemission tells
// them apart, for their level names, story text and window title. Like the
// gamemode, it comes from the IWAD's filename. Only called for a commercial IWAD.
static GameMission_t D_InferGamemission (const char* iwadpath)
{
    char	base[PATH_MAX];

    D_IwadBaseLower (iwadpath, base, sizeof(base));
    if (strstr(base,"plutonia"))
	return pack_plut;
    if (strstr(base,"tnt"))
	return pack_tnt;
    return doom2;
}

// DOOM-0495: build <dir>/<name> for an IWAD candidate (name in lower case). On a
// case-sensitive file system a lower-case name misses Steam's DOOM2.WAD, so when
// it is not there but the upper-case name is, use that. Mixed case is not tried.
static void D_IwadPath (char* out, size_t n, const char* dir, const char* name)
{
    char	upper[64];
    size_t	i;

    snprintf(out, n, "%s/%s", dir, name);
    if (!access(out, R_OK))
	return;
    for (i = 0; name[i] && i + 1 < sizeof(upper); i++)
	upper[i] = D_ToUpper (name[i]);
    upper[i] = '\0';
    snprintf(out, n, "%s/%s", dir, upper);
    if (access(out, R_OK))
	snprintf(out, n, "%s/%s", dir, name);	// neither: keep the documented name
}

// DOOM-0060 "remember last game": the app records which IWAD it last loaded in
// $HOME/.doom_ants_lastgame and defaults to it on the next launch, instead of the
// doom2.wad-first auto-detect. Best-effort — a missing/unreadable file, a
// read-only HOME, or a stored path that no longer exists all fall back cleanly.
static void D_LastGameFile (char* out, size_t n)
{
    const char* home = getenv("HOME");
#ifdef _WIN32
    if (!home) home = getenv("USERPROFILE");
#endif
    if (!home) home = ".";
    snprintf(out, n, "%s/.doom_ants_lastgame", home);
}

static int D_ReadLastGame (char* out, size_t n)
{
    char	file[PATH_MAX];
    FILE*	f;
    size_t	len;

    D_LastGameFile(file, sizeof(file));
    f = fopen(file, "r");
    if (!f)
	return 0;
    if (!fgets(out, (int)n, f)) { fclose(f); return 0; }
    fclose(f);
    len = strlen(out);
    while (len > 0 && (out[len-1] == '\n' || out[len-1] == '\r' || out[len-1] == ' '))
	out[--len] = '\0';
    return out[0] != '\0';
}

// DOOM-0280: `path` made absolute, in `out`. The remembered game is read back
// by a later launch, which may start in a different directory; a relative
// path from this one would not resolve there, and that launch would quietly
// open a different game. Returns 0 when the path cannot be resolved.
static int D_AbsolutePath (const char* path, char* out, size_t n)
{
#ifdef _WIN32
    return _fullpath (out, path, n) != NULL;
#else
    char	resolved[PATH_MAX];

    if (!realpath (path, resolved) || strlen (resolved) >= n)
	return 0;
    strcpy (out, resolved);
    return 1;
#endif
}

static void D_WriteLastGame (const char* iwadpath)
{
    char	file[PATH_MAX];
    char	abspath[PATH_MAX];
    FILE*	f;

    if (!iwadpath || !iwadpath[0])
	return;
    // Unresolvable is not remembered at all: a relative path is the defect.
    if (!D_AbsolutePath (iwadpath, abspath, sizeof(abspath)))
	return;
    D_LastGameFile(file, sizeof(file));
    f = fopen(file, "w");
    if (!f)
	return;                 // read-only HOME etc. -> remembering is simply off
    fprintf(f, "%s\n", abspath);
    fclose(f);
}

// Set by IdentifyVersion when an IWAD flag is given, even -iwad with no name
// after it, which keeps the game-select chooser hidden.
boolean iwadFromFlag;

//
// IdentifyVersion
// Picks the IWAD, adds it with D_AddFile and sets gamemode. The first match wins:
// -iwad <file>; a -shdev / -regdev / -comdev developer setup; the game last
// loaded (D_ReadLastGame); then the first known IWAD name found in DOOMWADDIR.
// French DOOM II, found any of these ways, also sets language. Also sets basedefault, the config path:
// ~/.doomrc from $HOME, or the developer setups' default.cfg.
//
void IdentifyVersion (void)
{
    // The IWADs looked for in DOOMWADDIR, in this order; the first readable one
    // is loaded. iwad_detect.h's IWAD_CANDIDATES names the same files for the
    // game-select chooser, in that chooser's own preference order, and
    // D_InferGamemode guesses the mode from any filename.
    static const struct
    {
	const char*	name;
	GameMode_t	mode;
    } iwads[] =
    {
	{ "doom2f.wad",		commercial },
	{ "doom2.wad",		commercial },
	{ "plutonia.wad",	commercial },
	{ "tnt.wad",		commercial },
	{ "doomu.wad",		retail },
	{ "doom.wad",		registered },
	{ "doom1.wad",		shareware },
	// DOOM-0494: Freedoom, the free stand-in data, tried after id's own.
	{ "freedoom2.wad",	commercial },
	{ "freedoom1.wad",	registered },	// promoted to retail after load
    };

    // A path that would not fit in PATH_MAX can't name a real file anyway, so
    // D_IwadPath's snprintf truncation is harmless.
    char	iwadpath[PATH_MAX];
    int		i;

    // Outside the NORMALUNIX guard: the "no IWAD found" message below names it.
    char *doomwaddir = getenv("DOOMWADDIR");
    if (!doomwaddir)
	doomwaddir = ".";

#ifdef NORMALUNIX
    char *home;

    home = getenv("HOME");
#ifdef _WIN32
    if (!home)
      home = getenv("USERPROFILE");	// Windows has no $HOME (DOOM-0006)
#endif
    if (!home)
      I_Error("Please set $HOME to your home directory");
    snprintf(basedefault, sizeof(basedefault), "%s/.doomrc", home);
#endif

    // DOOM_Ants: -iwad <file> selects the IWAD explicitly, so DOOM 1 and
    // DOOM 2 can share one folder instead of relying on the doom2.wad-first
    // auto-search. gamemode is inferred from the filename; a registered
    // doom.wad is promoted to retail after load if it carries episode 4.
    {
	int iwadparm = M_CheckParm("-iwad");
	if (iwadparm)		// with no operand too
	    iwadFromFlag = true;
	if (iwadparm && iwadparm < myargc-1)
	{
	    char* iwad = myargv[iwadparm+1];
	    gamemode = D_InferGamemode(iwad);
	    D_SetLanguageFromIwad (iwad);
	    D_AddFile (iwad);
	    return;
	}
    }

    if (M_CheckParm ("-shdev"))
    {
	iwadFromFlag = true;
	gamemode = shareware;
	devparm = true;
	D_AddFile (DEVDATA"doom1.wad");
	D_AddFile (DEVMAPS"data_se/texture1.lmp");
	D_AddFile (DEVMAPS"data_se/pnames.lmp");
	strcpy (basedefault,DEVDATA"default.cfg");
	return;
    }

    if (M_CheckParm ("-regdev"))
    {
	iwadFromFlag = true;
	gamemode = registered;
	devparm = true;
	D_AddFile (DEVDATA"doom.wad");
	D_AddFile (DEVMAPS"data_se/texture1.lmp");
	D_AddFile (DEVMAPS"data_se/texture2.lmp");
	D_AddFile (DEVMAPS"data_se/pnames.lmp");
	strcpy (basedefault,DEVDATA"default.cfg");
	return;
    }

    if (M_CheckParm ("-comdev"))
    {
	iwadFromFlag = true;
	gamemode = commercial;
	devparm = true;
	/* I don't bother
	if(plutonia)
	    D_AddFile (DEVDATA"plutonia.wad");
	else if(tnt)
	    D_AddFile (DEVDATA"tnt.wad");
	else*/
	    D_AddFile (DEVDATA"doom2.wad");
	    
	D_AddFile (DEVMAPS"cdata/texture1.lmp");
	D_AddFile (DEVMAPS"cdata/pnames.lmp");
	strcpy (basedefault,DEVDATA"default.cfg");
	return;
    }

    // DOOM-0060: prefer the game the player last loaded (remembered across runs)
    // over the doom2-first auto-detect below. A stored path that no longer exists
    // just falls through to auto-detect.
    {
	char last[PATH_MAX];
	if (D_ReadLastGame(last, sizeof(last)) && !access(last, R_OK))
	{
	    gamemode = D_InferGamemode(last);
	    D_SetLanguageFromIwad (last);
	    D_AddFile (last);
	    return;
	}
    }

    for (i = 0; i < (int)(sizeof(iwads)/sizeof(iwads[0])); i++)
    {
	D_IwadPath (iwadpath, sizeof(iwadpath), doomwaddir, iwads[i].name);
	if (access (iwadpath, R_OK))
	    continue;
	gamemode = iwads[i].mode;
	D_SetLanguageFromIwad (iwadpath);
	D_AddFile (iwadpath);
	return;
    }

    // No IWAD found. Tell the user exactly what to do — the packaged builds
    // (Windows zip / Linux AppImage) have no room for a long readme, and the
    // game data is not redistributable, so this message is where most players
    // learn where the WAD goes (DOOM-0040).
    printf("No DOOM game data (IWAD) found in: %s\n", doomwaddir);
    printf("Put a .wad file (doom1.wad, doom.wad or doom2.wad) in that folder\n");
    printf("- next to the program - or run with: -iwad <path-to-your.wad>\n");
    printf("The free shareware doom1.wad works, and so does Freedoom\n");
    printf("(freedoom1.wad or freedoom2.wad, from freedoom.github.io).\n");
    printf("Game mode indeterminate.\n");
    gamemode = indetermined;

    // We don't abort. Let's see what the PWAD contains.
    //exit(1);
    //I_Error ("Game mode indeterminate\n");
}

//
// DOOM-0060 game-select: detect installed IWADs + relaunch into the other game.
//
// D_DetectIwads records one representative path per family so the game-select
// chooser (m_menu_game.c) can offer both and relaunch into the other. The pure
// filename->family classification lives in iwad_detect.h (unit-tested); here we
// only do the directory scan (I/O) and the relaunch. Independent of which IWAD
// IdentifyVersion loaded. See docs/specs/DOOM-0060-game-select.md.
//
static char	iwadDoom1Path[PATH_MAX];
static char	iwadDoom2Path[PATH_MAX];
static boolean	iwadBothPresent;

// The "is it installed?" predicate iwad_select_reps calls: build <dir>/<name> and
// test it for readability. `ctx` is the WAD directory.
static int D_IwadPresent (const char* name, void* ctx)
{
    char path[PATH_MAX];

    D_IwadPath(path, sizeof(path), (const char*)ctx, name);	// DOOM-0495
    return !access(path, R_OK);
}

void D_DetectIwads (void)
{
    // The preference-ordered scan itself lives in iwad_detect.h (iwad_select_reps)
    // so the unit test drives the same loop with an in-memory present-set instead
    // of a copy of it. Here we supply the I/O half and rebuild the directory paths
    // from the shared name list (the stack-local path buffers in IdentifyVersion
    // can't be reused).
    const char* dir = getenv("DOOMWADDIR");
    int d1, d2;

    if (!dir)
	dir = ".";
    iwadDoom1Path[0] = iwadDoom2Path[0] = '\0';

    iwad_select_reps(D_IwadPresent, (void*)dir, &d1, &d2);
    if (d1 >= 0)
	D_IwadPath(iwadDoom1Path, PATH_MAX, dir, IWAD_CANDIDATES[d1]);
    if (d2 >= 0)
	D_IwadPath(iwadDoom2Path, PATH_MAX, dir, IWAD_CANDIDATES[d2]);

    iwadBothPresent = (iwadDoom1Path[0] != '\0' && iwadDoom2Path[0] != '\0');
}

int D_BothGamesPresent (void)
{
    return iwadBothPresent;
}

const char* D_IwadPathForFamily (int family)
{
    return (family == IWAD_DOOM2) ? iwadDoom2Path : iwadDoom1Path;
}

// Relaunch the engine into a different IWAD in a fresh process (DOOM-0060's
// chosen approach: a clean boot sidesteps tearing down WAD-global state). The
// child gets an explicit -iwad, so it skips the game-select picker.
void D_RelaunchWithIwad (const char* iwadpath)
{
    char	exe[PATH_MAX];
    char*	newargv[4];

    // Resolve our own executable's real path -- myargv[0] may be a bare name
    // (found via $PATH) or a relative path that won't re-exec after a chdir.
    exe[0] = '\0';
#ifdef _WIN32
    if (GetModuleFileNameA(NULL, exe, sizeof(exe)) == 0)
	exe[0] = '\0';
#else
    {
	ssize_t n = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
	if (n > 0)
	    exe[n] = '\0';
	else
	    exe[0] = '\0';
    }
#endif
    if (!exe[0])
    {
	if (myargv[0] && myargv[0][0])
	    snprintf(exe, sizeof(exe), "%s", myargv[0]);
	else
	    I_Error("game-select: cannot locate the engine executable to relaunch");
    }

    newargv[0] = exe;
    newargv[1] = "-iwad";
    newargv[2] = (char*)iwadpath;
    newargv[3] = NULL;

#ifdef _WIN32
    // _spawnv joins the arguments into one command line that the child splits
    // again, so each goes quoted: an IWAD under "Program Files" stays one
    // argument. Quoted before the teardown, so a refusal still has a window.
    static char	quoted[3][2*PATH_MAX+3];
    const char*	spawnargv[4];
    int		i;

    for (i = 0; i < 3; i++)
    {
	if (!WinQuoteArg(newargv[i], quoted[i], sizeof(quoted[i])))
	    I_Error("game-select: relaunch argument too long: %s", newargv[i]);
	spawnargv[i] = quoted[i];
    }
    spawnargv[3] = NULL;

    // The parent lingers after _spawnv, so release the window + audio device
    // first (the I_Quit teardown, which also saves config), then hand off. A
    // failed spawn must NOT fall through to exit(0) -- that would silently quit
    // the running game reporting success.
    I_QuitTeardown();
    if (_spawnv(_P_NOWAIT, exe, spawnargv) < 0)
	I_Error("game-select: could not relaunch %s: %s", exe, strerror(errno));
    exit(0);
#else
    // execv replaces the process image; the kernel reclaims the window, GPU and
    // audio device with the old image. Our own shutdown does not run across
    // execv, so the frame ledger's close line, the net game's goodbye packets and
    // the config are done by hand. i_net.c opens its sockets close-on-exec, so
    // the new engine can bind the port. execv returns only on failure.
    D_LedgerFinish();
    D_QuitNetGame();
    M_SaveDefaults();
    execv(exe, newargv);
    I_Error("game-select: relaunch failed: %s", strerror(errno));
#endif
}

// The IWAD, and from it gamemode and gamemission; remembers it for next launch.
void D_IdentifyGame (void)
{
    IdentifyVersion ();
    if (gamemode == commercial)
	gamemission = D_InferGamemission (wadfiles[0]);	// DOOM-0463
    D_DetectIwads ();       // DOOM-0060: note which games are installed (for the chooser)
    // DOOM-0060: remember the game that just loaded, so the next launch defaults to
    // it instead of the doom2-first auto-detect. wadfiles[0] is the IWAD.
    // DOOM-0483: a test or measurement run leaves the player's choice alone.
    if (gamemode != indetermined && !D_IsTestRun (myargc, myargv))
	D_WriteLastGame (wadfiles[0]);
}
