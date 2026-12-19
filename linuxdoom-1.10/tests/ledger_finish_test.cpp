// ledger_finish_test.cpp — DOOM-0764: how a -frameledger run ends.
//
// d_ledger.c is compiled in whole, with the real run_ledger.c behind it; what it
// links against from the rest of the engine is stubbed below.
//
//   C125: a file RL_Open refuses is closed and removed, not left empty and open.
//   C119: a finished -timedemo writes the close line before its result's I_Error,
//         which skips the quit teardown; G_CheckDemoStatus is read for it.
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <sys/stat.h>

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
char*		wadfiles[1] = { nullptr };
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
    }

    return check_summary ("ledger_finish");
}
