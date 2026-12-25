# squared-pg: sqpg, the squared SDK's project generator, MIT. It creates a
# workspace from a template, kits and packages (`sqpg new`), offline.
#
#   share/squared-pg/sqpg        the program (libc++ linked in, Lua 5.4 in)
#   share/squared-pg/lua/        its workflows (the control layer)
#   share/squared-pg/resources/  what it generates from: squared's templates,
#                                kits, packages and assets, and its own
#   bin/sqpg                     a link to it: sqpg finds its resources
#                                beside its own (real) path
#   bin/sqcart                   the sqcart package's link, listed here too
#                                (the same link) until pkg stops deleting,
#                                on an upgrade, a file another package lists:
#                                so upgrading squared-pg leaves it in place
#
# sqcart's CLI was built and carried here until 2026-12-24; it is the sqcart
# package now, which this one needs (packages/needs; the plan:
# docs/plans/sqcart-package.md). sqpg links sq.cart and never runs it.
#
# Its sources, each GitHub's archive checked by its sha256: squared-pg itself
# (its tag), and as `extra`, at the commits squared-pg pins, sqcart
# (SQCART_VERSION: sq.cart compiled into sqpg, as tools/bootstrap.lua
# would clone it to sqcart/) and squared (SQUARED_VERSION: its templates, kits, packages and
# assets, which bootstrap.lua would link from resources/.squared); and sqmake,
# for the build machine. Built as sqmake is: by a clang 23 for the build
# machine (LLVM_BIN) against the sysroot and runtimes packages, with
# squared-pg's own build.lua (packages/sqmake.sh).

version=0.1.0-alpha.13
license=MIT
file=squared-pg-$version.tar.gz
url=https://github.com/squared-netizen/squared-pg/archive/refs/tags/v$version.tar.gz
sha256=8e97cdfe0c4a21dfaa836f2f87766b6ec6ed305183ebf2b96d8371f604728ed9
top=squared-pg-$version
# "SUB URL SHA256": GitHub's archive of a commit, checked by its sha256.
extra="
sqcart  https://github.com/squared-netizen/sqcart/archive/cec77c282e37428f9bf6a3f6b4347e96feff1940.tar.gz 4948c28e30ef92d0b71067dcae83224adf8935ae5ba43cd798e84e555295e01d
sqmake  https://github.com/squared-netizen/sqmake/archive/refs/tags/v0.13.3.tar.gz 5dca3f88e79d023f65782fc14f548a636c34daabd3e53331d91ec8b96d6befd9
squared https://github.com/squared-netizen/squared/archive/ebeb2a17d46e27ca395701035e712e5df17744a2.tar.gz 9a49edd012b03341a9087e8d8bce3bb00b503f10691decaf2d0e763772d6b956
"
depends="sysroot runtimes"
inputs=packages/sqmake.sh
bundled=no
keep="bin/sqpg bin/sqcart share/squared-pg share/licenses/squared-pg"

recipe_build() {
  . "$ROOT/packages/sqmake.sh"
  local here=${dest%/dest}
  # The tree bootstrap.lua would assemble, in the unpacked source: sqcart/
  # and squared's resources.
  local tree=$src
  mkdir -p "$tree/sqcart" "$here/squared"
  tar -xzf "$extra_sqcart" -C "$tree/sqcart" --strip-components=1
  tar -xzf "$extra_squared" -C "$here/squared" --strip-components=1
  local kind
  for kind in templates kits packages assets; do
    cp -R "$here/squared/$kind" "$tree/resources/$kind"
  done
  sq_host_sqmake "$extra_sqmake"
  sq_android_tools
  sq_android_build "$tree" "$here/obj" sqpg

  local share=$dest$SQ_PREFIX/share/squared-pg
  mkdir -p "$share" "$dest$SQ_PREFIX/bin"
  cp "$here/obj/sqpg" "$share/sqpg"
  cp -R "$tree/lua" "$tree/resources" "$share/"
  cp "$tree/VERSION" "$share/VERSION"
  ln -sf ../share/squared-pg/sqpg "$dest$SQ_PREFIX/bin/sqpg"
  # The sqcart package's link, the same (see the top).
  ln -sf ../share/sqcart/sqcart "$dest$SQ_PREFIX/bin/sqcart"
  sq_android_program "$share/sqpg"
}

recipe_after() {
  local to=share/licenses/squared-pg
  mkdir -p "$to"
  cp "$src/LICENSE" "$to/LICENSE"
}
