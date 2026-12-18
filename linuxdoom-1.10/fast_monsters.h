// fast_monsters.h — DOOM-0756: are the fast-monster tics already applied?
//
// -fast and Nightmare halve the Demon's walk, attack and pain tics and speed up
// three missiles. G_InitNew edits the shared states[] and mobjinfo[] tables in
// place, and id keyed the edit on a skill CHANGE: halve when entering Nightmare
// (or whenever -fast is set), restore when leaving it.
//
// That is not a record of what the tables hold. G_DoLoadGame sets gameskill from
// the save before calling G_InitNew, so the "change" it sees is the save against
// itself. With -fast every load halved again; a demo with its fast byte set
// halved, and the reset after it never restored. The Demon's run tics are 2, so
// a second halving made them 0, and P_SetMobjState's "while (!mobj->tics)" loop
// then cycled 0-tic states forever: the game froze.
//
// So the edit is keyed on what the tables hold. Factored out here so a test can
// run load, demo and skill sequences against it with no game loaded.
#ifndef FAST_MONSTERS_H
#define FAST_MONSTERS_H

// Called once per G_InitNew. `want` is whether the new game has fast monsters
// (-fast, a demo's fast byte, or Nightmare); `*applied` is whether the tables
// are halved now. Returns 1 to halve them, -1 to restore them, 0 to leave them,
// and updates `*applied` to match.
static inline int FastMonstersStep (int want, int* applied)
{
    if (want && !*applied)
    {
	*applied = 1;
	return 1;
    }
    if (!want && *applied)
    {
	*applied = 0;
	return -1;
    }
    return 0;
}

#endif
