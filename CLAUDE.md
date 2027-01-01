# DOOM_Ants

A GPL v2 fork of id Software's original **DOOM** source (`linuxdoom-1.10`,
released 1997-12-23), being modernised in two stages:

1. **Make it run today** — compile and play the 1997 engine on modern
   64-bit Linux and Windows, swapping the legacy X11 video/sound layer for SDL2.
2. **The spin** — evolve the renderer toward true 3D with hardware
   ray/path tracing (global illumination + ray-traced shadows), dynamic and
   volumetric lighting, and a frame-rate floor (60 FPS rasterised, 30 ray
   traced) — while keeping it feeling like the
   original DOOM.

The roadmap (`ROADMAP.md`) is the source of truth for what's planned,
in progress, and shipped. Finished items graduate into `CHANGELOG.md`.

[`docs/definition-of-done.md`](docs/definition-of-done.md) says when the
project is done: the signs that make a release 1.0.0, and how to check each.

## Render tiers

The tiers are chosen in the menu. **What separates them is the ART, not the
lighting** — every tier below Classic gets the full effect set; only the source
of the textures changes. Each of Solid and Ultra has both a rasterised and a
ray-traced view (the `~` key / the menu's Ray Tracing row), so "which tier" and
"how it is traced" are independent choices.

| Tier | Art | Effects |
|---|---|---|
| **Classic** | The 1993/97 game exactly as released | None — this is the original renderer. Two concessions: widescreen, which is optional, and the Solid/Ultra menu look, drawn through SDL (DOOM-0211) |
| **Solid** | The **original** textures at their own size, with PBR / POM added on top; upscaling them is planned (DOOM-0172) | The full set — fog, lighting, shadows. Rasterised view: faked cheaply. Ray-traced view: ray traced, with cheaper methods allowed to keep the frame rate up; ray tracing is preferred |
| **Ultra** | **Replaced** with HD art | Every effect we can think of. That is the same set Solid gets: Ultra is where a new effect lands first, never the only place it lands. Rasterised view: all of them, faked cheaply. Ray-traced view: ray traced, unless a cheap fake cannot be told apart from it |

The distinction to hold on to: **Solid enhances DOOM's own art; Ultra
substitutes for it.** A player who wants the game to still *look like DOOM*
picks Solid.

Two consequences worth stating, because they are easy to get backwards:

- **Effects are not a tier ladder.** Do not gate a feature on Ultra because it is
  expensive. Build it for each view as the table says: faked cheaply in the
  rasterised view, ray traced in the ray-traced view. "Ultra-only" is correct
  only for things that need the HD art itself.
- **Performance is Solid's feature.** Solid in its rasterised view is currently
  the smoothest way to play, and that is a property worth protecting when adding
  to it.

## Repository layout

- `linuxdoom-1.10/` — the DOOM engine (the main game code; most work lands here)
- `sndserv/` — standalone sound server *(reference only)*
- `sersrc/` — serial/modem multiplayer driver *(reference only)*
- `ipx/` — IPX LAN multiplayer driver *(reference only)*
- `docs/standards/` — the house rules (read before contributing)
- `docs/specs/` — one design doc per large feature
- `LICENSE.TXT` / `README.TXT` — id Software's GPL licence and original release notes (keep verbatim)

`sndserv/`, `sersrc/` and `ipx/` are built by nothing. They are outside
`source_roots` in `.ants/project.json`, so the static-analysis sweeps do not
parse them. The findings already reported in them are recorded on DOOM-0414
and are **not** fixed. Do not fix one: nothing builds these directories, so
no finding in them can reach a player.

## House rules

These are the project's standards. Read the relevant one before working:

- **Coding** — `docs/standards/coding.md`
- **Commits** — `docs/standards/commits.md`
- **Documentation** — `docs/standards/documentation.md`
- **Roadmap format** — `docs/standards/roadmap-format.md`
- **Spec format** — `docs/standards/spec-format.md`
- **Dependencies** — `docs/standards/dependencies.md`
- **Testing** — `docs/standards/testing.md`
- **Security & untrusted input** — `docs/standards/security.md`
- **Releases** — `docs/standards/releases.md`
- **Versioning** — `docs/standards/versioning-overrides.md`, on top of the
  machine-wide versioning standard
- **Renderer & shaders** — `docs/standards/renderer.md`
- **Assets & licensing** — `docs/standards/assets.md`
- **Review & QA** — `docs/standards/review.md`
- **Performance** — `docs/standards/performance.md`

Quick summary of the load-bearing ones:

- Commit messages use `<ID>: <description>` — imperative subject, one concern per commit.
- Every actionable roadmap item carries a permanent `[DOOM-NNNN]` ID. IDs are
  append-only: never renumber, never reuse.
- Shortest correct implementation; reuse before rewriting.
- Tests live in `linuxdoom-1.10/tests/*_test.cpp` — one file, no Makefile edit.
  **`make` does not build them; only `make test` does.** So running
  `linux/<name>_test` straight after editing its source runs the *previous*
  binary and passes, which is the most convincing false green there is. Rebuild
  with `make test` before trusting a test you just changed — and before trying
  to break one on purpose to check it fires.
- A shader constant applied to a value *before* a threshold comparison is a
  division of that threshold, and no check that reads the threshold's own table
  can see it. DOOM-0331 INV-4 shipped a wall-blooming raster view that way; the
  spec's INV-4 and INV-9 amendments carry the story.
- Keep `CHANGELOG.md` and any version line in lockstep when releasing.
- `release.sh` stamps each build with the commit it came from and re-checks the
  published assets, so a release cannot ship a binary built from an earlier
  commit. The releases standard's "Cutting a release" section owns the
  procedure and what to do when an asset is wrong.
- Dependencies stay on the **latest stable** version (features *and* security).
  An older pin is a last resort — only when the newer version explicitly breaks
  a feature — and must be logged in the dependencies standard's Version
  Exception Ledger, naming the version that broke it so it can be re-tested later.

## Licence

This is a derivative of GPL-v2 DOOM, so DOOM_Ants is **GPL v2** as well.
`LICENSE.TXT` stays in place and id Software keeps its credit in the git
history and `README.TXT`.

## Game data

The source is the engine only. Running it needs a DOOM `.wad` data file
(e.g. the shareware `doom1.wad`), which is **not** in this repo for
licensing reasons.

## History

Why some of the rules above read the way they do — the dated decisions, the
wordings they replaced, and the arguments that settled them — is in
[`docs/history/claude-md.md`](docs/history/claude-md.md). Nothing there is a
rule.
