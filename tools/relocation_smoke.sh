#!/usr/bin/env bash
# tools/relocation_smoke.sh PKG: the programs that keep the folder they were
# built for (ncurses' tools, bash, make, lua, zsh), built for this machine
# for the placeholder (packages/build.sh --host-test, SQ_HOST_PREFIX), then
# installed by PKG (pkg built for this machine: sq_app/pkg/test/host.sh)
# into a short folder, and each run once there. A program whose folder was
# rewritten in its bytes but which worked out the folder's length when it
# was compiled (a std::string made from it, a strlen the compiler folded)
# fails here, not on a phone (docs/plans/packages-for-every-app.md, step 2).
#
# The sources must be in build/packages/sources/ (tools/fetch_packages.sh
# --sources NAME...; CI fetches them first). Uses the build's own folder.
set -euo pipefail
ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd -P)
PKG=$1
NAMES=${SMOKE_NAMES:-"ncurses bash make lua zsh"}
PLACEHOLDER=$(bash "$ROOT/packages/build.sh" --prefix)
SHORT=$ROOT/build/relocated/usr
say() { printf '== %s\n' "$*"; }
fails=0
check() { if "$@" > /dev/null 2>&1; then say "ok: $what"; else say "FAIL: $what"; fails=$((fails + 1)); fi; }

# shellcheck disable=SC2086
SQ_HOST_PREFIX=$PLACEHOLDER bash "$ROOT/packages/build.sh" --host-test $NAMES
mkdir -p "$SHORT"
export PREFIX=$SHORT
for name in $NAMES; do
  "$PKG" install "$ROOT"/build/packages/host/out/"$name"-*.tar.zst
done

# (pkg's records, var/lib/sqterm, keep the manifests, which name it.)
what="nothing in $SHORT keeps the placeholder"
check bash -c '! find "$1" -path "$1/var/lib/sqterm" -prune -o -type f -print0 |
  xargs -0 sqedit match -c -F "$2" | sqedit match -q -v -F ":0"' _ "$SHORT" "$PLACEHOLDER"

for name in $NAMES; do
  case $name in
    lua)
      what="lua's package.path names the short folder"
      check "$SHORT/bin/lua" -e "assert(package.path:find('$SHORT/share/lua/5.4/', 1, true))" ;;
    make)
      what="make lists the short folder's include folder"
      check bash -c '"$1/bin/make" -p -f /dev/null 2>/dev/null | sqedit match -q -F "$1/include"' _ "$SHORT" ;;
    zsh)
      what="zsh's fpath names the short folder"
      check bash -c '"$1/bin/zsh" -f -c "print -l \$fpath" | sqedit match -q -F "$1/share/zsh/functions"' _ "$SHORT"
      what="zsh reads the short folder's zshrc (its aliases)"
      check bash -c 'HOME=$(mktemp -d) TERM=dumb "$1/bin/zsh" -i -c "alias ll" < /dev/null' _ "$SHORT" ;;
    bash)
      what="bash runs"
      check "$SHORT/bin/bash" -c 'exit 0' ;;
    ncurses)
      what="infocmp finds sqterm's entry in the short folder"
      check env -u TERMINFO "$SHORT/bin/infocmp" -x sqterm ;;
  esac
done

say "$fails failed"
[ "$fails" -eq 0 ]
