# shellcheck shell=bash
# github_slug — prints origin's GitHub owner/repo, for `gh -R`; prints nothing
# when origin is not on GitHub. One copy for release.sh and ci-local.sh: gh
# otherwise asks the fork parent (id-Software/DOOM). Takes https://, git@ and
# ssh:// remotes alike.
github_slug() {
  git remote get-url origin 2>/dev/null |
    sed -nE 's#^.*github\.com[:/]+([^/]+/[^/]+)$#\1#p' | sed -E 's#\.git/?$##; s#/$##'
}
