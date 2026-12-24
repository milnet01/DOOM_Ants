// ledger_finish_test.cpp — DOOM-0764: how a -frameledger run ends.
//
// d_ledger.c is compiled in whole, with the real run_ledger.c behind it; what it
// links against from the rest of the engine is stubbed below.
//
//   C125: a file RL_Open refuses is closed and removed, not left empty and open.
//   D7:   a run that ends before the ledger opened says so, once; one that
//         did open says nothing more after its close line.
//   C119: a finished -timedemo (and -record) writes the close line before its I_Error,
//         which skips the quit teardown; G_CheckDemoStatus is read for it.
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../doomtype.h"
#include "../doomdef.h"
#include "../doomstat.h"
#include "../r_backend.h"
#include "../rb_vulkan.h"
#include "../run_ledger.c"
// d_ledger.c is C: it passes string literals as char*, which C++ warns about.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wwrite-strings"
#include "../d_ledger.c"
#pragma GCC diagnostic pop
#include "wiring_util.h"

// The engine's globals d_ledger.c reads.
GameMode_t	gamemode = shareware;
int		gameepisode = 1, gamemap = 1;
gamestate_t	gamestate = GS_LEVEL;
int		rendermode = RB_CLASSIC;
int		SCREENWIDTH = 320;
char*		wadfiles[2] = { nullptr, nullptr };
int		myargc = 0;
char**		myargv = nullptr;

int M_CheckParm (char*) { return 0; }
void I_Quit (void) { std::exit (0); }
void I_Error (char* error, ...)
{
    va_list	ap;
    va_start (ap, error);
    std::vfprintf (stderr, error, ap);
    va_end (ap);
    std::exit (1);
}
void RB_Vulkan_LedgerFacts (rl_facts_t*) {}

extern "C" {
Uint64 SDL_GetPerformanceCounter (void) { static Uint64 t; return t += 1000; }
Uint64 SDL_GetPerformanceFrequency (void) { return 1000000; }
int SDL_GetCPUCount (void) { return 1; }
const char* SDL_GetPlatform (void) { return "Linux"; }
}

static bool exists (const std::string& path)
{
    struct stat st;
    return stat (path.c_str(), &st) == 0;
}

// What fn printed to stdout, read back through a file in the build directory.
template <class F> static std::string printed (const std::string& file, F fn)
{
    std::fflush (stdout);
    const int saved = dup (1);
    const int fd = open (file.c_str(), O_CREAT | O_TRUNC | O_WRONLY, 0644);
    if (saved < 0 || fd < 0)
    {
	check (false, "stdout can be captured");
	return "";
    }
    dup2 (fd, 1);
    close (fd);
    fn ();
    std::fflush (stdout);
    dup2 (saved, 1);
    close (saved);
    std::string out = scrape_read (file);
    std::remove (file.c_str());
    return out;
}

int main()
{
    // In the build directory, not the system's temp directory.
    const std::string path = std::string (DOOM_TESTS_ROOT) + "/linux/ledger_finish_test.ledger";
    std::remove (path.c_str());

    // --- C125: RL_Open refuses (here because a run is already open). ---
    ledger_path = path.c_str();
    rl.active = 1;
    D_LedgerOpen ();
    rl.active = 0;
    check (ledger_failed, "a refused open marks the run failed");
    check (ledger_file == nullptr, "a refused open closes the file it opened");
    check (!exists (path), "a refused open leaves no empty file behind");
    std::remove (path.c_str());

    // --- D7: the run ends during the settling frames, before the ledger opened. ---
    const std::string out = std::string (DOOM_TESTS_ROOT) + "/linux/ledger_finish_test.stdout";
    ledger_path = path.c_str();
    ledger_failed = false;
    settled = 70;
    std::string said = printed (out, [] { D_LedgerFinish (); });
    check (said.find ("-frameledger: run ended after 70 of 120 settling frames; no file written") != std::string::npos,
	   "a run that ended before the ledger opened says how far it got");
    check (printed (out, [] { D_LedgerFinish (); }).empty(),
	   "a second finish says nothing more");
    check (!exists (path), "a run that never opened writes no file");

    // A failed open said why when it failed; the finish adds nothing.
    ledger_path = path.c_str();
    ledger_failed = true;
    check (printed (out, [] { D_LedgerFinish (); }).empty(),
	   "a run whose open failed adds nothing at the finish");

    // A run that opened: its finish writes the close line and says nothing.
    ledger_path = path.c_str();
    ledger_failed = false;
    settled = LEDGER_SETTLE;
    D_LedgerOpen ();
    check (RL_Active (), "the ledger opens once the settling frames are done");
    said = printed (out, [] { D_LedgerFinish (); });
    check (said.find ("no file written") == std::string::npos,
	   "a run that opened does not claim it wrote no file");
    check (!RL_Active () && ledger_file == nullptr, "the finish closes the run and its file");
    check (scrape_read (path).find ("# frameledger-close ") != std::string::npos,
	   "the opened run's file ends with its close line");
    check (printed (out, [] { D_LedgerFinish (); }).empty(),
	   "a finish after the run closed (a later quit) says nothing");
    std::remove (path.c_str());

    // --- DOOM-0839: a full disk is said, not passed over. ---
    ledger_path = "/dev/full";
    ledger_failed = false;
    D_LedgerOpen ();
    check (RL_Active (), "the ledger opens on a full disk");
    said = printed (out, [] { D_LedgerFinish (); });
    check (said.find ("-frameledger: /dev/full was not written whole") != std::string::npos,
	   "a run file that could not be written is named");

    // --- DOOM-0839: the header names a WAD, not the folders it is in. ---
    {
	const std::string wad = std::string (DOOM_TESTS_ROOT) + "/linux/C:\\Users\\bob\\doom.wad";
	std::fclose (std::fopen (wad.c_str (), "wb"));
	wadfiles[0] = const_cast<char*> (wad.c_str ());
	char inputs[512];
	D_BuildInputs (inputs, sizeof inputs);
	wadfiles[0] = nullptr;
	std::remove (wad.c_str ());
	check (std::string (inputs).find ("\"name\":\"doom.wad\"") != std::string::npos,
	       "a Windows path is cut at its last backslash too");
    }

    // --- C119: the timedemo's end finishes the ledger before I_Error. ---
    std::string b;
    if (get_body ("g_game.c", scrape_strip_code (slurp ("g_game.c")), "G_CheckDemoStatus", &b))
    {
	const std::string nb = nows (b);
	const size_t branch = nb.find ("if(timingdemo)");
	const size_t finish = nb.find ("D_LedgerFinish();", branch);
	const size_t error = nb.find ("I_Error(", branch);
	check (branch != std::string::npos && finish != std::string::npos && finish < error,
	       "a finished -timedemo closes the frame ledger before it exits through I_Error");

	// The same for a finished -record: after the demo is written, before its exit.
	const size_t written = nb.find ("M_WriteFile(demoname");
	const size_t rfinish = nb.find ("D_LedgerFinish();", written);
	const size_t failerr = nb.find ("I_Error(", written);
	const size_t recerr = nb.find ("I_Error(", failerr + 1);
	check (written != std::string::npos && rfinish != std::string::npos
	       && failerr != std::string::npos && rfinish < recerr,
	       "a finished -record closes the frame ledger before it exits through I_Error");
    }

    return check_summary ("ledger_finish");
}
