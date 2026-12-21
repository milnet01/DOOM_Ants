# Software renderer scale and span comments — history

Genre: record

Why some comments in the software renderer (`linuxdoom-1.10/r_main.c`,
`linuxdoom-1.10/r_plane.c`, `linuxdoom-1.10/r_draw.c`) read as they do.
Nothing here is a rule; the code's comments state what is true now.

## The psprite scale in R_ExecuteSetViewSize (DOOM-0027, DOOM-0147)

The comment above `pspritescale` in `linuxdoom-1.10/r_main.c` before DOOM-0774
cut it to the rule, verbatim.

```c
    // psprite scales. The weapon sprite's coordinates (psp->sx, BASEYCENTER)
    // are authored in the 320x200 logical space, so the scale maps logical->view
    // and must divide by ORIGWIDTH, not the physical SCREENWIDTH (DOOM-0027).
    // Dividing by SCREENWIDTH (640) halved the scale to FRACUNIT, which shrank
    // the gun and left its anchor mid-screen instead of at the view bottom.
    // DOOM-0147: use the non-wide view width so a wider FOV does NOT enlarge the
    // gun -- it keeps its authentic 4:3 size (== viewwidth at 4:3).
```

## The light-table width in R_InitLightTables (DOOM-0227)

The comment above the `zlight` scale in `linuxdoom-1.10/r_main.c` before
DOOM-0774 cut it to the rule, verbatim.

```c
	    // DOOM-0227: the 4:3 width, not SCREENWIDTH. The world is projected
	    // with the 4:3-equivalent half-width (centerxfrac_nonwide), so a
	    // table built from the wide one darkened floors and ceilings with
	    // distance at a different rate than walls on a wide display. At 4:3
	    // the two are the same number.
```

## The span guard in R_MapPlane (DOOM-0055, DOOM-0382)

The comment above the `RenderSpanValid` call in `linuxdoom-1.10/r_plane.c`
before DOOM-0774 cut it to the rule, verbatim.

```c
    // A view-size / visplane inconsistency at hi-res windowed screen sizes can
    // hand this an inverted or out-of-range span (DOOM-0055). The RANGECHECK
    // build aborts on it (I_Error -> the "game just closed" crash); a release
    // build would index screens[0] out of bounds. Skip the bad span instead:
    // no crash, no out-of-bounds write. A skipped span is the existing floor
    // smear, not a new symptom. Root cause (the visplane span open/close logic)
    // is tracked under DOOM-0055 and fixed separately; this is the safety guard.
    //
    // DOOM-0382: the test moved to render_bounds.h, which has its own tests and
    // corrects the row bound from > to >= -- the old form admitted
    // y == viewheight, one row past the last valid one.
```

## The dropped frac/fracstep in R_DrawFuzzColumn

The comment in `linuxdoom-1.10/r_draw.c` before DOOM-0774 cut it to the rule,
verbatim.

```c
    // The fuzz effect samples the FRAMEBUFFER, never the source column, so the
    // texture-coordinate walk the other column drawers keep here would be dead
    // stores: id's original `fracstep`/`frac` pair was computed and stepped and
    // never read. Dropped rather than kept for symmetry -- gcc -Wall flagged it.
```
