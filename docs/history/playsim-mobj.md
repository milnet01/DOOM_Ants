# Playsim monster and thing comments — history

Genre: record

Why some comments in the monster and thing code (`linuxdoom-1.10/p_enemy.c`,
`linuxdoom-1.10/p_mobj.c`) read as they do. Nothing here is a rule; the
code's comments state what is true now.

## The sound flood in P_RecursiveSound (DOOM-0672)

The comment above `soundtarget` in `linuxdoom-1.10/p_enemy.c` before DOOM-0819
cut it to the rule, verbatim.

```c
// DOOM-0672: id's version recursed once per sector, so a crafted map with a
// long chain of sectors could overflow the stack (1 MB on Windows). This walks
// the same depth-first order with its own stack, so which monsters wake, and
// in which order, is unchanged. A sector is entered at most twice on one path
// (soundtraversed goes 2, then 1, and never back), so the stack never holds
// more than 2 * numsectors + 1 frames.
```

## The hellfire spawn spot in A_VileTarget (DOOM-0672)

The comment above the `MT_FIRE` spawn in `linuxdoom-1.10/p_enemy.c` before
DOOM-0819 cut it to the rule, verbatim.

```c
    // DOOM-0672: id passed target->x as y too. A_Fire moves the flame onto
    // the target at once when the vile can see it, so mostly this changes
    // where it spawns. Fixed per the user's 2026-11-28 ruling; a demo keeps
    // id's spot.
```
