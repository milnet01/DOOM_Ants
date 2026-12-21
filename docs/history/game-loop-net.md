# Game loop and netgame — history

Genre: record

Why some comments in `linuxdoom-1.10/d_main.c`, `d_net.c` and `g_game.c`
read as they do. Nothing here is a rule; the code's comments state what is
true now. Each entry is the comment as it stood before DOOM-0777 cut it to its
rule, verbatim.

## The view-border test in D_Display (DOOM-0402)

```c
    // DOOM-0402: SCREENWIDTH, not the literal 320. This is the second half of
    // the stale comparison DOOM-0254 corrected in R_FillBackScreen and did not
    // carry here: scaledviewwidth counts PHYSICAL columns, so since DOOM-0027's
    // hi-res buffer it has never equalled 320 and the full-view case stopped
    // being recognised. It was harmless only because R_DrawViewBorder repeats
    // the same test correctly and returns, so the branch ran and did nothing.
```

## The pause graphic in D_Display (DOOM-0402)

```c
    // DOOM-0402: through V_DrawPatchAbs, for the reason R_FillBackScreen's
    // border tiles are. This x is the centre of the VIEW WINDOW in the frame,
    // so it is already in the buffer's logical space; V_DrawPatch would have
    // added WIDESCREENDELTA on top and pushed the graphic off centre. Measured
    // at 854 wide: drawn at physical x 464 against a view centre of 359, at
    // every screen size. 4:3 is unaffected -- there the delta is zero.
```

## NetbufferChecksum (DOOM-0256)

```c
    // DOOM-0256: this used to return 0 under NORMALUNIX -- which every build
    // this project ships defines -- so both peers computed 0, stored 0, and
    // HGetPacket's integrity test compared 0 against 0 and passed on anything.
    //
    // net_checksum.h sums bytes rather than vanilla's `unsigned` words, which
    // drops the dependence on word layout and covers the trailing bytes the /4
    // loop ignored. Read its header before concluding this is cross-endian: the
    // sum is over netbuffer, which is in HOST order at both ends, so two peers
    // of different endianness still disagree. Every platform this project ships
    // is little-endian, and the alternative was no check at all.
    //
    // HGetPacket has already established that datalength equals
    // NetbufferSize(), so every byte read here is one the datagram actually
    // carried.
```

## The par-time bounds in G_DoCompleted (DOOM-0401)

```c
    // DOOM-0401: both par-time tables were indexed with no bound.
    //
    // pars is [4][10] and holds episodes 1-3. G_InitNew permits episode 4 on
    // retail, and this fork WIDENED that: d_main.c promotes an ordinary
    // doom.wad to retail, where vanilla reached retail only through the
    // doomu.wad filename. So every Ultimate Doom E4 level except E4M8 -- which
    // ends the game before this line -- read pars[4][1..9], past the array.
    //
    // cpars is [32] and gamemap is NOT clamped above on commercial, so a PWAD
    // supplying a MAP33 or higher reads past that one. Unreachable from -warp
    // alone (the level load fails first) but reachable from a WAD, which is
    // untrusted input.
    //
    // id's 1.10 data has no episode-4 par times, so a level outside either
    // table reports none rather than a fabricated figure.
```

## The save buffer in G_DoSaveGame (DOOM-0421)

```c
    // Use a dedicated heap buffer. Stock linuxdoom parked the savegame inside
    // the video screen buffer (screens[1]+0x4000), but the four screens are a
    // single 256000-byte block, leaving only ~175 KiB there - smaller than
    // SAVEGAMESIZE - so a save overran the screen buffers into the heap and
    // crashed (worse on 64-bit, where the archived structs are larger). The
    // load path already uses a heap buffer via M_ReadFile; mirror it.
    // DOOM-0421: malloc'd, because P_SaveReserve grows it with realloc.
```
