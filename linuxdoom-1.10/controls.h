// controls.h -- the game's actions, the keys and pad buttons that drive them, and
// the rules for changing them (DOOM-0803).
//
// The Controls menu (m_menu_controls.c) changes the bindings; g_game.c, i_video.c,
// am_map.c and the config file (m_misc.c) read them here. This file and controls.c
// name no SDL type and call no other engine file, so tests/controls_test.cpp
// includes them as they are.

#ifndef __CONTROLS__
#define __CONTROLS__

#include "doomdef.h"		// KEY_*, NUMKEYS
#include "doomtype.h"

#ifdef __cplusplus
extern "C" {
#endif

// A pad button, as the config file stores it. The numbers are PERMANENT, because
// they are in players' files: a new input takes the next free one. The face
// buttons are named by place; I_PadHeld (i_video.c) maps SDL's names to them.
typedef enum
{
    pad_none = 0,
    pad_face_bottom = 1,
    pad_face_right = 2,
    pad_face_left = 3,
    pad_face_top = 4,
    pad_shoulder_left = 5,
    pad_shoulder_right = 6,
    pad_trigger_left = 7,
    pad_trigger_right = 8,
    pad_stick_left = 9,		// the stick pressed in
    pad_stick_right = 10,
    pad_dpad_up = 11,
    pad_dpad_down = 12,
    pad_dpad_left = 13,
    pad_dpad_right = 14,
    pad_back = 15,
    pad_start = 16,
    pad_guide = 17,
    pad_touch_right = 18,	// the right half of the touchpad
    NUMPADINPUTS
} pad_input_t;

// A set of pad buttons is an unsigned with bit CTL_PAD(input) set for each.
#define CTL_PAD(input)		(1u << (input))

// Every action, in the menu's order: its setting name, its label, its default keys
// (oldest, newest) and its default buttons (oldest, newest). 0 is an empty place.
// The stick rows have fixed buttons, so no pad setting. The lists are split where
// the menu's sections are.
#define CONTROLS_STICK_ROWS(X) \
    X(up,		"Forward",		KEY_UPARROW,	'w') \
    X(down,		"Back",			KEY_DOWNARROW,	's') \
    X(strafeleft,	"Step left",		',',		'a') \
    X(straferight,	"Step right",		'.',		'd') \
    X(left,		"Turn left",		KEY_LEFTARROW,	0) \
    X(right,		"Turn right",		KEY_RIGHTARROW,	0)

#define CONTROLS_MOVE_ROWS(X) \
    X(speed,	"Run (hold)",		KEY_RSHIFT, 0, pad_trigger_left, pad_shoulder_right) \
    X(strafe,	"Turn keys sidestep (hold)", KEY_RALT, 0, pad_face_right, 0)

#define CONTROLS_ACTION_ROWS(X) \
    X(fire,	"Fire",			KEY_RCTRL, 0,	pad_trigger_right, pad_face_bottom) \
    X(use,	"Use / open",		' ', 0,		pad_face_left, 0) \
    X(flashlight, "Flashlight",		'f', 0,		pad_dpad_up, 0) \
    X(automap,	"Automap",		KEY_TAB, 0,	pad_face_top, 0) \
    X(raytracing, "Ray tracing on/off",	'`', 0,		pad_touch_right, 0)

#define CONTROLS_WEAPON_ROWS(X) \
    X(nextweapon, "Next weapon",	0, 0,		pad_dpad_right, 0) \
    X(prevweapon, "Previous weapon",	0, 0,		pad_dpad_left, 0) \
    X(weaponwheel, "Weapon wheel (hold)", 0, 0,	pad_shoulder_left, 0) \
    X(weapon1,	"Weapon 1 - Fist",	'1', 0,		0, 0) \
    X(weapon2,	"Weapon 2 - Pistol",	'2', 0,		0, 0) \
    X(weapon3,	"Weapon 3 - Shotgun",	'3', 0,		0, 0) \
    X(weapon4,	"Weapon 4 - Chaingun",	'4', 0,		0, 0) \
    X(weapon5,	"Weapon 5 - Rocket launcher",	'5', 0,		0, 0) \
    X(weapon6,	"Weapon 6 - Plasma rifle",	'6', 0,		0, 0) \
    X(weapon7,	"Weapon 7 - BFG 9000",	'7', 0,		0, 0) \
    X(weapon8,	"Weapon 8 - Chainsaw",	'8', 0,		0, 0)

// The rows that take a pad button.
#define CONTROLS_BUTTON_ROWS(X) \
    CONTROLS_MOVE_ROWS(X) CONTROLS_ACTION_ROWS(X) CONTROLS_WEAPON_ROWS(X)

// ctl_up, ctl_down, ... : the actions.
typedef enum
{
#define X(name, ...)	ctl_##name,
    CONTROLS_STICK_ROWS(X)
    CONTROLS_BUTTON_ROWS(X)
#undef X
    NUMCONTROLS
} control_t;

// The bindings: place 0 is the oldest, place 1 the newest, 0 is empty. An action
// with one binding has it in place 0. The config file reads and writes these, and
// CTL_CheckLoaded puts them right afterwards; nothing else writes them but the
// CTL_ functions.
extern int	ctl_key[NUMCONTROLS][2];
extern int	ctl_pad[NUMCONTROLS][2];	// a pad_input_t each

// The config file's rows, for m_misc.c's defaults[]: key_<name>, key_<name>2,
// pad_<name> and pad_<name>2.
#define CTL_KEY_DEFAULTS(name, k0, k1) \
    {"key_" #name, &ctl_key[ctl_##name][0], k0}, \
    {"key_" #name "2", &ctl_key[ctl_##name][1], k1},
#define CTL_STICK_DEFAULTS(name, label, k0, k1) \
    CTL_KEY_DEFAULTS(name, k0, k1)
#define CTL_BUTTON_DEFAULTS(name, label, k0, k1, p0, p1) \
    CTL_KEY_DEFAULTS(name, k0, k1) \
    {"pad_" #name, &ctl_pad[ctl_##name][0], p0}, \
    {"pad_" #name "2", &ctl_pad[ctl_##name][1], p1},
#define CONTROLS_DEFAULTS \
    CONTROLS_STICK_ROWS(CTL_STICK_DEFAULTS) \
    CONTROLS_BUTTON_ROWS(CTL_BUTTON_DEFAULTS)

//
// The rules
//
const char*	CTL_Label (int action);
boolean		CTL_ButtonsFixed (int action);	// the sticks do it; no button binds
void		CTL_Reset (void);		// every binding back to its default
void		CTL_CheckLoaded (void);		// after the config file is read
boolean		CTL_KeyReserved (int key);
boolean		CTL_PadReserved (int input);

typedef enum { bind_done, bind_reserved, bind_fixed } bindresult_t;

// Make key or input the action's newest binding. *from is the action it was taken
// from, or -1.
bindresult_t	CTL_BindKey (int action, int key, int* from);
bindresult_t	CTL_BindPad (int action, int input, int* from);

//
// What the game reads
//
int		CTL_KeyOwner (int key);		// the action the key drives, or -1
int		CTL_PadOwner (int input);	// the action the button drives, or -1
boolean		CTL_KeyIs (int action, int key);
boolean		CTL_KeyDown (int action, const boolean* keydown);	// keydown[NUMKEYS]

// The flashlight and ray-tracing keys act before the game sees them. True when the
// press goes on to the game as well. Q ends a recording, whatever it is bound to.
boolean		CTL_KeyPassesOn (int key, boolean inlevel, boolean demo, boolean automap, boolean recording);
// The automap's own letters: true when the key is an action's, not the map's.
boolean		CTL_TakesMapLetter (int key);
boolean		CTL_PadDown (int action);
boolean		CTL_PadHeld (int action);	// physically down, in a menu too
boolean		CTL_Down (int action, const boolean* keydown);	// either
boolean		CTL_PadPressed (int action);	// went down at the last CTL_PadPoll
int		CTL_StickSide (void);		// left stick: -1 left, 1 right, 0 neither
void		CTL_SetStickSide (int side);

// One read of the pad: held is the buttons down now. Returns the ones the menu may
// use. In a menu no button drives an action, and while the Controls menu waits for
// an input the pad binds or cancels here.
unsigned	CTL_PadPoll (unsigned held, boolean menuopen);

//
// The Controls menu's wait for an input
//
typedef enum
{
    note_none,
    note_reserved,		// the input cannot be bound
    note_fixed,			// the row's buttons are the stick's
    note_moved			// bound, and taken from another action
} ctlnotekind_t;

typedef struct
{
    ctlnotekind_t	kind;
    boolean		pad;	// input is a pad_input_t, not a key
    int			input;	// note_moved: what moved
    int			from;	// note_moved: the action that lost it
} ctlnote_t;

void		CTL_StartWait (int action);
void		CTL_CancelWait (void);
int		CTL_WaitingFor (void);		// the action, or -1
ctlnote_t	CTL_Note (void);		// what the last input during a wait did
void		CTL_ClearNote (void);

// Every key press and release goes through these before the menu sees it. A press
// is true when it is not to be acted on: it answered a wait, or it repeats one
// that did.
boolean		CTL_KeyPress (int key);
void		CTL_KeyRelease (int key);

// Every read of the mouse buttons goes through this: held is the buttons down now.
// Returns them without the ones pressed during a wait, until those are released.
int		CTL_MouseButtons (int held);
// The buttons that went down since the last call: the menu and its prompts act on
// a press, never again while the button stays down.
int		CTL_MousePresses (int held);

//
// How inputs are shown
//
const char*	CTL_KeyName (int key);

typedef enum
{
    padstyle_ps3, padstyle_ps4, padstyle_ps5,
    padstyle_xbox360, padstyle_xboxone,
    padstyle_nintendo,
    padstyle_neutral,
    NUMPADSTYLES
} padstyle_t;

typedef enum
{
    look_letter,		// text in colour on a disc
    look_cross, look_circle, look_square, look_triangle,	// a shape in colour on a disc
    look_pill,			// text on a pill
    look_dpad_up, look_dpad_down, look_dpad_left, look_dpad_right
} padlookkind_t;

typedef struct
{
    padlookkind_t	kind;
    const char*		text;	// "" for a shape or the D-pad
    unsigned		colour;	// 0xRRGGBBAA
} padlook_t;

#define PAD_DISC_COLOUR		0x1C1E24FFu	// what a face button is drawn on

boolean		CTL_PadStyleHas (padstyle_t style, int input);	// false: the pad has no such button
padlook_t	CTL_PadLook (padstyle_t style, int input);

#ifdef __cplusplus
}
#endif
#endif
