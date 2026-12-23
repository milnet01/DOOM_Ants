// Emacs style mode select   -*- C++ -*- 
//-----------------------------------------------------------------------------
//
// This source is available for distribution and/or modification
// only under the terms of the GNU General Public License, version 2
// (LICENSE.TXT).
//
// DESCRIPTION:
//	The Controls menu (DOOM-0803): each action with its keys and its pad
//	buttons, drawn as they look on the pad in use. Choosing a row waits for a
//	key or button and binds it. controls.c owns the bindings, their rules and
//	the wait; this file draws them. Crisp skin only.
//
//-----------------------------------------------------------------------------

#include <stdio.h>
#include <string.h>

#include "doomdef.h"
#include "doomstat.h"
#include "dstrings.h"
#include "i_video.h"

#include "m_menu.h"
#include "m_menu_local.h"

#include "controls.h"
#include "menu_text.h"

static void M_ControlsChoose(int row);
static void M_ControlsReset(int row);
static void M_ControlsBack(int row);

// The rows are controls.h's lists, a section each.
enum
{
#define X(name, ...)	con_##name,
    con_move_head,
    CONTROLS_STICK_ROWS(X)
    CONTROLS_MOVE_ROWS(X)
    con_action_head,
    CONTROLS_ACTION_ROWS(X)
    con_weapons_head,
    CONTROLS_WEAPON_ROWS(X)
#undef X
    con_reset,
    con_back,
    con_end
};

static menuitem_t ControlsMenu[] =
{
#define X(name, ...)	{1,"",M_ControlsChoose,0},
    {-1,"",0},
    CONTROLS_STICK_ROWS(X)
    CONTROLS_MOVE_ROWS(X)
    {-1,"",0},
    CONTROLS_ACTION_ROWS(X)
    {-1,"",0},
    CONTROLS_WEAPON_ROWS(X)
#undef X
    {1,"",M_ControlsReset,'r'},
    {1,"",M_ControlsBack,'b'}
};

const char* controlsLabels[] =
{
#define X(name, label, ...)	label,
    "-  MOVE  -",
    CONTROLS_STICK_ROWS(X)
    CONTROLS_MOVE_ROWS(X)
    "-  ACTION  -",
    CONTROLS_ACTION_ROWS(X)
    "-  WEAPONS  -",
    CONTROLS_WEAPON_ROWS(X)
#undef X
    "Reset to defaults",
    "Back"
};

// The action a row binds, or -1.
static const signed char rowAction[] =
{
#define X(name, ...)	ctl_##name,
    -1,
    CONTROLS_STICK_ROWS(X)
    CONTROLS_MOVE_ROWS(X)
    -1,
    CONTROLS_ACTION_ROWS(X)
    -1,
    CONTROLS_WEAPON_ROWS(X)
#undef X
    -1,
    -1
};

menu_t  ControlsDef =
{
    con_end,
    &OptionsDef,
    ControlsMenu,
    NULL,
    60,37,
    con_move_head + 1
};

_Static_assert (con_end <= MAXCRISPROWS, "ControlsDef exceeds MAXCRISPROWS");
ASSERT_MENU_TABLES (ControlsMenu, controlsLabels, con_end);
_Static_assert (MENU_ROWS(rowAction) == con_end, "rowAction must list every row");


void M_Controls(int choice)
{
    CTL_ClearNote();
    M_SetupNextMenu(&ControlsDef);
}

static int	rowFits;	// the last frame had room for a row

static void M_ControlsChoose(int row)
{
    if (rowFits)		// nothing would show the wait
	CTL_StartWait(rowAction[row]);
}

static void M_ControlsResetResponse(int ch)
{
    if (ch == 'y')
	CTL_Reset();
}

static void M_ControlsReset(int row)
{
    M_StartMessage("Put every key and button\nback to its default?\n\n" PRESSYN,
		   M_ControlsResetResponse, true);
}

static void M_ControlsBack(int row)
{
    M_SetupNextMenu(&OptionsDef);
}

void M_ControlsCrispValue(int i, crispval_t* cv)
{
    if (i == con_back)
	cv->centered = 1;
}


//
// Drawing. Everything is placed from the row height, so it scales with the text.
//
static const unsigned	faintCol = 0x909090FFu;		// a fixed or an empty cell
static const unsigned	rimCol   = 0x6A6E78FFu;		// a button's edge, and an unlit D-pad

// The atlas shape for a look that draws one.
static rb_icon_t M_LookIcon(padlookkind_t kind)
{
    switch (kind)
    {
      case look_cross:		return RB_ICON_CROSS;
      case look_circle:		return RB_ICON_CIRCLE;
      case look_square:		return RB_ICON_SQUARE;
      case look_triangle:	return RB_ICON_TRIANGLE;
      case look_dpad_up:	return RB_ICON_DPAD_UP;
      case look_dpad_down:	return RB_ICON_DPAD_DOWN;
      case look_dpad_left:	return RB_ICON_DPAD_LEFT;
      case look_dpad_right:	return RB_ICON_DPAD_RIGHT;
      default:			return RB_ICON_DISC;
    }
}

// A round button's side, or a pill's height. Even, so a pill's ends are half of it.
static int M_PadSize(const padlook_t* look, int rowH)
{
    return (look->kind == look_pill ? rowH * 9 / 10 : rowH - 1) & ~1;
}

// How far below a row's top the middle of its capitals is: a button is centred there, to
// line up with the words beside it.
static int M_CapsMiddle(void)
{
    const rb_atlas_font_t* f = mt_font();
    const rb_glyph_t* cap = &f->glyphs['H' - RB_TEXT_FIRST_CHAR];

    return (int)(((float)f->ascent + cap->yoff + (float)(cap->y1 - cap->y0) / 2.0f) * crispScale + 0.5f);
}

static int M_PadWidth(const padlook_t* look, int rowH)
{
    const int size = M_PadSize(look, rowH);
    int w;

    if (look->kind != look_pill)
	return size;
    w = rb_text_width(look->text, crispScale) + size * 2 / 3;
    return w < size ? size : w;
}

static void M_DrawPill(int x, int y, int w, int h, unsigned rgba)
{
    const int end = h / 2;

    // The middle laps a pixel under each end, so no seam shows.
    rb_menu_fill(x + end - 1, y, w - 2*end + 2, h, rgba);
    rb_menu_draw_icon(RB_ICON_PILL_LEFT, x, y, end, h, rgba);
    rb_menu_draw_icon(RB_ICON_PILL_RIGHT, x + w - end, y, end, h, rgba);
}

// One pad button at x, in the row at y.
static void M_DrawPadLook(const padlook_t* look, int x, int y, int rowH)
{
    const int size = M_PadSize(look, rowH);
    const int w = M_PadWidth(look, rowH);
    const int rim = rowH / 24 + 1;
    const int top = y + M_CapsMiddle() - size / 2;

    switch (look->kind)
    {
      case look_dpad_up:
      case look_dpad_down:
      case look_dpad_left:
      case look_dpad_right:
	rb_menu_draw_icon(RB_ICON_DPAD, x, top, size, size, rimCol);
	rb_menu_draw_icon(M_LookIcon(look->kind), x, top, size, size, look->colour);
	return;
      case look_pill:
	M_DrawPill(x, top, w, size, rimCol);
	M_DrawPill(x + rim, top + rim, w - 2*rim, size - 2*rim, PAD_DISC_COLOUR);
	break;
      default:
	rb_menu_draw_icon(RB_ICON_DISC, x, top, size, size, rimCol);
	rb_menu_draw_icon(RB_ICON_DISC, x + rim, top + rim, size - 2*rim, size - 2*rim, PAD_DISC_COLOUR);
	if (look->kind != look_letter)
	{
	    rb_menu_draw_icon(M_LookIcon(look->kind), x, top, size, size, look->colour);
	    return;
	}
	break;
    }
    rb_text_draw(look->text, x + (w - rb_text_width(look->text, crispScale)) / 2, y,
		 crispScale, look->colour);
}

// The line at the foot: what the last input did, or what to do now.
static void M_DrawControlsHint(int y, const crisplayout_t* lay)
{
    const ctlnote_t	note = CTL_Note();
    const padstyle_t	style = I_PadStyle();
    padlook_t		look;
    char		text[80];
    int			padW = 0, x;

    switch (note.kind)
    {
      case note_reserved:
	snprintf(text, sizeof text, "That one is reserved");
	break;
      case note_fixed:
	snprintf(text, sizeof text, "The stick does this one");
	break;
      case note_moved:
	snprintf(text, sizeof text, "%s moved here from %s",
		 note.pad ? "" : CTL_KeyName(note.input), CTL_Label(note.from));
	if (note.pad)
	{
	    look = CTL_PadLook(style, note.input);
	    padW = M_PadWidth(&look, lay->rowH);
	}
	break;
      default:
	if (CTL_WaitingFor() >= 0)
	    snprintf(text, sizeof text, "Esc or %s cancels", CTL_PadLook(style, pad_start).text);
	else
	    snprintf(text, sizeof text, "Pick a row to change it");
	break;
    }

    x = (lay->dispW - padW - rb_text_width(text, crispScale)) / 2;
    if (padW)
	M_DrawPadLook(&look, x, y, lay->rowH);
    rb_text_draw(text, x + padW, y, crispScale, note.kind ? crispSelCol : crispLabelCol);
}

// A pad cell's gap between its two buttons.
static int M_PadGap(int rowH)
{
    return rowH / 3;
}

// The pad column's width: its prompt, or the widest two buttons the pad in use has.
static int M_PadColumnWidth(int rowH)
{
    const padstyle_t style = I_PadStyle();
    int widest = 0, second = 0, prompt, input;

    for (input = 1 ; input < NUMPADINPUTS ; input++)
	if (!CTL_PadReserved(input) && CTL_PadStyleHas(style, input))
	{
	    const padlook_t look = CTL_PadLook(style, input);
	    const int w = M_PadWidth(&look, rowH);

	    if (w > widest)
	    {
		second = widest;
		widest = w;
	    }
	    else if (w > second)
		second = w;
	}
    prompt = rb_text_width("or a button...", crispScale);
    widest += M_PadGap(rowH) + second;
    return prompt > widest ? prompt : widest;
}

// Where the key and pad columns start, from the label column's left edge, and where the
// pad column ends. Measured on fixed words and the pad in use, so rebinding shifts nothing.
static void M_ControlsColumns(int rowH, int* keyX, int* padX, int* end)
{
    int labelW = 0, i;

    for (i = 0 ; i < con_end ; i++)
    {
	int w = rb_text_width(controlsLabels[i], crispScale);
	if (w > labelW) labelW = w;
    }
    *keyX = labelW + rowH;
    *padX = *keyX + rb_text_width("Full stop, Comma", crispScale) + rowH;	// the widest usual pair
    *end = *padX + M_PadColumnWidth(rowH);
}

// The columns, with room for the skull at the left and a margin at the right.
int M_ControlsWidth(void)
{
    const int rowH = rb_text_line_height(crispScale);
    int keyX, padX, end;

    M_ControlsColumns(rowH, &keyX, &padX, &end);
    return end + rowH * 2;
}

// Place the three columns as a centred block, and draw what does not scroll: the
// columns' headings and the hint line, which the rows stay clear of.
void M_ControlsFrame(crisplayout_t* lay)
{
    int keyX, padX, end, headY, hintY;

    M_ControlsColumns(lay->rowH, &keyX, &padX, &end);
    lay->colX = (lay->dispW - end) / 2;
    if (lay->colX < lay->rowH * 3 / 2)
	lay->colX = lay->rowH * 3 / 2;				// room for the skull
    lay->keyX = lay->colX + keyX;
    lay->padX = lay->colX + padX;

    // In a very short window each is left out where it would reach the status bar or
    // the line above it. No row fits either by then.
    headY = lay->rowH * 5 / 2;
    if (headY + lay->rowH <= lay->bottom)
    {
	rb_text_draw("Action", lay->colX, headY, crispScale, crispHeadCol);
	rb_text_draw("Keys", lay->keyX, headY, crispScale, crispHeadCol);
	rb_text_draw("Controller", lay->padX, headY, crispScale, crispHeadCol);
    }
    lay->rowsTopY = headY + lay->rowH * 2;			// the up-arrow's row between

    hintY = lay->bottom - lay->rowH * 5 / 4;
    if (hintY >= headY + lay->rowH)
	M_DrawControlsHint(hintY, lay);
    lay->bottom = hintY - lay->rowH / 4;

    rowFits = lay->bottom - lay->rowsTopY >= lay->rowStride;
    if (!rowFits)
	CTL_CancelWait();
}

// Row i's keys and buttons, the newest first.
void M_ControlsCells(int i, int sel, int y, const crisplayout_t* lay)
{
    const int	action = rowAction[i];
    const int*	key;
    const int*	pad;
    char	text[48];
    int		x = lay->padX, place, shown = 0;

    if (action < 0)
	return;
    if (CTL_WaitingFor() == action)
    {
	rb_text_draw("Press a key...", lay->keyX, y, crispScale, crispSelCol);
	rb_text_draw("or a button...", lay->padX, y, crispScale, crispSelCol);
	return;
    }

    key = ctl_key[action];
    text[0] = 0;
    if (key[1])
	snprintf(text, sizeof text, "%s, ", CTL_KeyName(key[1]));
    if (key[0])
	snprintf(text + strlen(text), sizeof text - strlen(text), "%s", CTL_KeyName(key[0]));
    rb_text_draw(text[0] ? text : "-", lay->keyX, y, crispScale,
		 !text[0] ? faintCol : sel ? crispSelCol : crispValCol);

    pad = ctl_pad[action];
    if (CTL_ButtonsFixed(action))
	rb_text_draw(action == ctl_left || action == ctl_right ? "Right stick" : "Left stick",
		     x, y, crispScale, faintCol);
    for (place = 1 ; place >= 0 ; place--)
	if (pad[place] && CTL_PadStyleHas(I_PadStyle(), pad[place]))
	{
	    const padlook_t look = CTL_PadLook(I_PadStyle(), pad[place]);

	    M_DrawPadLook(&look, x, y, lay->rowH);
	    x += M_PadWidth(&look, lay->rowH) + M_PadGap(lay->rowH);
	    shown++;
	}
    if (!shown && !CTL_ButtonsFixed(action))
	rb_text_draw("-", x, y, crispScale, faintCol);
}
