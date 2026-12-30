// d_ledger.c — DOOM-0502: the engine's side of a frameledger benchmark run.
//
//   -frameledger FILE           write the run to FILE
//   -frameledger-frames N       stop and quit after N recorded frames
//   -frameledger-scene NAME     the header's scene; defaults to the first level
//   -frameledger-display NAME   the header's display: onscreen (the default),
//                               headless (a private display) or offscreen
//
// run_ledger.c owns the file. This owns what only the running engine knows: the
// flags, the clock, the machine readings, and which level a frame belongs to.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <SDL.h>

#include "frameledger.h"

#include "doomdef.h"
#include "doomstat.h"
#include "d_ledger.h"
#include "i_system.h"
#include "m_argv.h"
#include "m_misc.h"
#include "r_backend.h"
#include "rb_vulkan.h"
#include "run_ledger.h"

// The Makefile writes this. A syntax-only check, which runs no Makefile rule, has none.
#if __has_include("build_stamp.h")
#include "build_stamp.h"
#else
#define BUILD_COMMIT "unknown"
#define BUILD_DIRTY 1
#endif

extern char* wadfiles[];

// A frame's rows are a few hundred bytes, and the buffer writes itself out at
// every frame boundary, so only a single frame's rows must fit.
#define LEDGER_BUFFER	(16 * 1024 * 1024)

// Rendered frames each run draws in the level before its first recorded frame: the
// HD load lands in the first of them, and the denoiser's history fills in about a
// second of the rest. A frame that load lengthened would fail the budget alone.
#define LEDGER_SETTLE	120

static const char*	ledger_path;
static long long	ledger_frames;
static const char*	ledger_scene;
static const char*	ledger_display = "onscreen";
static double		load_start = -1;
static double		gpu_busy_start = -1;
static int		settled;
static FILE*		ledger_file;
static boolean		ledger_failed;

// CPU load as a share of the machine; below 0 where it cannot be read. Linux only:
// the format's Windows reading is a different measure, and absent means unknown.
static double D_ReadLoad (void)
{
    double load = -1;
    FILE* f = fopen ("/proc/loadavg", "r");
    if (f)
    {
	if (fscanf (f, "%lf", &load) != 1)
	    load = -1;
	fclose (f);
    }
    return load < 0 ? -1 : load / SDL_GetCPUCount ();
}

// The busiest GPU's busy share; below 0 where the driver does not say. amdgpu has
// this file; a card that lacks it simply is not counted.
static double D_ReadGpuBusy (void)
{
    double busiest = -1;
    int card;
    for (card = 0; card < 4; card++)
    {
	char path[64];
	int pct;
	FILE* f;
	snprintf (path, sizeof path, "/sys/class/drm/card%d/device/gpu_busy_percent", card);
	f = fopen (path, "r");
	if (!f)
	    continue;
	if (fscanf (f, "%d", &pct) == 1 && pct > busiest)
	    busiest = pct;
	fclose (f);
    }
    return busiest;
}

static double D_LedgerNowMs (void)
{
    return (double)SDL_GetPerformanceCounter () * 1000.0
	 / (double)SDL_GetPerformanceFrequency ();
}

void D_LedgerInit (void)
{
    int p = M_CheckParm ("-frameledger");
    if (!p || p + 1 >= myargc)
	return;
    ledger_path = myargv[p + 1];

    p = M_CheckParm ("-frameledger-frames");
    if (p && p + 1 < myargc)
    {
	ledger_frames = atoll (myargv[p + 1]);
	if (ledger_frames < 0)
	    I_Error ("-frameledger-frames takes 0 (no limit) or more, not %s",
		     myargv[p + 1]);
    }
    p = M_CheckParm ("-frameledger-scene");
    if (p && p + 1 < myargc)
	ledger_scene = myargv[p + 1];
    p = M_CheckParm ("-frameledger-display");
    if (p && p + 1 < myargc)
    {
	// FLED-0001 allows these three only; any other word makes a file check refuses.
	ledger_display = myargv[p + 1];
	if (strcmp (ledger_display, "onscreen") && strcmp (ledger_display, "headless")
	    && strcmp (ledger_display, "offscreen"))
	    I_Error ("-frameledger-display takes onscreen, headless or offscreen, not %s",
		     ledger_display);
    }

    // Before the engine loads anything, so they measure the machine, not this run.
    load_start = D_ReadLoad ();
    gpu_busy_start = D_ReadGpuBusy ();
}

// The header's inputs: the WADs by name, hash and size, so two runs can prove
// they ran the same game data. The list can be short, with no message: a WAD
// that cannot be hashed is left out, and it stops when out is nearly full.
static void D_BuildInputs (char* out, size_t n)
{
    size_t used = 0;
    int i;
    used += snprintf (out + used, n - used, "[");
    for (i = 0; wadfiles[i] && used + 256 < n; i++)
    {
	char hash[72], name[128];
	long long bytes;
	// Both separators: a Windows path would otherwise go in whole, with the
	// account name in it.
	const char* base = wadfiles[i];
	const char* c;
	for (c = base; *c; c++)
	    if (*c == '/' || *c == '\\')
		base = c + 1;
	if (!RL_HashFile (wadfiles[i], hash, &bytes))
	    continue;
	fled_json_escape (name, sizeof name, base);
	used += snprintf (out + used, n - used, "%s{\"name\":\"%s\",\"hash\":\"%s\",\"bytes\":%lld}",
			  used > 1 ? "," : "", name, hash, bytes);
    }
    snprintf (out + used, n - used, "]");
}

// Hashed at load, not when the run opens: the open comes after the settling frames,
// inside the level, and a hash there stalls live play and starts frame 0 late.
static char ledger_inputs[2048] = "[]";

void D_LedgerReadInputs (void)
{
    if (ledger_path)
	D_BuildInputs (ledger_inputs, sizeof ledger_inputs);
}

static void D_LevelName (char* out, size_t n)
{
    if (gamemode == commercial)
	snprintf (out, n, "map%02d", gamemap);
    else
	snprintf (out, n, "e%dm%d", gameepisode, gamemap);
}

static void D_LedgerOpen (void)
{
    static char		run_id[FLED_RUN_ID_MAX], started[32], scene[32], settings[1024];
    rl_facts_t		f;
    time_t		now = time (NULL);
    const struct tm*	utc = gmtime (&now);

    // gmtime has no answer for a clock outside its range, and a run with no
    // start time is not one the analyser can place.
    if (!utc || !strftime (started, sizeof started, "%Y-%m-%dT%H:%M:%SZ", utc))
    {
	printf ("-frameledger: the clock gave no usable time; this run writes no file.\n");
	ledger_failed = true;
	return;
    }
    memset (&f, 0, sizeof f);
    snprintf (run_id, sizeof run_id, "doom-%s-%llu", started,
	      (unsigned long long)(SDL_GetPerformanceCounter () % 1000000));
    D_LevelName (scene, sizeof scene);

    f.run_id = run_id;
    f.commit = BUILD_COMMIT;
    f.dirty = BUILD_DIRTY;
#ifdef DOOM_DEV
    f.build_type = "dev";
#else
    f.build_type = "release";
#endif
    f.display = ledger_display;
    f.scene = ledger_scene ? ledger_scene : scene;
    f.settling_frames = LEDGER_SETTLE;
    f.settled_frames = settled;
    f.os = SDL_GetPlatform ();
    f.started_utc = started;
    f.inputs_json = ledger_inputs;
    f.load_start = load_start;
    f.gpu_busy_start = gpu_busy_start;

    if (rendermode == RB_CLASSIC)
    {
	// No GPU work and no API to name: every frame is CPU work, drawn in software.
	f.device = f.renderer = f.driver = "none";
	f.api = "sdl2-software";
	f.tier = "classic";
	f.width = SCREENWIDTH;
	f.height = SCREENHEIGHT;
	f.render_scale_pct = 100;
    }
    else
    {
	f.tier = rendermode == RB_RT3D ? "ultra" : "solid";
	M_EffectSettingsJson (settings, sizeof settings);
	f.settings_json = settings;
	RB_Vulkan_LedgerFacts (&f);
    }

    ledger_file = fopen (ledger_path, "wb");
    if (!ledger_file || !RL_Open (ledger_file, &f, LEDGER_BUFFER, ledger_frames))
    {
	// The file RL_Open refused holds nothing: close it and leave none behind.
	if (ledger_file)
	{
	    fclose (ledger_file);
	    ledger_file = NULL;
	    remove (ledger_path);
	}
	printf ("-frameledger: could not start writing %s; this run writes no file.\n",
		ledger_path);
	ledger_failed = true;
	return;
    }
    printf ("-frameledger: recording to %s after %d settling frames.\n", ledger_path, settled);
}

void D_LedgerFrameBegin (void)
{
    if (!ledger_path || ledger_failed)
	return;

    if (!RL_Active ())
    {
	if (gamestate != GS_LEVEL)
	    return;
	if (settled < LEDGER_SETTLE)
	{
	    settled++;
	    return;
	}
	D_LedgerOpen ();
	if (!RL_Active ())
	    return;
    }

    if (RL_FrameBegin (D_LedgerNowMs ()))
    {
	printf ("-frameledger: %lld frames recorded.\n", ledger_frames);
	I_Quit ();
    }
}

// After the tics ran, since a tic is what changes the level. What the frame has
// done by now is the game's own CPU work, the only part of it the renderer's
// timers cannot see. On the tic-locked path (Classic, a demo) it also holds the
// wait for the next tic, so cpu/game and frame/cpu_span mean little there.
void D_LedgerAfterTics (int tics, double tic_ms)
{
    char level[32], segment[48];

    if (!RL_Active ())
	return;
    if (gamestate == GS_LEVEL)
    {
	D_LevelName (level, sizeof level);
	snprintf (segment, sizeof segment, "level:%s", level);
    }
    else
	snprintf (segment, sizeof segment, "screen:%d", (int)gamestate);
    RL_SetSegment (segment);
    if (tics > 0)
	RL_Event ("tic", (double)tics);
    RL_CpuPass ("game", tic_ms);
}

double D_LedgerClockMs (void)
{
    return ledger_path ? D_LedgerNowMs () : 0.0;
}

void D_LedgerFinish (void)
{
    if (!ledger_path)
	return;
    if (RL_Active ())
    {
	const int whole = RL_Finish (D_LedgerNowMs (), D_ReadLoad (),
				     D_ReadGpuBusy ());
	// fclose writes what stdio still holds, so it can fail too.
	if (fclose (ledger_file) != 0 || !whole)
	    printf ("-frameledger: %s was not written whole; the disk may be "
		    "full.\n", ledger_path);
	ledger_file = NULL;
    }
    else if (!ledger_failed)	// a failed open already said why
	printf ("-frameledger: run ended after %d of %d settling frames; no file written.\n",
		settled, LEDGER_SETTLE);
    // Finished: a later quit's teardown has nothing left to do or say.
    ledger_path = NULL;
}
