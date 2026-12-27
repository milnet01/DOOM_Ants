// weapon_wheel.c -- the controller's weapon wheel (DOOM-0804); see weapon_wheel.h.

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "weapon_wheel.h"
#include "weapon_slot.h"
#include "menu_text.h"		// rb_menu_*, rb_text_*, rb_display_*

#define WW_TAU		6.28318530718f
#define WW_STEP		(WW_TAU / WW_PLACES)	// one place's angle
#define WW_SEGMENTS	12			// straight pieces to a place's arc

static struct
{
    boolean	present, cancel;	// the last read of the pad
    int		rx, ry;

    boolean	armed;		// the button has been up while the wheel was allowed
    boolean	open;
    boolean	latched;	// closed, the stick not yet back in the middle
    boolean	cancelheld;	// the cancel button at the last tic
    int		stale;		// the place a stick already pushed at opening is on, or -1
    int		pointed;	// or -1
} ww = { .stale = -1, .pointed = -1 };

// Where each weapon's picture is in the sheet; w is 0 where it has none.
static struct { int x, y, w, h; } ww_pic[NUMWEAPONS];

static boolean StickWithin (int range)
{
    return (double)ww.rx * ww.rx + (double)ww.ry * ww.ry < (double)range * range;
}

// The place the stick is toward. SDL's Y is down.
static int StickPlace (void)
{
    float	a = atan2f ((float)ww.rx, (float)-ww.ry);

    if (a < 0)
	a += WW_TAU;
    return (int)((a + WW_STEP / 2) / WW_STEP) % WW_PLACES;
}

void WW_SetPad (boolean present, int rx, int ry, boolean cancel)
{
    ww.present = present;
    ww.rx = rx;
    ww.ry = ry;
    ww.cancel = cancel;
    if (!ww.open && rx <= WW_TURN_DEADZONE && rx >= -WW_TURN_DEADZONE)
	ww.latched = false;
}

static void Close (void)
{
    if (ww.open)
	ww.latched = true;
    ww.open = false;
    ww.armed = false;
    ww.pointed = -1;
}

void WW_Reset (void)
{
    Close ();
}

weapontype_t WW_PlaceWeapon (const ww_view_t* v, int place)
{
    weapontype_t	w = WeaponForSlot (v->owned, v->inhand, v->berserk, v->mode, place);

    // A key that gives nothing still shows its own weapon while that is in hand.
    if (w == wp_nochange && WeaponSlot (v->inhand) == place)
	w = v->inhand;
    return w;
}

static void Point (const ww_view_t* v)
{
    int		place;

    if (ww.stale >= 0)
    {
	if (StickWithin (WW_TURN_DEADZONE))
	    ww.stale = -1;
	else if (!StickWithin (WW_POINT_PUSH) && StickPlace () != ww.stale)
	    ww.stale = -1;
	else
	    return;
    }
    // Short of the push, the last pointed place stays picked.
    if (StickWithin (WW_POINT_PUSH))
	return;
    place = StickPlace ();
    ww.pointed = WW_PlaceWeapon (v, place) == wp_nochange ? -1 : place;
}

int WW_Tic (const ww_view_t* v, boolean down, boolean held)
{
    boolean	pressedcancel;
    int		pick;

    // Tested before the release: a menu opening or a pad unplugged also makes the
    // button read as released.
    if (v->notinlevel || v->loading || v->menu || v->paused || v->dead || v->demo
	|| v->automap || v->chat || v->nofont || !ww.present)
    {
	Close ();
	return -1;
    }

    if (!ww.open)
    {
	if (!down)
	{
	    if (!held)
		ww.armed = true;
	}
	else if (ww.armed)
	{
	    ww.armed = false;
	    ww.open = true;
	    ww.pointed = -1;
	    ww.cancelheld = ww.cancel;
	    ww.stale = StickWithin (WW_TURN_DEADZONE) ? -1 : StickPlace ();
	}
	if (!ww.open)
	    return -1;
    }

    pressedcancel = ww.cancel && !ww.cancelheld;
    ww.cancelheld = ww.cancel;
    if (pressedcancel)
    {
	Close ();
	return -1;
    }

    Point (v);
    if (down)
	return -1;

    pick = ww.pointed;
    if (pick >= 0 && WW_PlaceWeapon (v, pick) == wp_nochange)
	pick = -1;
    Close ();
    return pick;
}

boolean WW_Open (void)		{ return ww.open; }
int	WW_Pointed (void)	{ return ww.pointed; }
boolean WW_OwnsStick (void)	{ return ww.open || ww.latched; }

//
// The pictures
//
boolean WW_SheetAdd (unsigned char* sheet, int weapon, const unsigned char* rgba, int w, int h)
{
    const int	border = 4;	// clear, so the smooth sampler takes nothing from a neighbour
    int		cellx = (weapon % WW_SHEET_COLS) * WW_CELL_W;
    int		celly = (weapon / WW_SHEET_COLS) * WW_CELL_H;
    int		dw, dh, x, y, i;
    float	scale, tall;

    ww_pic[weapon].w = 0;
    if (!sheet || !rgba || w <= 0 || h <= 0)
	return false;
    for (i = 0 ; i < w * h && !rgba[i * 4 + 3] ; i++)
	;
    if (i == w * h)
	return false;

    scale = (float)(WW_CELL_W - 2 * border) / w;
    tall = (float)(WW_CELL_H - 2 * border) / h;
    if (tall < scale)
	scale = tall;
    dw = (int)(w * scale);
    dh = (int)(h * scale);
    if (dw < 1 || dh < 1)
	return false;

    // Nearest pixel, so DOOM's pixels stay crisp when the presenter samples smoothly.
    for (y = 0 ; y < dh ; y++)
	for (x = 0 ; x < dw ; x++)
	    memcpy (sheet + ((size_t)(celly + border + y) * WW_SHEET_W + cellx + border + x) * 4,
		    rgba + ((size_t)(y * h / dh) * w + x * w / dw) * 4, 4);

    ww_pic[weapon].x = cellx + border;
    ww_pic[weapon].y = celly + border;
    ww_pic[weapon].w = dw;
    ww_pic[weapon].h = dh;
    return true;
}

// The pistol from its side, facing right as the WAD's pickups do. Drawn for this game: a
// letter is a shade of grey, a dot is clear.
#define WW_PISTOL_W	40
#define WW_PISTOL_H	27
static const char ww_pistol[WW_PISTOL_H][WW_PISTOL_W + 1] =
{
    ".....0000...............................",
    ".....0330........................040....",
    "....0000000000000000000000000000000000..",
    ".0000555555555555500000000055555555550..",
    "..3004141414144444122222221444444442200.",
    "..0303141414143333111111111333333332210.",
    "...003141414143333333333333333333332200.",
    "...00111111111111111111111111111111220..",
    "....0000000000000000000000000000000000..",
    "....1111122222223333333333333333330.....",
    ".....111122222222222222222222222220.....",
    ".....111122222222222221111111111110.....",
    "......1110000000..3.....00000000000.....",
    ".....04422222220..3.....1...............",
    ".....44212121220..3.....1...............",
    ".....44223232300...3....1...............",
    ".....44121212200...2....1...............",
    "....442232323200........2...............",
    "....442121212200222222220...............",
    "....44223232300.........................",
    "....44121212200.........................",
    "...44223232320..........................",
    "...44212121220..........................",
    "...44223232300..........................",
    "..442222222200..........................",
    "..01111111100...........................",
    "..00000000000..........................."
};

boolean WW_SheetAddPistol (unsigned char* sheet)
{
    static const unsigned char	shade[] = { 19, 49, 74, 104, 144, 184, 226 };
    unsigned char		rgba[WW_PISTOL_W * WW_PISTOL_H * 4];
    int				i;

    for (i = 0 ; i < WW_PISTOL_W * WW_PISTOL_H ; i++)
    {
	const char	c = ww_pistol[i / WW_PISTOL_W][i % WW_PISTOL_W];

	memset (rgba + i * 4, c == '.' ? 0 : shade[c - '0'], 3);
	rgba[i * 4 + 3] = c == '.' ? 0 : 255;
    }
    return WW_SheetAdd (sheet, wp_pistol, rgba, WW_PISTOL_W, WW_PISTOL_H);
}

//
// The drawing. Sizes are in units of 1/1080 of the display's height.
//
#define WW_RING		350.0f
#define WW_HUB		125.0f
#define WW_PLACE_AT	241.5f		// a place's centre from the ring's
#define WW_EDGE		1.0f		// display pixels an edge fades over

#define COL_RING	0x0C0D11D7u
#define COL_WEDGE	0x965F19D7u
#define COL_RIM		0xFFEB5AFFu
#define COL_HUB		0x0C0D11EBu
#define COL_SPOKE	0x787D8C82u
#define COL_CIRCLE	0x787D8CA0u
#define COL_AMMO	0xE1E1E1FFu
#define COL_EMPTY	0xE6463CFFu
#define COL_NAME	0xFFEB5AFFu
#define COL_DOT		0x6E707878u

static const char* const ww_name[NUMWEAPONS] =
{
    "Fist", "Pistol", "Shotgun", "Chaingun", "Rocket launcher",
    "Plasma rifle", "BFG 9000", "Chainsaw", "Super shotgun"
};

// A ring piece from angle a0 to a1 (clockwise from the top), radius r0 to r1,
// its colour running from c0 at r0 to c1 at r1. Radii are in display pixels.
static void Arc (float cx, float cy, float r0, float r1, float a0, float a1,
		 int pieces, unsigned c0, unsigned c1)
{
    const unsigned	colour[4] = { c0, c1, c1, c0 };
    int			i;

    for (i = 0 ; i < pieces ; i++)
    {
	float		a = a0 + (a1 - a0) * i / pieces;
	float		b = a0 + (a1 - a0) * (i + 1) / pieces;
	const float	xy[8] =
	{
	    cx + sinf (a) * r0, cy - cosf (a) * r0,
	    cx + sinf (a) * r1, cy - cosf (a) * r1,
	    cx + sinf (b) * r1, cy - cosf (b) * r1,
	    cx + sinf (b) * r0, cy - cosf (b) * r0
	};

	rb_menu_fill4 (xy, colour);
    }
}

// A line along angle a from radius r0 to r1, both its sides faded.
static void Spoke (float cx, float cy, float a, float r0, float r1, float width, unsigned c)
{
    const float		dx = sinf (a), dy = -cosf (a);
    const float		off[4] = { -width / 2 - WW_EDGE, -width / 2, width / 2, width / 2 + WW_EDGE };
    const unsigned	col[4] = { c & ~0xFFu, c, c, c & ~0xFFu };
    int			i;

    for (i = 0 ; i < 3 ; i++)
    {
	const float	xy[8] =
	{
	    cx + dx * r0 - dy * off[i],     cy + dy * r0 + dx * off[i],
	    cx + dx * r1 - dy * off[i],     cy + dy * r1 + dx * off[i],
	    cx + dx * r1 - dy * off[i + 1], cy + dy * r1 + dx * off[i + 1],
	    cx + dx * r0 - dy * off[i + 1], cy + dy * r0 + dx * off[i + 1]
	};
	const unsigned	colour[4] = { col[i], col[i], col[i + 1], col[i + 1] };

	rb_menu_fill4 (xy, colour);
    }
}

// Text of the given height in display pixels, centred on x and y. A name longer
// than 9 letters breaks at its space.
static void Text (const char* s, float x, float y, float height, unsigned colour)
{
    const int		px = rb_text_line_height (1.0f);
    const char*		space = strlen (s) > 9 ? strchr (s, ' ') : NULL;
    char		first[32];
    const char*		line[2] = { s, NULL };
    int			i, lines = 1;
    float		scale;

    if (px <= 0)
	return;
    scale = height / px;
    if (space)
    {
	snprintf (first, sizeof first, "%.*s", (int)(space - s), s);
	line[0] = first;
	line[1] = space + 1;
	lines = 2;
    }
    for (i = 0 ; i < lines ; i++)
	rb_text_draw (line[i], (int)(x - rb_text_width (line[i], scale) / 2.0f),
		      (int)(y + (i - lines / 2.0f) * height), scale, colour);
}

void WW_DrawPointed (const ww_view_t* v, int pointed)
{
    const float	dw = (float)rb_display_width (), dh = (float)rb_display_height ();
    float	u = dh / 1080.0f;
    float	cx, cy, ring, hub, line, rim;
    int		i;

    if (dw / (2 * WW_RING + 20) < u)	// too narrow for the ring
	u = dw / (2 * WW_RING + 20);
    cx = dw / 2;
    cy = dh * 0.42f;
    ring = WW_RING * u;
    hub = WW_HUB * u;
    line = 2 * u < 1 ? 1 : 2 * u;
    rim = 5 * u < 1.5f ? 1.5f : 5 * u;

    Arc (cx, cy, 0, hub, 0, WW_TAU, WW_PLACES * WW_SEGMENTS / 2, COL_HUB, COL_HUB);
    for (i = 0 ; i < WW_PLACES ; i++)
    {
	const float	a0 = (i - 0.5f) * WW_STEP, a1 = (i + 0.5f) * WW_STEP;
	const unsigned	fill = i == pointed ? COL_WEDGE : COL_RING;
	const unsigned	edge = i == pointed ? COL_RIM : COL_CIRCLE;
	const float	wide = i == pointed ? rim : line;

	Arc (cx, cy, hub, ring - wide, a0, a1, WW_SEGMENTS, fill, fill);
	Arc (cx, cy, ring - wide, ring, a0, a1, WW_SEGMENTS, edge, edge);
	Arc (cx, cy, ring, ring + WW_EDGE, a0, a1, WW_SEGMENTS, edge, edge & ~0xFFu);
    }
    Arc (cx, cy, hub - line / 2 - WW_EDGE, hub - line / 2, 0, WW_TAU,
	 WW_PLACES * WW_SEGMENTS / 2, COL_CIRCLE & ~0xFFu, COL_CIRCLE);
    Arc (cx, cy, hub - line / 2, hub + line / 2, 0, WW_TAU,
	 WW_PLACES * WW_SEGMENTS / 2, COL_CIRCLE, COL_CIRCLE);
    Arc (cx, cy, hub + line / 2, hub + line / 2 + WW_EDGE, 0, WW_TAU,
	 WW_PLACES * WW_SEGMENTS / 2, COL_CIRCLE, COL_CIRCLE & ~0xFFu);
    for (i = 0 ; i < WW_PLACES ; i++)
	Spoke (cx, cy, (i + 0.5f) * WW_STEP, hub, ring - line, line / 2 < 1 ? 1 : line / 2,
	       COL_SPOKE);

    for (i = 0 ; i < WW_PLACES ; i++)
    {
	const float		x = cx + sinf (i * WW_STEP) * WW_PLACE_AT * u;
	const float		y = cy - cosf (i * WW_STEP) * WW_PLACE_AT * u;
	const float		larger = i == pointed ? 1.15f : 1.0f;
	const weapontype_t	w = WW_PlaceWeapon (v, i);
	const float		numtop = y + (34 - 18) * u;	// the number is 36 high, 34 below
	boolean			counted, empty;

	if (w == wp_nochange)
	{
	    Arc (x, y, 0, 5 * u, 0, WW_TAU, 10, COL_DOT, COL_DOT);
	    Arc (x, y, 5 * u, 5 * u + WW_EDGE, 0, WW_TAU, 10, COL_DOT, COL_DOT & ~0xFFu);
	    continue;
	}
	counted = v->ammo[w] >= 0;
	empty = v->ammo[w] == 0;
	if (counted)
	{
	    char	num[16];

	    snprintf (num, sizeof num, "%d", v->ammo[w]);
	    Text (num, x, y + 34 * u, 36 * u, empty ? COL_EMPTY : COL_AMMO);
	}

	if (rb_menu_wheel_ready () && ww_pic[w].w)
	{
	    float	boxw = 150 * u * larger;
	    // Pictures draw over the text, so one over a number ends above it.
	    float	boxh = (counted ? 68 : 93) * u * larger;
	    float	scale = boxw / ww_pic[w].w;
	    float	pw, ph, top;

	    if (boxh / ww_pic[w].h < scale)
		scale = boxh / ww_pic[w].h;
	    pw = ww_pic[w].w * scale;
	    ph = ww_pic[w].h * scale;
	    top = counted ? numtop - (boxh + ph) / 2 : y - ph / 2;
	    rb_menu_draw_wheel (x - pw / 2, top, pw, ph,
				(float)ww_pic[w].x / WW_SHEET_W, (float)ww_pic[w].y / WW_SHEET_H,
				(float)(ww_pic[w].x + ww_pic[w].w) / WW_SHEET_W,
				(float)(ww_pic[w].y + ww_pic[w].h) / WW_SHEET_H,
				empty ? 0xA6A6A6FFu : 0xFFFFFFFFu);
	}
	else
	    Text (ww_name[w], x, counted ? y - 18 * u : y, 24 * u, COL_AMMO);
    }

    if (pointed >= 0)
    {
	const weapontype_t	w = WW_PlaceWeapon (v, pointed);

	if (w != wp_nochange)
	    Text (ww_name[w], cx, cy, 38 * u, COL_NAME);
    }
}

void WW_Draw (const ww_view_t* v)
{
    if (ww.open)
	WW_DrawPointed (v, ww.pointed);
}
