// Behaviour test for the sector tag chains in p_spec.c (DOOM-0682):
// P_InitTagLists builds one chain per bucket, and P_FindSectorFromLineTag walks
// it. Every tagged action (doors, lifts, floors, lights) finds its sectors
// through this, in the order it returns them, and that order must stay the
// 1997 scan's ascending order or recorded demos drift. So each case compares
// the chain walk against a plain scan over a synthetic map: tag 0, negative
// tags, and tags that share a bucket.
//
// Single-TU include of p_spec.c, with everything else it links against
// stubbed below; none of the stubs is reached by these cases.
#include "check_util.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "../z_zone.h"

// p_spec.c is C: Z_Malloc's void* converts silently there, not in C++.
struct VoidPtr { void* p; template<class T> operator T*() const { return (T*)p; } };
#define Z_Malloc(size, tag, user) (VoidPtr{(Z_Malloc)(size, tag, user)})

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wwrite-strings"
#include "../p_spec.c"
#pragma GCC diagnostic pop

// ---- Stubs for what p_spec.c links against ----
void I_Error (char* error, ...)
{
    std::printf ("  FAIL: unexpected I_Error: %s\n", error);
    std::exit (1);
}
void* (Z_Malloc) (int size, int, void*) { return std::malloc (size); }
sector_t*	sectors;
int		numsectors;
side_t*		sides;
line_t*		lines;
int		numlines;
int		myargc;
char**		myargv;
int		leveltime, totalsecret;
player_t	players[MAXPLAYERS];
int		consoleplayer;
boolean		deathmatch;
boolean		demoplayback, demorecording, netkeeps1997;
int*		texturetranslation;
int*		flattranslation;
button_t	buttonlist[MAXBUTTONS];
void P_ClearActiveCeilings (void) {}
void P_ClearActivePlats (void) {}
int M_CheckParm (char*) { return 0; }
int R_CheckTextureNumForName (char*) { return 0; }
int R_TextureNumForName (char*) { return 0; }
int W_CheckNumForName (char*) { return 0; }
int R_FlatNumForName (char*) { return 0; }
void P_AddThinker (thinker_t*) {}
int EV_Teleport (line_t*, int, mobj_t*) { return 0; }
int EV_DoDoor (line_t*, vldoor_e) { return 0; }
void EV_LightTurnOn (line_t*, int) {}
int EV_DoPlat (line_t*, plattype_e, int) { return 0; }
int EV_BuildStairs (line_t*, stair_e) { return 0; }
int EV_DoCeiling (line_t*, ceiling_e) { return 0; }
int EV_DoFloor (line_t*, floor_e) { return 0; }
void EV_StopPlat (line_t*) {}
void EV_StartLightStrobing (line_t*) {}
void EV_TurnTagLightsOff (line_t*) {}
int EV_CeilingCrushStop (line_t*) { return 0; }
void HU_TriggerSecret (void) {}
void P_DamageMobj (mobj_t*, mobj_t*, mobj_t*, int) {}
int P_Random (void) { return 0; }
void S_StartSound (void*, int) {}
void G_ExitLevel (void) {}
void G_SecretExitLevel (void) {}
void T_MoveFloor (floormove_t*) {}
void P_SpawnLightFlash (sector_t*) {}
void P_SpawnFireFlicker (sector_t*) {}
void P_SpawnDoorRaiseIn5Mins (sector_t*, int) {}
void P_SpawnStrobeFlash (sector_t*, int, int) {}
void P_SpawnDoorCloseIn30 (sector_t*) {}
void P_SpawnGlowingLight (sector_t*) {}
void P_ChangeSwitchTexture (line_t*, int) {}

// ---- The map under test ----
// sectors[] sits between two guard bands, so a chain built with a bucket
// outside 0..numsectors-1 shows up as a changed guard byte.
#define GUARD	8
static std::vector<sector_t>	storage;

static void load_tags (const std::vector<short>& tags)
{
    storage.assign (tags.size () + 2*GUARD, sector_t ());
    std::memset (storage.data (), 0xA5, storage.size () * sizeof (sector_t));
    sectors = storage.data () + GUARD;
    numsectors = (int) tags.size ();
    for (int i = 0; i < numsectors; i++)
	sectors[i].tag = tags[i];
    P_InitTagLists ();
}

static bool guards_intact ()
{
    const unsigned char*	b = (const unsigned char*) storage.data ();
    const size_t		band = GUARD * sizeof (sector_t);
    const size_t		tail = (GUARD + numsectors) * sizeof (sector_t);

    for (size_t i = 0; i < band; i++)
	if (b[i] != 0xA5 || b[tail + i] != 0xA5)
	    return false;
    return true;
}

// The 1997 answer: the first sector after start with the tag, or -1.
static int scan_next (short tag, int start)
{
    for (int i = start + 1; i < numsectors; i++)
	if (sectors[i].tag == tag)
	    return i;
    return -1;
}

// Every start from -1 to past the end, for one tag: does the chain answer
// as the scan does?
static bool matches_scan (short tag)
{
    line_t	line;

    std::memset (&line, 0, sizeof (line));
    line.tag = tag;
    for (int start = -1; start <= numsectors; start++)
	if (P_FindSectorFromLineTag (&line, start) != scan_next (tag, start))
	    return false;
    return true;
}

// The whole walk a tagged action makes, from -1 until -1.
static std::vector<int> walk (short tag)
{
    line_t		line;
    std::vector<int>	found;

    std::memset (&line, 0, sizeof (line));
    line.tag = tag;
    for (int i = P_FindSectorFromLineTag (&line, -1); i >= 0; i = P_FindSectorFromLineTag (&line, i))
	found.push_back (i);
    return found;
}

int main ()
{
    // Seven sectors: tags 5 and 12 share bucket 5 (12 mod 7), and -3 reads
    // as 65533, bucket 6.
    load_tags ({ 12, 5, 0, -3, 5, 12, 0 });
    check (guards_intact (), "building the chains writes nothing outside sectors[]");
    check (walk (5) == std::vector<int> ({ 1, 4 }), "tag 5 finds sectors 1 then 4");
    check (walk (12) == std::vector<int> ({ 0, 5 }), "tag 12, sharing tag 5's bucket, finds sectors 0 then 5");
    check (walk (0) == std::vector<int> ({ 2, 6 }), "tag 0 finds sectors 2 then 6");
    check (walk (-3) == std::vector<int> ({ 3 }), "negative tag -3 finds sector 3");
    check (walk (19).empty (), "tag 19, in a used bucket but on no sector, finds nothing");
    check (matches_scan (5) && matches_scan (12) && matches_scan (0) && matches_scan (-3) && matches_scan (19),
	   "every start, including one on another tag, answers as the scan does");

    // The extremes of a short tag.
    load_tags ({ -32768, 32767, -1, -32768, 32767, -1 });
    check (guards_intact (), "extreme tags write nothing outside sectors[]");
    check (matches_scan (-32768) && matches_scan (32767) && matches_scan (-1),
	   "tags -32768, 32767 and -1 answer as the scan does");

    // One sector: every tag shares bucket 0.
    load_tags ({ 7 });
    check (walk (7) == std::vector<int> ({ 0 }) && walk (8).empty (), "a one-sector map finds its own tag only");

    // Many random maps: few tags, so buckets collide and chains run long.
    {
	unsigned	seed = 12345;
	bool		all = true;
	bool		guards = true;

	for (int map = 0; map < 400 && all; map++)
	{
	    std::vector<short>	tags;
	    seed = seed*1103515245u + 12345u;
	    const int		count = 1 + (int)((seed >> 16) % 60);

	    for (int i = 0; i < count; i++)
	    {
		seed = seed*1103515245u + 12345u;
		tags.push_back ((short)((int)((seed >> 16) % 13) - 4));
	    }
	    load_tags (tags);
	    guards = guards && guards_intact ();
	    for (short t = -6; t <= 10; t++)
		all = all && matches_scan (t);
	}
	check (guards, "random maps: nothing outside sectors[] is written");
	check (all, "random maps: every tag and start answers as the scan does");
    }

    return check_summary ("tag_lists_test");
}
