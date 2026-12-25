#!/usr/bin/env bash
# packages/build.sh: build sqterm's packages for its prefix (Sprint 12.5).
# Offline: it makes no network request. tools/fetch_packages.sh is the one
# step that downloads, and is run on purpose.
#
# Each package is a recipe (packages/<name>/recipe.sh): its source's URL and
# sha256, how to build it, and what of its install goes in the package. This
# script checks each source (already in build/packages/sources/) against the
# recipe's sha256 or packages/sources.lock, builds it with the NDK for API 28
# (Android 9), and packs what the recipe keeps as <name>-<version>.tar.zst in
# sq_android/assets/packages/, with an index the app reads. The app unpacks
# them into its prefix the first time it starts (and again when the index
# changes).
#
#   bash packages/build.sh              every package, in order (make packages)
#   bash packages/build.sh zsh          one (what it depends on must be built)
#   bash packages/build.sh --host-test  for this machine instead, into
#                                       build/packages/host/: to check a recipe
#                                       where there is no NDK (nothing packed
#                                       into the app)
#   bash packages/build.sh --keys       each package's name, version, key and
#                                       whether the APK carries it (yes, no)
#                                       (tools/fetch_packages.sh, CI)
#   bash packages/build.sh --index      write the index for the archives
#                                       already in sq_android/assets/packages/
#   bash packages/build.sh --list       the packages and their versions
#   bash packages/build.sh --prefix     the folder they are built for (the
#                                       placeholder: tools/pack_cartridges.sh)
#
# Two ways to fill sq_android/assets/packages/, both starting with a
# deliberate download:
#   tools/fetch_packages.sh             the packages CI built (GitHub Actions,
#                                       .github/workflows/packages.yml), or
#   tools/fetch_packages.sh --sources   the sources, then: make packages
#
# A build runs on the phone (Termux: clang, make, tar, xz, zstd, sqedit) with the NDK
# the APK builds use ($ANDROID_NDK_HOME, or the newest under
# $PREFIX/opt/android-sdk/ndk), and on CI's x86 Linux with the NDK's clang.
# Off the phone it is a cross build (SQ_CROSS=1): nothing it builds can run
# there, so the recipes give configure its answers and build what they must
# run (ncurses' tic) for the build machine too.
#
# sqedit (github.com/squared-netizen/sqedit) does what sed, grep and awk did
# in this script and the recipes: $SQEDIT, or sqedit on PATH, for the build
# machine (sqterm's own package on the phone; CI builds it first).
#
# Idempotent: each build starts from a fresh copy of the source; the package
# is written beside its old one and moved into place.
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
RECIPES=$ROOT/packages
WORK=$ROOT/build/packages
SOURCES=$WORK/sources
LOCK=$RECIPES/sources.lock
SQEDIT=${SQEDIT:-sqedit}
# The packages, in the order they build and install: packages/order, a
# name a line. Its own file, not this script: every key covers this script,
# and a package added would otherwise rebuild them all.
ORDER=
while IFS= read -r line; do
  case $line in '#'*) ;; *) ORDER+="$line " ;; esac
done < "$RECIPES/order"

# The second word of each packages/sources.lock line whose first word is $1.
lock_value() {
  local key value _
  [ -f "$LOCK" ] || return 0
  while read -r key value _; do
    if [ "$key" = "$1" ]; then echo "$value"; fi
  done < "$LOCK"
}

# The folder every program is built to find its files under: a placeholder
# no app has, 127 characters (docs/plans/packages-for-every-app.md, step 3).
# Each app built on sqterm (sqterm, sqIDE, ...) has it rewritten to its own
# folder, files/usr in its getFilesDir(), as a package lands
# (sq_app/src/unpack.cpp), from the manifest's built_prefix: text whole, a
# program's C strings in place, which needs the app's folder no longer than
# this. "/_sqterm_placeholder" padded with "_placehold" to 123, then "/usr".
SQ_PLACEHOLDER=/_sqterm_placeholder
while [ ${#SQ_PLACEHOLDER} -lt 123 ]; do SQ_PLACEHOLDER=${SQ_PLACEHOLDER}_placehold; done
SQ_PLACEHOLDER=${SQ_PLACEHOLDER:0:123}/usr
SQ_PREFIX=$SQ_PLACEHOLDER
# The folder packages were built for before (sqterm's): none may keep it, as
# nothing rewrites it from a package whose manifest names the placeholder.
SQ_OLD_PREFIX=/data/data/dev.squared.sqterm/files/usr
# The packages' API level: the oldest Android they run on. 28, not sqterm's
# SQ_MIN_SDK: the Android 5.1 tablet is no longer a target (2026-11-15), and
# 28 is sqterm's target SDK, which it must keep to run programs from its own
# files.
SQ_API=28
OUT=$ROOT/sq_android/assets/packages
# Large packages (bundled=no), not in the APK: pkg installs them from a file.
EXTRA=$ROOT/build/packages/extra
MODE=build
HOST_TEST=0

say() { printf '== %s\n' "$*"; }
fail() { printf 'packages: %s\n' "$*" >&2; exit 1; }

names=()
while [ $# -gt 0 ]; do
  case $1 in
    --host-test) HOST_TEST=1 ;;
    --keys) MODE=keys ;;
    --index) MODE=index ;;
    --prefix) echo "$SQ_PREFIX"; exit 0 ;;
    --list)
      for name in $ORDER; do
        (. "$RECIPES/$name/recipe.sh"; printf '  %-10s %s\n' "$name" "$version")
      done
      exit 0 ;;
    -h | --help) head -n 45 "$0" | tail -n +2; exit 0 ;;
    -*) fail "unknown option: $1 (see --help)" ;;
    *) [ -f "$RECIPES/$1/recipe.sh" ] || fail "no recipe: packages/$1/recipe.sh"
       names+=("$1") ;;
  esac
  shift
done
[ ${#names[@]} -gt 0 ] || read -r -a names <<< "$ORDER"
[ "$MODE" != build ] || command -v "$SQEDIT" >/dev/null ||
  fail "no sqedit (github.com/squared-netizen/sqedit): put it on PATH or set SQEDIT"

need() { command -v "$1" >/dev/null 2>&1 || fail "$1 is missing${2:+ (Termux: pkg install $2)}"; }

# A package's key: 16 hex digits of a sha256 over what decides what it is.
# Its recipe folder (not the READMEs), the files outside it it names in
# `inputs`, this script, its source's line in sources.lock, the API level,
# and the keys of what it depends on. A recipe changed rebuilds that package
# and what depends on it, nothing else: CI names each archive after its key
# (<name>-<version>-<key>.tar.zst), and a build here skips a package whose
# key and archive are already there. The same on the phone and on CI.
package_key() (
  . "$RECIPES/$1/recipe.sh"
  {
    { (cd "$ROOT" && find "packages/$1" -type f ! -name '*.md')
      for path in ${inputs:-}; do echo "$path"; done
      echo packages/build.sh; } | LC_ALL=C sort |
      while read -r path; do printf '%s %s\n' "$(sha256sum "$ROOT/$path" | cut -d ' ' -f 1)" "$path"; done
    # Its source's lines in sources.lock: its file, its clone, its others.
    local line key
    while IFS= read -r line; do
      read -r key _ <<< "$line"
      if [ "$key" = "$file" ] || [ "$key" = "$1@${tag:-}" ] ||
         { [[ $key == "$1."* ]] && [[ $key == *"@${tag:-}" ]]; }; then
        printf '%s\n' "$line"
      fi
    done < "$LOCK"
    printf 'api %s\n' "$SQ_API"
    for dependency in $depends; do printf 'depends %s %s\n' "$dependency" "$(package_key "$dependency")"; done
  } | sha256sum | cut -c 1-16
)

# The index the app reads: a line a package, "name version file sha", in the
# order they install. The app installs again when this file changes.
write_index() {
  local name archive base version
  {
    printf 'sqterm packages 1\n'
    for name in $ORDER; do
      for archive in "$OUT/$name"-*.tar.zst; do
        [ -f "$archive" ] || continue
        base=$(basename "$archive")
        version=${base#"$name"-}
        version=${version%.tar.zst}
        # zsh-*.tar.zst also matches zsh-autosuggestions-0.7.1.tar.zst: a
        # version starts with a digit, another package's name does not.
        case $version in [0-9]*) ;; *) continue ;; esac
        printf '%s %s %s %s\n' "$name" "$version" "$base" "$(sha256sum "$archive" | cut -c 1-16)"
      done
    done
  } > "$OUT/index.new"
  mv "$OUT/index.new" "$OUT/index"
  say "index: $(($(wc -l < "$OUT/index") - 1)) package(s) in ${OUT#"$ROOT"/}"
}

case $MODE in
  keys)
    for name in $ORDER; do
      printf '%s %s %s %s\n' "$name" "$(. "$RECIPES/$name/recipe.sh"; echo "$version")" \
        "$(package_key "$name")" "$(. "$RECIPES/$name/recipe.sh"; echo "${bundled:-yes}")"
    done
    exit 0 ;;
  index) mkdir -p "$OUT"; write_index; exit 0 ;;
esac


for tool in tar xz zstd make sha256sum; do need "$tool" "$tool"; done
need clang clang

# The toolchain. For Android: this host's clang (on CI, the NDK's), aimed at
# the NDK's sysroot for API $SQ_API (as mk/squared_generated.mk builds the
# app). Executables carry 16 KB pages for the devices that have them.
if [ "$HOST_TEST" = 1 ]; then
  # Where it will be unpacked, if not here (sqterm's host harness: its files).
  SQ_PREFIX=${SQ_HOST_PREFIX:-$WORK/host/usr}
  OUT=$WORK/host/out
  EXTRA=$WORK/host/extra
  WORK=$WORK/host/work
  export CC=${CC:-cc} AR=${AR:-ar} RANLIB=${RANLIB:-ranlib} STRIP=${STRIP:-strip}
  export CFLAGS="-O2" LDFLAGS=""
  SQ_HOST_TRIPLE=
  SQ_CROSS=0
  SQ_SYSROOT=
  SQ_NDK=
  say "host test: built for this machine, prefix $SQ_PREFIX"
else
  NDK=${ANDROID_NDK_HOME:-}
  if [ -z "$NDK" ]; then
    NDK=$(ls -d "${PREFIX:-/nonexistent}/opt/android-sdk/ndk"/* "${ANDROID_HOME:-/nonexistent}/ndk"/* \
            2>/dev/null | sort -Vr | head -n 1 || true)
  fi
  [ -n "$NDK" ] && [ -d "$NDK" ] || fail "no NDK: set ANDROID_NDK_HOME (the app's build finds it the same way)"
  SYSROOT=$(ls -d "$NDK"/toolchains/llvm/prebuilt/*/sysroot 2>/dev/null | head -n 1)
  SQ_SYSROOT=$SYSROOT
  SQ_NDK=$NDK
  [ -d "$SYSROOT/usr/lib/aarch64-linux-android/$SQ_API" ] || fail "the NDK at $NDK has no libraries for API $SQ_API"
  SQ_HOST_TRIPLE=aarch64-linux-android
  pick() { for tool in "$@"; do command -v "$tool" >/dev/null 2>&1 && { echo "$tool"; return; }; done; echo "$1"; }
  export CC="clang --target=$SQ_HOST_TRIPLE$SQ_API --sysroot=$SYSROOT"
  export AR=$(pick llvm-ar ar) RANLIB=$(pick llvm-ranlib ranlib) STRIP=$(pick llvm-strip strip)
  # Termux's clang looks for the unwinder Android links beside itself, which
  # --sysroot hides: the NDK clang's own (as the app's build takes it).
  UNWIND=$(ls -d "$NDK"/toolchains/llvm/prebuilt/*/lib/clang/*/lib/linux/aarch64/libunwind.a 2>/dev/null | head -n 1)
  [ -n "$UNWIND" ] || fail "the NDK at $NDK has no libunwind.a for aarch64"
  export CFLAGS="-O2 -fPIC"
  export LDFLAGS="-L$(dirname "$UNWIND") -Wl,-z,max-page-size=16384"
  # What configure builds to run here (config.guess, a recipe's helpers).
  export CC_FOR_BUILD=${CC_FOR_BUILD:-cc}
  # On an arm64 Android (the phone) what is built runs here; anywhere else
  # (CI's x86 Linux) nothing does, and a recipe builds what it must run for
  # this machine with CC_FOR_BUILD.
  if [ "$(uname -o 2>/dev/null)" = Android ] && [ "$(uname -m)" = aarch64 ]; then SQ_CROSS=0; else SQ_CROSS=1; fi
  say "for Android API $SQ_API (arm64), prefix $SQ_PREFIX; NDK $NDK$([ "$SQ_CROSS" = 1 ] && echo '; a cross build')"
fi
export CPPFLAGS="" PKG_CONFIG=/bin/false
JOBS=$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)
mkdir -p "$SOURCES" "$OUT" "$WORK"

# The source, already downloaded (tools/fetch_packages.sh --sources), checked
# against the recipe's sha256 or packages/sources.lock. No download here.
check_source() {
  local path=$SOURCES/$file
  [ -f "$path" ] || fail "$name: no source build/packages/sources/$file
          (offline: download the sources first, once: tools/fetch_packages.sh --sources)"
  local actual expected=$sha256
  actual=$(sha256sum "$path" | cut -d ' ' -f 1)
  if [ -z "$expected" ] && [ -f "$LOCK" ]; then
    expected=$(lock_value "$file")
  fi
  [ -n "$expected" ] || fail "$file: no sha256 in the recipe or packages/sources.lock
          (tools/fetch_packages.sh --sources records one)"
  [ "$actual" = "$expected" ] ||
    fail "$file: sha256 $actual, expected $expected (delete build/packages/sources/$file and fetch it again)"
}

# What a dependency installed (its headers and static libraries), for the next build.
dest_of() { echo "$WORK/$1/dest$SQ_PREFIX"; }
use_dependency() {
  local dir
  dir=$(dest_of "$1")
  [ -d "$dir" ] || fail "$name needs $1 built first: bash packages/build.sh $1 $name"
  CPPFLAGS="$CPPFLAGS -I$dir/include"
  LDFLAGS="$LDFLAGS -L$dir/lib"
}

# Which of what a package keeps holds the folder it was built for, into
# $holders, a line each: "program PATH" (a NUL in its first 8 KB: its C
# strings rewritten in place) or "text PATH" (rewritten whole). In the install
# (the current directory). The package is refused when it can't be moved:
# a link into the prefix that isn't relative (tar keeps a link's target in
# 100 bytes, and the placeholder is 127), a file that names the build
# machine's install folder ($dest), or one that keeps sqterm's old folder.
# The files of what the package keeps that hold $1, a line each ("PATH").
files_holding() {
  local line
  while IFS= read -r line; do
    [ "${line##*:}" = 0 ] || echo "${line%:*}"
  done < <(find $keep -type f -print0 | LC_ALL=C sort -z | xargs -0 -r "$SQEDIT" match -c -F "$1")
}

find_holders() {
  local link
  while IFS= read -r link; do
    case $(readlink "$link") in
      "$SQ_PREFIX"*) fail "$name: $link links to $(readlink "$link"); make it relative in recipe_after" ;;
    esac
  done < <(find $keep -type l)
  local path
  while IFS= read -r path; do
    if [ "$(head -c 8192 "$path" | tr -d '\000' | wc -c)" = "$(head -c 8192 "$path" | wc -c)" ]; then
      echo "text $path"
    else
      echo "program $path"
    fi
  done < <(files_holding "$SQ_PREFIX") > "$holders"
  local bad
  bad=$(files_holding "$dest")
  [ -z "$bad" ] || fail "$name: ${bad%%$'\n'*} names the build's install folder ($dest)"
  if [ "$SQ_PREFIX" != "$SQ_OLD_PREFIX" ]; then
    bad=$(files_holding "$SQ_OLD_PREFIX")
    [ -z "$bad" ] || fail "$name: ${bad%%$'\n'*} keeps sqterm's old folder ($SQ_OLD_PREFIX); build it for \$SQ_PREFIX"
  fi
  return 0
}

# SQ-INF/manifest.json, in the install (the current directory): the
# squared-cartridge envelope (sqcart's spec, kind "package"), and for sqterm
# the package's key, API level, what it was built with and every file it
# installs (not directories), which pkg reads to list, remove, upgrade and
# back up. The app unpacks it to usr/var/lib/sqterm/pkg/<name>/.
write_manifest() {
  local with= dependency
  for dependency in $depends; do with="$with${with:+, }\"$dependency\""; done
  mkdir -p SQ-INF
  {
    printf '{\n  "format": "squared-cartridge",\n  "format_version": 2,\n  "kind": "package",\n'
    printf '  "id": "%s",\n  "version": "%s",\n  "license": "%s",\n' "$name" "$version" "$license"
    printf '  "consumers": {\n    "sqterm": {\n      "key": "%s",\n      "api": %s,\n' "$key" "$SQ_API"
    printf '      "built_with": [%s],\n' "$with"
    # The folder it was built for, and the files that keep it (find_holders):
    # what the unpackers rewrite, and the app checks at each start.
    printf '      "built_prefix": "%s",\n      "holds_prefix": {' "$SQ_PREFIX"
    local comma= path kind
    while read -r kind path; do
      [ -n "$path" ] || continue
      path=${path//\\/\\\\}; path=${path//\"/\\\"}
      printf '%s\n        "%s": "%s"' "$comma" "$path" "$kind"; comma=,
    done < "$holders"
    [ -z "$comma" ] || printf '\n      '
    printf '},\n      "files": [\n'
    # Each a JSON string, a comma after all but the last.
    find $keep ! -type d | LC_ALL=C sort | {
      local f comma=
      while IFS= read -r f; do
        f=${f//\\/\\\\}; f=${f//\"/\\\"}
        printf '%s        "%s"' "$comma" "$f"; comma=$',\n'
      done
      [ -z "$comma" ] || echo
    }
    printf '      ]\n    }\n  }\n}\n'
  } > SQ-INF/manifest.json
}

build_one() {
  name=$1
  local recipe_dir=$RECIPES/$name
  # The recipe's variables and functions, fresh for each package.
  unset -f recipe_patch recipe_build recipe_after 2>/dev/null || true
  version= url= mirrors= sha256= file= top= depends= keep= inputs= license= bundled= git= tag= also= extra=
  . "$recipe_dir/recipe.sh"
  local here=$WORK/$name key holders=$WORK/$name/holders
  key=$(package_key "$name")
  # Up to date: built from this key, its archive and its install still here
  # (a package that depends on it builds against the install).
  # Where its archive goes: the APK's assets, or (bundled=no: a large
  # package, installed with pkg from a file) build/packages/extra/.
  local into=$OUT
  [ "${bundled:-yes}" = no ] && into=$EXTRA
  if [ "$(cat "$here/key" 2>/dev/null)" = "$key" ] && [ -f "$into/$name-$version.tar.zst" ] &&
     [ -d "$here/dest" ]; then
    say "$name $version: up to date ($key)"
    return
  fi
  say "$name $version ($key)"
  rm -rf "$here"
  mkdir -p "$here"
  dest=$here/dest
  if [ -n "$git" ]; then
    # A git source (git= and tag=): the clone tools/fetch_packages.sh made,
    # at the commit sources.lock records for name@tag. Read in place: a
    # recipe must not change it.
    src=$SOURCES/$name-$tag.git
    [ -d "$src/.git" ] || fail "$name: no clone build/packages/sources/$name-$tag.git
          (offline: tools/fetch_packages.sh --sources $name)"
    local want
    want=$(lock_value "$name@$tag")
    [ -n "$want" ] || fail "$name: no commit for $name@$tag in packages/sources.lock"
    [ "$(git -C "$src" rev-parse HEAD)" = "$want" ] ||
      fail "$name: the clone is not at $want (delete build/packages/sources/$name-$tag.git and fetch it again)"
    # `also`: the recipe's other repositories, as src_SUB.
    local sub
    while read -r sub _; do
      [ -n "$sub" ] || continue
      local also_src=$SOURCES/$name.$sub-$tag.git
      want=$(lock_value "$name.$sub@$tag")
      [ -d "$also_src/.git" ] && [ -n "$want" ] && [ "$(git -C "$also_src" rev-parse HEAD)" = "$want" ] ||
        fail "$name: no clone of $name.$sub@$tag at the commit sources.lock records
          (offline: tools/fetch_packages.sh --sources $name)"
      export "src_$sub=$also_src"
    done <<< "$also"
  elif [ -n "$file" ]; then
    check_source
    tar -xf "$SOURCES/$file" -C "$here"
    src=$here/$top
    [ -d "$src" ] || fail "$name: $file has no $top/"
    # `extra`: more source files, a line each: "SUB URL SHA256", kept as
    # NAME.SUB-<the URL's last part> and given to the recipe as extra_SUB
    # (a path; the recipe unpacks it where it wants it).
    local sub url_ sha_ path_
    while read -r sub url_ sha_; do
      [ -n "$sub" ] || continue
      path_=$SOURCES/$name.$sub-${url_##*/}
      [ -f "$path_" ] || fail "$name: no build/packages/sources/${path_##*/}
          (offline: tools/fetch_packages.sh --sources $name)"
      [ "$(sha256sum "$path_" | cut -d ' ' -f 1)" = "$sha_" ] ||
        fail "${path_##*/}: not the sha256 the recipe gives (delete it and fetch it again)"
      export "extra_$sub=$path_"
    done <<< "$extra"
  else
    # sqterm's own (pkg): built from this repository, named in `inputs`.
    src=$here/src
    mkdir -p "$src"
  fi
  local saved_cppflags=$CPPFLAGS saved_ldflags=$LDFLAGS
  for dependency in $depends; do use_dependency "$dependency"; done
  export CPPFLAGS LDFLAGS SQ_PREFIX SQ_HOST_TRIPLE SQ_CROSS SQ_API SQ_SYSROOT SQ_NDK JOBS ROOT SQEDIT src dest version
  # In a bash of its own, so a failing step stops it (set -e does not reach
  # into a command on the left of ||).
  bash -c 'set -euo pipefail; . "$1"; cd "$src"
           if declare -f recipe_patch >/dev/null; then recipe_patch; fi
           recipe_build' recipe "$recipe_dir/recipe.sh" > "$here/build.log" 2>&1 || {
      tail -n 30 "$here/build.log" >&2
      fail "$name: the build failed; all of it is in build/packages/$name/build.log"; }
  CPPFLAGS=$saved_cppflags LDFLAGS=$saved_ldflags
  local installed=$dest$SQ_PREFIX
  [ -d "$installed" ] || fail "$name: nothing was installed under $installed"
  if declare -f recipe_after >/dev/null; then ( cd "$installed" && recipe_after ); fi
  # Only what the package keeps; executables and libraries stripped.
  ( cd "$installed"
    for path in $keep; do [ -e "$path" ] || [ -L "$path" ] || fail "$name: keeps $path, which was not installed"; done
    # Android refuses hard links in an app's files: a package carries none.
    linked=$(find $keep -type f -links +1 -print -quit 2>/dev/null || true)
    [ -z "$linked" ] || fail "$name: $linked is hard-linked; make it a copy or a symbolic link in recipe_after"
    find $keep -type f -perm -u+x 2>/dev/null | while read -r program; do
      magic=; LC_ALL=C read -r -n 4 magic < "$program" || true
      if [ "$magic" = $'\x7fELF' ]; then $STRIP "$program" 2>/dev/null || true; fi
    done
    find_holders
    write_manifest )
  mkdir -p "$into"
  local archive=$into/$name-$version.tar.zst
  # ustar (names in its 255 bytes, as the app's reader takes), sorted, owned
  # by nobody in particular, dated at the epoch: the same bytes each build.
  # A 1 MB window (wlog 20): what the app's decoder must hold while it
  # unpacks (it refuses more than 2 MB), for a few percent of size.
  ( cd "$installed" &&
    tar --format=ustar --sort=name --owner=0 --group=0 --numeric-owner --mtime=@0 -cf - SQ-INF $keep ) |
    zstd -q -19 --zstd=wlog=20 -T0 -o "$archive.new" -f
  mv "$archive.new" "$archive"
  # Older versions of it go.
  for old in "$into/$name"-*.tar.zst; do [ "$old" = "$archive" ] || rm -f "$old"; done
  say "$name: $(du -k "$archive" | cut -f 1) KB packed, $(du -sk "$installed" | cut -f 1) KB installed"
  echo "$key" > "$here/key"
}

for package in "${names[@]}"; do build_one "$package"; done

write_index
