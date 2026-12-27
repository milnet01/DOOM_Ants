// weapon_wheel.h -- the controller's weapon wheel: its state, its rules and its
// drawing (DOOM-0804).
//
// I_PollGamepad hands it the pad, G_BuildTiccmd steps it once a tic and sends the
// pick, and M_Drawer queues it. It names no SDL type and reads no engine state:
// what it needs of the game comes in a ww_view_t, so tests/weapon_wheel_test.cpp
// includes weapon_wheel.c as it is.

#ifndef __WEAPON_WHEEL__
#define __WEAPON_WHEEL__

#include "doomdef.h"
#include "doomtype.h"

#ifdef __cplusplus
extern "C" {
#endif

#define WW_PLACES		7	// one per number key 1 to 7, clockwise from the top
#define WW_TURN_DEADZONE	8000	// the right stick turns the player beyond this
#define WW_POINT_PUSH		16000	// and points at a place from this

// The sheet of weapon pictures: a cell each, in weapontype_t order.
#define WW_CELL_W	320
#define WW_CELL_H	200
#define WW_SHEET_COLS	3
#define WW_SHEET_W	(WW_CELL_W * WW_SHEET_COLS)
#define WW_SHEET_H	(WW_CELL_H * ((NUMWEAPONS + WW_SHEET_COLS - 1) / WW_SHEET_COLS))

// What the wheel is told about the game. Any of the first group keeps it closed.
typedef struct
{
    boolean		notinlevel, loading, menu, paused, dead, demo, automap, chat, nofont;

    boolean		owned[NUMWEAPONS];
    weapontype_t	inhand;
    boolean		berserk;
    GameMode_t		mode;
    int			ammo[NUMWEAPONS];	// rounds for each weapon; -1: it uses none
} ww_view_t;

// The game's half (g_game.c): what the wheel is told now.
void		G_WheelView (ww_view_t* v);

// One read of the pad: whether there is one, the right stick, and whether the
// right face button, which cancels, is down.
void		WW_SetPad (boolean present, int rx, int ry, boolean cancel);

void		WW_Reset (void);	// a level is loading

// One tic. down: the wheel's button or key drives it. held: it is physically down,
// whether or not it drives anything. Returns the number-key slot picked, or -1.
int		WW_Tic (const ww_view_t* v, boolean down, boolean held);

boolean		WW_Open (void);
int		WW_Pointed (void);	// the place pointed at, or -1
boolean		WW_OwnsStick (void);	// the right stick must not turn the player

// The weapon the place shows, or wp_nochange for a dot.
weapontype_t	WW_PlaceWeapon (const ww_view_t* v, int place);

// Queue the wheel, after rb_text_begin: the open one, or nothing while it is closed.
// WW_DrawPointed draws it open or not, with that place lit (-1: none).
void		WW_Draw (const ww_view_t* v);
void		WW_DrawPointed (const ww_view_t* v, int pointed);

// Put one weapon's picture, straight-alpha RGBA, into the sheet. A NULL or fully
// clear picture leaves the weapon without one, and the wheel writes its name.
boolean		WW_SheetAdd (unsigned char* sheet, int weapon,
			     const unsigned char* rgba, int w, int h);

// The pistol's picture, which no WAD has: the game draws it only in the player's hand.
boolean		WW_SheetAddPistol (unsigned char* sheet);

#ifdef __cplusplus
}
#endif
#endif
