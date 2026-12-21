# Playsim movers — history

Genre: record

Why some comments in the plane movers and line specials
(`linuxdoom-1.10/p_floor.c`, `p_doors.c`, `p_switch.c`) read as they do. Nothing here is a rule; the code's comments state
what is true now.

## The DOOM-0672 fixes

DOOM-0672 fixed id's 1997 slips in these files. DOOM-0819 cut each comment to
its rule. These are the comments as they stood before that, verbatim.

`P_InitSwitchList` in `p_switch.c`:

```c
// DOOM-0672: id tested registered only, so The Ultimate DOOM (retail)
// never animated its episode 2 switches.
```

`P_ChangeSwitchTexture` in `p_switch.c`:

```c
// DOOM-0672: id played every switch sound from buttonlist[0]'s origin --
// none on the first press (full volume, no position), then whichever
// sector that slot last held -- so a switch was heard from the wrong
// place. Play it from this line's sector.
```

`P_SpawnDoorCloseIn30` in `p_doors.c`:

```c
// DOOM-0672: id never set these, so opening the door again while it
// waited or closed raised it toward height 0. It starts open, at its
// ceiling.
```

`EV_DoFloor`'s default case in `p_floor.c`:

```c
// DOOM-0672: a type with no case here (donutRaise is one; no caller
// passes it today) left floor->sector NULL for T_MoveFloor to read.
// Undo the spawn instead.
```
