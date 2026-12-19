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
// DESCRIPTION:
//	DOOM graphics stuff, SDL2 backend.
//	Replaces the original 1997 X11/MITSHM layer (DOOM-0004). The engine
//	still renders into the 320x200 8-bit paletted screens[0]; here we map
//	that through the current palette into an ARGB texture and present it
//	with integer scaling.
//
//-----------------------------------------------------------------------------

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#include <SDL.h>

#include "doomstat.h"
#include "i_system.h"
#include "v_video.h"
#include "m_argv.h"
#include "d_main.h"
#include "r_backend.h"   // rendermode / RB_CLASSIC (DOOM-0294's F12 screenshot)
#include "gfx_settings.h" // gfxRtModeNames: the `~` key's log line (DOOM-0617)
#include "g_game.h"      // G_ScreenShot: the Classic tier's half of that key
#include "rb_image.h"    // rb_devshot_path: shared -devshot naming (DOOM-0294)
#include "menu_text.h"   // DOOM-0211: the crisp menu queue this file draws under Classic
#include "rb_vulkan.h"   // DOOM-0650: the light lab's LAB_* bits and rb_lightlab

// Implemented in rb_image.c (vendored stb), same declaration r_vulkan.cpp uses.
extern int stbi_write_png(const char* filename, int w, int h, int comp,
			  const void* data, int stride_bytes);

#include "doomdef.h"

static SDL_Window*	window;
static SDL_Renderer*	renderer;
static SDL_Texture*	texture;

// 8-bit palette index -> ARGB8888, rebuilt by I_SetPalette.
static Uint32		palette[256];

// Integer scale of the 640x400 image (window is SCREENWIDTH*scale wide).
// Default 2 keeps the same physical window size as the old 320x200-at-scale-4.
static int		scale = 2;

static void I_ClassicMenuRect(void);   // DOOM-0211: defined above I_FinishUpdate


// --- Gamepad (DOOM-0038) ----------------------------------------------------
//
// Wires SDL2's GameController API into DOOM's input. The classic ev_joystick
// path (G_Responder / M_Responder) already routes a four-button, two-axis pad
// through both gameplay and the menus -- including the menu's auto-repeat
// throttle -- so forward/back, turn, the four action buttons and menu
// navigation all reuse it unchanged. The two things the two-axis ev_joystick
// contract can't carry, an independent strafe axis and a menu-open button, are
// synthesised as the engine's existing keyboard events (the configured strafe
// keys and KEY_ESCAPE), so no engine code changes.
//
// Default layout (SDL / Xbox names; in-menu rebinding is future work):
//   Left stick      move forward/back (Y) and strafe (X)
//   Right stick X   turn
//   D-pad           move/turn, and menu navigation
//   A / Right Trig  fire            (menu: select)
//   B               strafe modifier (menu: back)
//   X / Y           use / open door
//   LB / RB / L Trig run (speed)
//   Start / Back    menu (Escape)
static SDL_GameController*	gamepad;

// The strafe keycodes live in g_game.c; gamepad strafe is posted through them
// so it honours any rebind and reuses the existing movement path.
extern int	key_straferight;
extern int	key_strafeleft;

#define GP_AXIS_DEADZONE	8000	// ~25% of the 32767 stick range
#define GP_TRIGGER_THRESH	16000	// half-pull on a 0..32767 trigger


//
// Translates an SDL key event into a DOOM key code.
//
static int xlatekey(SDL_Keysym* sym)
{
    int rc = sym->sym;

    switch (rc)
    {
      case SDLK_LEFT:	return KEY_LEFTARROW;
      case SDLK_RIGHT:	return KEY_RIGHTARROW;
      case SDLK_DOWN:	return KEY_DOWNARROW;
      case SDLK_UP:	return KEY_UPARROW;
      case SDLK_ESCAPE:	return KEY_ESCAPE;
      case SDLK_RETURN:	return KEY_ENTER;
      case SDLK_TAB:	return KEY_TAB;
      case SDLK_F1:	return KEY_F1;
      case SDLK_F2:	return KEY_F2;
      case SDLK_F3:	return KEY_F3;
      case SDLK_F4:	return KEY_F4;
      case SDLK_F5:	return KEY_F5;
      case SDLK_F6:	return KEY_F6;
      case SDLK_F7:	return KEY_F7;
      case SDLK_F8:	return KEY_F8;
      case SDLK_F9:	return KEY_F9;
      case SDLK_F10:	return KEY_F10;
      case SDLK_F11:	return KEY_F11;
      case SDLK_F12:	return KEY_F12;

      case SDLK_BACKSPACE:
      case SDLK_DELETE:	return KEY_BACKSPACE;

      case SDLK_PAUSE:	return KEY_PAUSE;

      case SDLK_KP_EQUALS:
      case SDLK_EQUALS:	return KEY_EQUALS;

      case SDLK_KP_MINUS:
      case SDLK_MINUS:	return KEY_MINUS;

      case SDLK_LSHIFT:
      case SDLK_RSHIFT:	return KEY_RSHIFT;

      case SDLK_LCTRL:
      case SDLK_RCTRL:	return KEY_RCTRL;

      case SDLK_LALT:
      case SDLK_RALT:	return KEY_RALT;

      default:
	// Printable ASCII (incl. lowercase letters) maps to itself.
	if (rc >= SDLK_SPACE && rc < 0x80)
	    return rc;
	// DOOM-0404: anything left has no DOOM key code -- keypad keys, Home/End,
	// Caps Lock and the rest carry SDLK_SCANCODE_MASK, far above 0xff. Masking
	// them down aliased each onto an unrelated bound letter: keypad '.' became
	// 'c' (the automap's clear-marks key), keypad 9 'a', Caps Lock '9', Home
	// 'J'. The X11 layer this replaced left them as large unbound keysyms, so
	// the aliasing was new. Return 0 -- no DOOM key -- which every caller
	// already treats as unbound.
	return 0;
    }
}


//
// Builds the DOOM mouse-button bitmask from an SDL button state.
//  bit0 = left, bit1 = middle, bit2 = right (matches the original X11 order).
//
static int mousebuttons(Uint32 state)
{
    return ((state & SDL_BUTTON_LMASK) ? 1 : 0)
	 | ((state & SDL_BUTTON_MMASK) ? 2 : 0)
	 | ((state & SDL_BUTTON_RMASK) ? 4 : 0);
}


//
// Gamepad open/close. Only the first game-controller is tracked.
//
static void I_OpenGamepad(int device_index)
{
    if (gamepad)
	return;
    if (SDL_IsGameController(device_index))
	gamepad = SDL_GameControllerOpen(device_index);
}

static void I_CloseGamepad(void)
{
    if (gamepad)
    {
	SDL_GameControllerClose(gamepad);
	gamepad = NULL;
    }
}

// Open the first connected game controller, if none is open yet. Used at
// start-up and when the tracked pad is unplugged, so a second pad that is
// still connected takes over.
static void I_OpenFirstGamepad(void)
{
    int i;

    for (i = 0 ; i < SDL_NumJoysticks() && !gamepad ; i++)
	I_OpenGamepad(i);
}


//
// Posts a synthetic key event only when the held state changes, so a held
// axis/button reads as one keydown..keyup pair (DOOM keys are edge-triggered).
//
static void I_PostKeyEdge(boolean down, boolean* held, int doomkey)
{
    event_t event;

    if (down == *held)
	return;
    *held = down;
    event.type = down ? ev_keydown : ev_keyup;
    event.data1 = doomkey;
    D_PostEvent(&event);
}


//
// Toggle the path-tracer view (DOOM-0009), shared by the `~` key and the gamepad
// touchpad (DOOM-0136). With the Debug Views menu toggle off (rb_rtdebug_menu==0)
// it flips the Ray Tracing setting between Off and the last mode that was not
// Off (DOOM-0617, RB_ToggleRtMode); with it on it cycles the diagnostic views
// (mode 5, headless verify, is skipped). No-op without RT.
static void I_ToggleRtView(void)
{
    extern int rb_rtdebug;          // r_vulkan.cpp
    extern int rb_rtdebug_menu;     // r_vulkan.cpp (DOOM-0135)
    if (rb_rtdebug_menu)
    {
	rb_rtdebug++;
	if      (rb_rtdebug == 5) rb_rtdebug = 6;   // skip the verify-only mode
	else if (rb_rtdebug > 6)  rb_rtdebug = 0;
    }
    else
    {
	RB_ToggleRtMode();
	printf("Ray tracing: %s\n", gfxRtModeNames[rt_mode]);
    }
    {
	// Terminal proof of the active mode (the on-screen top-centre title is the
	// in-game proof; this mirrors it for headless/log debugging).
	static const char* const names[] = {
	    "Original (raster)", "HITS/normals", "white furnace",
	    "textured", "NEE direct (noisy)", "(verify)", "DENOISED (SVGF)"
	};
	printf("RT debug mode %d: %s\n", rb_rtdebug, names[rb_rtdebug]);
	fflush(stdout);
    }
}

// DOOM-0287: true when this run must ignore the keyboard, mouse and gamepad entirely,
// and must not hold the pointer. Two reasons, and the second is why it is a flag rather
// than a property of the capture modes alone:
//
//   1. CORRECTNESS. -shotverify / -shotcompare render ~45 warm-up frames on a
//      deliberately static view before grabbing one. The window holds the mouse, so a
//      nudge of it anywhere in that window turns the player and silently changes the
//      captured image -- measured as up to 10/255 mean-abs-error between two runs of an
//      UNCHANGED build, against a golden gate that fails at 3.0. Those two modes imply
//      this flag; they are never valid with input live. So do -timedemo and -bootsmoke
//      (DOOM-0613): SDL reads a gamepad whatever the display, and a press opens
//      the menu mid-run.
//
//   2. COURTESY, which -noinput exists for. A profiling run is not a capture run -- it
//      plays normally for tens of seconds -- yet it still seizes the pointer from whoever
//      is using the machine. An automated run has no business taking the mouse away from
//      the person at the desk, and its numbers are cleaner without stray input anyway.
//
// Read from argv, not from the renderer's rb_shotverify latch: that is not set until the
// first present, by which time the window exists and input is already flowing.
static boolean I_InputDisabled(void)
{
    static int cached = -1;
    if (cached < 0)
	cached = (M_CheckParm("-noinput")
		  || M_CheckParm("-shotverify")
		  || M_CheckParm("-shotcompare")
		  || M_CheckParm("-timedemo")
		  || M_CheckParm("-bootsmoke")) ? 1 : 0;
    return cached ? true : false;
}

// Reads the open gamepad once per tic and feeds DOOM's input: an ev_joystick
// for buttons + turn + forward (reused for menu navigation), plus synthetic
// strafe / Escape key edges for what the two-axis contract can't carry.
// Reads nothing while I_InputDisabled() is true.
static void I_PollGamepad(void)
{
    event_t	event;
    int		lx, ly, rx, lt, rt;
    int		buttons = 0;
    boolean	b_pressed;
    extern int rb_wireframe;            // r_vulkan.cpp: 3D wireframe debug toggle
    extern int rb_flashlight;           // r_vulkan.cpp: DOOM-0044 headlamp toggle
    // What the last read left held, for the press edges below. One struct, so
    // an unplugged pad clears all of it at once.
    static struct
    {
	boolean	strafe_r, strafe_l, esc, back, map;	// posted as DOOM key edges
	boolean	share, touchpad, dpad_up, dpad_l, dpad_r;	// flipped here directly
    } held;
    static boolean polled;	// a pad was read last tic, so its state may be held

    if (!gamepad)
    {
	// Unplugged with no pad to hand over to: release everything the last
	// read left held, or G_Responder keeps firing and turning on it.
	if (polled)
	{
	    event.type = ev_joystick;
	    event.data1 = event.data2 = event.data3 = 0;
	    D_PostEvent(&event);
	    I_PostKeyEdge(false, &held.strafe_r, key_straferight);
	    I_PostKeyEdge(false, &held.strafe_l, key_strafeleft);
	    I_PostKeyEdge(false, &held.esc, KEY_ESCAPE);
	    I_PostKeyEdge(false, &held.map, KEY_TAB);
	    I_PostKeyEdge(false, &held.back, KEY_BACKSPACE);
	    memset(&held, 0, sizeof(held));
	    polled = false;
	}
	return;
    }
    // DOOM-0287: the pad is read by STATE, not by events, so the event filter in
    // I_GetEvent cannot reach it -- a stick resting off-centre would still steer a
    // -noinput run's camera. Gate it at the source.
    if (I_InputDisabled())
	return;
    polled = true;

    lx =SDL_GameControllerGetAxis(gamepad, SDL_CONTROLLER_AXIS_LEFTX);
    ly = SDL_GameControllerGetAxis(gamepad, SDL_CONTROLLER_AXIS_LEFTY);
    rx = SDL_GameControllerGetAxis(gamepad, SDL_CONTROLLER_AXIS_RIGHTX);
    lt = SDL_GameControllerGetAxis(gamepad, SDL_CONTROLLER_AXIS_TRIGGERLEFT);
    rt = SDL_GameControllerGetAxis(gamepad, SDL_CONTROLLER_AXIS_TRIGGERRIGHT);

    // data2 = turn (right stick X or d-pad L/R),
    // data3 = forward/back (left stick Y or d-pad U/D); SDL's Y is up-negative,
    // matching DOOM's forward == -1.
    event.type = ev_joystick;
    event.data2 = 0;
    event.data3 = 0;

    // Read the D-pad once. It drives menu navigation (turn/forward channels) ONLY
    // while a menu is open; in play it is the weapon/flashlight pad handled by the
    // edge block lower down (LEFT/RIGHT cycle weapons, UP toggles the flashlight),
    // so it no longer turns or walks (DOOM-0153 / user gamepad remap).
    boolean	dp_l = SDL_GameControllerGetButton(gamepad, SDL_CONTROLLER_BUTTON_DPAD_LEFT);
    boolean	dp_r = SDL_GameControllerGetButton(gamepad, SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
    boolean	dp_u = SDL_GameControllerGetButton(gamepad, SDL_CONTROLLER_BUTTON_DPAD_UP);
    boolean	dp_d = SDL_GameControllerGetButton(gamepad, SDL_CONTROLLER_BUTTON_DPAD_DOWN);

    if (rx > GP_AXIS_DEADZONE || (menuactive && dp_r))
	event.data2 = 1;
    else if (rx < -GP_AXIS_DEADZONE || (menuactive && dp_l))
	event.data2 = -1;

    if (ly < -GP_AXIS_DEADZONE || (menuactive && dp_u))
	event.data3 = -1;
    else if (ly > GP_AXIS_DEADZONE || (menuactive && dp_d))
	event.data3 = 1;

    // data1 button mask, matching the joyb* defaults: bit0 fire (menu select),
    // bit1 strafe modifier (menu back), bit2 speed/run, bit3 use.
    if (SDL_GameControllerGetButton(gamepad, SDL_CONTROLLER_BUTTON_A)
	|| rt > GP_TRIGGER_THRESH)
	buttons |= 1;
    // B (Circle): the strafe / menu-back button in play, but while a menu is open
    // it acts as Escape (back/close) -- the PlayStation "back" convention -- so
    // only feed bit1 when no menu is up; the Escape edge below covers the menu.
    b_pressed = SDL_GameControllerGetButton(gamepad, SDL_CONTROLLER_BUTTON_B);
    if (b_pressed && !menuactive)
	buttons |= 2;
    // Run (speed): R1, L1, or either trigger. L1 is a run button again (DOOM-0153,
    // user mapping) -- the flashlight moved to D-pad UP in the edge block below.
    if (SDL_GameControllerGetButton(gamepad, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER)
	|| SDL_GameControllerGetButton(gamepad, SDL_CONTROLLER_BUTTON_LEFTSHOULDER)
	|| lt > GP_TRIGGER_THRESH)
	buttons |= 4;
    // Square (X) = use/open. Triangle (Y) is no longer a second use button; it
    // toggles the automap via the KEY_TAB edge posted below.
    if (SDL_GameControllerGetButton(gamepad, SDL_CONTROLLER_BUTTON_X))
	buttons |= 8;
    event.data1 = buttons;

    D_PostEvent(&event);

    // Left stick X has no ev_joystick channel; drive the engine's strafe keys.
    I_PostKeyEdge(lx >  GP_AXIS_DEADZONE, &held.strafe_r, key_straferight);
    I_PostKeyEdge(lx < -GP_AXIS_DEADZONE, &held.strafe_l, key_strafeleft);

    // Start toggles the menu (open from play, close from anywhere) via Escape.
    I_PostKeyEdge(
	SDL_GameControllerGetButton(gamepad, SDL_CONTROLLER_BUTTON_START),
	&held.esc, KEY_ESCAPE);

    // Share (PS4 "Back") toggles the 3D wireframe debug view on its press edge.
    // Not a DOOM key, so flip the renderer flag directly rather than post an
    // event; harmless in Classic (no Vulkan path reads it).
    {
	boolean share = SDL_GameControllerGetButton(gamepad, SDL_CONTROLLER_BUTTON_BACK);
	if (share && !held.share)
	    rb_wireframe = !rb_wireframe;
	held.share = share;
    }

    // DOOM-0153 / user gamepad remap: in play, the D-pad is the weapon + flashlight
    // pad. UP toggles the flashlight (DOOM-0044); RIGHT/LEFT cycle to the next/prev
    // owned weapon (fed into g_game.c's weaponcycle, consumed by G_BuildTiccmd like
    // a number key -- demo/net safe). Edge-detected so one press = one action, and
    // suppressed unless we're in actual gameplay (while a menu is up the D-pad
    // navigates it; in intermission/finale it does nothing).
    {
	extern int	weaponcycle;		// g_game.c
	boolean		live = (gamestate == GS_LEVEL) && !menuactive;
	boolean		up    = live && dp_u;
	boolean		left  = live && dp_l;
	boolean		right = live && dp_r;

	if (up && !held.dpad_up)
	    rb_flashlight = !rb_flashlight;
	if (right && !held.dpad_r)
	    weaponcycle += 1;			// next weapon
	if (left && !held.dpad_l)
	    weaponcycle -= 1;			// previous weapon

	held.dpad_up = up;
	held.dpad_r  = right;
	held.dpad_l  = left;
    }

    // DOOM-0136: clicking the RIGHT half of the touchpad toggles the path-tracer
    // view -- the gamepad equivalent of the `~` key. The whole-pad click is
    // BUTTON_TOUCHPAD; the finger position (SDL 2.0.14+) picks the half (x in
    // [0,1], so >= 0.5 is the right side). Edge-detected so one press = one toggle.
    // PS4/PS5 pads only; a controller with no touchpad never reports the button.
    {
	boolean tp = SDL_GameControllerGetButton(gamepad, SDL_CONTROLLER_BUTTON_TOUCHPAD);
	if (tp && !held.touchpad)
	{
	    Uint8 fstate = 0; float fx = 0.0f, fy = 0.0f, fpres = 0.0f;
	    if (SDL_GameControllerGetTouchpadFinger(gamepad, 0, 0, &fstate, &fx, &fy, &fpres) == 0
		&& fstate && fx >= 0.5f)
		I_ToggleRtView();
	}
	held.touchpad = tp;
    }

    // Triangle (Y) toggles the automap. KEY_TAB is the engine's automap key
    // (AM_STARTKEY/AM_ENDKEY in am_map.c); posting it as an edge means one press
    // opens the map and the next closes it -- same open/close toggle as Escape.
    I_PostKeyEdge(
	SDL_GameControllerGetButton(gamepad, SDL_CONTROLLER_BUTTON_Y),
	&held.map, KEY_TAB);

    // B (Circle) is "back" while a menu is open: M_Responder backs out one level
    // and closes when there is none left. In play (no menu) B stays strafe (bit1).
    I_PostKeyEdge(b_pressed && menuactive, &held.back, KEY_BACKSPACE);
}


// DOOM-0161: name of the face button that confirms menu selections and yes/no
// prompts on the connected pad, for on-screen text (e.g. the Quit dialog). The
// engine's confirm is always SDL's BUTTON_A -- the bottom face button -- so we
// just label it the way the player's hardware does. SDL already classifies the
// controller family (SDL_GameControllerGetType), so no per-device database is
// needed. Returns NULL when no pad is connected; the label is uppercase to suit
// DOOM's uppercase-only menu font. Unknown pads fall back to "A": the vast
// majority of generic PC pads are XInput/Xbox-style with A on the bottom.
const char* I_ControllerConfirmLabel(void)
{
    if (!gamepad)
	return NULL;

    switch (SDL_GameControllerGetType(gamepad))
    {
      case SDL_CONTROLLER_TYPE_PS3:
      case SDL_CONTROLLER_TYPE_PS4:
      case SDL_CONTROLLER_TYPE_PS5:
	return "X";		// PlayStation: the X-shaped bottom button (gamers call it X, not "Cross")
      case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_PRO:
	return "B";		// Nintendo: the bottom face button is labelled B
      default:
	return "A";		// Xbox + generic XInput default
    }
}


// Report a debug hotkey's new state BOTH to the terminal and on screen. The
// terminal alone is no good while the game has the display: a user pressing a
// toggle mid-play-test has no way to tell whether it registered, or which of four
// states it landed on (user, 2026-07-27, mid fog A/B). One shared buffer is
// deliberate -- a second press overwrites the first, which is what you want when
// the message IS the current state.
static void I_DebugKeyMessage(const char* text)
{
    static char buf[64];

    strncpy(buf, text, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';
    printf("%s\n", buf);
    fflush(stdout);
    // Only during play -- the HUD message line does not exist in the menus, and
    // players[] holds no mobj before a level is loaded.
    if (players[consoleplayer].mo)
	players[consoleplayer].message = buf;
}

// DOOM-0650: the light lab's kinds of light, in key order: key N is kinds[N-1].
// The torch has no LAB_* bit; it is rb_flashlight.
static const struct { int bit; const char* name; } labKinds[] = {
    { LAB_WALLS, "walls" }, { LAB_FLATS, "floors" }, { LAB_LAMPS, "lamps" },
    { LAB_GLOW, "glow" },   { LAB_ROOM, "room" },    { LAB_BOUNCE, "bounce" },
    { 0, "torch" },         { LAB_MUZZLE, "muzzle" },
};
#define LAB_KINDS ((int)(sizeof(labKinds) / sizeof(labKinds[0])))

// Says which kinds are on, short enough to stay clear of a top-right FPS counter:
// the sky is always on, so it goes unnamed, and past half on the kinds OFF are
// named instead. Shared with the F12 capture's text file (G_DevShotInfo).
void I_LightLabSummary(char* out, int size)
{
    extern int rb_flashlight;           // r_vulkan.cpp
    int on[LAB_KINDS], count = 0, i;

    for (i = 0; i < LAB_KINDS; i++)
    {
	on[i] = labKinds[i].bit ? (rb_lightlab & labKinds[i].bit) != 0 : rb_flashlight != 0;
	count += on[i];
    }
    if (count == 0)
	snprintf(out, size, "Sky only");
    else if (count == LAB_KINDS)
	snprintf(out, size, "All lights on");
    else
    {
	int listOn = count * 2 <= LAB_KINDS;

	snprintf(out, size, listOn ? "Lights on:" : "All on except:");
	for (i = 0; i < LAB_KINDS; i++)
	    if (on[i] == listOn)
	    {
		strncat(out, " ", size - strlen(out) - 1);
		strncat(out, labKinds[i].name, size - strlen(out) - 1);
	    }
    }
}

// DOOM-0650: one light-lab key. 1-6 and 8 flip one LAB_* kind, 7 the handheld torch,
// 9 puts every kind on and 0 takes every kind off, leaving the sky.
static void I_LightLabKey(int digit)
{
    extern int rb_flashlight;           // r_vulkan.cpp
    char msg[64], state[48];
    int  nowOn = 0;

    if (digit == 0)
	rb_lightlab = 0, rb_flashlight = 0;
    else if (digit == 9)
	rb_lightlab = LAB_ALL, rb_flashlight = 1;
    else if (labKinds[digit - 1].bit)
	nowOn = ((rb_lightlab ^= labKinds[digit - 1].bit) & labKinds[digit - 1].bit) != 0;
    else
	nowOn = rb_flashlight = !rb_flashlight;

    // DOOM-0657: a 1-8 press first names what it switched ("Bounce OFF."), then the whole
    // state; 0 and 9 switch everything, so the state alone says it.
    I_LightLabSummary(state, (int)sizeof state);
    if (digit == 0 || digit == 9)
	snprintf(msg, sizeof msg, "%s", state);
    else
	snprintf(msg, sizeof msg, "%c%s %s. %s", toupper(labKinds[digit - 1].name[0]),
		 labKinds[digit - 1].name + 1, nowOn ? "ON" : "OFF", state);
    I_DebugKeyMessage(msg);
}

// DOOM-0673: the debug keys are printable characters, and save names and chat lines
// are typed with them, so none fires while the menu or chat is taking keys.
static boolean I_HotkeyLive(const SDL_KeyboardEvent* key)
{
    extern boolean chat_on;             // hu_stuff.c
    return !key->repeat && !menuactive && !chat_on;
}

// DOOM-0650: the light-lab digit a key gives, 0 to 9, or -1 for any other key. The
// number pad works too, read by scancode so Num Lock does not matter; SDL numbers
// KP_1..KP_9 in a row and puts KP_0 after them.
static int I_LightLabDigit(const SDL_Keysym* keysym)
{
    if (keysym->sym >= SDLK_0 && keysym->sym <= SDLK_9)
	return keysym->sym - SDLK_0;
    if (keysym->scancode >= SDL_SCANCODE_KP_1 && keysym->scancode <= SDL_SCANCODE_KP_9)
	return keysym->scancode - SDL_SCANCODE_KP_1 + 1;
    if (keysym->scancode == SDL_SCANCODE_KP_0)
	return 0;
    return -1;
}

// True when I_HandleDebugKey would act on a fresh press of this key, so a repeat of
// it is eaten instead of reaching the game. Keep in step with I_HandleDebugKey.
static boolean I_IsDebugKey(const SDL_KeyboardEvent* key)
{
    static const SDL_Keycode hotkeys[] = {
	SDLK_f, SDLK_BACKQUOTE, SDLK_BACKSLASH, SDLK_RIGHTBRACKET,
	SDLK_LEFTBRACKET, SDLK_QUOTE, SDLK_SEMICOLON, SDLK_SLASH
    };
    extern boolean chat_on;             // hu_stuff.c
    int i;

#ifdef DOOM_DEV
    if (key->keysym.sym == SDLK_F12)	// not gated on the menu or chat
	return true;
#endif
    if (menuactive || chat_on)
	return false;
    if (lightlab && I_LightLabDigit(&key->keysym) >= 0)
	return true;
    for (i = 0; i < (int)(sizeof hotkeys / sizeof hotkeys[0]); i++)
	if (key->keysym.sym == hotkeys[i])
	    return true;
    return false;
}

//
// I_HandleDebugKey
// The developer and debug hotkeys. Returns true when the key press was one of
// them, so I_GetEvent does not also hand it to the game.
//
static boolean I_HandleDebugKey(SDL_Event* sdlevent)
{
    extern int rb_flashlight;           // r_vulkan.cpp: DOOM-0044 headlamp toggle

    // A held debug key's auto-repeats are eaten: they neither fire it again nor reach
    // the game as a DOOM key (F is automap follow there, digits switch weapons).
    if (sdlevent->key.repeat)
	return I_IsDebugKey(&sdlevent->key);

    // F toggles the player flashlight (DOOM-0044) on its press edge, like the
    // `~` debug cycle below. Not a DOOM key, so flip the renderer flag directly.
    // Gated by I_HotkeyLive so F still types normally in a save name or chat.
    if (sdlevent->key.keysym.sym == SDLK_f && I_HotkeyLive(&sdlevent->key))
    {
	rb_flashlight = !rb_flashlight;
	return true;
    }
    // DOOM-0650: in the light lab the number keys switch kinds of light, not weapons.
    if (lightlab && I_HotkeyLive(&sdlevent->key))
    {
	int digit = I_LightLabDigit(&sdlevent->key.keysym);

	if (digit >= 0)
	{
	    I_LightLabKey(digit);
	    return true;
	}
    }
    // Backquote/tilde (`~`) controls the path-tracer view (DOOM-0009). DOOM-0135:
    // with the "Debug Views" menu toggle OFF (the default, rb_rtdebug_menu==0) it
    // is a plain ray-tracing on/off switch (denoised SVGF <-> raster). With it ON
    // it cycles the full diagnostic set: off -> intersection -> white-furnace ->
    // textured (3a) -> NEE direct (3c, mode 4) -> SVGF denoised (step 6, mode 6);
    // mode 5 (headless -rtverify) is skipped. Not a DOOM key, so flip the renderer
    // flag directly instead of posting an event; the Vulkan present path reads it,
    // no-op without RT.
    if (sdlevent->key.keysym.sym == SDLK_BACKQUOTE && I_HotkeyLive(&sdlevent->key))
    {
	I_ToggleRtView();           // DOOM-0135/0136: shared with the touchpad
	return true;
    }
    // Backslash (`\`) toggles the per-pass GPU profiler (DOOM-0090): prints each
    // pass's GPU cost to the terminal once a second, in the rasterised and the traced
    // view alike. Classic has no GPU passes, so there it prints nothing.
    if (sdlevent->key.keysym.sym == SDLK_BACKSLASH && I_HotkeyLive(&sdlevent->key))
    {
	extern int rb_profile;          // r_vulkan.cpp
	rb_profile = !rb_profile;
	I_DebugKeyMessage(rb_profile ? "Per-pass GPU profiler ON"
				     : "Per-pass GPU profiler OFF");
	return true;
    }
    // Right-bracket (`]`) cycles the Ultra RT de-tile quality (DOOM-0181): off ->
    // 2-tap -> 4-tap -> off. Lets the de-tiling be A/B'd live for the perf pass.
    // Ultra RT + HD-materials only; a no-op elsewhere (the populate site forces 0).
    if (sdlevent->key.keysym.sym == SDLK_RIGHTBRACKET && I_HotkeyLive(&sdlevent->key))
    {
	extern int rb_detile;           // r_vulkan.cpp
	static const char* det_name[3] = { "OFF", "2-tap", "4-tap" };
	rb_detile = (rb_detile + 1) % 3;
	printf("Ultra de-tile %s (Ultra RT only)\n", det_name[rb_detile]);
	fflush(stdout);
	return true;
    }
    // Left-bracket (`[`) toggles the Ultra RT dirt-stain filth on/off (DOOM-0187).
    // Lets the stain layer be A/B'd live for the perf pass; also a standing perf option.
    // Ultra RT only; a no-op elsewhere.
    if (sdlevent->key.keysym.sym == SDLK_LEFTBRACKET && I_HotkeyLive(&sdlevent->key))
    {
	extern int rb_filth;            // r_vulkan.cpp
	rb_filth = !rb_filth;
	printf("Ultra filth %s (Ultra RT only)\n", rb_filth ? "ON" : "OFF");
	fflush(stdout);
	return true;
    }
    // Apostrophe (`'`) toggles the Ultra RT wet-liquid layers on/off (DOOM-0183):
    // the sheen, nukage ripples, and goo-puddle wet. The glow/cast-light is permanent
    // (CPU-built), so this is a sheen/ripple/puddle A/B, not a whole-feature switch.
    // Ultra RT only; a no-op elsewhere.
    if (sdlevent->key.keysym.sym == SDLK_QUOTE && I_HotkeyLive(&sdlevent->key))
    {
	extern int rb_wet;              // r_vulkan.cpp
	rb_wet = !rb_wet;
	printf("Ultra wet-liquid %s (Ultra RT only)\n", rb_wet ? "ON" : "OFF");
	fflush(stdout);
	return true;
    }
    // Semicolon (`;`) cycles the volumetric-fog strength (DOOM-0011): Off -> Low ->
    // Med -> High -> Off. Lets the fog be A/B'd live for the per-layer look + perf pass.
    // RT engaged only (modes 4/6, either tier); a no-op on the raster/Classic path.
    if (sdlevent->key.keysym.sym == SDLK_SEMICOLON && I_HotkeyLive(&sdlevent->key))
    {
	extern int rb_fog;              // r_vulkan.cpp
	static const char* fog_msg[4] = { "Volumetric fog: OFF",
					  "Volumetric fog: Low",
					  "Volumetric fog: Med",
					  "Volumetric fog: High" };
	rb_fog = (rb_fog + 1) % 4;
	I_DebugKeyMessage(fog_msg[rb_fog]);
	return true;
    }
#ifdef DOOM_DEV
    // DOOM-0294 (developer builds only): F12 saves the current frame to
    // dev-shots/shot-NNNN.png. Handled here, ahead of the game, so it works
    // during play without opening the menu -- which also means it shadows the
    // F12 spy key. That costs nothing here: spy cycles the view between players
    // in a net game, and in single player it is already a no-op.
    //
    // Classic is the 1997 software renderer and never builds an image for Vulkan
    // to present, so there it routes to DOOM's own screenshot instead (a .pcx
    // beside the executable). That is normally reachable only as F1 under
    // -devparm, which is no use to anyone who has not launched with the flag --
    // one key covering all three tiers is the point of doing it here.
    if (sdlevent->key.keysym.sym == SDLK_F12 && !sdlevent->key.repeat)
    {
	extern int rb_devshot;          // r_vulkan.cpp
	if (rendermode == RB_CLASSIC)
	{
	    G_ScreenShot();             // deferred; writes DOOM<nn>.pcx in the cwd
	    I_DebugKeyMessage("Screenshot (Classic: .pcx in the game folder)");
	}
	else
	    rb_devshot = 2;             // next-but-one present
	return true;
    }
#endif
    // TEMPORARY DIAGNOSTIC (DOOM-0267) -- slash (`/`) dumps where the player is
    // standing and every linedef of the sector they are in, with both sides'
    // live heights and textures. Lets a geometry bug that only reproduces at one
    // spot be analysed offline against the WAD. REMOVE once DOOM-0267 is closed.
    if (sdlevent->key.keysym.sym == SDLK_SLASH && I_HotkeyLive(&sdlevent->key))
    {
	mobj_t*   pm = players[consoleplayer].mo;
	if (pm)
	{
	    sector_t* sec = pm->subsector->sector;
	    int       si  = (int)(sec - sectors);
	    int       i;
	    printf("\n[DOOM-0267] pos=(%d,%d,%d) angle=%u  sector=%d "
		   "floor=%d ceil=%d type=%d tag=%d\n",
		   pm->x >> FRACBITS, pm->y >> FRACBITS, pm->z >> FRACBITS,
		   (unsigned)(pm->angle >> 24), si,
		   sec->floorheight >> FRACBITS, sec->ceilingheight >> FRACBITS,
		   sec->special, sec->tag);
	    for (i = 0; i < sec->linecount; i++)
	    {
		line_t*   ld = sec->lines[i];
		sector_t* fr = ld->frontsector;
		sector_t* bk = ld->backsector;
		printf("  line %4d flags=0x%03x special=%3d tag=%2d  ",
		       (int)(ld - lines), ld->flags, ld->special, ld->tag);
		if (!bk)
		    printf("ONE-SIDED front sec %d f=%d c=%d\n",
			   (int)(fr - sectors),
			   fr->floorheight >> FRACBITS, fr->ceilingheight >> FRACBITS);
		else
		    printf("front sec %d f=%d c=%d | back sec %d f=%d c=%d\n",
			   (int)(fr - sectors),
			   fr->floorheight >> FRACBITS, fr->ceilingheight >> FRACBITS,
			   (int)(bk - sectors),
			   bk->floorheight >> FRACBITS, bk->ceilingheight >> FRACBITS);
	    }
	    fflush(stdout);
	}
	return true;
    }
    return false;
}

// The mouse motion of the current I_StartTic drain, not yet posted.
static int mouse_dx, mouse_dy;

// Post the summed motion as one ev_mouse, with the buttons as they are now.
static void I_PostMouseMotion(void)
{
    event_t event;

    if (!mouse_dx && !mouse_dy)
	return;
    event.type = ev_mouse;
    event.data1 = mousebuttons(SDL_GetMouseState(NULL, NULL));
    // x4 as the X11 layer scaled it; a multiply, because << on the negative
    // half of every motion is undefined in C.
    event.data2 = mouse_dx * 4;
    event.data3 = -mouse_dy * 4;
    mouse_dx = mouse_dy = 0;
    D_PostEvent(&event);
}

static void I_GetEvent(SDL_Event* sdlevent)
{
    event_t event;

    // DOOM-0287: drop every input event on a -noinput / capture run. SDL_QUIT and window
    // events deliberately still pass, so a run that never reaches its capture is still
    // closeable. The gamepad is polled by state, not by events, so it cannot be filtered
    // here and is gated inside I_PollGamepad instead.
    if (I_InputDisabled())
	switch (sdlevent->type)
	{
	  case SDL_KEYDOWN:  case SDL_KEYUP:
	  case SDL_MOUSEMOTION: case SDL_MOUSEWHEEL:
	  case SDL_MOUSEBUTTONDOWN: case SDL_MOUSEBUTTONUP:
	    return;
	  default:
	    break;
	}

    switch (sdlevent->type)
    {
      case SDL_KEYDOWN:
	if (I_HandleDebugKey(sdlevent))
	    break;
	event.type = ev_keydown;
	event.data1 = xlatekey(&sdlevent->key.keysym);
	// DOOM-0404: 0 means "no DOOM key code for this key" (see xlatekey). Drop it
	// rather than posting a key-0 event; key-up is dropped the same way, so the
	// two stay paired.
	if (event.data1)
	    D_PostEvent(&event);
	break;

      case SDL_KEYUP:
	event.type = ev_keyup;
	event.data1 = xlatekey(&sdlevent->key.keysym);
	if (event.data1)
	    D_PostEvent(&event);
	break;

      case SDL_MOUSEBUTTONDOWN:
      case SDL_MOUSEBUTTONUP:
	event.type = ev_mouse;
	event.data1 = mousebuttons(SDL_GetMouseState(NULL, NULL));
	event.data2 = event.data3 = 0;
	D_PostEvent(&event);
	break;

      case SDL_MOUSEMOTION:
	// Summed, and posted once per drain by I_PostMouseMotion: one event per SDL
	// motion could overrun the event ring on a fast mouse.
	mouse_dx += sdlevent->motion.xrel;
	mouse_dy += sdlevent->motion.yrel;
	break;

      case SDL_MOUSEWHEEL:
	// DOOM-0153: scroll wheel cycles weapons. Post one notch per event; the
	// game (G_BuildTiccmd) steps to the next/previous owned weapon. y > 0 is
	// scroll-up = next weapon (flip handled by wheel.direction).
	{
	    int wy = sdlevent->wheel.y;
	    if (sdlevent->wheel.direction == SDL_MOUSEWHEEL_FLIPPED)
		wy = -wy;
	    if (wy != 0)
	    {
		event.type = ev_mousewheel;
		event.data1 = (wy > 0) ? 1 : -1;
		event.data2 = event.data3 = 0;
		D_PostEvent(&event);
	    }
	}
	break;

      case SDL_QUIT:
	I_Quit();
	break;

      case SDL_WINDOWEVENT:
	// DOOM-0211: a resize moves the picture, so the crisp menu's rectangle moves with it.
	if (sdlevent->window.event == SDL_WINDOWEVENT_SIZE_CHANGED)
	{
	    I_ClassicMenuRect();
	    RB_SetResolution (sdlevent->window.data1, sdlevent->window.data2);
	}
	break;

      case SDL_CONTROLLERDEVICEADDED:
	// cdevice.which is a device index here; a no-op while a pad is tracked.
	I_OpenGamepad(sdlevent->cdevice.which);
	break;

      case SDL_CONTROLLERDEVICEREMOVED:
	// cdevice.which is an instance id here; close only if it is ours.
	if (gamepad
	    && sdlevent->cdevice.which
	       == SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(gamepad)))
	{
	    I_CloseGamepad();
	    I_OpenFirstGamepad();	// hand over to another pad still plugged in
	}
	break;

      default:
	break;
    }
}


//
// I_StartFrame
//
void I_StartFrame (void)
{
    // Nothing to do per frame on the SDL backend; D_DoomLoop still calls it.
}


//
// I_StartTic
//
void I_StartTic (void)
{
    SDL_Event sdlevent;

    if (!window)
	return;

    while (SDL_PollEvent(&sdlevent))
	I_GetEvent(&sdlevent);
    I_PostMouseMotion();

    I_PollGamepad();
}

boolean I_QuitRequested (void)
{
    if (!SDL_WasInit(SDL_INIT_VIDEO))
	return false;
    return SDL_QuitRequested() ? true : false;
}


//
// I_UpdateNoBlit
//
void I_UpdateNoBlit (void)
{
    // Empty on the SDL backend; kept because D_Display still calls it.
}


#ifdef DOOM_DEV
//
// I_DevShotClassic  (DOOM-0294 / DOOM-0303)
// `-devshot N` in the Classic tier. The Vulkan tiers capture the swapchain image;
// Classic never builds one, so the equivalent is the SDL backbuffer, read after the
// frame is composed and before it is presented.
//
// Without it the flag would do nothing here, and an automated run would read
// whatever PNG was already on disk as this run's frame.
//
// F12 routes Classic to G_ScreenShot's .pcx (I_GetEvent's SDL_KEYDOWN case); that
// is the interactive path. This is the scriptable one, and it writes the same
// dev-shots/shot-NNNN.png every other tier writes so one harness covers all three.
//
static void I_DevShotClassic (void)
{
    extern int	rb_devshot;             // r_vulkan.cpp (shared counter, all tiers)
    static boolean armed = false;
    Uint32*	px;
    char	path[64];
    int		w, h, i, n;

    if (!armed)                         // arm from argv once, as the Vulkan path does
    {
	int p = M_CheckParm ("-devshot");
	armed = true;
	if (p && p + 1 < myargc)
	    rb_devshot = atoi (myargv[p + 1]);
    }

    if (rb_devshot <= 0 || --rb_devshot != 0)
	return;

    // Capture the VIEWPORT IN PIXELS -- viewport (logical units) x render scale.
    //
    // DOOM-0320: neither of the two obvious sizes is right, and picking either one
    // produces a wrong image rather than an error. SDL_RenderGetViewport reports
    // LOGICAL units (Classic's I_SetAspect sets a SCREENWIDTH x SCREENHEIGHT*6/5
    // logical size), so sizing the buffer from it overruns by the square of the
    // scale factor. But SDL_RenderReadPixels(NULL) reads the VIEWPORT, not the whole
    // target, so sizing from SDL_GetRendererOutputSize leaves every column past the
    // viewport unwritten -- which is a black bar down one side of a picture SDL
    // actually centres on screen. Measured before this fix: a 4:3 Classic shot on a
    // 3840x2160 output filled columns 0..2879 and left a false 960 px right bar.
    //
    // Multiplying the two gives the pixel rectangle SDL will actually hand back. It
    // is also a no-op on the path that was already correct: with Fill Screen on,
    // I_SetAspect passes (0,0) to disable logical scaling, so viewport == output and
    // scale == 1.
    {
	SDL_Rect	vp;
	float		sx = 1.0f, sy = 1.0f;
	int		ow, oh;

	if (SDL_GetRendererOutputSize (renderer, &ow, &oh) != 0 || ow <= 0 || oh <= 0)
	{
	    fprintf (stderr, "dev: screenshot size query failed: %s\n", SDL_GetError ());
	    return;
	}

	SDL_RenderGetViewport (renderer, &vp);
	SDL_RenderGetScale (renderer, &sx, &sy);

	w = (int)(vp.w * sx + 0.5f);
	h = (int)(vp.h * sy + 0.5f);

	// Clamp rather than trust the arithmetic: a rounding step past the output
	// would size the buffer smaller than the rows SDL writes into it.
	if (w <= 0 || w > ow) w = ow;
	if (h <= 0 || h > oh) h = oh;
    }

    px = (Uint32 *)malloc ((size_t)w * h * 4);
    if (!px)
    {
	fprintf (stderr, "dev: out of memory copying a %dx%d screenshot\n", w, h);
	return;
    }

    // ABGR8888 is the byte order stbi_write_png wants for RGBA on a little-endian
    // host, so no channel swizzle is needed here -- unlike the Vulkan path, whose
    // swapchain format is the surface's choice (BGRA on this hardware).
    if (SDL_RenderReadPixels (renderer, NULL, SDL_PIXELFORMAT_ABGR8888,
			      px, w * 4) != 0)
    {
	fprintf (stderr, "dev: screenshot read failed: %s\n", SDL_GetError ());
	free (px);
	return;
    }

    for (i = 0, n = w * h ; i < n ; i++)
	((unsigned char *)px)[i * 4 + 3] = 255;         // presented alpha carries nothing

    if (!rb_devshot_path (path, sizeof path))
	fprintf (stderr, "dev: dev-shots/ already holds 9999 screenshots\n");
    else if (stbi_write_png (path, w, h, 4, px, w * 4))
    {
	printf ("dev: wrote %s (%dx%d, Classic)\n", path, w, h);
	G_DevShotInfo (path, w, h);
    }
    else
    {
	fprintf (stderr, "dev: failed to write %s\n", path);
	remove (path);                                  // the empty file rb_devshot_path claimed
    }

    free (px);
    fflush (stdout);
}
#endif
//
// The crisp menu under Classic  (DOOM-0211)
//
// Draws menu_text.c's queue -- the same glyphs, dim, skull and logo the 3D tiers
// draw through Vulkan -- over Classic's frame with SDL, at output resolution.
// Built with the window (CreateSoftwareWindow), destroyed with it. Positions
// arrive in pixels of the image rectangle, the part of the output the game frame
// covers; dividing by the render scale puts them in SDL's logical units, and SDL
// rasterises at output resolution, so the glyphs stay crisp.
//
extern unsigned char	oxanium_ttf[];		// r_vulkan.cpp, from assets/Oxanium-SemiBold.ttf.h
extern unsigned int	oxanium_ttf_len;
extern const unsigned char* M_CursorSkullRGBA(int* out_w, int* out_h);	// m_menu.c
extern const unsigned char* M_MenuLogoRGBA(int* out_w, int* out_h);	// m_menu.c

static SDL_Texture*	menuFontTex;
static SDL_Texture*	menuCursorTex;
static SDL_Texture*	menuLogoTex;
static SDL_Rect		menuRect;		// the image rectangle, in output pixels
static float		menuScaleX = 1.0f, menuScaleY = 1.0f;
static SDL_Vertex	menuGeom[MT_TEXT_CAP];

// Re-read the image rectangle from SDL's own state: viewport (logical units) x
// scale, as I_DevShotClassic sizes its capture. Called when the window is made,
// when I_SetAspect changes the logical size, and on a window resize (which a
// fullscreen toggle also raises). Once the font is baked, a new height re-bakes
// it so the glyphs stay sized and crisp for the new rectangle.
static void I_BakeClassicMenuFont(void);
static void I_ClassicMenuRect(void)
{
    SDL_Rect	vp;
    float	sx = 1.0f, sy = 1.0f;

    if (!renderer)
	return;
    SDL_RenderGetViewport(renderer, &vp);
    SDL_RenderGetScale(renderer, &sx, &sy);
    if (sx <= 0.0f || sy <= 0.0f)
	return;
    menuScaleX = sx;
    menuScaleY = sy;
    menuRect.x = (int)(vp.x * sx + 0.5f);
    menuRect.y = (int)(vp.y * sy + 0.5f);
    menuRect.w = (int)(vp.w * sx + 0.5f);
    menuRect.h = (int)(vp.h * sy + 0.5f);
    mt_set_display(menuRect.w, menuRect.h);
    if (menuFontTex)
	I_BakeClassicMenuFont();
}

// A static RGBA texture, straight alpha, blended and linearly filtered. The
// global scale hint stays "nearest" for the game frame; this is per texture.
static SDL_Texture* I_MenuTexture(const unsigned char* rgba, int w, int h)
{
    SDL_Texture* t = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32,
				       SDL_TEXTUREACCESS_STATIC, w, h);
    if (!t)
	return NULL;
    if (SDL_UpdateTexture(t, NULL, rgba, w * 4) != 0
	|| SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND) != 0
	|| SDL_SetTextureScaleMode(t, SDL_ScaleModeLinear) != 0)
    {
	SDL_DestroyTexture(t);
	return NULL;
    }
    return t;
}

// Bake the font for the current image rectangle and upload it, replacing any
// earlier bake. The glyph size (rectangle height / 45, at least 24 px) is the rule
// the 3D tiers use in r_vulkan.cpp's CreateTextResources; change both together.
// Skipped when the glyph size has not
// changed, so a resize that keeps the height costs nothing. A failed re-bake
// keeps the previous font; a failed first bake leaves the ready flag clear, so
// the menu falls back to the bitmap skin.
static void I_BakeClassicMenuFont(void)
{
    rb_atlas_font_t*	f = mt_font();
    rb_atlas_font_t	nf;
    SDL_Texture*	tex = NULL;
    unsigned char*	rgba;
    int			px, i, n;

    px = menuRect.h / 45;
    if (px < 24)
	px = 24;
    if (menuFontTex && f->px_height == px)
	return;
    printf("I_ClassicMenuText: rect %d,%d %dx%d, glyph px=%d\n",
	   menuRect.x, menuRect.y, menuRect.w, menuRect.h, px);
    fflush(stdout);
    memset(&nf, 0, sizeof(nf));
    if (!rb_text_bake(oxanium_ttf, (int)oxanium_ttf_len, px, &nf))
    {
	fprintf(stderr, "I_ClassicMenuText: font bake failed -- %s.\n",
		menuFontTex ? "keeping the old size" : "bitmap menu");
	return;
    }

    // White glyphs, alpha = coverage; texel (0,0) is full coverage for the dim
    // quad, as the Vulkan atlas reserves it.
    nf.pixels[0] = 255;
    n = nf.w * nf.h;
    rgba = (unsigned char*)malloc((size_t)n * 4);
    if (rgba)
    {
	for (i = 0; i < n; i++)
	{
	    rgba[i*4+0] = rgba[i*4+1] = rgba[i*4+2] = 255;
	    rgba[i*4+3] = nf.pixels[i];
	}
	tex = I_MenuTexture(rgba, nf.w, nf.h);
	free(rgba);
    }
    rb_text_free_font(&nf);   // the glyph metrics stay; only the pixels go
    if (!tex)
    {
	fprintf(stderr, "I_ClassicMenuText: font texture failed (%s) -- %s.\n",
		SDL_GetError(), menuFontTex ? "keeping the old size" : "bitmap menu");
	return;
    }
    if (menuFontTex)
	SDL_DestroyTexture(menuFontTex);
    menuFontTex = tex;
    *f = nf;
    mt_set_font_ready(1);
}

// Bake the font, then the skull and logo. A failure leaves its ready flag
// clear, so the menu falls back to the bitmap skin (no font) or to the
// paletted skull and the text title (no skull, no logo).
static void I_CreateClassicMenuText(void)
{
    const unsigned char* src;
    int			w, h;

#ifdef DOOM_DEV
    if (M_CheckParm("-nocrispmenu"))	// force the bitmap fallback for a capture
	return;
#endif
    I_ClassicMenuRect();
    I_BakeClassicMenuFont();
    if (!menuFontTex)
	return;

    src = M_CursorSkullRGBA(&w, &h);
    if (src && w > 0 && h > 0 && (menuCursorTex = I_MenuTexture(src, w, h)))
	mt_set_cursor(1, w, h);
    src = M_MenuLogoRGBA(&w, &h);
    if (src && w > 0 && h > 0 && (menuLogoTex = I_MenuTexture(src, w, h)))
	mt_set_logo(1, w, h);
}

// Destroy the textures and clear the queue's state, so its ready flags never
// describe a presenter that has gone. Only while this presenter is live.
static void I_DestroyClassicMenuText(void)
{
    if (!renderer)
	return;
    if (menuFontTex)	SDL_DestroyTexture(menuFontTex);
    if (menuCursorTex)	SDL_DestroyTexture(menuCursorTex);
    if (menuLogoTex)	SDL_DestroyTexture(menuLogoTex);
    menuFontTex = menuCursorTex = menuLogoTex = NULL;
    mt_reset();
}

// Draw one queued list with one texture. 0 if SDL refused it.
static int I_MenuGeometry(SDL_Texture* t, const mt_vertex_t* v, int n)
{
    int i;

    if (n <= 0)
	return 1;
    for (i = 0; i < n; i++)
    {
	menuGeom[i].position.x  = v[i].x / menuScaleX;
	menuGeom[i].position.y  = v[i].y / menuScaleY;
	menuGeom[i].color.r     = v[i].r;
	menuGeom[i].color.g     = v[i].g;
	menuGeom[i].color.b     = v[i].b;
	menuGeom[i].color.a     = v[i].a;
	menuGeom[i].tex_coord.x = v[i].u;
	menuGeom[i].tex_coord.y = v[i].v;
    }
    return SDL_RenderGeometry(renderer, t, menuGeom, n, NULL, 0) == 0;
}

// Draw this frame's queue over the game frame: text and dim, then skull, then
// logo. Only on a frame the menu queued something, as FlushMenuText; a list SDL
// refuses clears its ready flag until the window is rebuilt.
static void I_FlushClassicMenuText(void)
{
    int			nText = 0, nCursor = 0, nLogo = 0;
    const mt_vertex_t*	text   = mt_text_verts(&nText);
    const mt_vertex_t*	cursor = mt_cursor_verts(&nCursor);
    const mt_vertex_t*	logo   = mt_logo_verts(&nLogo);

    if (!mt_font_ready() || !rb_menu_text_active || (nText == 0 && nCursor == 0 && nLogo == 0))
	return;
    if (!I_MenuGeometry(menuFontTex, text, nText))
    {
	fprintf(stderr, "I_ClassicMenuText: text draw failed (%s) -- bitmap menu.\n", SDL_GetError());
	mt_set_font_ready(0);
    }
    if (rb_menu_cursor_ready() && !I_MenuGeometry(menuCursorTex, cursor, nCursor))
	mt_set_cursor(0, 0, 0);
    if (rb_menu_logo_ready() && !I_MenuGeometry(menuLogoTex, logo, nLogo))
	mt_set_logo(0, 0, 0);
    rb_menu_text_active = 0;
}


//
// I_FinishUpdate
//
void I_FinishUpdate (void)
{
    static int	lasttic;
    int		tics;
    int		i;
    void*	pixels;
    int		pitch;
    int		x;
    int		y;
    byte*	src;

    // Vanilla's -devparm tic meter: one dot per tic since the last frame, up
    // to 20, along the bottom row. It is drawn into the frame itself, so it
    // shows in screenshots too.
    if (devparm)
    {
	i = I_GetTime();
	tics = i - lasttic;
	lasttic = i;
	if (tics > 20) tics = 20;

	for (i=0 ; i<tics*2 ; i+=2)
	    screens[0][ (SCREENHEIGHT-1)*SCREENWIDTH + i] = 0xff;
	for ( ; i<20*2 ; i+=2)
	    screens[0][ (SCREENHEIGHT-1)*SCREENWIDTH + i] = 0x0;
    }

    // Expand the 8-bit paletted frame into the ARGB streaming texture. A failed lock
    // leaves `pixels` untouched, so writing the frame anyway would run the loop below
    // through an uninitialised pointer -- drop this frame instead. Recoverable: the
    // next I_FinishUpdate re-locks, so a transient failure costs one frame, not the
    // session.
    if (SDL_LockTexture(texture, NULL, &pixels, &pitch) != 0)
	return;
    // DOOM-0682: locals, as in R_DrawColumn (DOOM-0445). Each store to dst may
    // alias the globals, so the compiler would reload them for every pixel.
    const int sw = SCREENWIDTH;
    const int sh = SCREENHEIGHT;
    src = screens[0];
    for (y=0 ; y<sh ; y++)
    {
	Uint32* dst = (Uint32*)((Uint8*)pixels + y*pitch);
	const byte* row = src + y*sw;
	for (x=0 ; x<sw ; x++)
	    dst[x] = palette[row[x]];
    }
    SDL_UnlockTexture(texture);

    SDL_RenderClear(renderer);
    SDL_RenderCopy(renderer, texture, NULL, NULL);
    I_FlushClassicMenuText();   // DOOM-0211: the crisp menu, before -devshot reads the frame

#ifdef DOOM_DEV
    I_DevShotClassic();         // DOOM-0294: -devshot N, read before the present
#endif

    SDL_RenderPresent(renderer);
}


//
// I_ReadScreen
//
void I_ReadScreen (byte* scr)
{
    memcpy (scr, screens[0], SCREENWIDTH*SCREENHEIGHT);
}


//
// I_SetPalette
//
// Takes a full 8-bit 256*3 RGB palette, applies the current gamma and stores
// it as the ARGB lookup used by I_FinishUpdate.
//
void I_SetPalette (byte* pal)
{
    int		i;
    int		r;
    int		g;
    int		b;

    RB_SetPalette(pal);     // the 3D tiers' version of this flash (DOOM-0379)

    for (i=0 ; i<256 ; i++)
    {
	r = gammatable[usegamma][*pal++];
	g = gammatable[usegamma][*pal++];
	b = gammatable[usegamma][*pal++];
	palette[i] = (0xffu << 24) | (r << 16) | (g << 8) | b;
    }
}


//
// I_DestroySoftwareWindow
// Tears down the 2D window, its renderer and its texture, with the crisp menu
// text drawn through them.
//
static void I_DestroySoftwareWindow(void)
{
    I_DestroyClassicMenuText();
    if (texture)	SDL_DestroyTexture(texture);
    if (renderer)	SDL_DestroyRenderer(renderer);
    if (window)		SDL_DestroyWindow(window);
    texture = NULL;
    renderer = NULL;
    window = NULL;
}


void I_ShutdownGraphics(void)
{
    I_DestroySoftwareWindow();
    I_CloseGamepad();
    SDL_QuitSubSystem(SDL_INIT_GAMECONTROLLER);
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
}


//
// I_GetWindow  (DOOM-0008)
//
// Hands the live SDL_Window to the Vulkan back-end as an opaque pointer, so the
// DOOM C translation units don't have to include SDL just to pass it through.
// The back-end casts it back to SDL_Window* for SDL_Vulkan_CreateSurface.
//
void* I_GetWindow(void)
{
    return window;
}


// Fullscreen is the default for the packaged builds; -windowed (-w) opts out.
// -fullscreen (-f) is still accepted (and harmless) for explicitness.
static boolean I_WantFullscreen(void)
{
    return !(M_CheckParm("-windowed") || M_CheckParm("-w"));
}


//
// I_CreateWindow
// The one window-creation call, shared by the Vulkan and Classic paths so they
// cannot drift (DOOM-0039). extraflags is SDL_WINDOW_VULKAN for the 3D back-end,
// else 0. Returns NULL on failure; the caller reports it.
//
static SDL_Window* I_CreateWindow(Uint32 extraflags)
{
    Uint32 flags = extraflags | (I_WantFullscreen()
				 ? SDL_WINDOW_FULLSCREEN_DESKTOP
				 : SDL_WINDOW_RESIZABLE);

    return SDL_CreateWindow(
	"DOOM",
	SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
	SCREENWIDTH*scale, SCREENHEIGHT*scale,
	flags);
}


//
// I_ShutdownGraphicsForVulkan  (DOOM-0008)
//
// The 3D back-end owns presentation, so it cannot share the 2D SDL_Renderer
// path. An existing window can't gain the Vulkan flag, so we tear down the
// renderer/texture/window and recreate the window with SDL_WINDOW_VULKAN. The
// SDL video subsystem stays initialised; only the 3D back-end is called after
// this, and only when it is the selected, available mode (DOOM-0026 clamp).
//
void I_ShutdownGraphicsForVulkan(void)
{
    I_DestroySoftwareWindow();

    window = I_CreateWindow(SDL_WINDOW_VULKAN);
    if (!window)
	I_Error("I_ShutdownGraphicsForVulkan: could not create Vulkan window: %s",
		SDL_GetError());

    // Same input grab as the Classic window -- except on a -noinput / capture run, which
    // must leave the pointer to whoever is using the desktop (DOOM-0287).
    SDL_SetRelativeMouseMode(I_InputDisabled() ? SDL_FALSE : SDL_TRUE);
}


//
// I_SetAspect  (DOOM-0147 Part C)
//
// Apply the present aspect from the `fillstretch` preference. Off (default):
// authentic DOOM pixel aspect -- logical SCREENWIDTH x SCREENHEIGHT*6/5, SDL
// letter-/pillar-boxes with black bars where the window shape differs. On: pass
// (0,0) to disable logical scaling, so the framebuffer stretches to fill the whole
// window (no bars, at the cost of dropping the 4:3 vertical correction). Safe to
// call any time -- the menu toggle re-applies it live; no-op before the renderer
// exists.
//
void I_SetAspect(void)
{
    if (!renderer)
	return;
    if (fillstretch)
	SDL_RenderSetLogicalSize(renderer, 0, 0);
    else
	SDL_RenderSetLogicalSize(renderer, SCREENWIDTH, SCREENHEIGHT * 6 / 5);
    I_ClassicMenuRect();	// DOOM-0211: the picture moved, so the crisp menu's rectangle did
}


//
// CreateSoftwareWindow  (DOOM-0008)
//
// Build the 2D window + accelerated renderer + streaming ARGB texture that the
// software path presents through. Shared by first-time init and the switch back
// from a 3D back-end (I_ReinitGraphicsForClassic). Assumes the SDL video
// subsystem is already up and `scale` is set.
//
static void CreateSoftwareWindow(void)
{
    window = I_CreateWindow(0);
    if (!window)
	I_Error("I_InitGraphics: could not create window: %s", SDL_GetError());

    renderer = SDL_CreateRenderer(window, -1,
	SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!renderer)
	renderer = SDL_CreateRenderer(window, -1, 0);
    if (!renderer)
	I_Error("I_InitGraphics: could not create renderer: %s", SDL_GetError());

    I_SetAspect();		// DOOM's pixel aspect, or fill-stretch per preference

    texture = SDL_CreateTexture(renderer,
	SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING,
	SCREENWIDTH, SCREENHEIGHT);
    if (!texture)
	I_Error("I_InitGraphics: could not create texture: %s", SDL_GetError());

    I_CreateClassicMenuText();	// DOOM-0211: the crisp menu's font, skull and logo

    // Trap and hide the cursor so relative motion drives turn/look,
    //  the way the original -grabmouse did. Not on a -noinput / capture run: that has no
    //  business taking the pointer from the person at the desk (DOOM-0287).
    SDL_SetRelativeMouseMode(I_InputDisabled() ? SDL_FALSE : SDL_TRUE);
}


// DOOM-0147: the physical software-render width and the UI-centring offset.
// Defaults are vanilla 4:3 -- safe if I_InitWidescreen never runs or the display
// query fails. I_InitWidescreen (called before V_Init/R_Init) overrides them.
int		SCREENWIDTH = ORIGWIDTH * HIRES;
int		WIDESCREENDELTA = 0;

// DOOM-0147 Part C: persisted display prefs (loaded from ~/.doomrc before
// I_InitWidescreen). widescreen=0 forces 4:3 even on a wide display (honoured at
// startup, hence "restart to apply"); fillstretch=1 stretches the present to fill
// the monitor (applied live by I_SetAspect). Defaults reproduce Part B exactly.
int		widescreen = 1;
int		fillstretch = 0;

//
// I_InitWidescreen  (DOOM-0147)
//
// Pick the physical render width from the real display aspect so the classic
// renderer fills a widescreen monitor by showing MORE of the level (Hor+), not by
// stretching it. MUST run before V_Init/R_Init: both the screen buffers and the
// projection read SCREENWIDTH. A 4:3-or-narrower display (e.g. the 5:4 1280x1024)
// clamps to NONWIDEWIDTH and renders authentic 4:3 -- Hor+ has no width to add.
// SDL video is brought up here (idempotent; I_InitGraphics re-inits it later).
//
void I_InitWidescreen(void)
{
    SDL_DisplayMode	dm;
    double		aspect = 4.0 / 3.0;	// safe default if the query fails
    int			logical;

    if (SDL_InitSubSystem(SDL_INIT_VIDEO) == 0
	&& SDL_GetDesktopDisplayMode(0, &dm) == 0
	&& dm.h > 0)
	aspect = (double)dm.w / (double)dm.h;

    // active logical width = NONWIDEWIDTH * aspect / (4/3) = 240 * aspect, rounded.
    logical = (int)(240.0 * aspect + 0.5);
    if (!widescreen)			logical = NONWIDEWIDTH;		// Part C: user forced 4:3
    // A 4:3-or-narrower display (or a failed query) clamps to 4:3 here. The saved
    // `widescreen` choice is left alone, so the next launch on a wide display uses it.
    if (logical < NONWIDEWIDTH)		logical = NONWIDEWIDTH;		// narrower than 4:3
    if (logical > MAXWIDTH / HIRES)	logical = MAXWIDTH / HIRES;	// ultrawide cap (24:9)

    SCREENWIDTH = logical * HIRES;
    WIDESCREENDELTA = (logical - NONWIDEWIDTH) / 2;
}

void I_InitGraphics(void)
{
    int		pnum;
    static int	firsttime = 1;

    if (!firsttime)
	return;
    firsttime = 0;

    // Window scale: -2/-3 like the original, or -scale N.
    if (M_CheckParm("-2"))
	scale = 2;
    if (M_CheckParm("-3"))
	scale = 3;
    if ( (pnum = M_CheckParm("-scale")) && pnum < myargc-1 )
    {
	scale = atoi(myargv[pnum+1]);
	// DOOM-0254: scale multiplies SCREENWIDTH/SCREENHEIGHT into the window
	// size and the blit loops; vanilla clamped only the low side, so a
	// large value overflowed the products.
	if (scale < 1) scale = 1;
	if (scale > 8) scale = 8;
    }

    if (SDL_InitSubSystem(SDL_INIT_VIDEO) < 0)
	I_Error("I_InitGraphics: SDL video init failed: %s", SDL_GetError());

    // Crisp nearest-neighbour upscale, no blur.
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "nearest");

    // The 2D window + renderer + texture (shared with the 3D->Classic switch).
    CreateSoftwareWindow();

    // Gamepad support (DOOM-0038): optional. A box with no controller (or no
    // GameController support) just runs keyboard/mouse as before. SDL queues a
    // CONTROLLERDEVICEADDED for each already-connected pad, but open any here
    // too so the first frame already has input.
    if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) == 0)
	I_OpenFirstGamepad();

    // screens[0] is allocated by V_Init; we only read it here.
}


//
// I_ReinitGraphicsForClassic  (DOOM-0008)
//
// Counterpart to I_ShutdownGraphicsForVulkan: switching a live game from a 3D
// back-end back to Classic. The window is then a SDL_WINDOW_VULKAN window with
// the 2D SDL_Renderer torn down (renderer == NULL), so destroy it and rebuild
// the software window/renderer/texture. No-op on the normal Classic path, where
// the 2D renderer is already live (first-boot and Classic->Classic).
//
void I_ReinitGraphicsForClassic(void)
{
    if (renderer)
	return;
    if (window)
    {
	SDL_DestroyWindow(window);
	window = NULL;
    }
    CreateSoftwareWindow();
}
