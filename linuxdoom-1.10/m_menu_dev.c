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
//	The developer menu (DOOM-0294): the testing instrument. Built only by
//	make DEV=1, so a released binary has none of it.
//
//-----------------------------------------------------------------------------

// The Makefile links this file only under DEV=1; the guard keeps it compiling
// empty for tools that compile every source file (the Windows syntax sweep).
#ifdef DOOM_DEV

#include <stdio.h>
#include <stdint.h>
#include <strings.h>   // strcasecmp, for -devmenu's name lookup (DOOM-0318)

#include "doomdef.h"
#include "doomstat.h"
#include "d_main.h"
#include "g_game.h"
#include "m_argv.h"
#include "p_local.h"     // P_ForgetPlayerTargets, dev_freezemonsters
#include "gfx_settings.h" // GfxRtViewIsValid, GfxStepRtView
#include "r_backend.h"
#include "rb_vulkan.h"   // rb_rtdebug, rb_rtdebug_menu, rb_devshot
#include "st_stuff.h"    // ST_Y: the band the Classic draw scrolls in

#include "m_menu.h"
#include "m_menu_local.h"

//
// DEVELOPER MENU (DOOM-0294): the testing instrument.
//
// Two things every look task needs and neither the game nor the assistant can
// supply: reaching a specific place, and being left alone once there. The level
// jump replaces the idclev cheat (typed blind, and it does not reliably
// register), and "Monsters Notice You" replaces god mode -- an invulnerable
// player is still shot at and shoved around, which ruins a screenshot just as
// thoroughly as dying does.
//
// The whole menu exists only in a developer build (make DEV=1). Every release
// path runs a plain make, so a published binary has no developer mode in it --
// see the Makefile's developer-build block for why the default is that way
// round.
//
// ONE "Level" row rather than an episode row plus a map row: the level list is
// flattened to a single index, so the row set does not have to change shape
// between DOOM 1 (episodes) and DOOM 2 (a flat 32), and there is no dead row on
// either. Which game is loaded is already known (gamemode), so nothing is asked.
//
// "Mode" is a PRESET, not a state: its displayed value is derived from the
// switches below it (everything off reads Play), so it can never claim one thing
// while the switches say another. Choosing it sets them all at once -- Play for
// testing a level as a player meets it, Inspect for looking at one.
//
// Reached from the Options menu's spliced "Developer" row. Draws crisp in the 3D
// tiers via the DOOM-0206 registry and classic under Classic (M_DrawDevMenu),
// like every other menu: INV-1 (Classic keeps its own style), INV-2 (HUD-safe --
// the generic paths clamp and scroll), INV-4 (no M_Responder change), INV-7 (one
// row size).
//
enum
{
    dev_mode,           // Play <-> Inspect preset (derived value)
    dev_world_head,     // "-  WORLD  -"
    dev_notarget,
    dev_freeze,
    dev_noclip,
    dev_invuln,
    dev_give,
    dev_lvl_head,       // "-  LEVEL  -"
    dev_level,          // status 2: left/right steps through the level list
    dev_skill,
    dev_warp,
    dev_pos,
    dev_view_head,      // "-  VIEW  -"
    dev_rtview,
    dev_shot,
    dev_video,
    dev_back,
    dev_end
} developer_e;

menuitem_t DeveloperMenu[]=
{
    {1,"",	M_DevMode,'m'},
    {-1,"",0},
    {1,"",	M_DevNoTarget,'n'},
    {1,"",	M_DevFreeze,'f'},
    {1,"",	M_DevNoClip,'c'},
    {1,"",	M_DevInvuln,'i'},
    {1,"",	M_DevGive,'g'},
    {-1,"",0},
    {2,"",	M_DevLevel,'l'},
    {2,"",	M_DevSkill,'s'},
    {1,"",	M_DevWarp,'j'},
    {1,"",	M_DevPrintPos,'p'},
    {-1,"",0},
    {2,"",	M_DevRtView,'r'},
    {1,"",	M_DevShot,'t'},
    {1,"",	M_DevVideo,'v'},
    {1,"",	M_DevBack,'b'}
};

menu_t  DeveloperDef =
{
    dev_end,
    &OptionsDef,
    DeveloperMenu,
    M_DrawDevMenu,
    60,32,
    0
};
const char* developerLabels[] =
{
    "Mode",
    "-  WORLD  -",
    "Monsters Notice You", "Freeze Monsters", "No Clip", "Invulnerable",
    "Give Keys & Weapons",
    "-  LEVEL  -",
    "Level", "Skill", "Jump to Level", "Print Position",
    "-  VIEW  -",
    "RT View", "Capture Screenshot (F12)", "Video & Effects",
    "Back"
};

// Short enough for a value column; the full sentences live in skillLabels[].
static const char* devSkillNames[] =
{
    "Too Young", "Not Too Rough", "Hurt Me Plenty", "Ultra-Violence", "Nightmare"
};
// An enum, so the arithmetic on devSkill stays signed.
enum { NUM_DEV_SKILLS = sizeof(devSkillNames) / sizeof(devSkillNames[0]) };

// The path-tracer's views, indexed by rb_rtdebug. GfxStepRtView steps through them in
// the order the `~` key does. 5 is the headless verify pass, not a view, so it is
// never offered and has no name.
static const char* devRtNames[7]  =
{
    "Original (raster)", "Hits / normals", "White furnace", "Textured",
    "NEE direct (noisy)", NULL, "Denoised (SVGF)"
};

//
// DOOM-0294: the level list, flattened to one 0-based index so a single "Level"
// row covers both games. DOOM 1 is 9 maps per episode; DOOM 2 is a flat 32.
// The counts are the IWAD's, not the cheat's -- idclev accepts DOOM II maps up
// to 34 (two lumps the stock wad does not have), and offering a level that
// cannot load is worse than not offering it.
//
static int devLevel;            // index into that list
static int devSkill = sk_medium;// the skill a jump starts on

static int M_DevLevelCount(void)
{
    switch (gamemode)
    {
      case commercial: return 32;       // MAP01..MAP32
      case shareware:  return 9;        // E1M1..E1M9
      case registered: return 27;       // 3 episodes x 9
      case retail:     return 36;       // Ultimate DOOM: 4 episodes x 9
      default:         return 9;        // indetermined: assume one episode
    }
}

static void M_DevLevelSplit(int idx, int* episode, int* map)
{
    if (gamemode == commercial)
    {
	*episode = 1;                   // G_InitNew ignores it for commercial
	*map     = idx + 1;
    }
    else
    {
	*episode = idx / 9 + 1;
	*map     = idx % 9 + 1;
    }
}

static const char* M_DevLevelName(void)
{
    static char buf[32];   // fits "E%dM%d" for any two ints (DOOM-0460)
    int episode, map;

    M_DevLevelSplit(devLevel, &episode, &map);
    // DOOM-0460: GCC cannot bound episode/map from M_DevLevelSplit, so the
    // buffer is sized for any int and the write is bounded anyway.
    if (gamemode == commercial)
	snprintf(buf, sizeof buf, "MAP%02d", map);
    else
	snprintf(buf, sizeof buf, "E%dM%d", episode, map);
    return buf;
}

// Every developer switch that alters the play sim, as one mask. "Mode" is
// DERIVED from it rather than stored, so the row can never say Play while a
// switch below it is still on.
static int M_DevCheatMask(void)
{
    return (players[consoleplayer].cheats & (CF_NOTARGET | CF_NOCLIP | CF_GODMODE))
	 | (dev_freezemonsters ? 1 : 0);
}

static const char* M_DevRtViewName(void)
{
    return GfxRtViewIsValid(rb_rtdebug) ? devRtNames[rb_rtdebug] : "?";
}

_Static_assert (dev_end <= MAXCRISPROWS, "DeveloperDef exceeds MAXCRISPROWS");
ASSERT_MENU_TABLES (DeveloperMenu, developerLabels, dev_end);
// DOOM-0294. "Monsters Notice You" is phrased as the state of the WORLD, not of
// a cheat flag, so the row reads the way the user asked for it -- Yes is normal
// play, No is the testing state (CF_NOTARGET set).
void M_DevCrispValue(int i, crispval_t* cv)
{
    player_t* p = &players[consoleplayer];

    switch (i)
    {
      case dev_mode:     cv->str = M_DevCheatMask() ? "Inspect" : "Play"; break;
      case dev_notarget: cv->str = (p->cheats & CF_NOTARGET) ? "No"  : "Yes"; break;
      case dev_freeze:   cv->str = dev_freezemonsters        ? "On"  : "Off"; break;
      case dev_noclip:   cv->str = (p->cheats & CF_NOCLIP)   ? "On"  : "Off"; break;
      case dev_invuln:   cv->str = (p->cheats & CF_GODMODE)  ? "On"  : "Off"; break;
      case dev_level:    cv->str = M_DevLevelName(); break;
      case dev_skill:    
	cv->str = devSkillNames[(devSkill >= 0 && devSkill < NUM_DEV_SKILLS) ? devSkill : sk_medium];
	break;
      case dev_rtview:   cv->str = M_DevRtViewName(); break;
      case dev_back:     cv->centered = 1; break;
      default: break;   // give/jump/print/video are action rows; headings are st == -1
    }
}
//
// DOOM-0294 developer view: the handlers + the Classic-tier draw.
//
void M_DevMenu(int choice)
{
    int i;

    // Open the level row on the level you are standing in, so a jump defaults to
    // reloading this map rather than to E1M1 from wherever you happen to be, and
    // the skill row on the skill you are actually playing.
    if (gamestate == GS_LEVEL)
    {
	i = (gamemode == commercial) ? gamemap - 1
				     : (gameepisode - 1) * 9 + gamemap - 1;
	if (i >= 0 && i < M_DevLevelCount())
	    devLevel = i;
	if (usergame)
	    devSkill = (int)gameskill;
    }

    M_SetupNextMenu(&DeveloperDef);
}

// Play <-> Inspect. A preset over the switches below, not a mode of its own --
// its displayed value is derived from them (M_DevCheatMask), so the two can
// never disagree, and touching an individual switch afterwards simply moves the
// reading rather than leaving a stale label.
//
// Play is the plain game: everything off, so a level can be tested the way a
// player meets it. Inspect is for looking at one -- the monsters lose interest
// and nothing in the world can kill you, which are the two things that end a
// look early. No Clip is deliberately NOT part of the preset: it changes how
// moving feels, and that is worth choosing rather than inheriting.
void M_DevMode(int choice)
{
    player_t* p = &players[consoleplayer];

    if (M_DevCheatMask())               // currently Inspect (or partly) -> Play
    {
	p->cheats &= ~(CF_NOTARGET | CF_NOCLIP | CF_GODMODE);
	dev_freezemonsters = 0;
	p->message = "Play mode";
    }
    else                                // -> Inspect
    {
	p->cheats |= CF_NOTARGET | CF_GODMODE;
	if (gamestate == GS_LEVEL)
	    P_ForgetPlayerTargets();
	p->message = "Inspect mode";
    }
}

// The user's own correction to "invincibility": an invulnerable player is still
// shot at and shoved around, which ruins a look just as thoroughly as dying.
// This makes the monsters not notice at all. Two halves -- CF_NOTARGET blocks
// new acquisition, P_ForgetPlayerTargets drops the ones already awake -- and
// only the pair of them is the feature; the flag alone leaves every room you
// have already walked into hostile for the rest of the level.
void M_DevNoTarget(int choice)
{
    player_t* p = &players[consoleplayer];

    p->cheats ^= CF_NOTARGET;

    // Only sweep with a level loaded: before the first P_SetupLevel the thinker
    // list has never been initialised and walking it would follow a null next.
    if ((p->cheats & CF_NOTARGET) && gamestate == GS_LEVEL)
	P_ForgetPlayerTargets();

    p->message = (p->cheats & CF_NOTARGET) ? "Monsters ignore you"
					   : "Monsters notice you";
}

// Monsters and their missiles only. Doors, lifts, platforms, animated textures
// and the level's own specials keep running -- freezing those would strand you
// behind whatever door happened to be shut, which is the objection the user
// raised when this was proposed as a whole-world freeze.
void M_DevFreeze(int choice)
{
    dev_freezemonsters = !dev_freezemonsters;
    players[consoleplayer].message = dev_freezemonsters ? "Monsters frozen"
							: "Monsters running";
}

void M_DevNoClip(int choice)
{
    player_t* p = &players[consoleplayer];
    p->cheats ^= CF_NOCLIP;
    p->message = (p->cheats & CF_NOCLIP) ? "No clip on" : "No clip off";
}

void M_DevInvuln(int choice)
{
    player_t* p = &players[consoleplayer];
    p->cheats ^= CF_GODMODE;
    p->message = (p->cheats & CF_GODMODE) ? "Invulnerable" : "Mortal";
}

// Keys are the point of this row: a locked door is the usual reason a room
// cannot be reached without playing the whole level to it. Weapons and full ammo
// come along because the other reason is arriving somewhere unarmed.
void M_DevGive(int choice)
{
    player_t* p = &players[consoleplayer];
    int i;

    if (gamestate != GS_LEVEL)
    {
	p->message = "Not in a level";
	return;
    }

    for (i = 0 ; i < NUMWEAPONS ; i++) p->weaponowned[i] = true;
    for (i = 0 ; i < NUMAMMO ; i++)    p->ammo[i] = p->maxammo[i];
    for (i = 0 ; i < NUMCARDS ; i++)   p->cards[i] = true;
    p->message = "All keys and weapons";
}

// status 2 row: choice 0 = left, 1 = right. Wraps, so either end of DOOM II's 32
// maps is a few taps away.
void M_DevLevel(int choice)
{
    int n = M_DevLevelCount();

    devLevel = choice ? (devLevel + 1) % n : (devLevel + n - 1) % n;
}

void M_DevSkill(int choice)
{
    devSkill = choice ? (devSkill + 1) % NUM_DEV_SKILLS
		      : (devSkill + NUM_DEV_SKILLS - 1) % NUM_DEV_SKILLS;
}

void M_DevWarp(int choice)
{
    int episode, map;

    M_DevLevelSplit(devLevel, &episode, &map);
    G_DeferedInitNew((skill_t)devSkill, episode, map);
    M_ClearMenus();
}

// Print the current spot as the -warpto line that reproduces it (DOOM-0268), so
// a place worth looking at can be handed to a headless capture verbatim. On
// stdout, which run-doom-ants.sh already tees to a log, plus the HUD message so
// it is visible without leaving the game.
void M_DevPrintPos(int choice)
{
    static char buf[64];
    mobj_t*     mo;
    int         deg;

    if (gamestate != GS_LEVEL || !players[consoleplayer].mo)
    {
	players[consoleplayer].message = "Not in a level";
	return;
    }

    mo  = players[consoleplayer].mo;
    deg = (int)(((int64_t)mo->angle * 90) / ANG90);     // the inverse of G_WarpToSpot's

    sprintf(buf, "-warpto %d %d %d", mo->x >> FRACBITS, mo->y >> FRACBITS, deg);
    players[consoleplayer].message = buf;

    if (gamemode == commercial)
	printf("dev: MAP%02d  %s\n", gamemap, buf);
    else
	printf("dev: E%dM%d  %s\n", gameepisode, gamemap, buf);
    fflush(stdout);
}

// Pick a path-tracer view by name instead of tapping `~` until the right one
// comes round. Choosing a DIAGNOSTIC view (hits / furnace / textured / NEE) also
// turns Debug Views on, because that is the flag which stops RB_ApplyTierRt
// reclaiming rb_rtdebug on the next tier switch -- without it the view would
// silently revert. Returning to a normal view turns it back off, so `~` goes
// back to being a plain ray-tracing on/off switch.
void M_DevRtView(int choice)
{
    rb_rtdebug = GfxStepRtView(rb_rtdebug, choice ? 1 : -1);
    rb_rtdebug_menu = (rb_rtdebug != 0 && rb_rtdebug != 6) ? 1 : 0;
}

// Save the frame to dev-shots/shot-NNNN.png. The menu closes first and the capture
// is taken a few frames later, so the picture is of the game and not of the menu
// that asked for it -- which is also why the row cannot simply write the file here.
// F12 does the same thing without the round trip through the menu.
//
// Classic is the 1997 software renderer and never builds an image for Vulkan to
// present, so there it falls back to DOOM's own screenshot: a .pcx beside the
// executable rather than a .png under dev-shots/.
void M_DevShot(int choice)
{

    if (rendermode == RB_CLASSIC)
	G_ScreenShot();                 // deferred to the next frame, menu gone by then
    else
	rb_devshot = 3;                 // presents from now -- time for the menu to go
    M_ClearMenus();
}

// The render toggles (flashlight, SSAO, de-tile, grime, wet, fog, upscaler,
// render scale, brightness, FPS, profiler) are shipped features and live in the
// Video menu, which is where a player finds them too. Linking rather than
// copying keeps one switch per setting -- two copies would be two things to keep
// in step, and they would eventually disagree.
void M_DevVideo(int choice)
{
    M_RendererMenu(choice);             // Classic -> ClassicVideoDef, 3D -> VideoDef
}

void M_DevBack(int choice)
{
    M_SetupNextMenu(&OptionsDef);
}

// Classic-tier draw (INV-1). The 3D tiers get the crisp skin from the DOOM-0206
// registry; this is the same content in the paletted HUD font at one size for
// every row (INV-7).
//
// This menu is taller than a 320x200 screen can hold (dev_end rows x LINEHEIGHT
// against the height between `top` and the status bar), so it scrolls the
// same way the crisp renderer does: a window derived from itemOn alone, no
// M_Responder change (INV-4). The generic HUD-safe shift assumes every row is
// drawn and would push the top of a list this long off-screen, so the placement
// is taken over here instead -- writing currentMenu->y is safe because M_DrawClassicMenu
// restores it after this routine returns, and it means the skull M_DrawClassicMenu draws
// afterwards lands on the right row for free.
void M_DrawDevMenu(void)
{
    const int top   = 24;
    int bound, maxRows, winRows, scrollTop, arrowRoom, v;

    // The down-arrow's slot stays inside the band, above the status bar (INV-2).
    bound   = (gamestate == GS_LEVEL) ? ST_Y : ORIGHEIGHT;
    maxRows = (bound - top) / LINEHEIGHT;
    M_ScrollWindow(maxRows, dev_end, itemOn, &winRows, &scrollTop, &arrowRoom);

    // Bias y by the scrolled-past rows so row i draws at its window slot, and
    // leave it biased: M_DrawClassicMenu's skull reads the same field.
    DeveloperDef.y = top - scrollTop * LINEHEIGHT;

    for (v = 0 ; v < winRows ; v++)
    {
	int i = scrollTop + v;
	int y = DeveloperDef.y + LINEHEIGHT * i;
	crispval_t cv;

	if (!developerLabels[i][0])
	    continue;
	M_WriteText(DeveloperDef.x, y, (char *)developerLabels[i]);

	cv.str = ""; cv.slider = 0; cv.num = 0; cv.den = 1; cv.centered = 0; cv.valcol = 0;
	M_DevCrispValue(i, &cv);
	// Right-aligned to the screen edge rather than parked at a fixed offset:
	// the longest value here ("Original (raster)") runs off a 320-wide screen
	// from any column that also clears the longest label.
	if (cv.str && cv.str[0])
	    M_WriteText(ORIGWIDTH - 4 - M_StringWidth((char *)cv.str), y, (char *)cv.str);
    }

    if (scrollTop > 0)
	M_WriteText(DeveloperDef.x + 140, top - LINEHEIGHT + 6, "^");
    if (arrowRoom && scrollTop + winRows < dev_end)
	M_WriteText(DeveloperDef.x + 140, top + winRows * LINEHEIGHT - 4, "v");
}
//
// M_DevMenuFromArgv  (DOOM-0318)
// `-devmenu <name>` opens a named menu as the level loads, so an automated
// capture can photograph one. DOOM-0294's -inspect/-freeze/-devshot reach every
// WORLD view but no menu, because opening a menu needs a keypress and Wayland
// will not let input be injected into the client.
//
// That gap blocks two items rather than one: DOOM-0050 needs the menu-over-status-bar
// region seen in Solid/Ultra, and DOOM-0205's Render Effects submenu (removed by
// DOOM-0211) had never been confirmed on screen. Both need exactly one frame of a named menu.
//
// Sets the same three globals M_StartControlPanel does, and restores the "no tic
// yet" mark in viewz if a new game cleared it. It makes a menu visible to a
// capture; it does not change how any menu draws or responds. Runs per level load, like G_DevInspectFromArgv, so the state survives
// a level change.
//
void M_DevMenuFromArgv (void)
{
    static const struct { const char* name; menu_t* def; } lut[] =
    {
	{ "main",      &MainDef      },
	{ "options",   &OptionsDef   },
	{ "classicvideo", &ClassicVideoDef },
	{ "video",     &VideoDef     },
	{ "sound",     &SoundDef     },
	{ "controls",  &ControlsDef  },
	{ "developer", &DeveloperDef },
    };
    int	p = M_CheckParm ("-devmenu");
    int	i;

    if (!p)
	return;

    // M_CheckParm returns 0 for "not found", so a hit is always >= 1; the name is
    // the next argument and may be absent if -devmenu ends the command line.
    if (p + 1 >= myargc)
    {
	printf ("-devmenu: needs a menu name\n");
	fflush (stdout);
	return;
    }

    for (i = 0; i < (int)(sizeof(lut)/sizeof(lut[0])); i++)
    {
	if (strcasecmp (myargv[p+1], lut[i].name))
	    continue;

	menuactive = 1;
	currentMenu = lut[i].def;
	itemOn = 0;
	while (currentMenu->menuitems[itemOn].status == -1)	// a heading takes no cursor
	    itemOn++;
	// A new game's G_PlayerReborn leaves viewz 0, over P_SetupLevel's
	// "no tic yet" mark, so the menu would pause the level before its first
	// tic and the view would sit at map height 0. Put the mark back.
	if (!players[consoleplayer].viewz)
	    players[consoleplayer].viewz = 1;
	printf ("-devmenu: opened '%s'\n", lut[i].name);
	fflush (stdout);
	return;
    }

    printf ("-devmenu: unknown menu '%s'\n", myargv[p+1]);
    fflush (stdout);
}

#endif // DOOM_DEV
