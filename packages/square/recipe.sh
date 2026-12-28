# square 0.8.0: the squared SDK's workspace manager, MIT. The one tool that
# knows what a workspace is: square info, where, owner, verify, roles, find,
# pack, explode, resources, show, add (a kit, and the template's files it
# changes, in one transaction), and square call (the SDK's tool protocol), on the workspaces sqpg makes (pkg install
# squared-pg) and the cartridges it installs, and your own
# ($XDG_DATA_HOME/squared-pg/resources).
#
#   bin/square     one static program (libc++ linked in; only Android's
#                  libc, libm and libdl at run time)
#
# C++23 modules (`import std`), so built as sqedit is: by a clang 23 for the
# build machine (LLVM_BIN), against the sysroot and runtimes packages, with
# square's own build.lua and sqmake (packages/sqmake.sh). sqdrive (how it
# packs and explodes) and the sqcart it builds on (with squared's sq.data
# and yyjson) are vendored in its repository. GitHub's archive of its tag,
# checked by its sha256 (an archive, not a clone: a git source takes no
# `extra`).

version=0.10.0
license=MIT
file=square-$version.tar.gz
url=https://github.com/squared-netizen/square/archive/refs/tags/v$version.tar.gz
sha256=ed93012cff0c7f9f55968b017b4492bd8a1fbccaf345cd4e1fb8ffb376d2ee2e
top=square-$version
# "SUB URL SHA256": sqmake, for the build machine (its tools/bootstrap.sh).
extra="
sqmake https://github.com/squared-netizen/sqmake/archive/refs/tags/v0.14.1.tar.gz f1406133fa6139e8c6d10b839473d2eb61e28079ca7ada4e990557a68d1ff74b
"
depends="sysroot runtimes"
inputs=packages/sqmake.sh
bundled=no
keep="bin/square share/licenses/square"

recipe_build() {
  . "$ROOT/packages/sqmake.sh"
  local here=${dest%/dest}
  sq_host_sqmake "$extra_sqmake"
  sq_android_tools
  # The source is only read: everything is built in $here/obj.
  sq_android_build "$src" "$here/obj" square
  mkdir -p "$dest$SQ_PREFIX/bin"
  cp "$here/obj/square" "$dest$SQ_PREFIX/bin/square"
  sq_android_program "$dest$SQ_PREFIX/bin/square"
}

recipe_after() {
  local to=share/licenses/square
  mkdir -p "$to"
  cp "$src/LICENSE" "$to/LICENSE"
  cp "$src/third_party/sqcart/LICENSE" "$to/sqcart.LICENSE"
  cp "$src/third_party/sqdrive/LICENSE" "$to/sqdrive.LICENSE"
}
