# Packaging

## The local CI gate

`ci-local.sh` runs the same gate as `.github/workflows/build.yml` — both jobs
(Linux build + unit tests + headless boot smoke, and the Windows cross-compile
syntax sweep) — from a clean `git archive` export of HEAD, so a red CI is caught
before the push rather than after.

```sh
packaging/ci-local.sh              # container if podman/docker is present, else native
packaging/ci-local.sh --native     # force native (fast, approximates CI's toolchain)
packaging/ci-local.sh --container  # force container (exactly what GitHub runs)
```

Run by hand, it always runs the whole gate.

**Every push runs it.** Install the pre-push hook once per clone (git hooks are
not themselves version-controlled):

```sh
git config core.hooksPath packaging/hooks
```

The hook hands the push to the machine-wide gate (`githooks/pre-push` in the
user's Claude config). That gate scans the pushed commits for secrets, then runs
`ci-local.sh` against the pushed commits and aborts the push on failure. A push
touching only paths in `build.yml`'s `paths-ignore` list is documentation-only.
GitHub runs nothing for one, so the gate skips it too, but only when GitHub's
last run on that branch passed; otherwise it runs everything. The settings are
in `.ants/gate.conf`. `git push --no-verify` bypasses all of it, and that is the
user's call.

## Linux AppImage (DOOM-0007)

A single self-contained file that runs on a fresh Linux install with no
dependency setup — SDL2, SDL2_mixer, FluidSynth, a compact General-MIDI
soundfont and Ultra's HD art are bundled, so the game and its music work out of
the box. Only a DOOM `.wad` is needed (not redistributable). `ultra-art.sh` says
which art files ship and bakes the pictures into one file, `ultra.hdpack`. `release.sh` checks
both downloads hold exactly those files, that pack's pictures, and LZ4's licence notice.

```sh
packaging/build-appimage.sh <version>   # -> packaging/build/doom_ants-<version>-x86_64.AppImage
```

It needs podman or docker, plus `glslc` and `xxd`. The host compiles the
shaders, bakes the art and stages the files. Inside an Ubuntu container,
`appimage-libs.sh` then builds SDL and the Vulkan loader from pinned sources, and
`appimage-inner.sh` compiles the program and packages both.

- `doom_ants.desktop`, `doom_ants.png` — committed launcher entry + icon.
- `build-appimage.sh` — builds the binary, bundles libraries (linuxdeploy) and
  packages the AppImage (appimagetool). The toolchain is pinned to release tags
  and checked against a recorded sha256 on every run (DOOM-0259); the script's
  own comments say how to move a pin. It is cached under `packaging/tools/` and
  the staging tree under `packaging/build/` (both git-ignored).
- `SOUNDFONT=/path/to.sf2 packaging/build-appimage.sh ...` swaps the bundled
  soundfont (e.g. the full 142 MB FluidR3_GM for higher-quality music).

**The oldest system it runs on:** an AppImage bundles libraries but not the
system's glibc, so it needs the glibc of wherever it was built.
`appimage-floor.sh` names that release, the oldest Ubuntu LTS still in free
standard support, and its glibc. The build and `release.sh` both fail if any
program or library inside needs a newer one.

## Windows (DOOM-0006)

Cross-compiled with mingw-w64 — see [`../mingw-deps/README.md`](../mingw-deps/README.md)
and `make windows` in `../linuxdoom-1.10/`.

### Testing the Windows build without cutting a release (DOOM-0324)

The mingw target used to be exercised exactly once per release — long enough for
two Windows-only compile errors to accumulate between 0.5.0 and 0.6.0. CI now
runs the `--syntax-only` half on every push (the `windows-syntax` job), and
`ci-local.sh` mirrors it; the Wine boot half below stays local, needing a display.

```sh
packaging/windows-smoke.sh --syntax-only   # ~15 s, no Wine: does the tree compile for Windows?
packaging/windows-smoke.sh                 # + link, then actually BOOT the .exe under Wine
```

The full run stages the `.exe` and its DLLs in a temp sandbox, starts a
private `Xvfb` display, boots the game under Wine in a throwaway `WINEPREFIX`,
and asserts the engine reached its `-bootsmoke` line. Exit codes are
deliberately distinct — `2` never booted, `3` booted but never exited — so a
shutdown hang cannot be normalised into "the smoke passes". Before the boot it
builds the HD pack reader's test (`tests/hd_pack_test.cpp`) for Windows and runs
it under Wine; a failure there exits `6`.

Needs `wine` and `xorg-x11-server-Xvfb`; without them the script still runs the
compile sweep and says plainly that the engine was not run. It never touches
your desktop: the game is confined to the virtual display, and teardown kills
only its own `wineserver`, never `wine` by name.
