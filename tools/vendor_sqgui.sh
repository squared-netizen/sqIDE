#!/usr/bin/env bash
# tools/vendor_sqgui.sh SQGUI: copy the modules sqgui edits layouts with
# (sqgui.edit, sqgui.structure, sqgui.history: the standard library only) into
# third_party/sqgui/, and record where from.
#
#   tools/vendor_sqgui.sh ../sqgui
#
# The GUI editor edits through them in the app itself (sq_app/src/ide/
# layout_desk.cppm), so an edit there and one by the program sqgui are the
# same code, with no program started for each. The copy is committed, so a
# checkout builds offline and without sqgui beside it. Run this again when
# sqgui changes, then build, test and commit third_party/sqgui/.
set -euo pipefail
SRC=${1:?"an sqgui checkout"}
[ -f "$SRC/src/structure.cppm" ] || { echo "no src/structure.cppm under $SRC" >&2; exit 1; }
ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd -P)
OUT=$ROOT/third_party/sqgui
mkdir -p "$OUT"
for m in edit structure history; do
  cp "$SRC/src/$m.cppm" "$OUT/"
done
cp "$SRC/LICENSE" "$OUT/"
commit=$(git -C "$SRC" rev-parse HEAD 2>/dev/null || echo unknown)
{
  echo "# sqgui's edit modules, copied by tools/vendor_sqgui.sh."
  echo "# Do not edit: change them in sqgui, then copy them again."
  echo "from: sqgui $commit"
  echo "copied: $(date -u +%Y-%m-%d)"
  (cd "$OUT" && find . -name '*.cppm' -type f | LC_ALL=C sort | xargs sha256sum)
} > "$OUT/PINNED"
echo "sqgui's edit modules copied into third_party/sqgui ($commit)"
