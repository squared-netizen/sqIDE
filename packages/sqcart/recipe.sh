# sqcart 3.0.0: the Squared Cartridge 3.0 tool, MIT. Reads, writes, packs
# and signs .sq cartridges: check, ls, cat, info, unpack, new, put, rm, mv,
# truncate, compact, pack, create and keygen. Jesse's own tool in place of
# zip (2026-12-24: "use sqcart instead of zip").
#
#   share/sqcart/sqcart  one static program (libc++ linked in; only
#                        Android's libc, libm and libdl at run time),
#                        sqcart's sqcart3, under the name it is typed as
#   bin/sqcart           a link to it. squared-pg's package lists the same
#                        link while pkg still deletes, on an upgrade, a file
#                        another package lists (docs/plans/sqcart-package.md)
#
# Once only inside squared-pg's package; its own since 2026-12-24 ("Give it
# its own package"). C++23 modules (`import std`), so built as sqedit is: by
# a clang 23 for the build machine (LLVM_BIN), against the sysroot package
# (bionic) and the runtimes package (libc++ 23 and its std.cppm), with
# sqcart's own v3/build.lua and sqmake (packages/sqmake.sh). zstd, yyjson,
# Monocypher and squared's sq.data and sq.errors are vendored in its
# repository. GitHub's archive of a commit, checked by its sha256: sqcart
# has no release tag yet (this proxy refuses ours), so 3.0.0 is the commit
# that makes sqcart say sqcart (sqcart PR 25); once v3.0.0 is tagged there,
# its archive takes this one's place, as sqedit's tag does.

version=3.0.0
license=MIT
commit=64143dc48c57eea9910636cbdd8399f1abca3b39
file=sqcart-$version.tar.gz
url=https://github.com/squared-netizen/sqcart/archive/$commit.tar.gz
sha256=c0349bb382db44fd8d2d37f185679afa3493b8d801260b4783d0c5a529dc6683
top=sqcart-$commit
# "SUB URL SHA256": sqmake, for the build machine (its tools/bootstrap.sh).
extra="
sqmake https://github.com/squared-netizen/sqmake/archive/refs/tags/v0.13.3.tar.gz 5dca3f88e79d023f65782fc14f548a636c34daabd3e53331d91ec8b96d6befd9
"
depends="sysroot runtimes"
inputs=packages/sqmake.sh
bundled=no
keep="bin/sqcart share/sqcart share/licenses/sqcart"

recipe_build() {
  . "$ROOT/packages/sqmake.sh"
  local here=${dest%/dest}
  sq_host_sqmake "$extra_sqmake"
  sq_android_tools
  # The source is only read: everything is built in $here/obj.
  sq_android_build "$src/v3" "$here/obj" sqcart3
  local share=$dest$SQ_PREFIX/share/sqcart
  mkdir -p "$share" "$dest$SQ_PREFIX/bin"
  cp "$here/obj/sqcart3" "$share/sqcart"
  sq_android_program "$share/sqcart"
  ln -sf ../share/sqcart/sqcart "$dest$SQ_PREFIX/bin/sqcart"
}

recipe_after() {
  local to=share/licenses/sqcart tp=$src/third_party
  mkdir -p "$to"
  cp "$src/LICENSE" "$to/LICENSE"
  cp "$tp/squared-data/LICENSE" "$to/squared-data.LICENSE"
  cp "$tp/squared-errors/LICENSE" "$to/squared-errors.LICENSE"
  cp "$tp/zstd-1.5.7/LICENSE" "$to/zstd.LICENSE"
  cp "$tp/yyjson-0.12.0/LICENSE" "$to/yyjson.LICENSE"
  cp "$tp/monocypher-4.0.3/LICENCE.md" "$to/monocypher.LICENCE.md"
}
