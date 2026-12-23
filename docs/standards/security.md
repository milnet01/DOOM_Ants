# Security & Untrusted Input Standard

Genre: standard

<!-- OWNED-HERE security.md — DOOM_Ants's own house rule (CLAUDE.md § House rules), read instead of the global security.md; decided 2026-09-28 (DOOM-0468) -->

DOOM loads data made by other people — WAD files, mods, network peers. The
original 1997 code assumed that data was local and trusted, so many of its
parsers read first and ask questions never. On a modern machine, downloading a
PWAD off the internet is normal, so **that data is untrusted** and every parser
that touches it is a trust boundary.

This is the umbrella theme tracked as **DOOM-0093**; the 2026-07-23 hardening
pass (DOOM-0212…0220) is the worked example.

## The trust boundaries

Untrusted bytes enter the engine at these points. Anything reading them must
validate before it trusts:

| Input | Where it's parsed | The risk |
|-------|-------------------|----------|
| WAD directory & lumps | `w_wad.c` | lump count / offsets / lengths drive reads and allocations |
| Patch graphics (pictures in a WAD) | `W_PatchLumpOk` / `W_PatchOk` in `w_wad.c`, over `PatchLumpValid` in `patch_bounds.h` | a patch's own column offsets and post lengths say where a reader reads; every reader asks the verdict first (DOOM-0432) |
| In-WAD music (MUS→MIDI) | `mus2mid.c` | a header can over-declare its own size and read past the lump |
| Netgame packets | `i_net.c`, `d_net.c` | packet fields (`numtics`, `player`) index fixed arrays |
| Command line & `@response` files | `d_main.c`, `d_iwad.c` | arg counts, `-warp` operands, response-file tokens |
| User config `~/.doomrc` | `m_misc.c`, `m_menu.c`, `m_menu_video.c` | out-of-range values index name/option arrays |
| Save games (`.dsg`) | `p_saveg.c` | serialized state read back into structs |
| Map lumps (vertexes, segs, sectors, sides, lines, nodes, blockmap, reject) | the `P_Load*` functions in `p_setup.c` | every cross-reference index is read from the WAD and indexes another lump's array (`P_WadIndex` refuses the map on a bad one); counts size allocations; BLOCKMAP dimensions say how far the reader walks (DOOM-0254) |
| Packed HD art (`ultra.hdpack`, under `DOOMASSETDIR`) | `RB_HdPackParse` in `rb_hdpack.h` | entry, level and name counts size allocations, and level offsets say where the loader reads; a level's unpacked size is computed, never read from the file, and an LZ4 level is unpacked into exactly that much room (DOOM-0632) |
| HD pictures (PNGs under `DOOMASSETDIR`) | `rb_image_load_capped` in `rb_image.c` | the header's width and height say how much the decoder allocates; a picture over the caller's edge limit (`kHdSourceMaxEdge`) is refused before decoding, and a budget set from the header refuses any larger allocation (DOOM-0755) |
| HD material table (`materials.csv`, under `DOOMASSETDIR`) | `rb_read_csv_line` and `rb_parse_material_line` in `rb_materials.h` | fields are copied into fixed buffers; a line or field too long for its buffer, a wrong column count, or an unknown source or flag refuses the row, never truncates it (DOOM-0410) |
| Pickup models (`models.csv` and its `.dmdl` files, under `DOOMASSETDIR`) | `RB_ModelCsvLine` and `RB_ModelParse` in `rb_model.h` | a row's file path is copied into a fixed buffer and refused if it does not fit; a model's counts are capped before they size anything, the file size must then match exactly, and every float must be finite and in its range (DOOM-0539) |
| Wall relief (`relief.csv`, under `DOOMASSETDIR`) | `RB_ReliefParseLine` in `wall_relief.h`, `RB_LoadWallRelief` in `r_mesh.c` | the rectangles say how many faces a wall builds; every number is range-checked, a file over `RELIEF_MAX_ROWS` rows is refused, a texture over `RB_RELIEF_MAX_RECTS` rectangles stays flat, and `RB_RELIEF_MAX_CELLS` and `RB_RELIEF_MAX_LEVEL_VERTS` cap the faces per wall and per level (DOOM-0541) |

## The rule

**Bound every value that came from untrusted data before you use it.** In
practice:

- **Never trust a self-declared size.** Bound a header's length against the
  *actual* buffer size, not the number the header claims (the `mus2mid` fix:
  thread the real lump length in, clamp to `min`).
- **Bound every index to its array** before indexing (`netconsole` against
  `MAXPLAYERS`, `numtics` against `BACKUPTICS`, config values to their table
  range).
- **Check return values** of `read`/`fread`/`ftell` and allocations — a short
  read or a failed `ftell` must not become a wild size.
- **Use `snprintf`**, not `sprintf`, for anything interpolating outside data
  (env vars, paths).

Repairing missing checks in the 1997 code is **in scope** — it is the same kind
of modernisation as fixing 64-bit integer sizes, not a rewrite. Match the
surrounding style, and reference the trust boundary in a comment so the check
reads as deliberate.

## GPU path

Untrusted counts and IDs that reach the Vulkan path tracer (emitter counts,
bindless texture IDs, subsector indices) must be bounded **host-side** before
they go into a push-constant or buffer — the shader trusts what the host hands
it. The RT path additionally carries the `-rtverify` self-test (see the renderer
standard) as a correctness guard.

## When you find a hole

1. **Roadmap it** as `Kind: security` (or `audit-fix`) so it is tracked, even if
   you fix it immediately.
2. **Add a regression test** proving the crafted input is now rejected, not
   read out of bounds (see the testing standard).
3. **Log false positives.** A finding you verify is *not* a bug gets recorded
   (`.ants_review_falsepos.jsonl` / `audit_falsepos_log`) with the reason, so the
   next audit doesn't re-raise it.

Netgame is opt-in peer-to-peer, not a listening service — but a malicious or
spoofed peer is still untrusted, so its packets get the same treatment.
