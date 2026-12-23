// weapon_wheel.c -- the controller's weapon wheel (DOOM-0804); see weapon_wheel.h.

#include <math.h>

#include "weapon_wheel.h"
#include "weapon_slot.h"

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

