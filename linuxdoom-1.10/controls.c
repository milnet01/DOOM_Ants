// controls.c -- see controls.h (DOOM-0803).

#include <stdio.h>
#include <string.h>

#include "controls.h"

int	ctl_key[NUMCONTROLS][2];
int	ctl_pad[NUMCONTROLS][2];

static const char* const	labels[NUMCONTROLS] =
{
#define X(name, label, ...)	label,
    CONTROLS_STICK_ROWS(X)
    CONTROLS_BUTTON_ROWS(X)
#undef X
};

static const int	defaultkey[NUMCONTROLS][2] =
{
#define X(name, label, k0, k1, ...)	{ k0, k1 },
    CONTROLS_STICK_ROWS(X)
    CONTROLS_BUTTON_ROWS(X)
#undef X
};

static const int	defaultpad[NUMCONTROLS][2] =
{
#define X(name, label, k0, k1)	{ 0, 0 },
    CONTROLS_STICK_ROWS(X)
#undef X
#define X(name, label, k0, k1, p0, p1)	{ p0, p1 },
    CONTROLS_BUTTON_ROWS(X)
#undef X
};


const char* CTL_Label (int action)
{
    return labels[action];
}

boolean CTL_ButtonsFixed (int action)
{
    return action < ctl_speed;		// the CONTROLS_STICK_ROWS come first
}

void CTL_Reset (void)
{
    memcpy (ctl_key, defaultkey, sizeof(ctl_key));
    memcpy (ctl_pad, defaultpad, sizeof(ctl_pad));
}

// Each of these already does something the player could not otherwise reach: the
// menu's own keys, the F-keys, the screen size and the display switches.
boolean CTL_KeyReserved (int key)
{
    static const unsigned char reserved[] =
    {
	KEY_ESCAPE, KEY_ENTER, KEY_BACKSPACE, KEY_PAUSE,
	KEY_F1, KEY_F2, KEY_F3, KEY_F4, KEY_F5, KEY_F6,
	KEY_F7, KEY_F8, KEY_F9, KEY_F10, KEY_F11, KEY_F12,
	KEY_MINUS, KEY_EQUALS, '\\', '[', ']', '\'', ';'
    };

    return key > 0 && key < NUMKEYS && memchr (reserved, key, sizeof(reserved)) != NULL;
}

boolean CTL_PadReserved (int input)
{
    return input == pad_start || input == pad_guide;
}

// Move a lone binding down to the oldest place.
static void CloseGap (int place[2])
{
    if (!place[0])
    {
	place[0] = place[1];
	place[1] = 0;
    }
}

// The action holding input in table, or -1.
static int OwnerIn (int (*table)[2], int input)
{
    int		i;

    if (input)
	for (i=0 ; i<NUMCONTROLS ; i++)
	    if (table[i][0] == input || table[i][1] == input)
		return i;
    return -1;
}

// Make input the action's newest binding in table, taking it off whatever held it.
// Returns the other action that lost it, or -1.
static int Bind (int (*table)[2], int action, int input)
{
    int		owner = OwnerIn (table, input);
    int*	place = table[action];

    if (owner >= 0)
    {
	table[owner][table[owner][0] == input ? 0 : 1] = 0;
	CloseGap (table[owner]);
    }
    if (place[0] && place[1])
    {
	place[0] = place[1];		// the oldest gives way
	place[1] = input;
    }
    else
	place[place[0] ? 1 : 0] = input;
    return owner == action ? -1 : owner;
}

bindresult_t CTL_BindKey (int action, int key, int* from)
{
    *from = -1;
    if (key <= 0 || key >= NUMKEYS || CTL_KeyReserved (key))
	return bind_reserved;
    *from = Bind (ctl_key, action, key);
    return bind_done;
}

bindresult_t CTL_BindPad (int action, int input, int* from)
{
    *from = -1;
    if (input <= pad_none || input >= NUMPADINPUTS || CTL_PadReserved (input))
	return bind_reserved;
    if (CTL_ButtonsFixed (action))
	return bind_fixed;
    *from = Bind (ctl_pad, action, input);
    return bind_done;
}

// Keep each input of table once: the oldest places are read before the newest, and
// the higher rows first, so an old config file's own key beats a new default.
static void DropRepeats (int (*table)[2], int limit)
{
    boolean	seen[NUMKEYS];
    int		place, i;

    memset (seen, 0, sizeof(seen));
    for (place=0 ; place<2 ; place++)
	for (i=0 ; i<NUMCONTROLS ; i++)
	{
	    int*	input = &table[i][place];

	    if (*input <= 0 || *input >= limit)
		*input = 0;
	    else if (seen[*input])
		*input = 0;
	    else
		seen[*input] = true;
	}
    for (i=0 ; i<NUMCONTROLS ; i++)
	CloseGap (table[i]);
}

void CTL_CheckLoaded (void)
{
    int		i, place;

    for (i=0 ; i<NUMCONTROLS ; i++)
	for (place=0 ; place<2 ; place++)
	{
	    int*	key = &ctl_key[i][place];
	    int*	pad = &ctl_pad[i][place];

	    if (*key < 0 || *key >= NUMKEYS)
		*key = defaultkey[i][place];
	    if (*pad < 0 || *pad >= NUMPADINPUTS || CTL_PadReserved (*pad)
		|| CTL_ButtonsFixed (i))
		*pad = defaultpad[i][place];
	}
    DropRepeats (ctl_key, NUMKEYS);
    DropRepeats (ctl_pad, NUMPADINPUTS);
}


int CTL_KeyOwner (int key)
{
    return OwnerIn (ctl_key, key);
}

int CTL_PadOwner (int input)
{
    return OwnerIn (ctl_pad, input);
}

// Cheats are typed in a level, and with the map open F is its follow key. A running
// demo keeps the press, because there any key opens the menu; its map can be open
// only in a demo played by name, where none does. A reserved key, which only a
// hand-edited config file can put here, always goes on, so Esc still opens the menu.
boolean CTL_KeyPassesOn (int key, boolean inlevel, boolean demo, boolean automap, boolean recording)
{
    return CTL_KeyReserved (key) || (recording && key == 'q') || (inlevel && (!demo || automap));
}

// The flashlight does nothing while the map is open, so its key stays the map's.
boolean CTL_TakesMapLetter (int key)
{
    int		owner = CTL_KeyOwner (key);

    return owner >= 0 && owner != ctl_flashlight;
}

boolean CTL_KeyIs (int action, int key)
{
    return key && (ctl_key[action][0] == key || ctl_key[action][1] == key);
}

boolean CTL_KeyDown (int action, const boolean* keydown)
{
    const int*	key = ctl_key[action];

    return (key[0] && keydown[key[0]]) || (key[1] && keydown[key[1]]);
}

static unsigned	padheld;	// the last poll's buttons, whatever they were for
static unsigned	padswallowed;	// down during a wait: nothing until released
static unsigned	padaction;	// the ones driving actions
static unsigned	padpressed;	// of those, the ones that went down at the last poll
static int	stickside;

// The action's buttons that are in set.
static boolean PadIn (int action, unsigned set)
{
    const int*	pad = ctl_pad[action];

    return (pad[0] && (set & CTL_PAD (pad[0]))) || (pad[1] && (set & CTL_PAD (pad[1])));
}

boolean CTL_PadDown (int action)
{
    return PadIn (action, padaction);
}

boolean CTL_PadHeld (int action)
{
    return PadIn (action, padheld);
}

boolean CTL_PadPressed (int action)
{
    return PadIn (action, padpressed);
}

boolean CTL_Down (int action, const boolean* keydown)
{
    return CTL_KeyDown (action, keydown) || CTL_PadDown (action);
}

int CTL_StickSide (void)
{
    return stickside;
}

void CTL_SetStickSide (int side)
{
    stickside = side;
}


static int		waiting = -1;	// the action the menu waits to bind, or -1
static ctlnote_t	note;
static boolean		keyswallowed[NUMKEYS];	// pressed during a wait: nothing until released

void CTL_StartWait (int action)
{
    waiting = action;
    CTL_ClearNote ();
}

void CTL_CancelWait (void)
{
    waiting = -1;
}

int CTL_WaitingFor (void)
{
    return waiting;
}

ctlnote_t CTL_Note (void)
{
    return note;
}

void CTL_ClearNote (void)
{
    memset (&note, 0, sizeof(note));
}

// Record what binding input did, and end the wait if it was bound.
static void AnswerWait (bindresult_t result, boolean pad, int input, int from)
{
    CTL_ClearNote ();
    if (result == bind_reserved)
	note.kind = note_reserved;
    else if (result == bind_fixed)
	note.kind = note_fixed;
    else
    {
	waiting = -1;
	if (from >= 0)
	{
	    note.kind = note_moved;
	    note.pad = pad;
	    note.input = input;
	    note.from = from;
	}
    }
}

boolean CTL_KeyPress (int key)
{
    int		from;

    if (key <= 0 || key >= NUMKEYS)
	return false;
    if (keyswallowed[key])
	return true;
    if (waiting < 0)
	return false;

    // Enter says nothing: the Enter that chose the row may still be repeating.
    keyswallowed[key] = true;
    if (key == KEY_ESCAPE)
    {
	CTL_CancelWait ();
	CTL_ClearNote ();
    }
    else if (key != KEY_ENTER)
    {
	bindresult_t	result = CTL_BindKey (waiting, key, &from);

	AnswerWait (result, false, key, from);
    }
    return true;
}

void CTL_KeyRelease (int key)
{
    if (key > 0 && key < NUMKEYS)
	keyswallowed[key] = false;
}

int CTL_MouseButtons (int held)
{
    static int	lastheld, swallowed;

    if (waiting >= 0)
	swallowed |= held & ~lastheld;
    swallowed &= held;
    lastheld = held;
    return held & ~swallowed;
}

int CTL_MousePresses (int held)
{
    static int	lastheld;
    int		pressed = held & ~lastheld;

    lastheld = held;
    return pressed;
}

unsigned CTL_PadPoll (unsigned held, boolean menuopen)
{
    unsigned	pressed = held & ~padheld;
    unsigned	usable;
    int		input, from;

    padheld = held;
    padswallowed &= held;
    if (waiting >= 0)
    {
	padswallowed |= held;
	if (pressed & CTL_PAD (pad_start))
	{
	    CTL_CancelWait ();
	    CTL_ClearNote ();
	}
	for (input=1 ; input<NUMPADINPUTS && waiting >= 0 ; input++)
	    if (pressed & CTL_PAD (input))
	    {
		bindresult_t	result = CTL_BindPad (waiting, input, &from);

		AnswerWait (result, true, input, from);
	    }
    }

    usable = held & ~padswallowed;
    padaction = menuopen ? 0 : usable;
    padpressed = padaction & pressed;
    return usable;
}


const char* CTL_KeyName (int key)
{
    static char	name[16];

    switch (key)
    {
      case KEY_RIGHTARROW:	return "Right";
      case KEY_LEFTARROW:	return "Left";
      case KEY_UPARROW:		return "Up";
      case KEY_DOWNARROW:	return "Down";
      case KEY_ESCAPE:		return "Esc";
      case KEY_ENTER:		return "Enter";
      case KEY_TAB:		return "Tab";
      case KEY_BACKSPACE:	return "Backspace";
      case KEY_PAUSE:		return "Pause";
      case KEY_F11:		return "F11";
      case KEY_F12:		return "F12";
      case KEY_RSHIFT:		return "Shift";
      case KEY_RCTRL:		return "Ctrl";
      case KEY_RALT:		return "Alt";
      case ' ':			return "Space";
      // Too small to read as marks.
      case ',':			return "Comma";
      case '.':			return "Full stop";
      case '`':			return "Tilde";		// the README's name for the key
      default:			break;
    }
    if (key >= KEY_F1 && key <= KEY_F10)
	snprintf (name, sizeof(name), "F%d", key - KEY_F1 + 1);
    else if (key > ' ' && key < KEY_BACKSPACE)
	snprintf (name, sizeof(name), "%c", D_ToUpper (key));
    else
	snprintf (name, sizeof(name), "Key %d", key);
    return name;
}


#define PAD_WHITE	0xF0F0F0FFu

// The face buttons in pad_input_t order: bottom, right, left, top. Every colour
// stands out from PAD_DISC_COLOUR by at least 4.5 to 1.
static const padlook_t	playstationface[4] =
{
    { look_cross,	"", 0x7CA8F0FFu },
    { look_circle,	"", 0xFF6A6AFFu },
    { look_square,	"", 0xF08CC8FFu },
    { look_triangle,	"", 0x3CD6A0FFu }
};

static const padlook_t	xboxface[4] =
{
    { look_letter,	"A", 0x6CD04CFFu },
    { look_letter,	"B", 0xFF6458FFu },
    { look_letter,	"X", 0x58A8FFFFu },
    { look_letter,	"Y", 0xFFCC30FFu }
};

// What the named buttons are called, pad_shoulder_left to pad_stick_right, then
// Back and Start.
typedef struct
{
    const char*	name[6];
    const char*	back;
    const char*	start;
} padnames_t;

static const padnames_t	padnames[NUMPADSTYLES] =
{
    { { "L1", "R1", "L2", "R2", "L3", "R3" }, "Select", "Start" },	// ps3
    { { "L1", "R1", "L2", "R2", "L3", "R3" }, "Share", "Options" },	// ps4
    { { "L1", "R1", "L2", "R2", "L3", "R3" }, "Create", "Options" },	// ps5
    { { "LB", "RB", "LT", "RT", "LS", "RS" }, "Back", "Start" },	// xbox360
    { { "LB", "RB", "LT", "RT", "LS", "RS" }, "View", "Menu" },		// xboxone
    { { "L", "R", "ZL", "ZR", "LS", "RS" }, "-", "+" },			// nintendo
    { { "LB", "RB", "LT", "RT", "LS", "RS" }, "Back", "Start" }		// neutral
};

// Of the makes that name themselves to SDL, only the PS4 and PS5 pads have a touchpad.
boolean CTL_PadStyleHas (padstyle_t style, int input)
{
    return input != pad_touch_right || style == padstyle_ps4 || style == padstyle_ps5;
}

padlook_t CTL_PadLook (padstyle_t style, int input)
{
    const padnames_t*	names = &padnames[style];
    padlook_t		look = { look_pill, "", PAD_WHITE };

    if (input >= pad_face_bottom && input <= pad_face_top)
    {
	int	face = input - pad_face_bottom;

	if (style <= padstyle_ps5)
	    return playstationface[face];
	look = xboxface[face];
	if (style != padstyle_xbox360 && style != padstyle_xboxone)
	    look.colour = PAD_WHITE;
	return look;
    }
    if (input >= pad_dpad_up && input <= pad_dpad_right)
	look.colour = 0xFFFFFFFFu;	// the lit arm, over dim ones
    if (input >= pad_shoulder_left && input <= pad_stick_right)
	look.text = names->name[input - pad_shoulder_left];
    else
	switch (input)
	{
	  case pad_dpad_up:	look.kind = look_dpad_up;	break;
	  case pad_dpad_down:	look.kind = look_dpad_down;	break;
	  case pad_dpad_left:	look.kind = look_dpad_left;	break;
	  case pad_dpad_right:	look.kind = look_dpad_right;	break;
	  case pad_back:	look.text = names->back;	break;
	  case pad_start:	look.text = names->start;	break;
	  case pad_guide:	look.text = "Guide";		break;
	  case pad_touch_right:	look.text = "Touchpad";		break;
	  default:		break;
	}
    return look;
}
