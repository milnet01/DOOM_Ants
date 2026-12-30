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
#include <unistd.h>	// access

#include "doomdef.h" 
#include "doomstat.h"

#include "z_zone.h"
#include "f_finale.h"
#include "m_argv.h"
#include "m_misc.h"
#include "m_menu.h"
#include "m_random.h"
#include "i_system.h"

#include "p_setup.h"
#include "p_saveg.h"
#include "p_tick.h"

#include "d_main.h"
#include "d_ledger.h"

#include "wi_stuff.h"
#include "hu_stuff.h"
#include "st_stuff.h"
#include "am_map.h"
#include "controls.h"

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



#include "g_game.h"
#include "bot_play.h"

#include "save_signature.h"
#include "save_writer.h"
#include "demo_bounds.h"
#include "weapon_slot.h"
#include "input_tap.h"
#include "weapon_wheel.h"	// DOOM-0804: the controller's weapon wheel
#include "d_items.h"	// weaponinfo: which ammo each weapon uses
#include "menu_text.h"	// mt_font_ready
#include "fast_monsters.h"
#include "save_name.h"
#include "range_limits.h"	// ClampTicMove


// 512 KiB: the save buffer's STARTING size. id's 0x2c000 (176 KiB) was sized
// for 32-bit structs; on 64-bit every saved pointer field doubles, and the
// mobjs alone on DOOM II's biggest maps (~700 * ~256 B) come to about 175 KiB.
//
// It is not a limit: every write in G_DoSaveGame asks P_SaveReserve first, which
// grows the buffer when the write does not fit.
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
 
char            demoname[1024]; 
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
// The keys and pad buttons are controls.c's.
int             mousebfire; 
int             mousebstrafe; 
int             mousebforward; 
 
 
 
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

// DOOM-0835: a press lasts until a tic has seen it (input_tap.h).
static unsigned char	keytaps[NUMKEYS];
static unsigned char	mousetaps[3];

// mouse values are used once
int             mousex;
int		mousey;
int		weaponcycle;	// DOOM-0153: pending weapon-cycle steps (+next/-prev): wheel, keys, pad

int             dclicktime;
int		dclickstate;
int		dclicks; 
int             dclicktime2;
int		dclickstate2;
int		dclicks2;

// joystick values are repeated 
int             joyxmove;
int		joyymove;
 
int		savegameslot; 
char		savedescription[32]; 
 
 
#define	BODYQUESIZE	32

mobj_t*		bodyque[BODYQUESIZE]; 
int		bodyqueslot; 
 
 
 
 
//
// G_DoubleClicked
// One double-click detector: true on the second press of `down` when each
// change came more than one tic after the last. A press held or released for
// over 20 tics starts the count again. G_BuildTiccmd keeps two, forward and
// strafe, each a use; the use key clears only the forward one's count.
//
static boolean
G_DoubleClicked
( int		down,
  int*		state,
  int*		clicks,
  int*		time )
{
    if (down != *state && *time > 1)
    {
	*state = down;
	if (*state)
	    (*clicks)++;
	if (*clicks == 2)
	{
	    *clicks = 0;
	    return true;
	}
	*time = 0;
	return false;
    }
    *time += ticdup;
    if (*time > 20)
    {
	*clicks = 0;
	*state = 0;
    }
    return false;
}

// DOOM-0804: what the weapon wheel is told about the game.
void G_WheelView (ww_view_t* v)
{
    extern boolean	chat_on;	// hu_stuff.c
    const player_t*	p = &players[consoleplayer];
    int			i;

    memset (v, 0, sizeof *v);
    v->notinlevel = gamestate != GS_LEVEL;
    v->loading = gameaction != ga_nothing;
    v->menu = menuactive;
    v->paused = paused;
    v->dead = p->playerstate != PST_LIVE;
    v->demo = demoplayback;
    v->automap = automapactive;
    v->chat = chat_on;
    v->nofont = !mt_font_ready ();
    v->inhand = p->readyweapon;
    v->berserk = p->powers[pw_strength] != 0;
    v->mode = gamemode;
    for (i=0 ; i<NUMWEAPONS ; i++)
    {
	const ammotype_t	ammo = weaponinfo[i].ammo;

	v->owned[i] = p->weaponowned[i];
	v->ammo[i] = ammo == am_noammo ? -1 : p->ammo[ammo];
    }
}

//
// G_BuildTiccmd
// Builds a ticcmd from all of the available inputs. Demo playback and
// recording happen in G_Ticker, not here.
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

 
    // DOOM-0803: controls.c says which keys and pad buttons drive each action.
    const boolean	turnright = CTL_Down (ctl_right, gamekeydown);
    const boolean	turnleft = CTL_Down (ctl_left, gamekeydown);

    strafe = CTL_Down (ctl_strafe, gamekeydown) || mousebuttons[mousebstrafe];
    speed = CTL_Down (ctl_speed, gamekeydown);

    // DOOM-0804: step the weapon wheel. While it has the right stick, the stick
    // does not turn.
    ww_view_t		view;
    G_WheelView (&view);
    const int		wheelpick =
	WW_Tic (&view, CTL_Down (ctl_weaponwheel, gamekeydown),
		CTL_KeyDown (ctl_weaponwheel, gamekeydown) || CTL_PadHeld (ctl_weaponwheel));
    const int		turn = WW_OwnsStick () ? 0 : joyxmove;
 
    forward = side = 0;
    
    // use two stage accelerative turning
    // on the keyboard and joystick
    if (turn < 0
	|| turn > 0  
	|| turnright
	|| turnleft) 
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
	if (turnright) 
	{
	    // fprintf(stderr, "strafe right\n");
	    side += sidemove[speed]; 
	}
	if (turnleft) 
	{
	    //	fprintf(stderr, "strafe left\n");
	    side -= sidemove[speed]; 
	}
	if (turn > 0) 
	    side += sidemove[speed]; 
	if (turn < 0) 
	    side -= sidemove[speed]; 
 
    } 
    else 
    { 
	if (turnright) 
	    cmd->angleturn -= angleturn[tspeed]; 
	if (turnleft) 
	    cmd->angleturn += angleturn[tspeed]; 
	if (turn > 0) 
	    cmd->angleturn -= angleturn[tspeed]; 
	if (turn < 0) 
	    cmd->angleturn += angleturn[tspeed]; 
    } 
 
    if (CTL_Down (ctl_up, gamekeydown))
    {
	// fprintf(stderr, "up\n");
	forward += forwardmove[speed];
    }
    if (CTL_Down (ctl_down, gamekeydown))
    {
	// fprintf(stderr, "down\n");
	forward -= forwardmove[speed];
    }
    if (joyymove < 0)
	forward += forwardmove[speed];
    if (joyymove > 0)
	forward -= forwardmove[speed];
    // The left stick's sideways push counts as the key, so both together step no faster.
    if (CTL_Down (ctl_straferight, gamekeydown) || CTL_StickSide () > 0)
	side += sidemove[speed];
    if (CTL_Down (ctl_strafeleft, gamekeydown) || CTL_StickSide () < 0)
	side -= sidemove[speed];
    
    // buttons
    cmd->chatchar = HU_dequeueChatChar(); 
 
    if (CTL_Down (ctl_fire, gamekeydown) || mousebuttons[mousebfire]) 
	cmd->buttons |= BT_ATTACK; 
 
    if (CTL_Down (ctl_use, gamekeydown)) 
    { 
	cmd->buttons |= BT_USE;
	// clear double clicks if hit use button 
	dclicks = 0;                   
    } 

    // Action ctl_weapon1 + N asks for weapontype_t N; P_PlayerThink may swap in
    // the chainsaw or the super shotgun.
    for (i=0 ; i<NUMWEAPONS-1 ; i++)
	if (CTL_Down (ctl_weapon1 + i, gamekeydown))
	{
	    cmd->buttons |= BT_CHANGE;
	    cmd->buttons |= i<<BT_WEAPONSHIFT;
	    break;
	}

    // DOOM-0804: the wheel's pick goes out like a number key, unless a weapon key won.
    // Pending cycle steps would step off the weapon just picked.
    if (wheelpick >= 0 && !(cmd->buttons & BT_CHANGE))
    {
	cmd->buttons |= BT_CHANGE;
	cmd->buttons |= wheelpick<<BT_WEAPONSHIFT;
	weaponcycle = 0;
    }

    // DOOM-0153: next / previous weapon, if a weapon's own key or button didn't already
    // pick a weapon this tic. Consume one step per tic so a fast scroll switches one
    // weapon at a time (can't outrun the switch animation); leftovers carry over.
    if (weaponcycle && !(cmd->buttons & BT_CHANGE))
    {
	player_t*	p = &players[consoleplayer];
	int		dir = (weaponcycle > 0) ? 1 : -1;
	int		slot = WeaponCycleSlot (p->weaponowned,
						WeaponSlot (p->pendingweapon == wp_nochange
							    ? p->readyweapon
							    : p->pendingweapon), dir);

	cmd->buttons |= BT_CHANGE;
	cmd->buttons |= (slot << BT_WEAPONSHIFT) & BT_WEAPONMASK;

	if (weaponcycle > 0)	weaponcycle--;
	else			weaponcycle++;
    }

    // mouse
    if (mousebuttons[mousebforward]) 
	forward += forwardmove[speed];
    
    // forward double click
    if (G_DoubleClicked (mousebuttons[mousebforward],
			 &dclickstate, &dclicks, &dclicktime))
	cmd->buttons |= BT_USE;
    
    // strafe double click. Only the mouse and pad buttons count: id left
    // the keyboard strafe key out, and the code shows no reason. Adding it
    // makes a double-tapped strafe key a use, so not without a demo check.
    bstrafe =
	mousebuttons[mousebstrafe] 
	|| CTL_PadDown (ctl_strafe); 
    if (G_DoubleClicked (bstrafe, &dclickstate2, &dclicks2, &dclicktime2))
	cmd->buttons |= BT_USE;
 
    // The mouse turns, or strafes while the strafe modifier is held. Its vertical
    // motion does not move the player; the keys do that.
    if (strafe)
	side += mousex*2;
    else
	cmd->angleturn -= mousex*0x8;

    mousex = mousey = 0;

    TapsSeen (gamekeydown, keytaps, NUMKEYS);
    TapsSeen (mousebuttons, mousetaps, 3);
	 
    if (forward > MAXPLMOVE) 
	forward = MAXPLMOVE; 
    else if (forward < -MAXPLMOVE) 
	forward = -MAXPLMOVE; 
    if (side > MAXPLMOVE) 
	side = MAXPLMOVE; 
    else if (side < -MAXPLMOVE) 
	side = -MAXPLMOVE; 
 
    cmd->forwardmove += ClampTicMove (forward);
    cmd->sidemove += ClampTicMove (side);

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
	wipegamestate = GS_FORCEWIPE;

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
    memset (keytaps, 0, sizeof(keytaps));
    joyxmove = joyymove = 0; 
    WW_Reset ();	// DOOM-0804: its button must be pressed again in this level
    mousex = mousey = 0; 
    sendpause = sendsave = paused = false; 
    memset (mousearray, 0, sizeof(mousearray));
    memset (mousetaps, 0, sizeof(mousetaps));
} 
 
 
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
	if (ev->type == ev_keydown || ev->type == ev_action ||
	    (ev->type == ev_mouse && ev->data1) || 
	    (ev->type == ev_joystick && ev->data1) ) 
	{ 
	    M_StartControlPanel (); 
	    return true; 
	} 
	return false; 
    } 
 
    if (gamestate == GS_LEVEL && HU_Responder (ev))
	return true;	// chat ate the event 

    // Q ends a recording even when an action holds it, so it is noted before the
    // automap can take it. G_WriteDemoTiccmd reads it.
    if (demorecording && ev->type == ev_keydown && ev->data1 == 'q')
	gamekeydown['q'] = true;

    if (gamestate == GS_LEVEL) 
    { 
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
	{
	    // A held key repeats its press, so only the first one steps the weapon.
	    if ((!gamekeydown[ev->data1] || (keytaps[ev->data1] & TAP_UP))
		&& gamestate == GS_LEVEL && !menuactive)
	    {
		if (CTL_KeyIs (ctl_nextweapon, ev->data1))
		    weaponcycle++;
		else if (CTL_KeyIs (ctl_prevweapon, ev->data1))
		    weaponcycle--;
	    }
	    TapSet (&gamekeydown[ev->data1], &keytaps[ev->data1], true);
	}
	return true;    // eat key down events 
 
      case ev_keyup: 
	if (ev->data1 <NUMKEYS) 
	    TapSet (&gamekeydown[ev->data1], &keytaps[ev->data1], false);
	return false;   // always let key up events filter down 
		 
      case ev_mouse: 
	// While the Controls menu waits for an input, a release counts and nothing else:
	// the click that chose the row is still down.
	{
	    const boolean	waiting = CTL_WaitingFor () >= 0;

	    for (int i=0 ; i<3 ; i++)
	    {
		const boolean	held = (ev->data1 >> i) & 1;

		if (!waiting || !held)
		    TapSet (&mousebuttons[i], &mousetaps[i], held);
	    }
	    if (waiting)
		return true;
	}
	mousex = ev->data2*(mouseSensitivity+5)/10; 
	mousey = ev->data3*(mouseSensitivity+5)/10; 
	return true;    // eat events 
 
      case ev_joystick:
	// The buttons in data1 are the menu's; G_BuildTiccmd asks controls.c.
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
// Runs one game tic: reborns, pending game actions, each player's ticcmd
// (demo read and write, consistency check), special buttons, then the
// current gamestate's tickers.
//
void G_Ticker (void) 
{ 
    int		i;
    int		buf; 
    ticcmd_t*	cmd;
    boolean	playing;
    
    // do player reborns if needed
    for (i=0 ; i<MAXPLAYERS ; i++) 
	if (playeringame[i] && players[i].playerstate == PST_REBORN) 
	    G_DoReborn (i);
    
    // DOOM-0719: the save is written on its own thread, so say it is saved
    // only once it is on disk. Only a level in play shows a message, and a load
    // or a new level clears it, so the result waits for one.
    if (gamestate == GS_LEVEL && gameaction == ga_nothing)
	switch (SaveWriter_Poll ())
	{
	  case SAVEWRITE_DONE:
	    players[consoleplayer].message = GGSAVED;
	    break;
	  case SAVEWRITE_FAILED:
	    players[consoleplayer].message = GGSAVEFAILED;
	    break;
	  case SAVEWRITE_NONE:
	    break;
	}

    // do things to change the game state
    // Each case must change gameaction, or this loop never ends.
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
    playing = demoplayback;
 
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
	    
	    // check for turbo cheats: one player every 32 tics, in turn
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
    
    // The demo ended in this tic. Its level must not run on: the players may
    // all have left it, and P_LookForPlayers needs one.
    if (playing && !demoplayback)
	return;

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
		    // A demo is a lump of any WAD, and the save slots are the
		    // player's. Saving changes nothing in the level.
		    if (demoplayback)
			break;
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
    an = P_MapThingAngle (mthing->angle) >> ANGLETOFINESHIFT; 
 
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
 
    // no good spot, so the player will probably get stuck: at their own
    // start, or, in play on a map with none, at the spot drawn last. A demo
    // keeps id's 1997 rule, which uses the entry whether the map set it or not.
    if (!DEMO_KEEPS_1997_RULES && !playerstartplaced[playernum])
    {
	deathmatchstarts[i].type = playernum+1;
	P_SpawnPlayer (&deathmatchstarts[i]);
	return;
    }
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
	
	// try to spawn at one of the other players spots. Play takes only
	// spots this map placed; a demo keeps id's 1997 rule and tries all.
	for (i=0 ; i<MAXPLAYERS ; i++)
	{
	    if (!DEMO_KEEPS_1997_RULES && !playerstartplaced[i])
		continue;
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
	    gameaction = ga_victory;	// the episode's last map
	    return;
	  case 9: 
	    for (i=0 ; i<MAXPLAYERS ; i++) 
		players[i].didsecret = true; 	// leaving the secret level
	    break;
	}
    
	 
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
	      // A secret exit on any other map goes to the next one. id's code
	      // left wminfo.next as the last level set it, so demos keep that.
	      default: if (!DEMO_KEEPS_1997_RULES) wminfo.next = gamemap;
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
    // Both tables are bounds-checked: pars holds episodes 1-3, though retail
    // reaches episode 4, and a PWAD can supply a commercial map past cpars.
    // A level outside either table reports no par time (history:
    // docs/history/game-loop-net.md).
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

// The fixed-size header: description, version, layout signature, then skill,
// episode, map, one in-game flag per player and three bytes of leveltime.
// Where the in-game flags start after the signature: past the skill, episode
// and map bytes.
#define SAVE_INGAME_OFFSET	3
#define SAVE_HEADER_SIZE	(SAVESTRINGSIZE + VERSIONSIZE + SAVE_SIGNATURE_SIZE \
				 + SAVE_INGAME_OFFSET + MAXPLAYERS + 3)

//
// G_SaveSignature
// DOOM-0426: the layout signature stamped into a save and checked on load.
// DOOM-0675: it measures structs that P_ArchiveThinkers, P_ArchivePlayers and
// P_ArchiveSpecials copy whole, plus the pointer width; the list below says
// which one is missing. sector_t is left out on purpose: P_ArchiveWorld
// writes it field by field, so its size says nothing about the file. One
// function, so the save and load paths cannot measure different lists.
//
static void G_SaveSignature (char* out)
{
    // Every struct the save copies whole belongs here: one that is missing can
    // change size and its old saves are misread, not refused. fireflicker_t is
    // missing: adding an entry refuses every save made before it, so its size is
    // held here instead (DOOM-0821). The day it must change, list it above.
    _Static_assert (sizeof(void *) != 8 || sizeof(fireflicker_t) == 48,
		    "fireflicker_t changed size: add it to sizes[] and drop this check");
    const unsigned	sizes[] =
    {
	sizeof(mobj_t), sizeof(player_t),
	sizeof(ceiling_t), sizeof(vldoor_t), sizeof(floormove_t),
	sizeof(plat_t), sizeof(lightflash_t), sizeof(strobe_t),
	sizeof(glow_t), sizeof(void *)
    };

    SaveFormatSignature (out, sizes, (int)(sizeof(sizes)/sizeof(sizes[0])));
}

//
// G_RefuseLoad
// A save G_DoLoadGame will not read: free it, say so, and keep the game the
// player is in. With no player body there is no level to return to, so fall
// back to the title -- DOOM-0400: leaving P_Ticker to run with a NULL mobj
// segfaulted. gamestate moves here, not in D_StartTitle, which only raises a
// flag D_DoomLoop reads on its NEXT pass, after this call has reached P_Ticker.
// The test is the body, not gamestate: GS_LEVEL is the first enumerator, so
// an untouched gamestate already reads as "in a level". The players' messages
// show only in a level, so outside one the reason goes in a menu box.
//
static void G_RefuseLoad (char* why)
{
    static char	box[80];

    free (savebuffer);
    savebuffer = NULL;

    if (!players[consoleplayer].mo)
    {
        gamestate = GS_DEMOSCREEN;
        D_StartTitle ();
    }

    if (gamestate == GS_LEVEL)
	players[consoleplayer].message = why;
    else
    {
	snprintf (box, sizeof(box), "%s\n\n%s", why, PRESSKEY);
	M_StartMessage (box, NULL, false);
    }
}


void G_DoLoadGame (void) 
{ 
    int		i;
    int		a,b,c;
    int		length;
    char	vcheck[VERSIONSIZE];

    gameaction = ga_nothing;
    SaveWriter_Wait ();		// a quickload can follow its quicksave at once

    // M_ReadFile quits the game on a file it cannot open, and a quickload can
    // name a slot whose first save failed.
    if (access (savename, R_OK))
    {
	printf ("G_DoLoadGame: cannot read %s\n", savename);
	G_RefuseLoad (GGLOADMISSING);
	return;
    }

    // DOOM-0255: vanilla discarded this length, so nothing downstream knew where
    // the file ended and every read below walked the heap on faith. A .dsg is
    // untrusted input (docs/standards/security.md), and a truncated one reached
    // the version strcmp before a single struct was read back.
    length = M_ReadFile (savename, &savebuffer);
    save_p = savebuffer;
    save_end = savebuffer + length;

    // The header is fixed-size, so it is bounded in one go. DOOM-0675: a file
    // too short for it is refused like a wrong version, not I_Error'd -- a
    // truncated save in the menu should not quit the game. strncmp rather than
    // strcmp for the version compare: the stored version is exactly
    // VERSIONSIZE bytes and a crafted file need not put a terminator in it.
    if (length < SAVE_HEADER_SIZE)
    {
	printf ("G_DoLoadGame: %s is too short to be a save\n", savename);
	G_RefuseLoad (GGLOADFAIL);
	return;
    }
    // skip the description field
    save_p += SAVESTRINGSIZE;

    memset (vcheck,0,sizeof(vcheck));
    sprintf (vcheck,"version %i",VERSION);
    if (strncmp ((char *)save_p, vcheck, VERSIONSIZE))
    {
	// DOOM-0399: this returned in silence, so from the menu a save written
	// by another build simply did nothing -- no message, no diagnostic, and
	// nothing to tell it apart from a load that worked. DOOM-0400: and with
	// -loadgame it left the game with no level, which G_RefuseLoad handles.
	printf ("G_DoLoadGame: %s is not a \"%s\" save\n", savename, vcheck);
	G_RefuseLoad (GGLOADFAIL);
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

	G_SaveSignature (scheck);

	if (memcmp (save_p, scheck, SAVE_SIGNATURE_SIZE))
	{
	    printf ("G_DoLoadGame: %s was written by a build whose data layout "
		    "differs from this one -- refusing it rather than reading "
		    "it as this build's structs\n", savename);
	    G_RefuseLoad (GGLOADFAIL);
	    return;
	}
    }
    save_p += SAVE_SIGNATURE_SIZE;

    // The in-game flags come from the file, and nothing else marks the console
    // player present: with its flag clear, no body is spawned or archived for
    // it, and the first rendered frame dereferences players[consoleplayer].mo.
    // Checked before any game state is overwritten, so the refusal can keep
    // the game instead of quitting.
    if (!save_p[SAVE_INGAME_OFFSET + consoleplayer])
    {
	printf ("G_DoLoadGame: %s has no player %d in it -- refusing it\n",
		savename, consoleplayer + 1);
	G_RefuseLoad (GGLOADFAIL);
	return;
    }

    gameskill = *save_p++;
    gameepisode = *save_p++;
    gamemap = *save_p++;
    for (i=0 ; i<MAXPLAYERS ; i++)
	playeringame[i] = *save_p++;

    // A demo playing behind the menu set these from its own header.
    if (demoplayback)
    {
	respawnparm = false;
	fastparm = false;
	nomonsters = false;
	deathmatch = false;
    }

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
// G_SaveGameName
// The file a save slot lives in: doomsav<slot>.dsg, in c:\doomdata under
// -cdrom. `slot` is the slot's character, '0' to '9'.
//
void G_SaveGameName (char* name, size_t size, char slot)
{
    G_FormatSaveGameName (name, size, slot, M_CheckParm("-cdrom") != 0);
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
	
    G_SaveGameName (name, sizeof(name), '0' + savegameslot);
    description = savedescription;

    // A heap buffer of its own, as the load path's M_ReadFile gives; malloc'd
    // because P_SaveReserve grows it with realloc (history:
    // docs/history/game-loop-net.md).
    save_p = savebuffer = malloc (SAVEGAMESIZE);
    if (!savebuffer)
	I_Error ("G_DoSaveGame: could not allocate the savegame buffer");
    save_max = savebuffer + SAVEGAMESIZE;

    // DOOM-0374: every write below is asked for first, so the buffer is grown
    // before it is overrun rather than overrun first. The header is fixed-size,
    // so it is bounded in one go, mirroring the load path above.
    P_SaveReserve (SAVE_HEADER_SIZE, "header");

    memcpy (save_p, description, SAVESTRINGSIZE);
    save_p += SAVESTRINGSIZE; 
    memset (name2,0,sizeof(name2)); 
    sprintf (name2,"version %i",VERSION); 
    memcpy (save_p, name2, VERSIONSIZE); 
    save_p += VERSIONSIZE; 

    // DOOM-0426: VERSION is id's 1.10 number and does not move when this fork
    // changes an archived struct, so it cannot tell two builds apart. Stamp the
    // layout the file is actually written in. save_signature.h owns the format.
    G_SaveSignature ((char *)save_p);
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
	 
    P_SaveReserve (1, "consistancy marker");
    *save_p++ = 0x1d;		// consistancy marker 
	 
    length = save_p - savebuffer;
    // The writer frees the buffer; G_Ticker shows how the write went.
    SaveWriter_Start (name, savebuffer, length);
    savebuffer = NULL;
    gameaction = ga_nothing;
    savedescription[0] = 0;		 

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
    int             step;
    static int      fast_applied;	// DOOM-0756: Demon tics halved now
	 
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
		
    // DOOM-0756: keyed on what states[] holds, not on a skill change, so a
    // load or a demo cannot halve the tics twice (fast_monsters.h).
    step = FastMonstersStep (fastparm || skill == sk_nightmare, &fast_applied);
    if (step > 0)
    { 
	for (i=S_SARG_RUN1 ; i<=S_SARG_PAIN2 ; i++) 
	    states[i].tics >>= 1; 
	mobjinfo[MT_BRUISERSHOT].speed = 20*FRACUNIT; 
	mobjinfo[MT_HEADSHOT].speed = 20*FRACUNIT; 
	mobjinfo[MT_TROOPSHOT].speed = 20*FRACUNIT; 
    } 
    else if (step < 0)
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
 
    // set the sky map for the episode. DOOM 2's goes by map number and
    // G_DoLoadLevel, called below, picks it.
    if ( gamemode != commercial)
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
void G_ReadDemoTiccmd (ticcmd_t* cmd) 
{ 
    // demo_bounds.h stops at the marker or the end of the buffer.
    if (!DemoReadTic (&demo_p, demoend, cmd))
    {
	// end of demo data stream 
	G_CheckDemoStatus (); 
	return; 
    } 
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
	
    // Recording keeps id's 1997 rules, and every machine in a net game must
    // keep the same ones. Only the key player's setup packet can ask for them.
    if (netgame && !netkeeps1997)
    {
	fprintf (stderr, "-record: not recording; in a net game player 1 must also use -record\n");
	return;
    }

    usergame = false;
    // -record takes an unbounded command-line name. One that does not fit is
    // refused: cut short, the demo would be written to some other file.
    if (!DemoFileName (demoname, sizeof demoname, name))
	I_Error ("-record: the demo name %s is too long; it must be under %d characters",
		 name, (int)sizeof demoname - 4);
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
= Ends the demo in progress. Playback returns to the demo loop, or quits for
= a single demo; -timedemo and a recording end the program through I_Error,
= so code after a call runs only when playback ended or no demo was running.
= Returns true when playback ended.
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
	// A finished run, not a crash: write the frame ledger's close line, which
	// I_Error's shutdown would skip.
	D_LedgerFinish ();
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
	D_LedgerFinish ();	// a finished recording, not a crash, as for -timedemo
	// Success exits here too: I_Error ends the program and never returns.
	I_Error ("Demo %s recorded",demoname); 
    } 
	 
    return false; 
} 
 
 
 
