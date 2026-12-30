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
//	Testing tools: -warpto in every build; in a DEV=1 build, also -inspect,
//	-freeze and the note written beside an F12 capture.
//
//-----------------------------------------------------------------------------

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <limits.h>
#include <time.h>

#include "doomdef.h"
#include "doomstat.h"
#include "m_argv.h"
#include "i_system.h"
#include "p_local.h"
#include "r_state.h"
#ifdef DOOM_DEV
#include "m_misc.h"
#include "i_video.h"		// DOOM-0650: I_LightLabSummary for the shot note
#include "d_main.h"
#include "r_backend.h"		// DOOM-0501: rendermode, RB_ModeName for the shot note
#include "rb_vulkan.h"		// rb_rtdebug, rb_lightlab, rb_flashlight for the shot note
#endif

#include "g_game.h"


//
// G_WarpToSpot  (DOOM-0268)
// `-warpto X Y [ANGLE]` drops the player at an arbitrary map position right after
// the level loads, instead of at the map's start Thing. Its reason for existing is
// testing: a renderer bug that only reproduces at one spot in one room previously
// needed a human to walk there, which meant every diagnosis was a guess and every
// fix needed a play-test round-trip to check. Paired with -shotverify (capture a
// PNG and exit) this makes such a spot reproducible headlessly, in any tier.
//
// X and Y are DOOM map units, exactly as the `/` diagnostic and any map editor
// print them. ANGLE is optional, in degrees, 0 = east and counter-clockwise (the
// same convention as a Thing's angle); omitted leaves the start Thing's facing.
// The player is dropped onto the destination sector's floor, so Z needs no arg.
//
void G_WarpToSpot (void)
{
    int       p;
    mobj_t*   mo;
    sector_t* sec;
    fixed_t   x, y;

    p = M_CheckParm ("-warpto");
    if (!p || p >= myargc - 2)
        return;

    mo = players[consoleplayer].mo;
    if (!mo)
        return;

    // DOOM-0401: the operands were shifted by FRACBITS with no range test, so
    // a large number overflowed int -- signed overflow, which is undefined
    // rather than merely wrong. A DOOM map coordinate is a short in the
    // VERTEXES lump, so that range is the whole of what a real spot can be,
    // and a value outside it is an operator typo worth naming.
    {
	int ax = atoi (myargv[p+1]);
	int ay = atoi (myargv[p+2]);

	if (ax < SHRT_MIN || ax > SHRT_MAX || ay < SHRT_MIN || ay > SHRT_MAX)
	    I_Error ("-warpto: (%d,%d) is outside DOOM's map coordinate range "
		     "(%d to %d)", ax, ay, SHRT_MIN, SHRT_MAX);

	x = ax << FRACBITS;
	y = ay << FRACBITS;
    }

    // Move the thing properly: unlink from the old blockmap/sector lists, set the
    // position, relink. Setting mo->x/y directly would leave it indexed under its
    // old subsector and every sight/collision test would use the wrong one.
    P_UnsetThingPosition (mo);
    mo->x = x;
    mo->y = y;
    P_SetThingPosition (mo);

    sec        = mo->subsector->sector;
    mo->z      = sec->floorheight;
    mo->floorz = sec->floorheight;
    mo->ceilingz = sec->ceilingheight;

    // Optional third arg: facing, in degrees.
    if (p < myargc - 3 && myargv[p+3][0] != '-')
        mo->angle = (angle_t)(((int64_t)atoi (myargv[p+3]) * ANG90) / 90);

    players[consoleplayer].viewz = mo->z + VIEWHEIGHT;
    players[consoleplayer].mo->momx = players[consoleplayer].mo->momy = 0;
    players[consoleplayer].mo->momz = 0;

    printf ("-warpto: player placed at (%d,%d,%d) angle=%u sector=%d "
            "floor=%d ceil=%d\n",
            mo->x >> FRACBITS, mo->y >> FRACBITS, mo->z >> FRACBITS,
            AngleToWholeDegrees (mo->angle), (int)(sec - sectors),
            sec->floorheight >> FRACBITS, sec->ceilingheight >> FRACBITS);
    fflush (stdout);
}

#ifdef DOOM_DEV
//
// G_DevShotInfo  (DOOM-0501)
// Writes shot-NNNN.txt beside the dev-shots/shot-NNNN.png just saved: where the
// player stood, how the frame was drawn, and a -warp/-warpto line that stands
// them there again. A screenshot of a bug is only useful if the spot can be
// found again, and the picture alone does not say where it was taken.
//
// The whole config goes in, not only the renderer: a hidden toggle in ~/.doomrc
// has faked a regression before, and a note naming only the tier would hide it.
//
void G_DevShotInfo (const char* pngpath, int w, int h)
{
    char	path[256];
    size_t	n = strlen (pngpath);
    FILE*	f;
    mobj_t*	mo = players[consoleplayer].mo;
    time_t	now = time (NULL);
    char	when[32];
    unsigned	deg;

    if (n < 4 || n - 4 + sizeof ".txt" > sizeof path || !mo)
	return;
    memcpy (path, pngpath, n - 4);
    strcpy (path + n - 4, ".txt");
    f = fopen (path, "w");
    if (!f)
    {
	fprintf (stderr, "dev: could not write %s\n", path);
	return;
    }

    deg = AngleToWholeDegrees (mo->angle);
    strftime (when, sizeof when, "%Y-%m-%d %H:%M:%S", localtime (&now));

    fprintf (f, "# DOOM_Ants F12 capture: where it was taken and how it was drawn.\n");
    fprintf (f, "shot:\t\t%s\n", pngpath);
    fprintf (f, "taken:\t\t%s\n", when);
    fprintf (f, "iwad:\t\t%s\n", wadfiles[0] ? wadfiles[0] : "?");
    if (gamemode == commercial)
	fprintf (f, "map:\t\tMAP%02d\n", gamemap);
    else
	fprintf (f, "map:\t\tE%dM%d\n", gameepisode, gamemap);
    fprintf (f, "skill:\t\t%d\n", gameskill + 1);
    fprintf (f, "position:\t%d %d %d\t(x y z, map units)\n",
	     mo->x >> FRACBITS, mo->y >> FRACBITS, mo->z >> FRACBITS);
    fprintf (f, "angle:\t\t%u\t(degrees, 0 = east, counter-clockwise)\n", deg);
    fprintf (f, "sector:\t\t%d\n", (int)(mo->subsector->sector - sectors));
    fprintf (f, "renderer:\t%s, ray tracing %s\n", RB_ModeName (rendermode),
	     rendermode != RB_CLASSIC && rb_rtdebug == 6 ? "on" : "off");
    fprintf (f, "image:\t\t%dx%d\n", w, h);
    // DOOM-0650: in the light lab, which kinds of light were on.
    if (lightlab)
    {
	char		lab[64];

	I_LightLabSummary (lab, (int)sizeof lab);
	fprintf (f, "light lab:\t%s\t(-lightlab %d, torch %s)\n", lab, rb_lightlab,
		 rb_flashlight ? "on" : "off");
    }
    fprintf (f, "launched:\t");
    for (int i = 1; i < myargc; i++)
	fprintf (f, "%s%s", i > 1 ? " " : "", myargv[i]);
    fprintf (f, "\n");
    if (gamemode == commercial)
	fprintf (f, "repeat:\t\t-warp %d", gamemap);
    else
	fprintf (f, "repeat:\t\t-warp %d %d", gameepisode, gamemap);
    fprintf (f, " -skill %d -warpto %d %d %u", gameskill + 1,
	     mo->x >> FRACBITS, mo->y >> FRACBITS, deg);
    if (lightlab)
    {
	fprintf (f, " -lightlab %d", rb_lightlab);
    }
    fprintf (f, "\n");
    fprintf (f, "\n# settings this frame was drawn with (config file format)\n");
    M_WriteDefaults (f);

    if (fclose (f) != 0)
	fprintf (stderr, "dev: could not write %s\n", path);
    else
	printf ("dev: wrote %s\n", path);
}

//
// G_DevStateLog  (DOOM-0425)
// `-statelog FILE` writes one line a drawn frame with where the player is and what they
// have; under -timedemo that is one line a tic. scripts/play_script.py reads it back by
// column name, so a run can check a door opened or a key was taken, not only show it.
//
void G_DevStateLog (void)
{
    static FILE*	f;
    static boolean	asked;
    const player_t*	p = &players[consoleplayer];
    int			i, keys = 0, live = 0;
    const thinker_t*	th;

    if (!asked)
    {
	const int	arg = M_CheckParm ("-statelog");

	asked = true;
	if (arg && arg + 1 < myargc)
	{
	    f = fopen (myargv[arg + 1], "w");
	    if (!f)
		I_Error ("-statelog: could not write %s", myargv[arg + 1]);
	    fprintf (f, "tic,state,episode,map,x,y,z,angle,sector,floor,ceiling,health,armour,"
		     "weapon,ammo,keys,kills,items,secrets,monsters\n");
	}
    }
    if (!f || gamestate != GS_LEVEL || !p->mo)
	return;

    for (i = 0; i < NUMCARDS; i++)
	keys |= p->cards[i] ? 1 << i : 0;
    for (th = thinkercap.next; th != &thinkercap; th = th->next)
	if (th->function.acp1 == (actionf_p1)P_MobjThinker)
	{
	    const mobj_t*	mo = (const mobj_t*)th;

	    live += (mo->flags & MF_COUNTKILL) && mo->health > 0;
	}
    fprintf (f, "%d,%d,%d,%d,%d,%d,%d,%u,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d\n",
	     gametic, p->playerstate, gameepisode, gamemap,
	     p->mo->x >> FRACBITS, p->mo->y >> FRACBITS, p->mo->z >> FRACBITS,
	     AngleToWholeDegrees (p->mo->angle), (int)(p->mo->subsector->sector - sectors),
	     p->mo->subsector->sector->floorheight >> FRACBITS,
	     p->mo->subsector->sector->ceilingheight >> FRACBITS,
	     p->health, p->armorpoints, p->readyweapon + 1,
	     weaponinfo[p->readyweapon].ammo == am_noammo ? -1 : p->ammo[weaponinfo[p->readyweapon].ammo],
	     keys, p->killcount, p->itemcount, p->secretcount, live);
    fflush (f);
}

//
// G_DevInspectFromArgv  (DOOM-0294)
// `-inspect` applies the developer menu's Inspect preset as the level loads, and
// `-freeze` holds the monsters still. Both already exist as menu rows; what they
// did not have was a route in from argv, and a menu is exactly what an automated
// run cannot reach -- keypresses cannot be injected into a Wayland client.
// 
// That gap is not cosmetic, because a capture taken in a live level is not a
// measurement. Two captures meant to differ only by an effect toggle also differ
// by however far a monster walked between them and by whatever the nukage took
// off the health counter, and that motion is indistinguishable from the effect
// under test -- measured here as 15% of pixels moved on an A/B whose real signal
// was a tenth of that. An A/B needs the world to hold still.
// 
// Runs on every level load rather than once at startup, so the state survives
// a level change the same way the menu's does.
// 
void G_DevInspectFromArgv (void)
{
    player_t*	p = &players[consoleplayer];

    if (M_CheckParm ("-inspect"))
    {
	// The same pair M_DevMode sets, and it takes both: CF_NOTARGET blocks new
	// acquisition, P_ForgetPlayerTargets drops the monsters already awake.
	// God mode is what stops a nukage floor ending the shot -- the player is
	// dropped onto the destination sector's floor, which for a liquid fixture
	// is the liquid.
	p->cheats |= CF_NOTARGET | CF_GODMODE;
	P_ForgetPlayerTargets ();
	printf ("-inspect: monsters ignore you, nothing can hurt you\n");
	fflush (stdout);
    }

    if (M_CheckParm ("-freeze"))
    {
	dev_freezemonsters = 1;
	printf ("-freeze: monsters and missiles held still\n");
	fflush (stdout);
    }
}
#endif
