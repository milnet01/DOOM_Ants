// Emacs style mode select   -*- C++ -*- 
//-----------------------------------------------------------------------------
//
// $Id:$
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
// $Log:$
//
// DESCRIPTION:  none
//
//-----------------------------------------------------------------------------


static const char
rcsid[] __attribute__((used)) = "$Id: g_game.c,v 1.8 1997/02/03 22:45:09 b1 Exp $";

#include <string.h>
#include <stdlib.h>
#include <stdint.h>
#include <limits.h>
#include <time.h>

#include "doomdef.h" 
#include "doomstat.h"

#include "z_zone.h"
#include "f_finale.h"
#include "m_argv.h"
#include "m_misc.h"
#include "m_menu.h"
#include "m_random.h"
#include "i_system.h"
#include "i_video.h"		// DOOM-0650: I_LightLabSummary for the shot note

#include "p_setup.h"
#include "p_saveg.h"
#include "p_tick.h"

#include "d_main.h"

#include "wi_stuff.h"
#include "hu_stuff.h"
#include "st_stuff.h"
#include "am_map.h"

// Needs access to LFB.
#include "v_video.h"

#include "w_wad.h"

#include "p_local.h" 

#include "s_sound.h"

// Data.
#include "dstrings.h"
#include "sounds.h"

// SKY handling - still the wrong place.
#include "r_data.h"
#include "r_sky.h"
#include "r_backend.h"		// DOOM-0501: rendermode, RB_ModeName for the shot note



#include "g_game.h"
#include "bot_play.h"

#include "save_signature.h"
#include "demo_bounds.h"


// 512 KiB: the save buffer's STARTING size. The original 0x2c000 (180 KiB)
// was sized for 1997 32-bit structs; on 64-bit every saved pointer field
// doubles, so a busy stock level's save (mobjs are the bulk, ~700 * ~256 B on
// DOOM II's biggest maps ≈ 220 KiB) can exceed it. 512 KiB leaves >2x headroom.
//
// It is not a limit. DOOM-0374 made every write in G_DoSaveGame ask P_SaveRoom
// first, and DOOM-0421 made P_SaveRoom grow the buffer when a write does not
// fit, so a large PWAD's save regrows past this rather than being refused.
#define SAVEGAMESIZE	0x80000
#define SAVESTRINGSIZE	24



boolean	G_CheckDemoStatus (void); 
void	G_ReadDemoTiccmd (ticcmd_t* cmd); 
void	G_WriteDemoTiccmd (ticcmd_t* cmd); 
void	G_PlayerReborn (int player); 
void	G_InitNew (skill_t skill, int episode, int map); 
 
void	G_DoReborn (int playernum); 
 
void	G_DoLoadLevel (void); 
void	G_DoNewGame (void); 
void	G_DoLoadGame (void); 
void	G_DoPlayDemo (void); 
void	G_DoCompleted (void); 
void	G_DoVictory (void); 
void	G_DoWorldDone (void); 
void	G_DoSaveGame (void); 
 
 
gameaction_t    gameaction; 
gamestate_t     gamestate; 
skill_t         gameskill; 
boolean		respawnmonsters;
int             gameepisode; 
int             gamemap; 
 
boolean         paused; 
boolean         sendpause;             	// send a pause event next tic 
boolean         sendsave;             	// send a save event next tic 
boolean         usergame;               // ok to save / end game 
 
boolean         timingdemo;             // if true, exit with report on completion 
boolean         nodrawers;              // for comparative timing purposes 
int             starttime;          	// for comparative timing purposes  	 
 
boolean         viewactive; 
 
boolean         deathmatch;           	// only if started as net death 
boolean         netgame;                // only true if packets are broadcast 
boolean         playeringame[MAXPLAYERS]; 
player_t        players[MAXPLAYERS]; 
 
int             consoleplayer;          // player taking events and displaying 
int             displayplayer;          // view being displayed 
int             gametic; 
int             levelstarttic;          // gametic at level start 
int             totalkills, totalitems, totalsecret;    // for intermission 
 
char            demoname[32]; 
boolean         demorecording; 
boolean         demoplayback; 
boolean		netdemo; 
byte*		demobuffer;
byte*		demo_p;
byte*		demoend; 
boolean         singledemo;            	// quit after playing a demo from cmdline 
 
boolean         precache = true;        // if true, load all graphics at start 
 
wbstartstruct_t wminfo;               	// parms for world map / intermission 
 
short		consistancy[MAXPLAYERS][BACKUPTICS]; 
 
byte*		savebuffer;
 
 
// 
// controls (have defaults) 
// 
int             key_right;
int		key_left;

int		key_up;
int		key_down; 
int             key_strafeleft;
int		key_straferight; 
int             key_fire;
int		key_use;
int		key_strafe;
int		key_speed; 
 
int             mousebfire; 
int             mousebstrafe; 
int             mousebforward; 
 
int             joybfire; 
int             joybstrafe; 
int             joybuse; 
int             joybspeed; 
 
 
 
#define MAXPLMOVE		(forwardmove[1]) 
 
#define TURBOTHRESHOLD	0x32

fixed_t		forwardmove[2] = {0x19, 0x32}; 
fixed_t		sidemove[2] = {0x18, 0x28}; 
fixed_t		angleturn[3] = {640, 1280, 320};	// + slow turn 

#define SLOWTURNTICS	6 
 

boolean         gamekeydown[NUMKEYS]; 
int             turnheld;				// for accelerative turning 
 
boolean		mousearray[4]; 
boolean*	mousebuttons = &mousearray[1];		// allow [-1]

// mouse values are used once
int             mousex;
int		mousey;
int		weaponcycle;	// DOOM-0153: pending weapon-cycle steps (+next/-prev): mouse wheel + D-pad

int             dclicktime;
int		dclickstate;
int		dclicks; 
int             dclicktime2;
int		dclickstate2;
int		dclicks2;

// joystick values are repeated 
int             joyxmove;
int		joyymove;
boolean         joyarray[5]; 
boolean*	joybuttons = &joyarray[1];		// allow [-1] 
 
int		savegameslot; 
char		savedescription[32]; 
 
 
#define	BODYQUESIZE	32

mobj_t*		bodyque[BODYQUESIZE]; 
int		bodyqueslot; 
 
 
 
 
//
// DOOM-0153: weapon-cycling helpers (mouse wheel + gamepad D-pad).
// A weapon maps to its number-key slot (0-6); the chainsaw shares the fist slot
// (0) and the super shotgun shares the shotgun slot (2). Cycling walks to the next
// slot the player owns and emits it through the normal BT_CHANGE weapon bits, so
// it behaves exactly like tapping a number key (demo/net safe).
//
static int G_WeaponSlot (weapontype_t w)
{
    if (w == wp_chainsaw)		return 0;	// shares fist
    if (w == wp_supershotgun)		return 2;	// shares shotgun
    if (w >= wp_fist && w <= wp_bfg)	return (int)w;	// fist0 .. bfg6 map 1:1
    return 0;
}

static boolean G_SlotOwned (player_t* p, int slot)
{
    if (slot == 0)	return true;			// fist always owned
    if (slot == 2)	return p->weaponowned[wp_shotgun]
			    || p->weaponowned[wp_supershotgun];
    return p->weaponowned[slot];	// slots 1,3,4,5,6 == pistol,chaingun,missile,plasma,bfg
}

// Step one weapon in `dir` (+1 next / -1 previous) from slot `from` to the next
// owned slot, wrapping the seven number-key slots. Fist (slot 0) is always owned,
// so this always terminates.
static int G_CycleWeaponSlot (player_t* p, int from, int dir)
{
    int	slot = from;
    int	i;

    for (i=0 ; i<7 ; i++)
    {
	slot = (slot + dir + 7) % 7;
	if (G_SlotOwned(p, slot))
	    break;
    }
    return slot;
}


//
// G_BuildTiccmd
// Builds a ticcmd from all of the available inputs
// or reads it from the demo buffer.
// If recording a demo, write it out
//
void G_BuildTiccmd (ticcmd_t* cmd)
{
    int		i; 
    boolean	strafe;
    boolean	bstrafe; 
    int		speed;
    int		tspeed; 
    int		forward;
    int		side;
    
    ticcmd_t*	base;

    base = I_BaseTiccmd ();		// empty, or external driver
    memcpy (cmd,base,sizeof(*cmd)); 
	
    cmd->consistancy = 
	consistancy[consoleplayer][maketic%BACKUPTICS]; 

 
    strafe = gamekeydown[key_strafe] || mousebuttons[mousebstrafe] 
	|| joybuttons[joybstrafe]; 
    speed = gamekeydown[key_speed] || joybuttons[joybspeed];
 
    forward = side = 0;
    
    // use two stage accelerative turning
    // on the keyboard and joystick
    if (joyxmove < 0
	|| joyxmove > 0  
	|| gamekeydown[key_right]
	|| gamekeydown[key_left]) 
	turnheld += ticdup; 
    else 
	turnheld = 0; 

    if (turnheld < SLOWTURNTICS) 
	tspeed = 2;             // slow turn 
    else 
	tspeed = speed;
    
    // let movement keys cancel each other out
    if (strafe) 
    { 
	if (gamekeydown[key_right]) 
	{
	    // fprintf(stderr, "strafe right\n");
	    side += sidemove[speed]; 
	}
	if (gamekeydown[key_left]) 
	{
	    //	fprintf(stderr, "strafe left\n");
	    side -= sidemove[speed]; 
	}
	if (joyxmove > 0) 
	    side += sidemove[speed]; 
	if (joyxmove < 0) 
	    side -= sidemove[speed]; 
 
    } 
    else 
    { 
	if (gamekeydown[key_right]) 
	    cmd->angleturn -= angleturn[tspeed]; 
	if (gamekeydown[key_left]) 
	    cmd->angleturn += angleturn[tspeed]; 
	if (joyxmove > 0) 
	    cmd->angleturn -= angleturn[tspeed]; 
	if (joyxmove < 0) 
	    cmd->angleturn += angleturn[tspeed]; 
    } 
 
    // WASD is wired in alongside the arrow keys: W/S move, A/D strafe.
    if (gamekeydown[key_up] || gamekeydown['w'])
    {
	// fprintf(stderr, "up\n");
	forward += forwardmove[speed];
    }
    if (gamekeydown[key_down] || gamekeydown['s'])
    {
	// fprintf(stderr, "down\n");
	forward -= forwardmove[speed];
    }
    if (joyymove < 0)
	forward += forwardmove[speed];
    if (joyymove > 0)
	forward -= forwardmove[speed];
    if (gamekeydown[key_straferight] || gamekeydown['d'])
	side += sidemove[speed];
    if (gamekeydown[key_strafeleft] || gamekeydown['a'])
	side -= sidemove[speed];
    
    // buttons
    cmd->chatchar = HU_dequeueChatChar(); 
 
    if (gamekeydown[key_fire] || mousebuttons[mousebfire] 
	|| joybuttons[joybfire]) 
	cmd->buttons |= BT_ATTACK; 
 
    if (gamekeydown[key_use] || joybuttons[joybuse] ) 
    { 
	cmd->buttons |= BT_USE;
	// clear double clicks if hit use button 
	dclicks = 0;                   
    } 

    // chainsaw overrides
    for (i=0 ; i<NUMWEAPONS-1 ; i++)
	if (gamekeydown['1'+i])
	{
	    cmd->buttons |= BT_CHANGE;
	    cmd->buttons |= i<<BT_WEAPONSHIFT;
	    break;
	}

    // DOOM-0153: mouse-wheel / D-pad weapon cycling, if a number key didn't already
    // pick a weapon this tic. Consume one step per tic so a fast scroll switches one
    // weapon at a time (can't outrun the switch animation); leftovers carry over.
    if (weaponcycle && !(cmd->buttons & BT_CHANGE))
    {
	player_t*	p = &players[consoleplayer];
	int		dir = (weaponcycle > 0) ? 1 : -1;
	int		slot = G_CycleWeaponSlot(p, G_WeaponSlot(p->readyweapon), dir);

	cmd->buttons |= BT_CHANGE;
	cmd->buttons |= (slot << BT_WEAPONSHIFT) & BT_WEAPONMASK;

	if (weaponcycle > 0)	weaponcycle--;
	else			weaponcycle++;
    }

    // mouse
    if (mousebuttons[mousebforward]) 
	forward += forwardmove[speed];
    
    // forward double click
    if (mousebuttons[mousebforward] != dclickstate && dclicktime > 1 ) 
    { 
	dclickstate = mousebuttons[mousebforward]; 
	if (dclickstate) 
	    dclicks++; 
	if (dclicks == 2) 
	{ 
	    cmd->buttons |= BT_USE; 
	    dclicks = 0; 
	} 
	else 
	    dclicktime = 0; 
    } 
    else 
    { 
	dclicktime += ticdup; 
	if (dclicktime > 20) 
	{ 
	    dclicks = 0; 
	    dclickstate = 0; 
	} 
    }
    
    // strafe double click
    bstrafe =
	mousebuttons[mousebstrafe] 
	|| joybuttons[joybstrafe]; 
    if (bstrafe != dclickstate2 && dclicktime2 > 1 ) 
    { 
	dclickstate2 = bstrafe; 
	if (dclickstate2) 
	    dclicks2++; 
	if (dclicks2 == 2) 
	{ 
	    cmd->buttons |= BT_USE; 
	    dclicks2 = 0; 
	} 
	else 
	    dclicktime2 = 0; 
    } 
    else 
    { 
	dclicktime2 += ticdup; 
	if (dclicktime2 > 20) 
	{ 
	    dclicks2 = 0; 
	    dclickstate2 = 0; 
	} 
    } 
 
    // User request 2026-07-01: the mouse turns only -- vertical motion no longer
    // walks the player forward/back (the arrow keys / WASD handle movement). Mouse X
    // still turns, or strafes while the strafe modifier is held. (Was: forward += mousey.)
    if (strafe)
	side += mousex*2;
    else
	cmd->angleturn -= mousex*0x8;

    mousex = mousey = 0;
	 
    if (forward > MAXPLMOVE) 
	forward = MAXPLMOVE; 
    else if (forward < -MAXPLMOVE) 
	forward = -MAXPLMOVE; 
    if (side > MAXPLMOVE) 
	side = MAXPLMOVE; 
    else if (side < -MAXPLMOVE) 
	side = -MAXPLMOVE; 
 
    cmd->forwardmove += forward; 
    cmd->sidemove += side;

#ifdef DOOM_DEV
    if (bot_active)
	BOT_BuildTiccmd (cmd);	// DOOM-0529
#endif
    
    // special buttons
    if (sendpause) 
    { 
	sendpause = false; 
	cmd->buttons = BT_SPECIAL | BTS_PAUSE; 
    } 
 
    if (sendsave) 
    { 
	sendsave = false; 
	cmd->buttons = BT_SPECIAL | BTS_SAVEGAME | (savegameslot<<BTS_SAVESHIFT); 
    } 
} 
 

//
// G_DoLoadLevel 
//
extern  gamestate_t     wipegamestate; 
 
void G_DoLoadLevel (void) 
{ 
    int             i; 

    // Set the sky map.
    // First thing, we have a dummy sky texture name,
    //  a flat. The data is in the WAD only because
    //  we look for an actual index, instead of simply
    //  setting one.
    skyflatnum = R_FlatNumForName ( SKYFLATNAME );

    // DOOM determines the sky texture to be used
    // depending on the current episode, and the game version.
    // DOOM-0139: pack_tnt/pack_plut are GameMission_t, not GameMode_t. Vanilla
    // compared them against gamemode; since pack_tnt==commercial==2 and
    // pack_plut==retail==3 numerically, that wrongly pulled retail (Ultimate Doom)
    // into the commercial map-range sky branch, forcing SKY1 over the episode sky
    // G_InitNew already set. Compare the correct gamemission field so only
    // Doom 2 / TNT / Plutonia take the commercial sky.
    if ( (gamemode == commercial)
	 || ( gamemission == pack_tnt )
	 || ( gamemission == pack_plut ) )
    {
	skytexture = R_TextureNumForName ("SKY3");
	if (gamemap < 12)
	    skytexture = R_TextureNumForName ("SKY1");
	else
	    if (gamemap < 21)
		skytexture = R_TextureNumForName ("SKY2");
    }

    levelstarttic = gametic;        // for time calculation
    
    if (wipegamestate == GS_LEVEL) 
	wipegamestate = -1;             // force a wipe 

    gamestate = GS_LEVEL; 

    for (i=0 ; i<MAXPLAYERS ; i++) 
    { 
	if (playeringame[i] && players[i].playerstate == PST_DEAD) 
	    players[i].playerstate = PST_REBORN; 
	memset (players[i].frags,0,sizeof(players[i].frags)); 
    } 
		 
    // DOOM-0650: the light lab is a map to look at, not to play: no monsters, and the
    // player can neither be hurt nor stopped by a wall. Set per level, because a new
    // game from the menu clears nomonsters.
    if (lightlab)
	nomonsters = true;
    P_SetupLevel (gameepisode, gamemap, 0, gameskill);    
    if (lightlab)
	players[consoleplayer].cheats |= CF_GODMODE | CF_NOCLIP;
    G_WarpToSpot ();                    // DOOM-0268: -warpto X Y [ANGLE]
#ifdef DOOM_DEV
    G_DevInspectFromArgv ();            // DOOM-0294: -inspect / -freeze
    M_DevMenuFromArgv ();               // DOOM-0318: -devmenu <name>
#endif
    displayplayer = consoleplayer;		// view the guy you are playing    
    starttime = I_GetTime (); 
    gameaction = ga_nothing; 
    Z_CheckHeap ();
    
    // clear cmd building stuff
    memset (gamekeydown, 0, sizeof(gamekeydown)); 
    joyxmove = joyymove = 0; 
    mousex = mousey = 0; 
    sendpause = sendsave = paused = false; 
    memset (mousearray, 0, sizeof(mousearray));
    memset (joyarray, 0, sizeof(joyarray));
} 
 
 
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
            (unsigned)(mo->angle >> 24), (int)(sec - sectors),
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
    extern int	rb_rtdebug;		// r_vulkan.cpp: 6 = ray tracing on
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

    // -warpto takes whole degrees; round the BAM angle to the nearest one.
    deg = (unsigned)((((uint64_t)mo->angle * 360) + (1u << 31)) >> 32) % 360;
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
	extern int	rb_lightlab, rb_flashlight;	// r_vulkan.cpp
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
	extern int	rb_lightlab;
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

// 
// G_Responder  
// Get info needed to make ticcmd_ts for the players.
// 
boolean G_Responder (event_t* ev) 
{ 
    // allow spy mode changes even during the demo
    if (gamestate == GS_LEVEL && ev->type == ev_keydown 
	&& ev->data1 == KEY_F12 && (singledemo || !deathmatch) )
    {
	// spy mode 
	do 
	{ 
	    displayplayer++; 
	    if (displayplayer == MAXPLAYERS) 
		displayplayer = 0; 
	} while (!playeringame[displayplayer] && displayplayer != consoleplayer); 
	return true; 
    }
    
    // any other key pops up menu if in demos
    if (gameaction == ga_nothing && !singledemo && 
	(demoplayback || gamestate == GS_DEMOSCREEN) 
	) 
    { 
	if (ev->type == ev_keydown ||  
	    (ev->type == ev_mouse && ev->data1) || 
	    (ev->type == ev_joystick && ev->data1) ) 
	{ 
	    M_StartControlPanel (); 
	    return true; 
	} 
	return false; 
    } 
 
    if (gamestate == GS_LEVEL) 
    { 
#if 0 
	if (devparm && ev->type == ev_keydown && ev->data1 == ';') 
	{ 
	    G_DeathMatchSpawnPlayer (0); 
	    return true; 
	} 
#endif 
	if (HU_Responder (ev)) 
	    return true;	// chat ate the event 
	if (ST_Responder (ev)) 
	    return true;	// status window ate it 
	if (AM_Responder (ev)) 
	    return true;	// automap ate it 
    } 
	 
    if (gamestate == GS_FINALE) 
    { 
	if (F_Responder (ev)) 
	    return true;	// finale ate the event 
    } 
	 
    switch (ev->type) 
    { 
      case ev_keydown: 
	if (ev->data1 == KEY_PAUSE) 
	{ 
	    sendpause = true; 
	    return true; 
	} 
	if (ev->data1 <NUMKEYS) 
	    gamekeydown[ev->data1] = true; 
	return true;    // eat key down events 
 
      case ev_keyup: 
	if (ev->data1 <NUMKEYS) 
	    gamekeydown[ev->data1] = false; 
	return false;   // always let key up events filter down 
		 
      case ev_mouse: 
	mousebuttons[0] = ev->data1 & 1; 
	mousebuttons[1] = ev->data1 & 2; 
	mousebuttons[2] = ev->data1 & 4; 
	mousex = ev->data2*(mouseSensitivity+5)/10; 
	mousey = ev->data3*(mouseSensitivity+5)/10; 
	return true;    // eat events 
 
      case ev_joystick:
	joybuttons[0] = ev->data1 & 1;
	joybuttons[1] = ev->data1 & 2;
	joybuttons[2] = ev->data1 & 4;
	joybuttons[3] = ev->data1 & 8;
	joyxmove = ev->data2;
	joyymove = ev->data3;
	return true;    // eat events

      case ev_mousewheel:
	// DOOM-0153: accrue wheel notches for weapon cycling; consumed a step per
	// tic in G_BuildTiccmd. Only in-game (not while a menu is up).
	if (gamestate == GS_LEVEL && !menuactive)
	    weaponcycle += ev->data1;
	return true;    // eat events

      default:
	break; 
    } 
 
    return false; 
} 
 
 
 
//
// G_Ticker
// Make ticcmd_ts for the players.
//
void G_Ticker (void) 
{ 
    int		i;
    int		buf; 
    ticcmd_t*	cmd;
    
    // do player reborns if needed
    for (i=0 ; i<MAXPLAYERS ; i++) 
	if (playeringame[i] && players[i].playerstate == PST_REBORN) 
	    G_DoReborn (i);
    
    // do things to change the game state
    while (gameaction != ga_nothing) 
    { 
	switch (gameaction) 
	{ 
	  case ga_loadlevel: 
	    G_DoLoadLevel (); 
	    break; 
	  case ga_newgame: 
	    G_DoNewGame (); 
	    break; 
	  case ga_loadgame: 
	    G_DoLoadGame (); 
	    break; 
	  case ga_savegame: 
	    G_DoSaveGame (); 
	    break; 
	  case ga_playdemo: 
	    G_DoPlayDemo (); 
	    break; 
	  case ga_completed: 
	    G_DoCompleted (); 
	    break; 
	  case ga_victory: 
	    F_StartFinale (); 
	    break; 
	  case ga_worlddone: 
	    G_DoWorldDone (); 
	    break; 
	  case ga_screenshot: 
	    M_ScreenShot (); 
	    gameaction = ga_nothing; 
	    break; 
	  case ga_nothing: 
	    break; 
	} 
    }
    
    // get commands, check consistancy,
    // and build new consistancy check
    buf = (gametic/ticdup)%BACKUPTICS; 
 
    for (i=0 ; i<MAXPLAYERS ; i++)
    {
	if (playeringame[i]) 
	{ 
	    cmd = &players[i].cmd; 
 
	    memcpy (cmd, &netcmds[i][buf], sizeof(ticcmd_t)); 
 
	    if (demoplayback) 
		G_ReadDemoTiccmd (cmd); 
	    if (demorecording) 
		G_WriteDemoTiccmd (cmd);
	    
	    // check for turbo cheats
	    if (cmd->forwardmove > TURBOTHRESHOLD 
		&& !(gametic&31) && ((gametic>>5)&3) == i )
	    {
		static char turbomessage[80];
		extern char *player_names[4];
		sprintf (turbomessage, "%s is turbo!",player_names[i]);
		players[consoleplayer].message = turbomessage;
	    }
			
	    if (netgame && !netdemo && !(gametic%ticdup) ) 
	    { 
		if (gametic > BACKUPTICS 
		    && consistancy[i][buf] != cmd->consistancy) 
		{ 
		    I_Error ("consistency failure (%i should be %i)",
			     cmd->consistancy, consistancy[i][buf]); 
		} 
		if (players[i].mo) 
		    consistancy[i][buf] = players[i].mo->x; 
		else 
		    consistancy[i][buf] = rndindex; 
	    } 
	}
    }
    
    // check for special buttons
    for (i=0 ; i<MAXPLAYERS ; i++)
    {
	if (playeringame[i]) 
	{ 
	    if (players[i].cmd.buttons & BT_SPECIAL) 
	    { 
		switch (players[i].cmd.buttons & BT_SPECIALMASK) 
		{ 
		  case BTS_PAUSE: 
		    paused ^= 1; 
		    if (paused) 
			S_PauseSound (); 
		    else 
			S_ResumeSound (); 
		    break; 
					 
		  case BTS_SAVEGAME: 
		  {
		    // The mask carries 0-7, and a peer's packet can carry any of
		    // them, but the menu has SAVEGAME_SLOTS: a save to slot 6 or 7
		    // could never be loaded.
		    int slot = (players[i].cmd.buttons & BTS_SAVEMASK)>>BTS_SAVESHIFT;
		    if (slot >= SAVEGAME_SLOTS)
			break;
		    if (!savedescription[0]) 
			strcpy (savedescription, "NET GAME"); 
		    savegameslot = slot;
		    gameaction = ga_savegame; 
		    break; 
		  }
		} 
	    } 
	}
    }
    
    // do main actions
    switch (gamestate) 
    { 
      case GS_LEVEL: 
	P_Ticker (); 
	ST_Ticker (); 
	AM_Ticker (); 
	HU_Ticker ();            
	break; 
	 
      case GS_INTERMISSION: 
	WI_Ticker (); 
	break; 
			 
      case GS_FINALE: 
	F_Ticker (); 
	break; 
 
      case GS_DEMOSCREEN: 
	D_PageTicker (); 
	break; 
    }        
} 
 
 
//
// PLAYER STRUCTURE FUNCTIONS
// also see P_SpawnPlayer in P_Things
//

//
// G_PlayerFinishLevel
// Can when a player completes a level.
//
void G_PlayerFinishLevel (int player) 
{ 
    player_t*	p; 
	 
    p = &players[player]; 
	 
    memset (p->powers, 0, sizeof (p->powers)); 
    memset (p->cards, 0, sizeof (p->cards)); 
    p->mo->flags &= ~MF_SHADOW;		// cancel invisibility 
    p->extralight = 0;			// cancel gun flashes 
    p->fixedcolormap = 0;		// cancel ir gogles 
    p->damagecount = 0;			// no palette changes 
    p->bonuscount = 0; 
} 
 

//
// G_PlayerReborn
// Called after a player dies 
// almost everything is cleared and initialized 
//
void G_PlayerReborn (int player) 
{ 
    player_t*	p; 
    int		i; 
    int		frags[MAXPLAYERS]; 
    int		killcount;
    int		itemcount;
    int		secretcount; 
#ifdef DOOM_DEV
    int		devcheats;      // DOOM-0294: switches that outlive the wipe below
#endif
	 
    memcpy (frags,players[player].frags,sizeof(frags)); 
    killcount = players[player].killcount; 
    itemcount = players[player].itemcount; 
    secretcount = players[player].secretcount; 
#ifdef DOOM_DEV
    // DOOM-0294: the developer switches survive across levels. Wiping the player
    // is the whole point of this function -- a level starts you with a pistol and
    // 100% however you arrived -- but Inspect mode is a property of the testing
    // session, not of the player, and jumping to the next map to look at it should
    // not quietly hand the monsters their attention back. In Play mode these bits
    // are zero, so nothing carries.
    devcheats = players[player].cheats & (CF_NOTARGET | CF_NOCLIP | CF_GODMODE);
#endif
	 
    p = &players[player]; 
    memset (p, 0, sizeof(*p)); 
 
    memcpy (players[player].frags, frags, sizeof(players[player].frags)); 
    players[player].killcount = killcount; 
    players[player].itemcount = itemcount; 
    players[player].secretcount = secretcount; 
#ifdef DOOM_DEV
    p->cheats |= devcheats;
#endif
 
    p->usedown = p->attackdown = true;	// don't do anything immediately 
    p->playerstate = PST_LIVE;       
    p->health = MAXHEALTH; 
    p->readyweapon = p->pendingweapon = wp_pistol; 
    p->weaponowned[wp_fist] = true; 
    p->weaponowned[wp_pistol] = true; 
    p->ammo[am_clip] = 50; 
	 
    for (i=0 ; i<NUMAMMO ; i++) 
	p->maxammo[i] = maxammo[i]; 
		 
}

//
// G_CheckSpot  
// Returns false if the player cannot be respawned
// at the given mapthing_t spot  
// because something is occupying it 
//
void P_SpawnPlayer (mapthing_t* mthing); 
 
boolean
G_CheckSpot
( int		playernum,
  mapthing_t*	mthing ) 
{ 
    fixed_t		x;
    fixed_t		y; 
    subsector_t*	ss; 
    unsigned		an; 
    mobj_t*		mo; 
    int			i;
	
    if (!players[playernum].mo)
    {
	// first spawn of level, before corpses
	// DOOM-0665: a lower slot that is not in the game has no mo; a demo
	// may name any set of players, so skip it rather than read NULL.
	for (i=0 ; i<playernum ; i++)
	    if (players[i].mo
		&& players[i].mo->x == mthing->x << FRACBITS
		&& players[i].mo->y == mthing->y << FRACBITS)
		return false;	
	return true;
    }
		
    x = mthing->x << FRACBITS; 
    y = mthing->y << FRACBITS; 
	 
    if (!P_CheckPosition (players[playernum].mo, x, y) ) 
	return false; 
 
    // flush an old corpse if needed 
    if (bodyqueslot >= BODYQUESIZE) 
	P_RemoveMobj (bodyque[bodyqueslot%BODYQUESIZE]); 
    bodyque[bodyqueslot%BODYQUESIZE] = players[playernum].mo; 
    bodyqueslot++; 
	
    // spawn a teleport fog 
    ss = R_PointInSubsector (x,y); 
    an = ( ANG45 * (mthing->angle/45) ) >> ANGLETOFINESHIFT; 
 
    mo = P_SpawnMobj (x+20*finecosine[an], y+20*finesine[an] 
		      , ss->sector->floorheight 
		      , MT_TFOG); 
	 
    if (players[consoleplayer].viewz != 1) 
	S_StartSound (mo, sfx_telept);	// don't start sound on first frame 
 
    return true; 
} 


//
// G_DeathMatchSpawnPlayer 
// Spawns a player at one of the random death match spots 
// called at level load and each death 
//
void G_DeathMatchSpawnPlayer (int playernum) 
{ 
    int             i,j; 
    int				selections; 
	 
    selections = deathmatch_p - deathmatchstarts; 
    if (selections < 4) 
	I_Error ("Only %i deathmatch spots, 4 required", selections); 
 
    for (j=0 ; j<20 ; j++) 
    { 
	i = P_Random() % selections; 
	if (G_CheckSpot (playernum, &deathmatchstarts[i]) ) 
	{ 
	    deathmatchstarts[i].type = playernum+1; 
	    P_SpawnPlayer (&deathmatchstarts[i]); 
	    return; 
	} 
    } 
 
    // no good spot, so the player will probably get stuck 
    P_SpawnPlayer (&playerstarts[playernum]); 
} 

//
// G_DoReborn 
// 
void G_DoReborn (int playernum) 
{ 
    int                             i; 
	 
    if (!netgame)
    {
	// reload the level from scratch
	gameaction = ga_loadlevel;  
    }
    else 
    {
	// respawn at the start

	// first dissasociate the corpse 
	players[playernum].mo->player = NULL;   
		 
	// spawn at random spot if in death match 
	if (deathmatch) 
	{ 
	    G_DeathMatchSpawnPlayer (playernum); 
	    return; 
	} 
		 
	if (G_CheckSpot (playernum, &playerstarts[playernum]) ) 
	{ 
	    P_SpawnPlayer (&playerstarts[playernum]); 
	    return; 
	}
	
	// try to spawn at one of the other players spots 
	for (i=0 ; i<MAXPLAYERS ; i++)
	{
	    if (G_CheckSpot (playernum, &playerstarts[i]) ) 
	    { 
		playerstarts[i].type = playernum+1;	// fake as other player 
		P_SpawnPlayer (&playerstarts[i]); 
		playerstarts[i].type = i+1;		// restore 
		return; 
	    }	    
	    // he's going to be inside something.  Too bad.
	}
	P_SpawnPlayer (&playerstarts[playernum]); 
    } 
} 
 
 
void G_ScreenShot (void) 
{ 
    gameaction = ga_screenshot; 
} 
 


// DOOM Par Times
int pars[4][10] = 
{ 
    {0}, 
    {0,30,75,120,90,165,180,180,30,165}, 
    {0,90,90,90,120,90,360,240,30,170}, 
    {0,90,45,90,150,90,90,165,30,135} 
}; 

// DOOM II Par Times
int cpars[32] =
{
    30,90,120,120,90,150,120,120,270,90,	//  1-10
    210,150,150,150,210,150,420,150,210,150,	// 11-20
    240,150,180,150,150,300,330,420,300,180,	// 21-30
    120,30					// 31-32
};

// DOOM-0401: the extents the lookup in G_DoCompleted bounds against, derived
// from the tables themselves so adding a row cannot leave the bound behind.
#define NUM_PAR_EPISODES	((int)(sizeof(pars)/sizeof(pars[0])))
#define NUM_PAR_MAPS		((int)(sizeof(pars[0])/sizeof(pars[0][0])))
#define NUM_CPARS		((int)(sizeof(cpars)/sizeof(cpars[0])))
 

//
// G_DoCompleted 
//
boolean		secretexit; 
extern char*	pagename; 
 
void G_ExitLevel (void) 
{ 
    secretexit = false; 
    gameaction = ga_completed; 
} 

// Here's for the german edition.
void G_SecretExitLevel (void) 
{ 
    // IF NO WOLF3D LEVELS, NO SECRET EXIT!
    if ( (gamemode == commercial)
      && (W_CheckNumForName("map31")<0))
	secretexit = false;
    else
	secretexit = true; 
    gameaction = ga_completed; 
} 
 
void G_DoCompleted (void) 
{ 
    int             i; 
	 
    gameaction = ga_nothing; 
 
    for (i=0 ; i<MAXPLAYERS ; i++) 
	if (playeringame[i]) 
	    G_PlayerFinishLevel (i);        // take away cards and stuff 
	 
    if (automapactive) 
	AM_Stop (); 
	
    if ( gamemode != commercial)
	switch(gamemap)
	{
	  case 8:
	    gameaction = ga_victory;
	    return;
	  case 9: 
	    for (i=0 ; i<MAXPLAYERS ; i++) 
		players[i].didsecret = true; 
	    break;
	}
		
//#if 0  Hmmm - why?
    if ( (gamemap == 8)
	 && (gamemode != commercial) ) 
    {
	// victory 
	gameaction = ga_victory; 
	return; 
    } 
	 
    if ( (gamemap == 9)
	 && (gamemode != commercial) ) 
    {
	// exit secret level 
	for (i=0 ; i<MAXPLAYERS ; i++) 
	    players[i].didsecret = true; 
    } 
//#endif
    
	 
    wminfo.didsecret = players[consoleplayer].didsecret; 
    wminfo.epsd = gameepisode -1; 
    wminfo.last = gamemap -1;
    
    // wminfo.next is 0 biased, unlike gamemap
    if ( gamemode == commercial)
    {
	if (secretexit)
	    switch(gamemap)
	    {
	      case 15: wminfo.next = 30; break;
	      case 31: wminfo.next = 31; break;
	    }
	else
	    switch(gamemap)
	    {
	      case 31:
	      case 32: wminfo.next = 15; break;
	      default: wminfo.next = gamemap;
	    }
    }
    else
    {
	if (secretexit) 
	    wminfo.next = 8; 	// go to secret level 
	else if (gamemap == 9) 
	{
	    // returning from secret level 
	    switch (gameepisode) 
	    { 
	      case 1: 
		wminfo.next = 3; 
		break; 
	      case 2: 
		wminfo.next = 5; 
		break; 
	      case 3: 
		wminfo.next = 6; 
		break; 
	      case 4:
		wminfo.next = 2;
		break;
	    }                
	} 
	else 
	    wminfo.next = gamemap;          // go to next level 
    }
		 
    wminfo.maxkills = totalkills; 
    wminfo.maxitems = totalitems; 
    wminfo.maxsecret = totalsecret; 
    wminfo.maxfrags = 0; 
    // DOOM-0401: both par-time tables were indexed with no bound.
    //
    // pars is [4][10] and holds episodes 1-3. G_InitNew permits episode 4 on
    // retail, and this fork WIDENED that: d_main.c promotes an ordinary
    // doom.wad to retail, where vanilla reached retail only through the
    // doomu.wad filename. So every Ultimate Doom E4 level except E4M8 -- which
    // ends the game before this line -- read pars[4][1..9], past the array.
    //
    // cpars is [32] and gamemap is NOT clamped above on commercial, so a PWAD
    // supplying a MAP33 or higher reads past that one. Unreachable from -warp
    // alone (the level load fails first) but reachable from a WAD, which is
    // untrusted input.
    //
    // id's 1.10 data has no episode-4 par times, so a level outside either
    // table reports none rather than a fabricated figure.
    if ( gamemode == commercial )
	wminfo.partime = (gamemap >= 1 && gamemap <= NUM_CPARS)
	    ? 35*cpars[gamemap-1] : 0;
    else
	wminfo.partime = (gameepisode >= 0 && gameepisode < NUM_PAR_EPISODES
			  && gamemap >= 0 && gamemap < NUM_PAR_MAPS)
	    ? 35*pars[gameepisode][gamemap] : 0;
    wminfo.pnum = consoleplayer; 
 
    for (i=0 ; i<MAXPLAYERS ; i++) 
    { 
	wminfo.plyr[i].in = playeringame[i]; 
	wminfo.plyr[i].skills = players[i].killcount; 
	wminfo.plyr[i].sitems = players[i].itemcount; 
	wminfo.plyr[i].ssecret = players[i].secretcount; 
	wminfo.plyr[i].stime = leveltime; 
	memcpy (wminfo.plyr[i].frags, players[i].frags 
		, sizeof(wminfo.plyr[i].frags)); 
    } 
 
    gamestate = GS_INTERMISSION; 
    viewactive = false; 
    automapactive = false; 
 
    WI_Start (&wminfo); 
} 


//
// G_WorldDone 
//
void G_WorldDone (void) 
{ 
    gameaction = ga_worlddone; 

    if (secretexit) 
	players[consoleplayer].didsecret = true; 

    if ( gamemode == commercial )
    {
	switch (gamemap)
	{
	  case 15:
	  case 31:
	    if (!secretexit)
		break;
	  case 6:
	  case 11:
	  case 20:
	  case 30:
	    F_StartFinale ();
	    break;
	}
    }
} 
 
void G_DoWorldDone (void) 
{        
    gamestate = GS_LEVEL; 
    gamemap = wminfo.next+1; 
    G_DoLoadLevel (); 
    gameaction = ga_nothing; 
    viewactive = true; 
} 
 


//
// G_InitFromSavegame
// Can be called by the startup code or the menu task. 
//
extern boolean setsizeneeded;
void R_ExecuteSetViewSize (void);

char	savename[256];

void G_LoadGame (char* name) 
{ 
    strcpy (savename, name); 
    gameaction = ga_loadgame; 
} 
 
#define VERSIONSIZE		16 


void G_DoLoadGame (void) 
{ 
    int		i;
    int		a,b,c;
    int		length;
    char	vcheck[VERSIONSIZE];

    gameaction = ga_nothing;

    // DOOM-0255: vanilla discarded this length, so nothing downstream knew where
    // the file ended and every read below walked the heap on faith. A .dsg is
    // untrusted input (docs/standards/security.md), and a truncated one reached
    // the version strcmp before a single struct was read back.
    length = M_ReadFile (savename, &savebuffer);
    save_p = savebuffer;
    save_end = savebuffer + length;

    // The header is fixed-size, so it is bounded in one go: the description
    // field, then the version field the compare below reads. strncmp rather than
    // strcmp for that compare — the stored version is exactly VERSIONSIZE bytes
    // and a crafted file need not put a terminator in it.
    P_SaveNeed (SAVESTRINGSIZE + VERSIONSIZE + SAVE_SIGNATURE_SIZE, "header");
    save_p += SAVESTRINGSIZE;

    // skip the description field
    memset (vcheck,0,sizeof(vcheck));
    sprintf (vcheck,"version %i",VERSION);
    if (strncmp ((char *)save_p, vcheck, VERSIONSIZE))
    {
	free (savebuffer);		// bad version: free the buffer M_ReadFile
	savebuffer = NULL;		// allocated, matching the normal path's
					// free below (DOOM-0031)

	// DOOM-0399: this returned in silence, so from the menu a save written
	// by another build simply did nothing -- no message, no diagnostic, and
	// nothing to tell it apart from a load that worked.
	players[consoleplayer].message = GGLOADFAIL;
	printf ("G_DoLoadGame: %s is not a \"%s\" save\n", savename, vcheck);

	// DOOM-0400: and it left the game with NO level. d_main.c skips its
	// title-screen and autostart branch entirely when -loadgame set
	// gameaction, so this early return was the only thing left to establish
	// one -- and P_Ticker then ran with a NULL player mobj and the game
	// segfaulted instead of refusing the save.
	//
	// The test is the player's body, not gamestate: GS_LEVEL is the first
	// enumerator, so an untouched gamestate already reads as "in a level"
	// and cannot tell the two apart. No body means no level to return to,
	// so fall back to the title. A player who IS in a game keeps it, which
	// is what a failed load from the in-game menu should do.
	//
	// gamestate must move HERE and not be left to D_StartTitle. That only
	// raises the advancedemo flag, which D_DoomLoop reads at the top of the
	// NEXT iteration -- while this function falls straight from the
	// gameaction switch into the gamestate switch, reaching P_Ticker on this
	// same call. GS_DEMOSCREEN is where D_DoAdvanceDemo is about to put it.
	//
	// Found by reading a core dump this refusal produced, not by the review.
	if (!players[consoleplayer].mo)
	{
	    gamestate = GS_DEMOSCREEN;
	    D_StartTitle ();
	}

	return;
    }
    save_p += VERSIONSIZE;

    // DOOM-0426: the version above is id's 1.10 number, which does not move when
    // this fork changes an archived struct -- so two builds that lay mobj_t out
    // differently both call themselves "version 110" and read each other's saves
    // as garbage. The stamped layout signature is what tells them apart.
    //
    // A save written before this field existed has skill/episode/map here
    // instead, which will not match either, so it is refused by the same test.
    {
	char	scheck[SAVE_SIGNATURE_SIZE];

	SaveFormatSignature (scheck,
			     (unsigned) sizeof(mobj_t),
			     (unsigned) sizeof(player_t),
			     (unsigned) sizeof(sector_t),
			     (unsigned) sizeof(void *));

	if (memcmp (save_p, scheck, SAVE_SIGNATURE_SIZE))
	{
	    free (savebuffer);
	    savebuffer = NULL;

	    players[consoleplayer].message = GGLOADFAIL;
	    printf ("G_DoLoadGame: %s was written by a build whose data layout "
		    "differs from this one -- refusing it rather than reading "
		    "it as this build's structs\n", savename);

	    // The same recovery the version refusal above takes: without a
	    // player body there is no level to return to, so fall back to the
	    // title rather than letting P_Ticker run with a NULL mobj.
	    if (!players[consoleplayer].mo)
	    {
		gamestate = GS_DEMOSCREEN;
		D_StartTitle ();
	    }

	    return;
	}
    }
    save_p += SAVE_SIGNATURE_SIZE;

    // skill, episode and map, then one in-game flag per player, then the three
    // bytes of leveltime read after G_InitNew.
    P_SaveNeed (3 + MAXPLAYERS + 3, "header");

    // The in-game flags come from the file, and nothing else marks the console
    // player present: with its flag clear, no body is spawned or archived for
    // it, and the first rendered frame dereferences players[consoleplayer].mo.
    // Checked before any game state is overwritten, so the refusal can take the
    // same recovery as the signature refusal above instead of quitting.
    if (!save_p[3 + consoleplayer])
    {
	free (savebuffer);
	savebuffer = NULL;

	players[consoleplayer].message = GGLOADFAIL;
	printf ("G_DoLoadGame: %s has no player %d in it -- refusing it\n",
		savename, consoleplayer + 1);

	if (!players[consoleplayer].mo)
	{
	    gamestate = GS_DEMOSCREEN;
	    D_StartTitle ();
	}

	return;
    }

    gameskill = *save_p++;
    gameepisode = *save_p++;
    gamemap = *save_p++;
    for (i=0 ; i<MAXPLAYERS ; i++)
	playeringame[i] = *save_p++;

    // load a base level 
    G_InitNew (gameskill, gameepisode, gamemap); 
 
    // get the times 
    a = *save_p++; 
    b = *save_p++; 
    c = *save_p++; 
    leveltime = (a<<16) + (b<<8) + c; 
	 
    // dearchive all the modifications
    P_UnArchivePlayers (); 
    P_UnArchiveWorld (); 
    P_UnArchiveThinkers (); 
    P_UnArchiveSpecials (); 
    P_FindBrainTargets ();	// DOOM-0665: the loaded spots, not freed ones
 
    P_SaveNeed (1, "consistancy marker");
    if (*save_p != 0x1d)
	I_Error ("Bad savegame");
    
    // done 
    free (savebuffer); 
    savebuffer = NULL;
 
    if (setsizeneeded)
	R_ExecuteSetViewSize ();
    
    // draw the pattern into the back screen
    R_FillBackScreen ();   
} 
 

//
// G_SaveGame
// Called by the menu task.
// Description is a 24 byte text string 
//
void
G_SaveGame
( int	slot,
  char*	description ) 
{ 
    savegameslot = slot; 
    strcpy (savedescription, description); 
    sendsave = true; 
} 
 
void G_DoSaveGame (void) 
{ 
    char	name[100]; 
    char	name2[VERSIONSIZE]; 
    char*	description; 
    int		length; 
    int		i; 
	
    if (M_CheckParm("-cdrom"))
	sprintf(name,"c:\\doomdata\\"SAVEGAMENAME"%d.dsg",savegameslot);
    else
	sprintf (name,SAVEGAMENAME"%d.dsg",savegameslot); 
    description = savedescription;

    // Use a dedicated heap buffer. Stock linuxdoom parked the savegame inside
    // the video screen buffer (screens[1]+0x4000), but the four screens are a
    // single 256000-byte block, leaving only ~175 KiB there - smaller than
    // SAVEGAMESIZE - so a save overran the screen buffers into the heap and
    // crashed (worse on 64-bit, where the archived structs are larger). The
    // load path already uses a heap buffer via M_ReadFile; mirror it.
    // DOOM-0421: malloc'd, because P_SaveRoom grows it with realloc.
    save_p = savebuffer = malloc (SAVEGAMESIZE);
    if (!savebuffer)
	I_Error ("G_DoSaveGame: could not allocate the savegame buffer");
    save_max = savebuffer + SAVEGAMESIZE;

    // DOOM-0374: every write below is asked for first, so the buffer is grown
    // before it is overrun rather than overrun first. The header is fixed-size,
    // so it is bounded in one go, mirroring the load path above.
    P_SaveRoom (SAVESTRINGSIZE + VERSIONSIZE + SAVE_SIGNATURE_SIZE
		+ 3 + MAXPLAYERS + 3, "header");

    memcpy (save_p, description, SAVESTRINGSIZE);
    save_p += SAVESTRINGSIZE; 
    memset (name2,0,sizeof(name2)); 
    sprintf (name2,"version %i",VERSION); 
    memcpy (save_p, name2, VERSIONSIZE); 
    save_p += VERSIONSIZE; 

    // DOOM-0426: VERSION is id's 1.10 number and does not move when this fork
    // changes an archived struct, so it cannot tell two builds apart. Stamp the
    // layout the file is actually written in. save_signature.h owns the format.
    SaveFormatSignature ((char *)save_p,
			 (unsigned) sizeof(mobj_t),
			 (unsigned) sizeof(player_t),
			 (unsigned) sizeof(sector_t),
			 (unsigned) sizeof(void *));
    save_p += SAVE_SIGNATURE_SIZE;
	 
    *save_p++ = gameskill; 
    *save_p++ = gameepisode; 
    *save_p++ = gamemap; 
    for (i=0 ; i<MAXPLAYERS ; i++) 
	*save_p++ = playeringame[i]; 
    *save_p++ = leveltime>>16; 
    *save_p++ = leveltime>>8; 
    *save_p++ = leveltime; 
 
    P_ArchivePlayers (); 
    P_ArchiveWorld (); 
    P_ArchiveThinkers (); 
    P_ArchiveSpecials (); 
	 
    P_SaveRoom (1, "consistancy marker");
    *save_p++ = 0x1d;		// consistancy marker 
	 
    length = save_p - savebuffer;
    // DOOM-0399: atomically, so a crash mid-write cannot destroy the save this
    // one is replacing -- which is the save the player would want back.
    if (!M_WriteFileAtomic (name, savebuffer, length))
	fprintf (stderr, "G_DoSaveGame: could not write %s\n", name);
    free (savebuffer);
    savebuffer = NULL;
    gameaction = ga_nothing;
    savedescription[0] = 0;		 
	 
    players[consoleplayer].message = GGSAVED; 

    // draw the pattern into the back screen
    R_FillBackScreen ();	
} 
 

//
// G_InitNew
// Can be called by the startup code or the menu task,
// consoleplayer, displayplayer, playeringame[] should be set. 
//
skill_t	d_skill; 
int     d_episode; 
int     d_map; 
 
void
G_DeferedInitNew
( skill_t	skill,
  int		episode,
  int		map) 
{ 
    d_skill = skill; 
    d_episode = episode; 
    d_map = map; 
    gameaction = ga_newgame; 
} 


void G_DoNewGame (void) 
{
    demoplayback = false; 
    netdemo = false;
    netgame = false;
    deathmatch = false;
    playeringame[1] = playeringame[2] = playeringame[3] = 0;
    respawnparm = false;
    fastparm = false;
    nomonsters = false;
    consoleplayer = 0;
    G_InitNew (d_skill, d_episode, d_map); 
    gameaction = ga_nothing; 
} 

// The sky texture to be used instead of the F_SKY1 dummy.
extern  int	skytexture; 


void
G_InitNew
( skill_t	skill,
  int		episode,
  int		map ) 
{ 
    int             i; 
	 
    if (paused) 
    { 
	paused = false; 
	S_ResumeSound (); 
    } 
	

    if (skill > sk_nightmare) 
	skill = sk_nightmare;


    // This was quite messy with SPECIAL and commented parts.
    // Supposedly hacks to make the latest edition work.
    // It might not work properly.
    if (episode < 1)
      episode = 1; 

    if ( gamemode == retail )
    {
      if (episode > 4)
	episode = 4;
    }
    else if ( gamemode == shareware )
    {
      if (episode > 1) 
	   episode = 1;	// only start episode 1 on shareware
    }  
    else
    {
      if (episode > 3)
	episode = 3;
    }
    

  
    if (map < 1) 
	map = 1;
    
    if ( (map > 9)
	 && ( gamemode != commercial) )
      map = 9; 
		 
    M_ClearRandom (); 
	 
    if (skill == sk_nightmare || respawnparm )
	respawnmonsters = true;
    else
	respawnmonsters = false;
		
    if (fastparm || (skill == sk_nightmare && gameskill != sk_nightmare) )
    { 
	for (i=S_SARG_RUN1 ; i<=S_SARG_PAIN2 ; i++) 
	    states[i].tics >>= 1; 
	mobjinfo[MT_BRUISERSHOT].speed = 20*FRACUNIT; 
	mobjinfo[MT_HEADSHOT].speed = 20*FRACUNIT; 
	mobjinfo[MT_TROOPSHOT].speed = 20*FRACUNIT; 
    } 
    else if (skill != sk_nightmare && gameskill == sk_nightmare) 
    { 
	for (i=S_SARG_RUN1 ; i<=S_SARG_PAIN2 ; i++) 
	    states[i].tics <<= 1; 
	mobjinfo[MT_BRUISERSHOT].speed = 15*FRACUNIT; 
	mobjinfo[MT_HEADSHOT].speed = 10*FRACUNIT; 
	mobjinfo[MT_TROOPSHOT].speed = 10*FRACUNIT; 
    } 
	 
			 
    // force players to be initialized upon first level load         
    for (i=0 ; i<MAXPLAYERS ; i++) 
	players[i].playerstate = PST_REBORN; 
 
    usergame = true;                // will be set false if a demo 
    paused = false; 
    demoplayback = false; 
    automapactive = false; 
    viewactive = true; 
    gameepisode = episode; 
    gamemap = map; 
    gameskill = skill; 
 
    // set the sky map for the episode
    if ( gamemode == commercial)
    {
	skytexture = R_TextureNumForName ("SKY3");
	if (gamemap < 12)
	    skytexture = R_TextureNumForName ("SKY1");
	else
	    if (gamemap < 21)
		skytexture = R_TextureNumForName ("SKY2");
    }
    else
	switch (episode) 
	{ 
	  case 1: 
	    skytexture = R_TextureNumForName ("SKY1"); 
	    break; 
	  case 2: 
	    skytexture = R_TextureNumForName ("SKY2"); 
	    break; 
	  case 3: 
	    skytexture = R_TextureNumForName ("SKY3"); 
	    break; 
	  case 4:	// Special Edition sky
	    skytexture = R_TextureNumForName ("SKY4");
	    break;
	} 
 
    G_DoLoadLevel (); 
} 
 

//
// DEMO RECORDING 
// 
#define DEMOMARKER		0x80


void G_ReadDemoTiccmd (ticcmd_t* cmd) 
{ 
    // DOOM-0371: stop at the end of the buffer as well as at the marker.
    // Playback set no end bound at all, so a demo whose DEMOMARKER was
    // truncated away was read four bytes per tic off the end of its lump.
    // The bound is tested first, so *demo_p is never read past the end.
    if (demo_p + 4 > demoend || *demo_p == DEMOMARKER) 
    {
	// end of demo data stream 
	G_CheckDemoStatus (); 
	return; 
    } 
    cmd->forwardmove = ((signed char)*demo_p++); 
    cmd->sidemove = ((signed char)*demo_p++); 
    cmd->angleturn = ((unsigned char)*demo_p++)<<8; 
    cmd->buttons = (unsigned char)*demo_p++; 
} 


void G_WriteDemoTiccmd (ticcmd_t* cmd) 
{ 
    if (gamekeydown['q'])           // press q to end demo recording 
	G_CheckDemoStatus (); 
    *demo_p++ = cmd->forwardmove; 
    *demo_p++ = cmd->sidemove; 
    *demo_p++ = (cmd->angleturn+128)>>8; 
    *demo_p++ = cmd->buttons; 
    demo_p -= 4; 
    if (demo_p > demoend - 16)
    {
	// no more space 
	G_CheckDemoStatus (); 
	return; 
    } 
	
    G_ReadDemoTiccmd (cmd);         // make SURE it is exactly the same 
} 
 
 
 
//
// G_RecordDemo 
// 
void G_RecordDemo (char* name) 
{ 
    int             i; 
    int				maxsize;
	
    usergame = false;
    // -record takes an unbounded command-line name; snprintf bounds it to
    // demoname[32] (and always NUL-terminates) so a long name can't overflow
    // the buffer the way strcpy+strcat did.
    snprintf (demoname, sizeof(demoname), "%s.lmp", name);
    maxsize = 0x20000;
    i = M_CheckParm ("-maxdemo");
    if (i && i<myargc-1)
    {
	// DOOM-0401: the operand is a size in KiB and was used unvalidated.
	// `-maxdemo 0` gave a zero-byte Z_Malloc that G_BeginRecording then
	// wrote its 13-byte header into; a negative reached Z_Malloc as a
	// negative; and a value whose *1024 overflows int wrapped to either.
	// Bound the operand before multiplying -- dividing the int ceiling
	// cannot wrap, where a check on the product already has.
	int kib = atoi (myargv[i+1]);

	if (kib < 1 || kib > INT_MAX/1024)
	    I_Error ("-maxdemo: %s KiB is out of range (1 to %d)",
		     myargv[i+1], INT_MAX/1024);
	maxsize = kib*1024;
    }
    demobuffer = Z_Malloc (maxsize,PU_STATIC,NULL); 
    demoend = demobuffer + maxsize;
	
    demorecording = true; 
} 
 
 
void G_BeginRecording (void) 
{ 
    int             i; 
		
    demo_p = demobuffer;
	
    *demo_p++ = VERSION;
    *demo_p++ = gameskill; 
    *demo_p++ = gameepisode; 
    *demo_p++ = gamemap; 
    *demo_p++ = deathmatch; 
    *demo_p++ = respawnparm;
    *demo_p++ = fastparm;
    *demo_p++ = nomonsters;
    *demo_p++ = consoleplayer;
	 
    for (i=0 ; i<MAXPLAYERS ; i++) 
	*demo_p++ = playeringame[i]; 		 
} 
 

//
// G_PlayDemo 
//

char*	defdemoname; 
 
void G_DeferedPlayDemo (char* name) 
{ 
    defdemoname = name; 
    gameaction = ga_playdemo; 
} 
 
void G_DoPlayDemo (void) 
{ 
    skill_t skill; 
    int             i, episode, map; 
    int             demolength;
	 
    gameaction = ga_nothing; 
    demobuffer = demo_p = W_CacheLumpName (defdemoname, PU_STATIC);
    demolength = W_LumpLength (W_GetNumForName (defdemoname));
    // DOOM-0371: demoend was written only by G_RecordDemo, so G_ReadDemoTiccmd
    // had no end bound on the playback path. Set it from the lump.
    demoend = demobuffer + demolength;
    // DOOM-0254: the demo lump is PWAD data, and the 13-byte header below is
    // read before any bounds are known. A truncated lump takes the same
    // graceful path as a version mismatch -- and so does a header whose
    // console player is not in the game, which no recorder writes and which
    // left that player with no body for the first frame to dereference.
    // demo_bounds.h owns the decision and its test.
    // DOOM-0503: a demo asked for by name may also be id's 1.9 version.
    if (!DemoHeaderPlayable (demobuffer, demolength,
			     DemoVersionAccepted (demobuffer, demolength, VERSION,
						  singledemo || timingdemo),
			     MAXPLAYERS))
    {
      fprintf( stderr, "Demo is truncated, from a different game version, "
	       "or names a player who is not in it!\n");
      // A version-mismatched demo never loads a level, so the tick loop must
      // not run P_Ticker on a player with no mobj. Release the lump and either
      // quit (an explicit -playdemo / -timedemo) or fall back to the attract-
      // mode title screen, rather than crashing in P_PlayerThink (DOOM-0030).
      Z_ChangeTag (demobuffer, PU_CACHE);
      gameaction = ga_nothing;
      if (singledemo || timingdemo)
	I_Quit ();
      gamestate = GS_DEMOSCREEN;
      D_AdvanceDemo ();
      return;
    }
    demo_p++;		// the version byte DemoHeaderPlayable checked
    
    skill = *demo_p++; 
    episode = *demo_p++; 
    map = *demo_p++; 
    deathmatch = *demo_p++;
    respawnparm = *demo_p++;
    fastparm = *demo_p++;
    nomonsters = *demo_p++;
    // DOOM-0371: this byte picks the player slot that players[], netcmds[] and
    // S_UpdateSounds all index, and D_DoAdvanceDemo plays demo lumps from any
    // loaded WAD with no user action. MAXPLAYERS is 4; the byte is 0..255, so
    // demo_bounds.h clamps it -- the same slot DemoHeaderPlayable checked.
    consoleplayer = DemoConsolePlayer (demobuffer, MAXPLAYERS);
    demo_p++;
	
    for (i=0 ; i<MAXPLAYERS ; i++) 
	playeringame[i] = *demo_p++; 
    if (playeringame[1]) 
    { 
	netgame = true; 
	netdemo = true; 
    }

    // don't spend a lot of time in loadlevel 
    precache = false;
    G_InitNew (skill, episode, map); 
    precache = true; 

    usergame = false; 
    demoplayback = true; 
} 

//
// G_TimeDemo 
//
void G_TimeDemo (char* name) 
{ 	 
    nodrawers = M_CheckParm ("-nodraw"); 
    timingdemo = true; 
    singletics = true; 

    defdemoname = name; 
    gameaction = ga_playdemo; 
} 
 
 
/* 
=================== 
= 
= G_CheckDemoStatus 
= 
= Called after a death or level completion to allow demos to be cleaned up 
= Returns true if a new demo loop action will take place 
=================== 
*/ 
 
boolean G_CheckDemoStatus (void) 
{ 
    int             endtime; 
	 
    if (timingdemo) 
    { 
#ifdef DOOM_DEV
	BOT_Report ("replay");	// DOOM-0529: must match the recording's state
#endif
	endtime = I_GetTime (); 
	I_Error ("timed %i gametics in %i realtics",gametic 
		 , endtime-starttime); 
    } 
	 
    if (demoplayback) 
    { 
	if (singledemo) 
	    I_Quit (); 
			 
	Z_ChangeTag (demobuffer, PU_CACHE); 
	demoplayback = false; 
	netdemo = false;
	netgame = false;
	deathmatch = false;
	playeringame[1] = playeringame[2] = playeringame[3] = 0;
	respawnparm = false;
	fastparm = false;
	nomonsters = false;
	consoleplayer = 0;
	D_AdvanceDemo (); 
	return true; 
    } 
 
    if (demorecording) 
    { 
	boolean written;

	*demo_p++ = DEMOMARKER; 
	written = M_WriteFile (demoname, demobuffer, demo_p - demobuffer); 
	Z_Free (demobuffer); 
	demorecording = false; 
	if (!written)
	    I_Error ("Demo %s could not be written", demoname);
	I_Error ("Demo %s recorded",demoname); 
    } 
	 
    return false; 
} 
 
 
 
