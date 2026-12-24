<!-- ants-spec-format: 1 -->
# DOOM-0539 — Draw Ultra's pickups as real Blender models, with lights placed inside them

**Status:** accepted (2026-11-02).
**Kind:** feature.
**Source:** ROADMAP DOOM-0539 (user request 2026-11-02).
**Pairs with:** DOOM-0112 (glowing collectibles), DOOM-0482 (pickup light reach).
**Blocked by:** DOOM-0178 for `_emis.png` in the traced denoised view: that view does not read an
HD emissive map, so a model's glowing parts cannot show there until it does. The lights of B4 do
not wait.

**Layman:** Health, armour, ammo, keys and power-ups stop being flat pictures and become real 3D
objects, and their glow comes from an exact spot inside each one. They are only for show: picking
them up and walking past them work as they always have.

## 1. Goal

In both of Ultra's views, every pickup is drawn as a real model built in Blender, lit by the scene,
and casting its own light from points set inside the model. Nothing about play changes.

## 2. Where this sits

`RB_BuildSprites` in `r_mesh.c` fills the vertex buffer its caller passes. `sprite_quad` writes six
`rb_vertex_t` per Thing. The rasterised view draws `g.spriteVbuf` through `mesh.frag` and its torch
shadow pass (`shadow.frag`). Where the GPU can trace, it calls it into `g.sprWorldCpu`, which feeds
the emitters, and copies that set into `g.spriteVbuf` when it fits (DOOM-0680); otherwise it calls it
into `g.spriteVbuf` directly. The traced view calls it into `g.sprWorldCpu`, copies
that to `g.sprWorldBuf`, and builds its sprite BLAS from the copy (DOOM-0569). So a triangle added
there reaches both views.

Sprite light has one route. `BuildDynamicEmitters` in `r_vulkan.cpp` walks `g.sprWorldCpu`'s
triangles, and those flagged `RB_MESH_EMISSIVE` become emitters, with colour from `g.matEmissive`
per material. The rasterised view's point lights derive from the same list. Shadow rays skip the
sprite BLAS: it is instanced with mask `0x02`, and they cull to `0x01`.

There is no model loader. `rb_vertex_t` flags name a billboard (`RB_MESH_SPRITE`), and a sprite's
material is paletted: `mesh.frag` sets `worldSurf` false for sprites, and `materials.csv` resolves
only wall and flat names (`ResolveDoomName`).

## 3. Scope decisions

- **Real models, not pre-rendered sprites.** User, 2026-11-02: new models for all the pickups, so
  that light sources can be set accurately within them.
- **Ultra only; Solid keeps its sprites.** Follows from `CLAUDE.md` § Render tiers: Solid enhances
  DOOM's art and Ultra substitutes for it, and a model is substituted art. Classic is untouched.
- **Every pickup sprite, in both IWADs.** The set is every sprite whose `mobjinfo` carries
  `MF_SPECIAL`, listed in §5. Monsters stay out (DOOM-0080).
- **And the decorations listed in §5** (DOOM-0620). User, 2026-11-15: "Can we also get the rest of
  the props in E1M1 created in 3D please". Everything below holds for them as for a pickup.
- **Show only.** A model never blocks anything: no game code reads it. It stays inside the space
  the sprite occupied, per INV-3.

## 4. Design

### 4.1 Authoring

One builder per model in `/mnt/Games/3D Engine Assets/Blender Scripts/pickups/`, sharing a
`lib/pickupbake.py`. A copy of each `.blend` goes to `Models/Props/Pickups/`. The script writes the
game's files to `assets/ultra/models/`:

- `<SPR>.dmdl`, the mesh and lights (§4.2);
- `<SPR>_alb.png`, `_nrm.png`, `_emis.png`, an atlas on the model's UVs.

A Blender empty named `light_<anything>` is a light. Its custom properties `rgb` and `reach` give
its colour and range. The model's origin is the Thing's floor point. One Blender unit is one map
unit. A lighting artist therefore places a light by moving an empty.

### 4.2 The file

Little-endian, written by the exporter and read by a new `rb_model.h`, header-only so a test reaches
it without the engine.

```
char     magic[4]   "DMDL"
uint32   version    1
uint32   numVerts   3..RB_MODEL_MAX_VERTS, a multiple of 3
uint32   numLights  0..RB_MODEL_MAX_LIGHTS
float    verts[numVerts][8]    x y z, nx ny nz, u v; three per triangle, no index list
float    lights[numLights][7]  x y z, r g b, reach
```

`RB_MODEL_MAX_VERTS` is 900, so 300 triangles. `RB_MODEL_MAX_LIGHTS` is 4. `u v` run 0..1 across
the atlas, with v 0 at the PNG's top row. The reader also refuses a value out of its range: a
position past `RB_MODEL_MAX_EXTENT` on any axis, a normal not within 0.9..1.1 of unit length, `u v`
outside 0..1, a light channel below 0 or over `RB_MODEL_MAX_LIGHT_RGB`, a reach below 0 or over
`RB_MODEL_MAX_REACH` (DOOM-0547). A reach of 0 is a room light with no cut-off (§4.4).

### 4.3 Drawing

`assets/ultra/models.csv` lists `sprite,file`. A third word, `bubbles`, on a sprite's first row sets
`RB_FLAG_BUBBLES` on its `ctrl[]` row: both views then draw rising bubbles where its glow map is lit
(`shaders/formulas/bubbles.glsl`, DOOM-0619). `RB_BuildSprites` gets one more branch: under
`RB_RT3D`, a Thing whose current sprite has a loaded model emits that model's triangles,
placed at the Thing and turned by a fixed angle, in place of `sprite_quad`. The angle comes from
where the map placed the Thing (`thing_hash`), so a shot barrel does not turn as it slides; a monster's
drop has no such place and uses where it lies. A sprite may be named on up to four rows of
`models.csv` (`RB_MODEL_VARIANTS`): each row is a variant, the same hash picks one per Thing, and
all of them read the sprite's one set of maps (DOOM-0641).
Each `u v` is multiplied by the first lump's width and height, because the shaders divide a vertex's
UV by its material's texture size (`mesh.frag`, `hdBaseUV`). All of a sprite's animation frames
share one model, and a Thing whose state changes to a sprite with no model draws that sprite: a
shot barrel turns from `BAR1` to `BEXP`, so its explosion stays DOOM's. Sector light sets `light`;
`FF_FULLBRIGHT` does not, so a lamp's model is shaded and its glow is its `_emis.png`.

These vertices carry `RB_MESH_SPRITE | RB_MESH_MODEL`, a new flag at `0x400`, without
`RB_MESH_EMISSIVE`, and `texnum` the sprite's first lump, so the existing id arithmetic holds.
`mesh.frag` and `pathtrace.comp` treat `RB_MESH_MODEL` as a world surface in three ways: HD maps
apply, palette index 0 does not discard, and the sprite-only alpha test does not run. `shadow.frag`
skips its palette test for the flag too. In all else the model stays a sprite in both views: no
filth, no paletted self-glow (`addEmis`), and SSAO ignores it. So the rasterised view lights it with
sector light and the torch, without point lights or baked bounce, which find their subsector through
`triSs` by primitive.

`ctrl[]` already has a row for every sprite id, and `EnsureHdMaterials` fills the model's row from
`models.csv`, with `RB_FLAG_NO_DETILE`, because de-tiling would scramble an atlas. The row is not a
hero. Its paths are `models/<SPR>_<suffix>.png`, a new branch beside the hero and derived ones.
`primaryHitSurface` reads `ctrl[]` on every hit today and must change: a sprite hit without the flag
ignores its row, because a far Thing's quad (§4.5) can carry the lump holding the model's row. A
model whose albedo is missing or over budget (§5) counts as not loaded, and its Thing draws as its
sprite.

### 4.4 Lights

For each light, the Thing emits one small triangle (2 map units across) at the light's position,
flagged `RB_MESH_EMISSIVE | RB_MESH_MODEL`, carrying its colour in `nx ny nz` and its reach in
`vtexoff`, so `rb_vertex_t` keeps the 18-float layout the shaders read. The triangle has no
`RB_MESH_SPRITE`, and `mesh.frag`, `shadow.frag` and `spriteCandidateOpaque` reject it, so it is never
drawn or traced as a surface. `BuildDynamicEmitters` reads colour and reach from these instead of
`g.matEmissive`, so the traced view's emitters and the rasterised view's point lights both come from
them. Reach limits the point lights alone (`g.frameDynReach`); the traced view's emitters have none.
A reach of 0 sets no limit, as a lamp sprite's light has none: a lamp's or candelabra's light joins
the room's shared sum below, so the room stays as bright as the sprite left it.
`BuildDynamicEmitters` stores such a light's reach as `-RASTER_LAMP_POOL_REACH`, which adds the
close pool every lamp has (DOOM-0170 section 4.1, DOOM-0645).
`rgb` is the light's linear colour. The traced record multiplies it by `kModelLightTraceGain`, because
a traced emitter's power scales with its area. `kSpriteEmitBoost` does not apply. `mesh.frag` uses a
record's colour alone, normalised by its largest channel, so the gain does not reach the rasterised
view. There, a light with a reach rolls off on its own instead of in the room's shared sum, which the
room's other lights already fill. That holds in Solid too, where a pickup sprite's light has a reach
(user, 2026-11-04: Solid gets the pickup light pools).
Shadow rays skip the sprite BLAS (§2), so a model's shell does not shadow its own light (INV-5) and
casts no traced shadow. Glow shown on the model itself comes from `_emis.png`.

### 4.5 Distance and budget

At most 12000 model triangles per frame, nearest Things first. Beyond that budget, or beyond 1024
map units, a Thing draws as its sprite. That quad carries `RB_MESH_HASMODEL`, a new flag at `0x800`:
it keeps its self-glow, and `BuildDynamicEmitters` skips it. The model's lights stay either way, so
the room's light does not change with distance.

The swap is a fade, not a pop (DOOM-0631). Over the last 160 map units before the cutoff, or the
cutoff's last quarter when the budget has pulled it nearer, the Thing draws both its model and its
sprite. `RB_ModelFadeLevel` gives the model's share of the pixels, the vertex flags carry it
(`RB_MESH_FADE_*`), and `modelFadeKeeps` in `shaders/formulas/model_fade.glsl` shares the pixels
between the two with an ordered dither in both views. Only the model casts the torch's shadow while
both draw. When the budget moves the cutoff, a Thing's share can still jump.

## 5. Data & resources

Pickup sprites, from the game's own table, so an inventory test can compare (INV-2):

`AMMO ARM1 ARM2 BFUG BKEY BON1 BON2 BPAK BROK BSKU CELL CELP CLIP CSAW LAUN MEDI MEGA MGUN PINS PINV
PLAS PMAP PSTR PVIS RKEY ROCK RSKU SBOX SGN2 SHEL SHOT SOUL STIM SUIT YKEY YSKU`

Decorations (DOOM-0620), none of them `MF_SPECIAL`: `BAR1` (barrel), `COLU` (floor lamp), `ELEC`
(tall tech column), `CBRA` (candelabra), `CAND` (candle, DOOM-0644).

Each of a model's three maps is at most 512x512: 1.33 MB of video memory with mips (`mbOf` in
`EnsureHdMaterials`), so 4 MB per model, inside `kHdBudgetMB`'s accounting. A sprite with variants
gives each a 512x512 quarter of 1024x1024 maps, 16 MB for the sprite (DOOM-0641). A model's row has no
level-mesh traffic, so `rb_apply_budget` considers it last: over the ceiling, a model is the
first row turned back to paletted, and its Things draw as sprites. A level loads only the models
of sprites it can show, its Things' and the items its monsters drop when they die
(`RB_MarkLevelSprites`; `tests/model_drops_test.cpp` holds its drop table to `P_KillMobj`;
DOOM-0626). `g.spriteVertCap` and `g.sprWorldVertCap`
both grow by the 12000-triangle budget's 36000 vertices plus room for the light triangles.
`SPR_EMIT_MAX` grows from 1024 to 2048, as MAP18's 290 pickups at 4 lights pass 1024. Past it a
frame keeps the lights nearest the eye and the bounce bake the strongest (DOOM-0842). No new dependency.

## 6. Performance budget

Ultra keeps its floors in `docs/standards/performance.md`. Against the same build with `models.csv`
absent, same map, same render scale: at most 1.0 ms added to the frame in the traced view and 0.5 ms
in the rasterised view, at E1M1's start, at E2M2 `790 1472 180` and at MAP18's start, the map with
the most pickups. Each sprite light costs the traced view a shadow ray per hit (`pt_common.glsl`), so
if lights cause a miss, models carry fewer. If triangles cause it, build step B5 moves models to one
BLAS per model plus TLAS instances.

## 7. Build order

- **B1** `rb_model.h` and its test; the exporter and one model, `BON1`. Check: `make test`; the file
  loads.
- **B2** Drawing in the rasterised view (§4.3). Check: E1M1 capture shows the model; Solid unchanged.
- **B3** Traced view, surfaces only. Check: `-rtverify` passes; the model is hit and lit.
- **B4** Lights (§4.4). Check: the floor under `BON1` takes its colour in both views.
- **B5** Budget and distance (§4.5); measure §6.
- **B6** The other sprites, in batches the user sees between.

## 8. Invariants

- **INV-1** — Play is untouched: no game-logic file reads a model. *Test:*
  `grep -il rb_model linuxdoom-1.10/p_*.c` → no output. *Breaks when:* a model's size reaches a blocking or pickup check.
- **INV-2** — Every pickup sprite has a model once B6 is done, and the list stays complete. *Test:*
  `tests/pickup_models_test.cpp` compares `models.csv` against `MF_SPECIAL` in `info.c`, and holds
  §5's decorations in a table of their own. *Breaks
  when:* a sprite in §5 has no row, or a new `MF_SPECIAL` entry lands without one.
- **INV-3** — A model stays inside the sprite's space: its footprint within the larger of the Thing's
  `radius` and half the sprite's width, its top within 1.25 times the sprite's top offset
  (`spritetopoffset`, at its highest frame). User, 2026-11-02: a weapon may be as wide as its picture,
  so it stays the size players know. The player can never see a part stand in their way that the sprite
  did not fill. *Test:*
  `tests/pickup_models_test.cpp` reads each `.dmdl`'s bounds against a table of those widths and offsets
  held in the test, copied from the IWADs, because a test takes no WAD (`docs/standards/testing.md`).
  A decoration's row also holds its radius, which the test checks against `info.c`.
  *Breaks when:* a builder scales a model past those bounds.
- **INV-4** — A malformed `.dmdl` is refused and that sprite draws as its sprite; it never crashes or
  reads out of bounds. Assets are read from a user-settable folder (`DOOMASSETDIR`), so this crosses
  a trust boundary. *Test:* `tests/rb_model_test.cpp`: bad magic, wrong version, counts over the
  caps, a vertex count not a multiple of 3, a truncated body, NaN or infinite coordinates, and
  each field out of its §4.2 range. *Breaks when:* a count is trusted before the size is checked, or
  a finite value near `FLT_MAX` reaches the vertex buffer or the emitter weights.
- **INV-5** — A light inside a model lights the room: its own shell does not block it. *Test:* a B4
  capture of `BON1` in a dark sector, Ultra traced and rasterised, with its `.dmdl` and with a copy holding
  `numLights` 0, floor mean compared against a same-build control. *Breaks when:* the sprite BLAS
  joins the shadow rays' cull mask, or a light's triangle stops reaching the emitter list.
- **INV-6** — Solid and Classic are unchanged. *Test:* `scripts/ab_capture.sh` at E1M1 against the
  commit before B2, plus a same-build control, in `renderer 2` and in Classic: signal within noise.
  *Breaks when:* the model branch is not gated on `RB_RT3D`.
- **INV-7** — With no `models.csv`, Ultra draws sprites as it does today. *Test:* the same capture
  with `DOOMASSETDIR` holding no `models.csv`, in Ultra's rasterised view. *Breaks when:* the sprite
  path comes to depend on a loaded model.
- **INV-8** — A pickup's light does not change as the player walks away. *Test:* emitter count printed
  by the existing `BuildDynamicEmitters` diagnostic, near and past 1024 units from the same pickup:
  equal. *Breaks when:* a light is tied to the model being drawn.
- **INV-9** — The frame budget in §6 holds. *Test:* `-frameledger` on both arms as §6 sets them,
  medians compared. *Breaks when:* the budget or the distance cap is lifted.

## 9. Alternatives considered (and rejected)

- **Render each model to sprite frames.** No engine work, but a flat card has no inside, so it cannot
  give the accurate light positions the user asked for, and it stays flat from every angle.
- **glTF through a vendored parser.** A standard format, but a parser and a dependency to serve fields
  this project does not use. The exporter is the only writer, so a small fixed format is shorter.
- **One BLAS per model from the start.** Cheaper per frame in the trace, but it needs per-instance
  material and vertex lookup in the hit path. Kept as the fallback in §6, on measurement.
- **Solid too.** Rejected by the tier rule in §3.

## 10. Open questions

- Should pickups turn slowly? They stand still as designed, because the sprites do. It is one line to
  add if the user wants it after seeing B2.
- Powerups' sprite frames pulse. Whether `_emis.png` should pulse with `thing->frame` is left to the
  B4 look.

## 11. What checks this

| Rule | What catches a breach |
|------|----------------------|
| INV-1 | **nothing** automatic — the grep by hand at B6 |
| INV-2 | `tests/pickup_models_test.cpp` |
| INV-3 | `tests/pickup_models_test.cpp` |
| INV-4 | `tests/rb_model_test.cpp` |
| INV-5 | **nothing** automatic — a capture at B4; re-run by hand |
| INV-6 | **nothing** automatic — `scripts/ab_capture.sh` by hand at B2 and B6 |
| INV-7 | **nothing** automatic — a capture by hand at B2 |
| INV-8 | **nothing** automatic — the emitter diagnostic by hand at B5 |
| INV-9 | **nothing** automatic — `-frameledger` by hand at B5 and B6 |

## 12. Cross-doc impact

`docs/standards/assets.md` gains the models folder and its licence, decorations included. `assets/ultra/LICENSES` gains each
model's PNGs, path by path. `CHANGELOG.md` on shipping. DOOM-0080's body points here for the file format.

## 13. Cold-eyes loop log

Rows live in `../reviews/DOOM-0539-pickup-models-loop-log.md`.
