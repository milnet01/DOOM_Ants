# shellcheck shell=bash
# progress.sh -- sourced: reports how far a run is to `quiet-machine queue`.
# Does nothing where quiet-machine is not installed (CI), and never fails its caller.
#
#   progress_total N   this run has N steps
#   progress_step      one more is done
#
# The script that calls progress_total first owns the count. One it starts, such as
# the push gate inside release.sh, leaves the count alone.
progress_total() {
  [ -z "${PROGRESS_OWNER:-}" ] || return 0
  export PROGRESS_OWNER=$$
  progress_send "$1"
}
progress_step() {
  [ "${PROGRESS_OWNER:-}" = $$ ] || return 0
  progress_send +1
}
progress_send() {
  if command -v quiet-machine >/dev/null 2>&1; then quiet-machine tasks "$1" || true; fi
}
