// weapon_wheel_test.cpp -- DOOM-0804: the controller's weapon wheel.
//
// What a place shows, when a release picks, when the wheel may open, and who has the
// right stick. Each tic here is what the game does: WW_SetPad, then WW_Tic.
//
// Build/run: `make test` (from linuxdoom-1.10/). No WAD or GPU needed.
#include <cmath>
#include <cstring>
#include <string>

#include "check_util.h"

#include "../weapon_wheel.c"

static ww_view_t game;		// what g_game.c would report
static bool button;		// the wheel's button or key
static int stickx, sticky;	// the right stick
static bool cancel;		// the right face button
static bool pad = true;

static int tic()
{
    WW_SetPad(pad, pad ? stickx : 0, pad ? sticky : 0, cancel);
    return WW_Tic(&game, button, button);
}

// Aim at a place, at `push` from the middle. Place 0 is at the top.
static void aim(int place, int push = 30000)
{
    const double a = place * 6.283185307179586 / WW_PLACES;
    stickx = (int)std::lround(std::sin(a) * push);
    sticky = (int)std::lround(-std::cos(a) * push);
}

static void centre() { stickx = sticky = 0; }

// A level, a pad, every weapon owned, the pistol in hand; the wheel closed and armed.
static void fresh()
{
    std::memset(&game, 0, sizeof game);
    for (int w = 0; w < NUMWEAPONS; w++) game.owned[w] = true;
    for (int w = 0; w < NUMWEAPONS; w++) game.ammo[w] = 50;
    game.ammo[wp_fist] = game.ammo[wp_chainsaw] = -1;
    game.inhand = wp_pistol;
    game.mode = commercial;
    button = cancel = false;
    pad = true;
    centre();
    WW_Reset();
    tic();
}

// Press the button and leave it held.
static void open()
{
    button = true;
    tic();
}

static int release()
{
    button = false;
    return tic();
}

// --- INV-2: what a place shows ------------------------------------------------------
static void inv2()
{
    fresh();
    check_eq_int(WW_PlaceWeapon(&game, 0), wp_chainsaw, "INV-2: place 1 shows the chainsaw");
    game.inhand = wp_chainsaw;
    check_eq_int(WW_PlaceWeapon(&game, 0), wp_chainsaw, "INV-2: with the chainsaw in hand, still the chainsaw");
    game.berserk = true;
    check_eq_int(WW_PlaceWeapon(&game, 0), wp_fist, "INV-2: with berserk too, the fist");

    fresh();
    check_eq_int(WW_PlaceWeapon(&game, 2), wp_supershotgun, "INV-2: place 3 shows the super shotgun");
    game.inhand = wp_supershotgun;
    check_eq_int(WW_PlaceWeapon(&game, 2), wp_shotgun, "INV-2: with it in hand, the shotgun");
    game.owned[wp_shotgun] = false;
    check_eq_int(WW_PlaceWeapon(&game, 2), wp_supershotgun, "INV-2: the super shotgun alone, in hand");
    game.inhand = wp_pistol;
    check_eq_int(WW_PlaceWeapon(&game, 2), wp_supershotgun, "INV-2: the super shotgun alone, not in hand");
    game.owned[wp_supershotgun] = false;
    check_eq_int(WW_PlaceWeapon(&game, 2), wp_nochange, "INV-2: no shotgun is a dot");

    fresh();
    game.mode = shareware;
    check_eq_int(WW_PlaceWeapon(&game, 5), wp_nochange, "INV-2: no plasma rifle in shareware");
    check_eq_int(WW_PlaceWeapon(&game, 6), wp_nochange, "INV-2: no BFG in shareware");
    check_eq_int(WW_PlaceWeapon(&game, 4), wp_missile, "INV-2: the rocket launcher stays");
}

// --- INV-3: only a release after pointing picks -------------------------------------
static void inv3()
{
    fresh();
    open();
    check(WW_Open(), "INV-3: a press opens the wheel");
    aim(3);
    tic();
    check_eq_int(WW_Pointed(), 3, "INV-3: the stick points at its place");
    centre();
    tic();
    check_eq_int(WW_Pointed(), 3, "INV-3: back in the middle keeps the pick");
    check_eq_int(release(), 3, "INV-3: a release picks it");
    check_eq_int(tic(), -1, "INV-3: and only once");

    for (int i = 0; i < WW_PLACES; i++)
    {
	fresh();
	open();
	aim(i, WW_POINT_PUSH + 100);
	tic();
	check_eq_int(release(), i, "INV-3: each direction picks its own place");
    }

    fresh();
    open();
    aim(3, WW_POINT_PUSH - 100);
    tic();
    check_eq_int(release(), -1, "INV-3: a push short of the mark points at nothing");

    fresh();
    open();
    check_eq_int(release(), -1, "INV-3: a release without pointing picks nothing");

    struct { boolean ww_view_t::* flag; const char* name; } closes[] = {
	{ &ww_view_t::notinlevel, "not in a level" }, { &ww_view_t::loading, "loading" },
	{ &ww_view_t::menu, "a menu" }, { &ww_view_t::paused, "paused" },
	{ &ww_view_t::dead, "dead" }, { &ww_view_t::demo, "a demo" },
	{ &ww_view_t::automap, "the automap" }, { &ww_view_t::chat, "chat" },
	{ &ww_view_t::nofont, "no font" },
    };
    for (const auto& c : closes)
    {
	fresh();
	open();
	aim(3);
	tic();
	game.*c.flag = true;
	check_eq_int(release(), -1, (std::string("INV-3: no pick as it closes: ") + c.name).c_str());
	check(!WW_Open(), (std::string("INV-3: closed: ") + c.name).c_str());
	game.*c.flag = false;
	check_eq_int(tic(), -1, (std::string("INV-3: nor later: ") + c.name).c_str());
    }

    fresh();
    open();
    aim(3);
    tic();
    pad = false;
    check_eq_int(release(), -1, "INV-3: no pick as the pad is unplugged");
    pad = true;
    check_eq_int(tic(), -1, "INV-3: nor when it is back");

    fresh();
    open();
    aim(3);
    tic();
    cancel = true;
    tic();
    check(!WW_Open(), "INV-3: the cancel button closes it");
    check_eq_int(release(), -1, "INV-3: with no pick");

    fresh();
    cancel = true;	// already down when the wheel opens
    tic();
    open();
    check(WW_Open(), "INV-3: a cancel button held from before does not cancel");

    fresh();
    game.owned[wp_chaingun] = false;
    open();
    aim(1);
    tic();
    aim(3);
    tic();
    check_eq_int(WW_Pointed(), -1, "INV-3: pointing at a dot clears the pick");
    check_eq_int(release(), -1, "INV-3: a dot is never picked");

    fresh();
    aim(3);		// turning when the wheel is tapped
    tic();
    open();
    check_eq_int(WW_Pointed(), -1, "INV-3: a stick already pushed points at nothing");
    tic();
    check_eq_int(release(), -1, "INV-3: so a tap while turning picks nothing");

    fresh();
    aim(3, 12000);	// turning gently
    tic();
    open();
    aim(3);
    tic();
    check_eq_int(WW_Pointed(), -1, "INV-3: nor when pushed further the same way");
    aim(5);
    tic();
    check_eq_int(WW_Pointed(), 5, "INV-3: another place points");

    fresh();
    aim(3);
    tic();
    open();
    centre();
    tic();
    aim(3);
    tic();
    check_eq_int(WW_Pointed(), 3, "INV-3: after the middle, the same place points");
}

// --- INV-4: a button held from before never opens it --------------------------------
static void inv4()
{
    fresh();
    button = true;
    WW_Reset();		// a level loads with the button down
    tic();
    tic();
    check(!WW_Open(), "INV-4: held across a reset");
    release();
    open();
    check(WW_Open(), "INV-4: a new press opens it");

    fresh();
    game.menu = true;
    button = true;
    tic();
    game.menu = false;
    tic();
    tic();
    check(!WW_Open(), "INV-4: held across a menu closing");
    release();
    open();
    check(WW_Open(), "INV-4: a new press after the menu opens it");

    // In a menu no button drives an action, so it reads not down but is still held.
    fresh();
    game.menu = true;
    tic();
    game.menu = false;
    WW_SetPad(true, 0, 0, false);
    WW_Tic(&game, false, true);
    button = true;
    tic();
    check(!WW_Open(), "INV-4: held but not yet driving does not arm it");

    fresh();
    pad = false;
    tic();
    button = true;	// a bound key, no pad
    tic();
    check(!WW_Open(), "INV-4: no pad, no wheel");
    pad = true;
    tic();
    check(!WW_Open(), "INV-4: held while the pad was plugged in");
}

// --- INV-6: the stick is the wheel's until it is back in the middle -----------------
static void inv6()
{
    fresh();
    check(!WW_OwnsStick(), "INV-6: closed, the stick turns");
    open();
    check(WW_OwnsStick(), "INV-6: open, it does not");
    aim(2);
    tic();
    check_eq_int(release(), 2, "INV-6: the pick");
    check(WW_OwnsStick(), "INV-6: held over through the release, it does not turn");
    tic();
    check(WW_OwnsStick(), "INV-6: nor after it");
    centre();
    tic();
    check(!WW_OwnsStick(), "INV-6: back in the middle, it turns again");
    aim(2);
    tic();
    check(!WW_OwnsStick(), "INV-6: and keeps turning");

    fresh();
    open();
    aim(2);
    tic();
    game.menu = true;
    tic();
    check(WW_OwnsStick(), "INV-6: the same after it closes for a menu");
}

int main()
{
    inv2();
    inv3();
    inv4();
    inv6();
    return check_summary("weapon_wheel");
}
