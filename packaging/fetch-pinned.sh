# shellcheck shell=bash
# fetch_pinned <dest> <url> <sha256> -- the one "download and check SHA-256" step,
# sourced by build-appimage.sh (the AppImage tools) and mingw-deps.sh (the Windows
# SDL2 / Vulkan files).
#
# Downloads <url> to <dest> unless <dest> is already there, then checks the hash on
# EVERY run, not only after a download: a cached file is exactly as untrusted as
# one arriving now. A mismatch deletes <dest>, so the next run fetches it again
# rather than failing forever on a bad cache entry, prints the hash it got (the
# value to record after a version bump, once the new file has been checked against
# the upstream release page) and exits the calling script with status 1.
#
# --retry-all-errors: GitHub's release CDN returns a transient 503 often enough
# to matter (one turned a whole Windows CI job red on 2026-08-12, run
# 31622988836), and it also covers a connection reset, which a bare --retry does
# not. --max-time makes a stalled download fail instead of hanging the build.
#
# curl writes to <dest>.part and the file is renamed only once curl succeeds, so an
# interrupted download never leaves a partial <dest> for the next run to refuse.
fetch_pinned() {
  local dest="$1" url="$2" want="$3" got
  if [ ! -f "$dest" ]; then
    curl -fsSL --connect-timeout 20 --max-time 600 --retry 5 --retry-delay 3 --retry-all-errors \
      -o "$dest.part" "$url" || { rm -f "$dest.part"; exit 1; }
    mv -f "$dest.part" "$dest" || exit 1
  fi
  got="$(sha256sum < "$dest" | cut -d' ' -f1)"
  if [ "$got" != "$want" ]; then
    echo "${0##*/}: $url is not the pinned file -- refusing it." >&2
    echo "  expected $want" >&2
    echo "  got      $got" >&2
    rm -f "$dest"
    exit 1
  fi
}
