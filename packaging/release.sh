#!/usr/bin/env bash
#
# release.sh — build (and optionally publish) a DOOM_Ants release for both
# Linux and Windows in one shot. This is the "just run it" release tool.
#
# Usage:
#   packaging/release.sh 0.3.0                     # build both artifacts locally
#   packaging/release.sh 0.3.0 --publish           # also tag, push, GitHub release
#   packaging/release.sh 0.3.0 --publish --theme="ray-traced sky + flashlight"
#   packaging/release.sh 0.3.0 --rebuild           # force a clean rebuild
#
# What it does, in order (any failure stops the release — a broken build never
# gets tagged or published):
#   1. Runs the unit tests (make test) as a gate.
#   2. Builds the Linux AppImage  -> packaging/build/doom_ants-<ver>-x86_64.AppImage
#   3. Builds + zips the Windows build -> packaging/build/doom_ants-<ver>-windows-x86_64.zip,
#      then checks that each artifact holds exactly Ultra's HD art, packed, and LZ4's notice,
#      and that nothing in the AppImage needs a newer glibc than appimage-floor.sh states.
#   With --publish, additionally:
#   4. Brings the CHANGELOG heading, its compare links and README's "Latest
#      release" line up to <ver> -- whichever of them are not there already --
#      and commits them.
#   5. Tags v<ver>, pushes the branch + tag.
#   6. Creates the GitHub release (notes = the CHANGELOG section, both artifacts
#      attached). A version with a "-" suffix (e.g. 0.3.0-pre.1) is published as
#      a pre-release; otherwise it is marked Latest.
#   7. Re-downloads both published assets and checks they are byte-identical to
#      what was built.
#
# An artifact is only reused when it was built from the commit being released
# (each build stamps <artifact>.commit) -- so --rebuild is for forcing a clean
# rebuild, never for correctness.
#
# Requirements: podman or docker (the AppImage is built in a container), the
# mingw-w64 cross toolchain + staged libs (see
# mingw-deps/README.md), the AppImage toolchain (auto-fetched by
# build-appimage.sh), `zip`, `unzip`, and `gh` (authenticated) for --publish.
#
set -euo pipefail

# ---- parse arguments ----
PUBLISH=0
REBUILD=0
THEME=""
VERSION=""
for arg in "$@"; do
  case "$arg" in
    --publish)   PUBLISH=1 ;;
    --rebuild)   REBUILD=1 ;;
    --theme=*)   THEME="${arg#--theme=}" ;;
    -*)          echo "release.sh: unknown flag '$arg'" >&2; exit 2 ;;
    *)           if [ -z "$VERSION" ]; then VERSION="$arg"
                 else echo "release.sh: unexpected argument '$arg'" >&2; exit 2; fi ;;
  esac
done

if [ -z "$VERSION" ]; then
  echo "usage: packaging/release.sh <X.Y.Z> [--publish] [--rebuild] [--theme=\"...\"]" >&2
  exit 2
fi
if ! [[ "$VERSION" =~ ^[0-9]+\.[0-9]+\.[0-9]+(-[A-Za-z0-9.]+)?$ ]]; then
  echo "release.sh: '$VERSION' is not a valid X.Y.Z[-pre.N] version" >&2
  exit 2
fi

REPO="$(cd "$(dirname "$0")/.." && pwd)"
cd "$REPO"

TAG="v$VERSION"
DIST="$REPO/packaging/build"
APPIMAGE="$DIST/doom_ants-$VERSION-x86_64.AppImage"
WINZIP="$DIST/doom_ants-$VERSION-windows-x86_64.zip"
case "$VERSION" in *-*) PRERELEASE=1 ;; *) PRERELEASE=0 ;; esac

# ---- artifact freshness (DOOM-0356) ----
# An artifact counts as "already built" only if it was built from the commit we
# are about to release. The filename carries the version alone, which says
# nothing about the source, so testing for the file shipped a stale binary
# whenever one of that name happened to exist. Each build therefore writes
# <artifact>.commit, and the test below compares that against HEAD.
HEAD_SHA="$(git rev-parse HEAD)"
TREE_DIRTY=0
[ -n "$(git status --porcelain --untracked-files=no)" ] && TREE_DIRTY=1

# A dirty tree never matches: what it built is not identified by any commit.
artifact_is_fresh() {
  [ "$REBUILD" = 0 ]     || return 1
  [ "$TREE_DIRTY" = 0 ]  || return 1
  [ -f "$1" ] && [ -f "$1.commit" ] && [ "$(cat "$1.commit")" = "$HEAD_SHA" ]
}
# A resume after a failed push stands on the release commit, so it rebuilds both
# artifacts: a cost, kept because the stamp must name the commit the binary embeds.
stamp_artifact() {
  if [ "$TREE_DIRTY" = 1 ]; then rm -f "$1.commit"
  else printf '%s\n' "$HEAD_SHA" > "$1.commit"; fi
}

# An existing tag means this version was released from a particular commit, and
# a build of it from any other commit would carry the version's name with
# another commit's code -- which is exactly what the asset-replacement route in
# releases.md would then upload over the good one (DOOM-0392). Check the tag
# out first.
if git rev-parse -q --verify "refs/tags/$TAG" >/dev/null &&
   [ "$(git rev-parse "$TAG^{commit}")" != "$HEAD_SHA" ]; then
  echo "release.sh: tag $TAG points at $(git rev-parse --short "$TAG^{commit}"), not HEAD;" >&2
  echo "            run 'git checkout $TAG' first to rebuild that release" >&2
  exit 1
fi

# --rebuild promises a clean build, so it removes every object and generated
# header first; without this a stale object survives the rebuild (DOOM-0392).
if [ "$REBUILD" = 1 ]; then
  echo "==> --rebuild: make clean..."
  make -C "$REPO/linuxdoom-1.10" clean
fi

# shellcheck source=packaging/progress.sh
source "$REPO/packaging/progress.sh"
if [ "$PUBLISH" = 1 ]; then progress_total 7; else progress_total 4; fi

# ---- 1. test gate ----
echo "==> Running unit tests (make test)..."
make -C "$REPO/linuxdoom-1.10" test
progress_step

# ---- 2. Linux AppImage ----
if artifact_is_fresh "$APPIMAGE"; then
  echo "==> Reusing existing AppImage, built from $HEAD_SHA: $APPIMAGE"
else
  echo "==> Building Linux AppImage..."
  "$REPO/packaging/build-appimage.sh" "$VERSION"
  [ -f "$APPIMAGE" ] || { echo "release.sh: AppImage was not produced" >&2; exit 1; }
  stamp_artifact "$APPIMAGE"
fi
progress_step

# ---- 3. Windows build + zip ----
if artifact_is_fresh "$WINZIP"; then
  echo "==> Reusing existing Windows zip, built from $HEAD_SHA: $WINZIP"
else
  # One Windows packaging recipe, not two (DOOM-0413): this block used to be a
  # near-verbatim copy of windows-build.sh that had already drifted (no mkdir for
  # the output directory). Same output path, so the freshness stamp below applies.
  echo "==> Building Windows zip..."
  "$REPO/packaging/windows-build.sh" "$VERSION"
  [ -f "$WINZIP" ] || { echo "release.sh: Windows zip was not produced" >&2; exit 1; }
  stamp_artifact "$WINZIP"
fi
progress_step

# ---- each artifact carries the HD art (DOOM-0498) ----
# Looks inside the finished files, so a reused artifact is checked as well.
# shellcheck source=packaging/ultra-art.sh
source "$REPO/packaging/ultra-art.sh"
echo "==> Checking the HD art and LZ4's notice in both artifacts..."
make -C "$REPO/linuxdoom-1.10" hdpack >/dev/null   # check_ultra_art lists the pack with it
ART_DIR="$(mktemp -d -p "$DIST")"
trap 'rm -rf "$ART_DIR"' EXIT
( cd "$ART_DIR" && "$APPIMAGE" --appimage-extract >/dev/null )
# shellcheck source=packaging/appimage-floor.sh
source "$REPO/packaging/appimage-floor.sh"
echo "==> Checking that nothing in the AppImage needs a newer glibc than $APPIMAGE_GLIBC..."
check_glibc_floor "$APPIMAGE_GLIBC" "$APPIMAGE" "$ART_DIR/squashfs-root"
check_ultra_art "$ART_DIR/squashfs-root/usr/bin/assets/ultra"
check_lz4_notice "$ART_DIR/squashfs-root/usr/share/licenses/doom_ants/LICENSE-LZ4.txt"
unzip -q "$WINZIP" -d "$ART_DIR/zip"
check_ultra_art "$ART_DIR/zip/doom_ants-$VERSION-windows-x86_64/assets/ultra"
check_lz4_notice "$ART_DIR/zip/doom_ants-$VERSION-windows-x86_64/LICENSE-LZ4.txt"
rm -rf "$ART_DIR"
trap - EXIT
progress_step

echo
echo "Artifacts:"
echo "  Linux:   $APPIMAGE"
echo "  Windows: $WINZIP"

if [ "$PUBLISH" = 0 ]; then
  echo
  echo "Build-only run complete. Re-run with --publish to tag and release."
  exit 0
fi

# ---- 4+. publish ----
command -v gh >/dev/null || { echo "release.sh: gh CLI not found; cannot --publish" >&2; exit 1; }

# Repo slug from origin (gh otherwise defaults to the fork parent id-Software/DOOM).
# shellcheck source=packaging/github-slug.sh
source "$REPO/packaging/github-slug.sh"
SLUG="$(github_slug)"
[ -n "$SLUG" ] || { echo "release.sh: origin is not a GitHub repository" >&2; exit 1; }
BASE_URL="https://github.com/$SLUG"

# A tag with no GitHub release is a publish that failed after tagging (a push or
# gh error). The check near the top already refused a tag on any commit but HEAD,
# so this run resumes: it reuses the tag and carries on with the push and the
# release. A GitHub release that exists is refused below.
TAG_EXISTS=0
if git rev-parse -q --verify "refs/tags/$TAG" >/dev/null; then
  TAG_EXISTS=1
  echo "==> Tag $TAG already exists on HEAD; resuming the publish"
fi
# Only "release not found" means there is none; a network or auth error is not an answer.
if VIEW="$(gh release view "$TAG" -R "$SLUG" 2>&1)"; then
  echo "release.sh: a GitHub release $TAG already exists; refusing to overwrite" >&2; exit 1
elif [ "$VIEW" != "release not found" ]; then
  echo "release.sh: cannot tell whether $TAG has a GitHub release: $VIEW" >&2; exit 1
fi
# Don't fold stray edits into the release commit.
if [ -n "$(git status --porcelain --untracked-files=no)" ]; then
  echo "release.sh: working tree has uncommitted tracked changes; commit or stash first" >&2
  git status --short
  exit 1
fi

# docs/standards/releases.md: the version lives in three places in lockstep --
# the tag, the CHANGELOG heading and README's "Latest release" line -- plus the
# CHANGELOG compare links, which move with the heading. They move together,
# driven by this tool. Each leg below is applied only where it is missing, so a
# CHANGELOG section dated by hand no longer skips the other three (DOOM-0357).
CHANGED=0

if grep -q "^## \[$VERSION\]" CHANGELOG.md; then
  echo "==> CHANGELOG already has a [$VERSION] section; leaving it as-is"
else
  echo "==> Promoting CHANGELOG [Unreleased] -> [$VERSION]..."
  TODAY="$(date +%F)"
  awk -v V="$VERSION" -v D="$TODAY" '
    /^## \[Unreleased\]$/ && !h { print; print ""; print "## [" V "] - " D; h=1; next }
    { print }
  ' CHANGELOG.md > CHANGELOG.md.tmp && mv CHANGELOG.md.tmp CHANGELOG.md
  CHANGED=1
fi

if grep -q "^\[$VERSION\]: " CHANGELOG.md; then
  echo "==> CHANGELOG already has a [$VERSION] compare link"
else
  echo "==> Adding CHANGELOG compare links for $VERSION..."
  # `|| true`: under set -euo pipefail a grep that finds nothing would end the
  # script right here, with no message, before the diagnostic below (DOOM-0413).
  # sed -n ... p prints only on a match, so a link of another shape leaves PREV
  # empty rather than holding the whole line.
  PREV="$(grep -m1 '^\[Unreleased\]:' CHANGELOG.md | sed -nE 's#.*/compare/(.+)\.\.\.HEAD$#\1#p' || true)"
  if [ -z "$PREV" ]; then echo "release.sh: could not find an [Unreleased] .../compare/<tag>...HEAD link" >&2; exit 1; fi
  UL_NEW="[Unreleased]: $BASE_URL/compare/$TAG...HEAD"
  VER_LINK="[$VERSION]: $BASE_URL/compare/$PREV...$TAG"
  awk -v UL="$UL_NEW" -v NL="$VER_LINK" '
    /^\[Unreleased\]:/ { print UL; print NL; next }
    { print }
  ' CHANGELOG.md > CHANGELOG.md.tmp && mv CHANGELOG.md.tmp CHANGELOG.md
  CHANGED=1
fi

# README's "Latest release" line tracks the latest STABLE version: it is what a
# player should download. A `-`-suffixed pre-release therefore skips this leg
# rather than writing a version the X.Y.Z match below would no longer recognise,
# which used to abort the *next* release (DOOM-0357).
if [ "$PRERELEASE" = 1 ]; then
  echo "==> Pre-release: leaving README's 'Latest release' line at the last stable version"
elif grep -qF "Latest release: **$VERSION**." README.md; then
  echo "==> README already advertises $VERSION"
else
  if ! grep -q 'Latest release: \*\*[0-9]\+\.[0-9]\+\.[0-9]\+\*\*\.' README.md; then
    echo "release.sh: could not find README 'Latest release' line to bump" >&2; exit 1
  fi
  sed -i -E "s/Latest release: \*\*[0-9]+\.[0-9]+\.[0-9]+\*\*\./Latest release: **$VERSION**./" README.md
  CHANGED=1
fi

if [ "$CHANGED" = 1 ]; then
  git add CHANGELOG.md README.md
  git commit -m "$VERSION: ${THEME:-release}"
else
  echo "==> Version files already read $VERSION; nothing to commit"
fi

# Lockstep guard: never move the tag past a leg that did not move. This also
# catches a leg edited by hand to the wrong value (DOOM-0357).
lockstep_fail() { echo "release.sh: refusing to tag $TAG -- $1" >&2; exit 1; }
grep -q "^## \[$VERSION\]" CHANGELOG.md || lockstep_fail "CHANGELOG has no [$VERSION] section"
grep -q "^\[$VERSION\]: "  CHANGELOG.md || lockstep_fail "CHANGELOG has no [$VERSION] compare link"
if [ "$PRERELEASE" = 0 ]; then
  grep -qF "Latest release: **$VERSION**." README.md ||
    lockstep_fail "README's 'Latest release' line does not read $VERSION"
fi

# Release notes = the CHANGELOG section for this version. Extracted here, before
# the tag, because a release with a blank body is not a release -- and after the
# tag is pushed there is nothing left to refuse (DOOM-0358).
NOTES="$(awk -v v="$VERSION" '
  $0 ~ "^## \\[" v "\\]" { grab=1; next }
  grab && /^## \[/       { exit }
  grab                   { print }
' CHANGELOG.md)"
[ -n "$(printf '%s' "$NOTES" | tr -d '[:space:]')" ] ||
  lockstep_fail "CHANGELOG section [$VERSION] is empty; nothing to release"

echo "==> Tagging $TAG and pushing..."
[ "$TAG_EXISTS" = 1 ] || git tag -a "$TAG" -m "$VERSION"
git push origin HEAD
git push origin "$TAG"
progress_step

echo "==> Creating GitHub release $TAG..."
TITLE="DOOM_Ants $VERSION"
[ -n "$THEME" ] && TITLE="$TITLE — $THEME"
LATEST_FLAG="--latest"
[ "$PRERELEASE" = 1 ] && LATEST_FLAG="--prerelease"
gh release create "$TAG" -R "$SLUG" \
  --title "$TITLE" \
  "$LATEST_FLAG" \
  --notes "$NOTES" \
  "$APPIMAGE" "$WINZIP"
progress_step

# Post-publish assertion (DOOM-0356). The stamp above proves the local artifacts
# were built from HEAD; this proves the published assets are those artifacts. A
# release that passes both carries the commit it claims.
echo "==> Verifying the published assets are the ones just built..."
VERIFY_DIR="$(mktemp -d -p "$DIST")"   # on disk beside the artifacts: /tmp is RAM here
trap 'rm -rf "$VERIFY_DIR"' EXIT
gh release download "$TAG" -R "$SLUG" -D "$VERIFY_DIR" --clobber
for f in "$APPIMAGE" "$WINZIP"; do
  REMOTE="$VERIFY_DIR/$(basename "$f")"
  [ -f "$REMOTE" ] || { echo "release.sh: published release is missing $(basename "$f")" >&2; exit 1; }
  if [ "$(sha256sum <"$f" | cut -d' ' -f1)" != "$(sha256sum <"$REMOTE" | cut -d' ' -f1)" ]; then
    echo "release.sh: published $(basename "$f") does not match the local build" >&2; exit 1
  fi
done
rm -rf "$VERIFY_DIR"
trap - EXIT
progress_step
# HEAD_SHA is what the binaries were built from. If a release commit was made
# above, the tag sits on its child, which touches only CHANGELOG.md and
# README.md; say both rather than name the parent as if it were the tag
# (DOOM-0413).
TAG_SHA="$(git rev-parse "$TAG^{commit}")"
if [ "$TAG_SHA" = "$HEAD_SHA" ]; then
  echo "    both assets match the local build of $HEAD_SHA (the tagged commit)"
else
  echo "    both assets match the local build of $HEAD_SHA, the parent of tagged"
  echo "    commit $TAG_SHA (which changes only CHANGELOG.md and README.md)"
fi

echo
echo "Released $TAG:"
gh release view "$TAG" -R "$SLUG" --json url -q .url
