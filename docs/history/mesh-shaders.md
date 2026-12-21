# Raster mesh shaders — comment history

Genre: record

Cases and measurements behind rules in the comments of
`linuxdoom-1.10/shaders/mesh.frag`. Nothing here is a rule; the code's comments
state what is true now.

## One-sided walls (DOOM-0267)

The case behind the masked mid-wall clause of `main()`'s one-sided wall test, as
the comment stood before DOOM-0773 moved it here, verbatim.

```glsl
    // This includes MASKED mid-walls, which is the case that actually bit: E1M1's
    // line 458 is the secret room's doorway, and only sidedef 628 (the outside,
    // sector 53) carries the BROWNGRN midtexture -- sidedef 629 (inside, sector 58)
    // has none. Classic draws a two-sided midtexture PER SIDEDEF, so from inside it
    // draws nothing and the doorway is open; the mesh emitted one quad over the
    // whole 104..176 opening and showed it both ways, sealing the secret. A genuine
    // grate has a midtexture on BOTH sidedefs, so the seg walk emits TWO quads --
    // one per side, each facing its own sector -- and stays visible both ways.
```

## No directional term in the sector light (DOOM-0069)

The measurement behind `main()`'s rule that sector light has no directional term:
the clause, verbatim.

```glsl
    // An earlier Lambert key
    // light here (0.55 + 0.45*dot(N,L)) dropped down-facing ceilings to ~0.55x
    // and pushed dim ones to black, while floors sat near 0.93x (DOOM-0069);
    // faithful lighting omits it.
```
