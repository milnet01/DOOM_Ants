# Dependencies Standard

Genre: standard

<!-- OWNED-HERE dependencies.md — DOOM_Ants's own house rule (CLAUDE.md § House rules), read instead of the global dependencies.md; decided 2026-09-28 (DOOM-0468) -->

Dependencies stay **current**. The default, always, is the latest stable
version — for new features *and* for security. A stale dependency is a bug
waiting to happen; an unpatched one is a security hole. Newer by default, and
you don't need a feature reason to bump — keeping up *is* the reason.

"Dependency" is broad: linked libraries (SDL2, Vulkan…), build tools (gcc,
g++, glslc, mold…), language runtimes/dialects, the CI workflow's pinned actions
and runner image, and the staged-library snapshot the Windows cross-build
carries. The main loci are enumerated under "Where this project's dependencies
live" below; the end-user *runtime* libraries have their canonical list in
`docs/RELEASE_README.txt`.

## The only exception

Hold an older version **only** when the latest one *explicitly breaks* a
feature and there is no reasonable way to move forward on the new version. A
hold is a last resort, never a default. "Haven't got round to bumping" is not
a hold — it's debt.

When you genuinely must hold, all three of these are mandatory:

1. **Pin it at the build site** (the Makefile, CI workflow, or staged prefix)
   with an inline comment naming the constraint, so the pin reads as
   *deliberate*, not neglected.
2. **Log it in the Version Exception Ledger below.** Not optional. An
   undocumented hold is indistinguishable from rot six months later.
3. **Name the first version that breaks us** — the re-test anchor. The Version
   Exception Ledger below defines how it's used (re-test when a newer version
   ships; drop the hold once it's fixed), so the rule isn't restated here.

A hold is **temporary by definition** — you expect some future version to fix
it. A constraint that will *never* be re-tested away — legacy code that needs an
old dialect, or a minimum version the code requires — is not a hold: record it
under **Permanent constraints** below, not in the ledger. When you're unsure
whether a newer version could ever clear the break, file it as a re-testable
hold — err toward re-testing.

## Version Exception Ledger

Temporary, re-testable holds live here — cases where a *future* version is
expected to fix the breakage. When a newer-than-broken version ships, re-test
the named feature; if it passes, bump it, delete the row, and say so in the
commit. If it still breaks, update "First broken version" to the newest version
you confirmed broken (so the next re-test starts above it). A row exists only
while the hold is active — resolving it means deleting the row, so there is no
separate status to track, and "First broken version" is the sole re-test anchor.

| Dependency | Held at | First broken version | What breaks (feature → symptom) | Recorded (ISO date) |
|------------|---------|-----------------------|----------------------------------|---------------------|
| SDL2 (Windows download) | 2.32.10 | SDL3 3.4.22, through sdl2-compat 2.32.76 | Closing the game on Windows → a crash in some runs, with sound on or off; SDL2 has none. Figures: DOOM-0261 | 2026-12-31 |
| SDL2_mixer | 2.8.2 | SDL3_mixer 3.2.6 | Music on Windows → SDL3_mixer dropped Windows' own MIDI player, and its official Windows build has no FluidSynth, so the zip would play no music without extra files. DOOM-0708 would clear this | 2026-12-31 |

The two rows move together: the engine's own code changes to SDL3 only when both clear.
The Linux download already runs on SDL3, through sdl2-compat.

A filled row looks like:

```
| libfoo | 2.3.1 | 2.4.0 | Ultra HD upscaler → libfoo 2.4 dropped the foo_scale() entry point the path calls, link fails | 2026-08-01 |
```

Re-test the moment a libfoo newer than 2.4.0 ships; delete the row once it works
again.

## Permanent constraints (not holds)

These version constraints are **not** temporary holds and do **not** go in the
ledger, because no version bump resolves them. Record them here so nobody
"downgrades to comply" or wastes a re-test on them. The two in this project
freeze opposite directions:

- a **cap** — never go *above* version X (a newer version breaks code that would
  have to be rewritten to move); and
- a **floor** — never drop *below* version X (the code requires at least X).

(A pin made purely for reproducibility — freeze at *exactly* version X, with
nothing broken — is the same kind of permanent, non-re-testable constraint;
record it here too, with its reason. This project has none today.)

Which direction each is matters, so it's named per entry:

- **Cap — C engine `-std=gnu11`** (the Makefile's `CSTD`). The 1997 engine's
  action-function table in `info.c` uses K&R empty `()` = *unspecified args*.
  C23 — which recent gcc selects by default, so the `-std=gnu11` pin is what
  keeps the engine on the old rules — makes empty `()` mean *no args* and rejects
  the table's function-pointer assignments, so the C engine won't compile under
  it. Clearing it means rewriting `info.c`'s idiom, not waiting for a newer gcc,
  so there is nothing to re-test.
- **Floor — shader target `--target-env=vulkan1.2`** (the Makefile's `glslc` rule). The
  *minimum* SPIR-V/Vulkan level `pathtrace.comp` needs (`VK_KHR_ray_query` +
  `buffer_reference` want SPIR-V 1.5). A newer target env is acceptable; older is
  not — a lower bound we require, not a version we're stuck under.

## Where this project's dependencies live

There is no package-manager lockfile — this is a Makefile C/C++ project on
system libraries. The dependency surface is (the legacy `sndserv/` sound-server
sub-Makefile is not built by CI or the default `make`, so it's out of scope):

- **Linked libraries**, resolved by `pkg-config` at build time: SDL2, SDL2_mixer,
  and the Vulkan loader (the Makefile's `SDL_LIBS` and `VULKAN_LIBS`; Vulkan falls
  back to `-lvulkan` if pkg-config lacks it). Kept current automatically by the rolling
  distro (openSUSE Tumbleweed) — so "check for updates" here means a system
  update, and the pins to watch are ours, not theirs.
- **Runtime libraries (music):** SDL2_mixer renders the in-WAD music through
  **FluidSynth** + a General-MIDI soundfont — a shared-library dependency
  SDL2_mixer pulls in, not something the engine links itself (see
  docs/specs/DOOM-0016-music.md). These plus the full end-user runtime set are
  the canonical list in `docs/RELEASE_README.txt` (its "What you need" section);
  keep that list current
  with the rest.
- **Build tools:** gcc, g++, `glslc` (shaderc), `xxd`, `mold` (optional faster
  linker), `pkg-config`, `make`.
- **Language dialects:** C engine `-std=gnu11` (a frozen dialect — see Permanent
  constraints); C++ renderer back-end `-std=c++23` (the Makefile's `CXXSTD`, bumped from
  C++17 on 2026-07-03 per this rule — no caller changes needed; native build +
  unit tests green). The back-end tracks the latest C++ standard, so it moves
  forward on a sweep whenever a newer one lands, using current idioms.
- **Windows cross-build:** `mingw64-cross-gcc`/`-c++` (the Makefile's `windows` target) plus
  SDL2 / SDL2_mixer / Vulkan dev libs staged under `../mingw-deps/prefix`
  (`WIN_PREFIX`). The staged versions and their SHA-256 hashes are pinned in the
  variables at the top of `packaging/mingw-deps.sh`, the single source of truth — a *manual
  snapshot*, the one place a version can silently go stale, so it gets the closest
  watch on the sweep.
- **CI (GitHub Actions):** `.github/workflows/build.yml` pins the action
  `actions/checkout` **by commit SHA**, with the release it corresponds to in a
  trailing comment (today `3d3c42e5…` / `# v7.0.1`), and runs on a pinned
  `ubuntu-NN.NN` runner image. The SHA pin landed 2026-09-01: a tag can be
  repointed at any commit, so pinning by tag trusts whoever can move it. Its Linux
  build-deps are the single-source-of-truth apt list `packaging/ci-deps.txt`
  (`build-essential`, `libsdl2-dev`, `libsdl2-mixer-dev`, `libvulkan-dev`,
  `glslc`, `xxd`), shared with the local mirror
  `packaging/ci-local.sh`. Two
  version pins here are ours to keep current: the `actions/checkout` SHA (bump
  the SHA **and** its version comment together — a stale comment beside a live
  SHA is worse than neither), and the runner image in `runs-on:`.
  `packaging/ci-local.sh` reads its container image from `runs-on:`, so the two
  cannot drift. It refuses to run if the jobs name different runners or a
  floating one such as `ubuntu-latest`.
- **Release packaging (AppImage):** `packaging/build-appimage.sh` (driven by
  `packaging/release.sh`) builds and bundles the runtime libs, and fetches `linuxdeploy`, `appimagetool` and
  `type2-runtime`, each pinned to a release tag with a recorded sha256 (the
  `LINUXDEPLOY_TAG`, `APPIMAGETOOL_TAG` and `RUNTIME_TAG` assignments in
  build-appimage.sh; DOOM-0259). They are downloaded and then executed, so these
  ARE pins a sweep must check and bump. So are the `SDL3_VER`, `SDL2COMPAT_VER`,
  `SDL2_MIXER_VER`, `FLUIDSYNTH_VER`, `GCEM_VER` (the commit that FluidSynth release
  names) and `VULKAN_VER` sources beside them, which
  `packaging/appimage-libs.sh` builds in an Ubuntu container. To bump one: change it, run the script, and
  verify the sha256 it prints against the upstream release page before
  committing it. The other bundled libs are that Ubuntu release's own
  (`packaging/appimage-floor.sh`).
- `linuxdoom-1.10/stb_image.h` v2.34 (PNG decoder for the HD materials, DOOM-0042),
  `stb_image_write.h` v1.19 (PNG writer for screenshots, DOOM-0202) and
  `stb_truetype.h` v1.28 (glyph rasterizer for the menu text, DOOM-0206) — vendored
  public-domain single headers, copied unchanged from `github.com/nothings/stb` at commit
  `21866938dc8288aec83f31bb02e655a0d3847cd7` (2026-12-11; the repository tags no
  releases). No link dependency. SHA-256 of `stb_image.h`
  `dfc2aadda6295f67f677587773f25e5bf8c8ad427ed0db7c518525c91e72e020`, of
  `stb_image_write.h` `5d89edc8bffd848f3e138b2a1dbec67aadbed591894bde16ade7c83dc233af9b`,
  of `stb_truetype.h` `428cfe93520f2aed5e413a220b0db5bba5b17e2ebe5a64e4a8efa9eeeb67ec5f`.
  Bump on the dependency sweep.
- `linuxdoom-1.10/bc7enc.cpp` and `bc7enc.h` — vendored BC7 block encoder for the HD art
  baker (`hdpack`, DOOM-0632), copied unchanged from `github.com/richgel999/bc7enc_rdo` at
  commit `b9438627eef73a1157e84201b6fa6eb2ffd6d9f0` (2026-07-31; the repository tags no
  releases). MIT or public domain, the taker's choice; the licence text is at the end of
  `bc7enc.cpp`. SHA-256 of `bc7enc.cpp`
  `b90444a091530a13c61fa6375583fcc9bc9ca47e474fd71f818876de68c1b581`, of `bc7enc.h`
  `f40f4a956ed6a8845b7909e83831de09512424408b32ca29551bf49aee2fecf6`. Built into the baker
  only, never the game. Re-check upstream on the dependency sweep.
- `linuxdoom-1.10/lz4.c`, `lz4.h`, `lz4hc.c` and `lz4hc.h` — vendored LZ4, copied unchanged
  from `lib/` of `github.com/lz4/lz4` at release `v1.11.1` (2026-11-10), for the packed HD
  art (DOOM-0632). `lz4.c` is built into the game, the baker and `hd_pack_test`; `lz4hc.c`
  into the baker only. BSD 2-Clause; each file carries the notice, and a shipped binary must
  too: `packaging/ultra-art.sh` puts it in both downloads as `LICENSE-LZ4.txt`. SHA-256 of `lz4.c`
  `2e58f124f1032f15aecc99772b7de624c4289245729fa5403506f00b06a54937`, of `lz4.h`
  `c204caad0638a12c9ce80831094ec8fffb34aa57e74307067b08fc9452fc2611`, of `lz4hc.c`
  `44344dc172a6b8f6e4b915d0e792f32911b966d1df1d39731674327ffaec40f3`, of `lz4hc.h`
  `8b55bd835048b399ab451dad77d40227fcbcce5d2db7b622a79d92f36dc563e1`. Bump on the
  dependency sweep.
- `linuxdoom-1.10/frameledger.h` — vendored run-file writer (DOOM-0502), copied
  unchanged from frameledger v0.9.0. Its release archive holds the analyser too:
  `https://github.com/milnet01/frameledger/releases/download/v0.9.0/frameledger-v0.9.0.zip`,
  SHA-256 `e3fde3fa1f356b049534afbc08e53189049e07ee9769c2b267345468f72beee4`. Nothing
  in CI runs the analyser, so `packaging/ci-deps.txt` needs no Python for it. Bump on
  the dependency sweep.
- `scripts/requirements.txt` — numpy and Pillow for the offline art tools: the oldest
  versions they are known to run with. Nothing in the build or CI uses them. Raise them
  when the tools have been run with newer ones.
- `linuxdoom-1.10/assets/Oxanium-SemiBold.ttf` v2.000 (SemiBold weight) — bundled OFL
  font for the crisp Solid/Ultra menu text (DOOM-0206). Fetched from the canonical
  upstream `github.com/sevmeyer/oxanium` (tag `2.000`); ships with its licence at
  `linuxdoom-1.10/assets/OFL.txt`. Embedded into the binary as `oxanium_ttf[]`
  (`linuxdoom-1.10/assets/Oxanium-SemiBold.ttf.h`, generated by the Makefile's `xxd -n` step). Bump on
  the dependency sweep.
- `branding/doom-logo-source.svg` — the "DOOM" lettering behind the project wordmark,
  from Wikimedia Commons (`File:Doom – Game's logo.svg`), PD-textlogo. Not built or
  shipped; a trademark of id Software. Provenance and credit in `branding/README.md`.
  No version to track.

## Staying current (sweep posture)

Check, don't wait for a break:

- **On dep-adjacent work:** whenever you touch the Makefile or `mingw-deps/` for
  any reason, glance at the versions on the way past.
- **At the start of a release cycle:** check what's behind — `pkg-config
  --modversion <lib>`, the distro's update channel, and the upstream releases
  of the mingw-staged libraries.
- **Check the CI pins.** Every `uses: <action>@vN` in
  `.github/workflows/build.yml` is a version pin this rule governs — glance at
  them on the release-cycle sweep. GitHub deprecates the action runtime on a
  cadence, so a lagging `@vN` warns today and hard-fails later. The pinned
  `runs-on:` runner is a version pin too: move it to the newest Ubuntu runner
  GitHub offers. The local gate follows it with no edit.
- **Bump and idiom-refresh ship together.** When you move a dependency forward,
  update the code that calls it to the new version's current idioms *in the same
  change* — never bump the library and leave stale-API calls behind. Otherwise
  the cleanup never happens and the codebase rots into a museum of "compiles,
  but nobody meant it to."
- **Re-test the ledger.** Any ledger hold whose "First broken version" is now
  older than the latest available version is due a re-test — see above.
  Permanent constraints are exempt: there is nothing to re-test.

## Security

Security rides on the latest-stable default above — no separate track, and you
never wait for a feature reason to take a security patch. The one point worth
stating on its own: a known-vulnerable pinned version is itself a defect. If a
documented hold ever traps a dependency
on a version with a security advisory, that is a **priority to resolve** (find a
way forward on the patched version, or carry a local patch) — never something to
sit on because the ledger row exists.
