#!/usr/bin/env bash
#
# appimage-floor.sh — the oldest Linux the AppImage runs on, and the check that it
# does (DOOM-0823). Sourced by build-appimage.sh and release.sh.
#
# The floor is the oldest Ubuntu LTS that still gets free standard support. Read
# Ubuntu's release table (ubuntu.com/about/release-cycle) at each release, since
# the answer moves as releases age out. README.md states the glibc version too.

# shellcheck disable=SC2034  # read by the scripts that source this
APPIMAGE_UBUNTU=22.04   # the build container
# shellcheck disable=SC2034
APPIMAGE_GLIBC=2.35     # that release's glibc

# check_glibc_floor <floor> <file or dir>...: fails if any ELF file there needs a
# newer glibc than <floor>, or if there is no ELF file to check. Prints what each
# file needs.
check_glibc_floor() {
  local floor="$1" f needs top seen=0 bad=0
  shift
  command -v readelf >/dev/null || { echo "appimage-floor.sh: readelf is not installed" >&2; return 1; }
  while IFS= read -r -d '' f; do
    [ "$(head -c4 "$f" | od -An -c | tr -d ' ')" = '177ELF' ] || continue
    seen=$((seen + 1))
    needs="$(readelf -V --wide "$f")" || { echo "appimage-floor.sh: cannot read $f" >&2; return 1; }
    # GLIBC_ABI_DT_RELR carries no number; glibc 2.36 is the first to have it.
    top="$(sed -n "/Version needs/,\$ {
        s/.*Name: GLIBC_\([0-9][0-9.]*\).*/\1/p
        s/.*Name: GLIBC_ABI_DT_RELR.*/2.36/p
      }" <<<"$needs" | sort -V | tail -1)"
    echo "  glibc ${top:-none}  ${f##*/}"
    if [ -n "$top" ] && [ "$(printf '%s\n%s\n' "$floor" "$top" | sort -V | tail -1)" != "$floor" ]; then
      echo "appimage-floor.sh: $f needs glibc $top, newer than the floor $floor" >&2
      bad=1
    fi
  done < <(find "$@" -type f -print0)
  [ "$seen" -gt 0 ] || { echo "appimage-floor.sh: no ELF file found in $*" >&2; return 1; }
  return "$bad"
}
