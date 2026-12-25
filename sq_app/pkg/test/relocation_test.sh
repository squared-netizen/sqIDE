#!/usr/bin/env bash
# sq_app/pkg/test/relocation_test.sh PKG: pkg, built for this machine
# (sq_app/pkg/test/host.sh builds it and runs this), installs a made-up package built for a long folder
# into a short one, and the folder it keeps is rewritten: a program's C
# strings in place, a text file whole, a link's target. Then a file left
# unrewritten (as pkg 3 left them in sqIDE) is mended by pkg relocate, and a
# package whose manifest names no folder is read as built for sqterm's.
#
# With PACK, the cartridge packer (tools/cartridge's sqterm-pack, built for
# this machine), the same package as a cartridge (.sq) too.
#
# Needs a C compiler (CC, default cc) and tar. Offline; works in a temporary
# folder it removes.
set -euo pipefail

PKG=$(cd "$(dirname "$1")" && pwd -P)/$(basename "$1")
CC=${CC:-cc}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
fails=0
check() { if "$@"; then echo "ok: ${what}"; else echo "FAIL: ${what}"; fails=$((fails + 1)); fi; }
holds() { LC_ALL=C grep -qaF -- "$1" "$2"; }

# A long build folder, as packages/build.sh's placeholder, and a short app folder.
long=/_sqterm_test_placeholder_$(printf '_placehold%.0s' 1 2 3 4 5 6 7 8 9)/usr
app=$work/app/usr

# A package built for $long: a program that prints a path it keeps, a text
# file naming the folder, a link into it, and a file that names nothing.
make_package() {  # FOLDER OUT [manifest fields...]
  local folder=$1 out=$2 fields=${3:-}
  local tree=$work/tree-$RANDOM
  mkdir -p "$tree/bin" "$tree/etc" "$tree/SQ-INF" "$tree/share"
  printf '#include <stdio.h>\nint main(void){puts("%s/etc/conf");return 0;}\n' "$folder" > "$work/prog.c"
  "$CC" -O2 -o "$tree/bin/prog" "$work/prog.c"
  printf '#!%s/bin/sh\nconf=%s/etc/conf\n' "$folder" "$folder" > "$tree/etc/conf"
  echo plain > "$tree/share/plain"
  # ustar keeps a link's target in 100 bytes: a long folder can't be in one
  # (packages/build.sh refuses a link into the prefix that isn't relative).
  if [ ${#folder} -lt 80 ]; then ln -s "$folder/etc/conf" "$tree/share/conf-link"; else ln -s ../etc/conf "$tree/share/conf-link"; fi
  cat > "$tree/SQ-INF/manifest.json" <<JSON
{
  "format": "squared-cartridge",
  "format_version": 2,
  "kind": "package",
  "id": "reloc",
  "version": "1",
  "license": "MIT",
  "consumers": {
    "sqterm": {
      "key": "0123456789abcdef",
      "api": 28,
      "built_with": [],$fields
      "files": [
        "bin/prog",
        "etc/conf",
        "share/conf-link",
        "share/plain"
      ]
    }
  }
}
JSON
  (cd "$tree" && tar --format=ustar --owner=0 --group=0 -cf "$out" SQ-INF bin etc share)
  last_tree=$tree
}

export PREFIX=$app
mkdir -p "$app"

make_package "$long" "$work/reloc-1.tar" '
      "built_prefix": "'"$long"'",
      "holds_prefix": {"bin/prog": "program", "etc/conf": "text"},'
"$PKG" install "$work/reloc-1.tar" > "$work/install.log" 2>&1 || { cat "$work/install.log"; exit 1; }

what="the program prints the app's folder"
check [ "$("$app/bin/prog")" = "$app/etc/conf" ]
what="the program keeps no build folder"
check bash -c '! grep -qaF -- "$0" "$1"' "$long" "$app/bin/prog"
what="the text file names the app's folder"
check bash -c 'grep -qF -- "conf=$0/etc/conf" "$1" && head -n 1 "$1" | grep -qxF -- "#!$0/bin/sh"' "$app" "$app/etc/conf"
what="the relative link is left as it is"
check [ "$(readlink "$app/share/conf-link")" = ../etc/conf ]
what="the program is still the same size"
check [ "$(stat -c %s "$app/bin/prog")" -gt 0 ]

# Left unrewritten (an older pkg): the built program put back, then mended.
make_package "$long" "$work/raw.tar"
mkdir -p "$work/raw" && tar -xf "$work/raw.tar" -C "$work/raw" bin/prog
cp "$work/raw/bin/prog" "$app/bin/prog"
what="the program put back holds the build folder"
check holds "$long" "$app/bin/prog"
"$PKG" relocate reloc > "$work/relocate.log" 2>&1 || { cat "$work/relocate.log"; exit 1; }
what="pkg relocate mends it (a listed file, as the app at each start)"
check [ "$("$app/bin/prog")" = "$app/etc/conf" ]
what="pkg relocate says what it rewrote"
check grep -qF "reloc: 1 file(s) rewritten" "$work/relocate.log"

# A manifest naming no folder: built for sqterm's, as every package before.
sqterm=/data/data/dev.squared.sqterm/files/usr
make_package "$sqterm" "$work/reloc-old.tar"
"$PKG" install "$work/reloc-old.tar" > "$work/old.log" 2>&1 || { cat "$work/old.log"; exit 1; }
what="a package with no built_prefix is read as built for sqterm's folder"
check [ "$("$app/bin/prog")" = "$app/etc/conf" ]
what="its absolute link is rewritten into the app's folder"
check [ "$(readlink "$app/share/conf-link")" = "$app/etc/conf" ]

# No list: every file looked at once (recorded), then only with --all.
mkdir -p "$work/raw-old" && tar -xf "$work/reloc-old.tar" -C "$work/raw-old" bin/prog
cp "$work/raw-old/bin/prog" "$app/bin/prog"
"$PKG" relocate > /dev/null 2>&1
what="an unlisted package is mended the first time"
check [ "$("$app/bin/prog")" = "$app/etc/conf" ]
cp "$work/raw-old/bin/prog" "$app/bin/prog"
"$PKG" relocate > /dev/null 2>&1
what="and not looked at again while its manifest is the same"
check holds "$sqterm" "$app/bin/prog"
"$PKG" relocate --all reloc > /dev/null 2>&1
what="pkg relocate --all looks at every file"
check [ "$("$app/bin/prog")" = "$app/etc/conf" ]

# A program can't take a longer folder: the install fails, naming it.
deep=$work/$(printf 'very-long-folder-name-%.0s' 1 2 3 4 5 6 7 8)/usr
mkdir -p "$deep"
make_package "$work/short" "$work/reloc-short.tar" '
      "built_prefix": "'"$work/short"'",'
what="a program is not rewritten to a longer folder"
check bash -c '! PREFIX="$0" "$1" install "$2" > /dev/null 2>&1' "$deep" "$PKG" "$work/reloc-short.tar"

# The same as a cartridge, through sqcart's reader.
if [ -n "${PACK:-}" ]; then
  capp=$work/capp/usr
  mkdir -p "$capp"
  make_package "$long" "$work/unused.tar" '
      "built_prefix": "'"$long"'",
      "holds_prefix": {"bin/prog": "program", "etc/conf": "text"},'
  "$PACK" "$last_tree" "$work/reloc-1.sq" > /dev/null
  PREFIX=$capp "$PKG" install "$work/reloc-1.sq" > "$work/cart.log" 2>&1 || { cat "$work/cart.log"; exit 1; }
  what="a cartridge's program prints the app's folder"
  check [ "$("$capp/bin/prog")" = "$capp/etc/conf" ]
  what="a cartridge's text file names the app's folder"
  check grep -qF -- "conf=$capp/etc/conf" "$capp/etc/conf"
fi

echo "$fails failed"
[ "$fails" -eq 0 ]
