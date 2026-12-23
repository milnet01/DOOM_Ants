// weapon_slot_test.cpp — DOOM-0153: where the weapon cycle lands.
//
// The mouse wheel and D-pad step through the seven number-key slots. A wrong
// wrap or owned-slot rule skips a weapon, picks one the player lacks, or makes
// the chainsaw a slot of its own. weapon_slot.h holds the rules; G_BuildTiccmd
// is scraped to check it still calls them.
#include <cstring>
#include <string>

#include "../weapon_slot.h"
#include "check_util.h"
#include "scrape_util.h"

// id's rule for what a weapon key does, written out: the weapon it makes pending,
// or wp_nochange for none. WeaponForSlot plus P_PlayerChangeWeapon's test against
// the weapon in hand must agree with it everywhere.
static int OriginalPick(const boolean* owned, int inhand, int berserk, GameMode_t mode, int slot)
{
    int w = slot;
    if (w == wp_fist && owned[wp_chainsaw] && !(inhand == wp_chainsaw && berserk))
	w = wp_chainsaw;
    if (mode == commercial && w == wp_shotgun && owned[wp_supershotgun] && inhand != wp_supershotgun)
	w = wp_supershotgun;
    if (owned[w] && w != inhand)
	if ((w != wp_plasma && w != wp_bfg) || mode != shareware)
	    return w;
    return wp_nochange;
}

int main()
{
    boolean owned[NUMWEAPONS];

    // --- Every weapon type's slot. ---
    check_eq_int(WeaponSlot(wp_fist), 0, "fist is slot 0");
    check_eq_int(WeaponSlot(wp_pistol), 1, "pistol is slot 1");
    check_eq_int(WeaponSlot(wp_shotgun), 2, "shotgun is slot 2");
    check_eq_int(WeaponSlot(wp_chaingun), 3, "chaingun is slot 3");
    check_eq_int(WeaponSlot(wp_missile), 4, "rocket launcher is slot 4");
    check_eq_int(WeaponSlot(wp_plasma), 5, "plasma rifle is slot 5");
    check_eq_int(WeaponSlot(wp_bfg), 6, "BFG is slot 6");
    check_eq_int(WeaponSlot(wp_chainsaw), 0, "chainsaw shares the fist slot");
    check_eq_int(WeaponSlot(wp_supershotgun), 2, "super shotgun shares the shotgun slot");
    check_eq_int(WeaponSlot(wp_nochange), 0, "a non-weapon falls back to slot 0");

    // --- Fist only: every step lands back on the fist. ---
    std::memset(owned, 0, sizeof owned);
    owned[wp_fist] = 1;
    check_eq_int(WeaponCycleSlot(owned, 0, 1), 0, "fist only: next stays on the fist");
    check_eq_int(WeaponCycleSlot(owned, 0, -1), 0, "fist only: previous stays on the fist");
    check(WeaponSlotOwned(owned, 0) != 0, "the fist slot is owned even with nothing");

    // --- Super shotgun only owns slot 2. ---
    owned[wp_supershotgun] = 1;
    check(WeaponSlotOwned(owned, 2) != 0, "the super shotgun alone owns slot 2");
    check_eq_int(WeaponCycleSlot(owned, 0, 1), 2, "fist + SSG: next from the fist is slot 2");
    check_eq_int(WeaponCycleSlot(owned, 0, -1), 2, "fist + SSG: previous from the fist wraps to slot 2");
    check_eq_int(WeaponCycleSlot(owned, 2, 1), 0, "fist + SSG: next from slot 2 wraps to the fist");

    // --- Gaps are skipped and both ends wrap. ---
    std::memset(owned, 0, sizeof owned);
    owned[wp_fist] = owned[wp_pistol] = owned[wp_plasma] = 1;
    check_eq_int(WeaponCycleSlot(owned, 1, 1), 5, "next from the pistol skips to the plasma rifle");
    check_eq_int(WeaponCycleSlot(owned, 5, -1), 1, "previous from the plasma rifle skips to the pistol");
    check_eq_int(WeaponCycleSlot(owned, 5, 1), 0, "next from slot 5 wraps past an unowned BFG to the fist");
    check_eq_int(WeaponCycleSlot(owned, 0, -1), 5, "previous from the fist wraps to the plasma rifle");
    check(WeaponSlotOwned(owned, 6) == 0, "an unowned BFG is not owned");
    owned[wp_bfg] = 1;
    check_eq_int(WeaponCycleSlot(owned, 6, 1), 0, "next from the BFG wraps to the fist");
    check_eq_int(WeaponCycleSlot(owned, 0, -1), 6, "previous from the fist wraps to the BFG");

    // --- Everything owned: one step at a time. ---
    for (int w = 0; w < NUMWEAPONS; w++) owned[w] = 1;
    for (int s = 0; s < 7; s++)
    {
	check_eq_int(WeaponCycleSlot(owned, s, 1), (s + 1) % 7, "all owned: next is the following slot");
	check_eq_int(WeaponCycleSlot(owned, s, -1), (s + 6) % 7, "all owned: previous is the slot before");
    }

    // --- DOOM-0804 INV-1: a number key gives the same weapon as id's rule. ---
    {
	const GameMode_t modes[] = { shareware, registered, commercial, retail, indetermined };
	long differences = 0, picks = 0;

	for (unsigned set = 0; set < (1u << NUMWEAPONS); set++)
	{
	    for (int w = 0; w < NUMWEAPONS; w++) owned[w] = (set >> w) & 1;
	    for (int inhand = 0; inhand < NUMWEAPONS; inhand++)
		for (int berserk = 0; berserk < 2; berserk++)
		    for (GameMode_t mode : modes)
			for (int slot = 0; slot < 8; slot++)	// what BT_WEAPONMASK holds
			{
			    int got = WeaponForSlot(owned, (weapontype_t)inhand, berserk, mode, slot);
			    if (got == inhand) got = wp_nochange;
			    if (got != OriginalPick(owned, inhand, berserk, mode, slot)) differences++;
			    else if (got != wp_nochange) picks++;
			}
	}
	check_eq_int((int)differences, 0, "WeaponForSlot agrees with id's rule everywhere");
	check(picks > 0, "the comparison reaches cases that pick a weapon");

	const std::string src = scrape_strip_code(
	    scrape_read(std::string(DOOM_TESTS_ROOT) + "/p_user.c"));
	std::string body;
	check(scrape_body_of(src, "P_PlayerChangeWeapon", &body), "p_user.c defines P_PlayerChangeWeapon");
	check(scrape_call_pos(body, "WeaponForSlot") != std::string::npos,
	      "P_PlayerChangeWeapon asks WeaponForSlot");
    }

    // G_BuildTiccmd must cycle through these, or the checks above guard nothing
    // the engine runs.
    {
	const std::string src = scrape_strip_code(
	    scrape_read(std::string(DOOM_TESTS_ROOT) + "/g_game.c"));
	std::string body;
	check(scrape_body_of(src, "G_BuildTiccmd", &body), "g_game.c defines G_BuildTiccmd");
	check(scrape_call_pos(body, "WeaponCycleSlot") != std::string::npos &&
	      scrape_call_pos(body, "WeaponSlot") != std::string::npos,
	      "G_BuildTiccmd cycles weapons through weapon_slot.h");
    }

    return check_summary("weapon_slot");
}
