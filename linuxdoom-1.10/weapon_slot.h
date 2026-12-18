// weapon_slot.h — DOOM-0153: which number-key slot a weapon cycle lands on.
//
// The mouse wheel and the gamepad D-pad step through the seven number-key slots
// (0-6). The chainsaw shares the fist slot (0) and the super shotgun shares the
// shotgun slot (2). G_BuildTiccmd emits the slot through the normal BT_CHANGE
// weapon bits, so a cycle behaves exactly like tapping a number key (demo/net
// safe).
//
// Here rather than in g_game.c so tests/weapon_slot_test.cpp can run it with no
// player and no level.
#ifndef WEAPON_SLOT_H
#define WEAPON_SLOT_H

#include "doomtype.h"
#include "doomdef.h"

// The number-key slot weapon `w` sits in.
static inline int WeaponSlot (weapontype_t w)
{
    if (w == wp_chainsaw)		return 0;	// shares fist
    if (w == wp_supershotgun)		return 2;	// shares shotgun
    if (w >= wp_fist && w <= wp_bfg)	return (int)w;	// fist0 .. bfg6 map 1:1
    return 0;
}

// Does a player owning `owned` (indexed by weapontype_t) have a weapon in `slot`?
static inline int WeaponSlotOwned (const boolean* owned, int slot)
{
    if (slot == 0)	return 1;			// fist always owned
    if (slot == 2)	return owned[wp_shotgun] || owned[wp_supershotgun];
    return owned[slot];	// slots 1,3,4,5,6 == pistol,chaingun,missile,plasma,bfg
}

// Step one weapon in `dir` (+1 next / -1 previous) from slot `from` to the next
// owned slot, wrapping the seven number-key slots. Fist (slot 0) is always owned,
// so this always terminates.
static inline int WeaponCycleSlot (const boolean* owned, int from, int dir)
{
    int	slot = from;
    int	i;

    for (i=0 ; i<7 ; i++)
    {
	slot = (slot + dir + 7) % 7;
	if (WeaponSlotOwned (owned, slot))
	    break;
    }
    return slot;
}

#endif // WEAPON_SLOT_H
