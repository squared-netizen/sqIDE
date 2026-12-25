#!/usr/bin/env bash
# tools/prune_release.sh: list, or delete, the archives in the `packages`
# release that no recipe asks for any more.
#
#   tools/prune_release.sh             list them (nothing is changed)
#   tools/prune_release.sh --delete    delete them, and their .sha256
#
# CI adds an archive to the release for every key a package has had
# (<name>-<version>-<key>.tar.zst), and never removes one: a recipe changed
# ten times leaves ten. This keeps those the recipes in this folder ask for
# (`bash packages/build.sh --keys`), as tarballs and as cartridges (.sq), the
# `index-4` pkg 5 reads, and `index` and `index-3` with every archive they
# name: the last packages built for sqterm's folder, which pkg 4 and older
# install (CI no longer rewrites those two), and nothing
# else, so run it from an up-to-date main: a checkout that is behind would
# delete what main needs,
# and one that is ahead would keep what main does not. It refuses to delete
# unless HEAD is origin/main as last fetched.
#
# A checkout older than main asks for keys that are gone once this has run:
# git pull, then tools/fetch_packages.sh again.
#
# Needs gh (the GitHub CLI), signed in with write access to the repository
# for --delete (Termux: pkg install gh; gh auth login). Environment:
# SQ_PACKAGES_REPO (default squared-netizen/sqterm).
set -euo pipefail

ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd -P)
SQ_PACKAGES_REPO=${SQ_PACKAGES_REPO:-squared-netizen/sqterm}
RELEASE=packages

say() { printf '  %-14s %s\n' "$1" "$2"; }
fail() { printf 'prune_release: %s\n' "$*" >&2; exit 1; }

DELETE=0
case ${1:-} in
  '') ;;
  --delete) DELETE=1 ;;
  -h | --help) head -n 22 "$0" | tail -n +2; exit 0 ;;
  *) fail "unknown option: $1 (see --help)" ;;
esac
command -v gh >/dev/null 2>&1 || fail "gh is missing (Termux: pkg install gh; gh auth login)"

if [ "$DELETE" = 1 ]; then
  # main as GitHub has it now, not as this checkout last fetched it: a
  # checkout behind main does not know main's newest packages, and would
  # delete them (2026-11-19: sqdrive's, uploaded minutes before).
  head=$(git -C "$ROOT" rev-parse HEAD)
  main=$(git -C "$ROOT" ls-remote origin refs/heads/main | cut -f 1)
  [ -n "$main" ] || fail "cannot read main from origin"
  [ "$head" = "$main" ] || fail "HEAD is not main as it is on GitHub ($main): check out main and git pull first"
  [ -z "$(git -C "$ROOT" status --porcelain -- packages)" ] || fail "packages/ has changes not on main"
fi

# What the recipes ask for: <name>-<version>-<key>.tar.zst, and the same
# package as a cartridge, .sq (the release carries both, 2026-11-19).
declare -A wanted=()
while read -r name version key _; do
  wanted["$name-$version-$key.tar.zst"]=1
  wanted["$name-$version-$key.sq"]=1
done < <(bash "$ROOT/packages/build.sh" --keys)
[ ${#wanted[@]} -gt 0 ] || fail "no keys from packages/build.sh --keys"

# What pkg 4 and older install: the archives the release's index (tarballs)
# and index-3 (cartridges) name, as they were left.
frozen=$(mktemp -d)
trap 'rm -rf "$frozen"' EXIT
for list in index index-3; do
  curl -fsSL -o "$frozen/$list" "https://github.com/$SQ_PACKAGES_REPO/releases/download/$RELEASE/$list" ||
    fail "cannot read the release's $list (it keeps what pkg 4 and older install)"
  [ "$list" = index ] && type=.tar.zst || type=.sq
  while read -r name version key _; do
    case $name in sqterm | '') continue ;; esac
    wanted["$name-$version-$key$type"]=1
  done < "$frozen/$list"
done

# What the release has: id and name of each asset.
assets=$(gh api --paginate "repos/$SQ_PACKAGES_REPO/releases/tags/$RELEASE" \
           --jq '.assets[] | "\(.id) \(.name)"') || fail "cannot read the release $RELEASE"

kept=0 stale=0
while read -r id asset; do
  [ -n "$id" ] || continue
  archive=${asset%.sha256}
  # The indexes pkg reads: index-4 (CI rewrites it on every run on main),
  # and index and index-3 as they were left.
  if [ -n "${wanted[$archive]:-}" ] || [ "$asset" = index ] || [ "$asset" = index-3 ] || [ "$asset" = index-4 ]; then
    kept=$((kept + 1))
    continue
  fi
  stale=$((stale + 1))
  if [ "$DELETE" = 1 ]; then
    gh api -X DELETE "repos/$SQ_PACKAGES_REPO/releases/assets/$id" > /dev/null
    say deleted "$asset"
  else
    say stale "$asset"
  fi
done <<< "$assets"

if [ "$DELETE" = 1 ]; then
  say done "$stale deleted, $kept kept"
else
  say total "$stale stale, $kept kept"
  [ "$stale" -eq 0 ] || say next "tools/prune_release.sh --delete"
fi
