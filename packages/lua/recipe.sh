# lua: Lua 5.4 (MIT), the interpreter, for scripts: what sqterm's own
# scripts become in place of zsh and bash ones, and anyone's. Small, so it
# is in the APK. Its library and headers too, for a program to embed it.
#
#   bin/lua, bin/lua5.4                 the interpreter (readline left out)
#   lib/liblua5.4.a, include/           to embed it
#   share/lua/5.4/, lib/lua/5.4/        where require() looks first (the prefix's)
#
# A git source, Lua's own mirror (github.com/lua/lua: lua.org's downloads
# are not reachable from everywhere CI and the phone are): the tag's commit
# is in packages/sources.lock. The mirror is the source tree, not the
# release's layout: the files are built here as its makefile builds them,
# without the test hooks (ltests.c).

version=5.4.9
license="MIT"
git=https://github.com/lua/lua
tag=v$version
file=
top=
depends=
keep="bin/lua bin/lua5.4 lib/liblua5.4.a include/lua5.4 share/lua lib/lua share/licenses/lua"

recipe_build() {
  # A git source is read in place, never changed: the tag's files, as git
  # has them (whatever the clone's working tree holds), into a folder of
  # this build's own, and the change made there.
  local work=${dest%/dest}/work
  rm -rf "$work"
  mkdir -p "$work"
  git -C "$src" archive HEAD | tar -x -C "$work"
  cd "$work"
  # require() looks in the prefix, not /usr/local.
  "$SQEDIT" sub -F --in-place --expect 1 '"/usr/local/"' "\"$SQ_PREFIX/\"" luaconf.h

  local core="lapi lcode lctype ldebug ldo ldump lfunc lgc llex lmem lobject lopcodes lparser
              lstate lstring ltable ltm lundump lvm lzio lauxlib lbaselib ldblib liolib
              lmathlib loslib ltablib lstrlib lutf8lib loadlib lcorolib linit"
  local flags="-std=c99 -DLUA_USE_LINUX" f objects=
  for f in $core; do
    $CC $CFLAGS $flags -c "$f.c" -o "$f.o"
    objects="$objects $f.o"
  done
  $AR rc liblua.a $objects
  $RANLIB liblua.a
  $CC $CFLAGS $flags -c lua.c -o lua.o
  # -Wl,-E: a C module require() loads finds Lua's functions in the program.
  $CC $CFLAGS $LDFLAGS -Wl,-E -o lua lua.o liblua.a -lm -ldl

  local prefix=$dest$SQ_PREFIX
  mkdir -p "$prefix/bin" "$prefix/lib" "$prefix/include/lua5.4" "$prefix/share/lua/5.4" \
    "$prefix/lib/lua/5.4" "$prefix/share/licenses/lua"
  cp lua "$prefix/bin/lua5.4"
  ln -s lua5.4 "$prefix/bin/lua"
  cp liblua.a "$prefix/lib/liblua5.4.a"
  cp lua.h luaconf.h lualib.h lauxlib.h "$prefix/include/lua5.4/"
  # Its licence is the end of lua.h.
  tail -n 24 lua.h > "$prefix/share/licenses/lua/LICENSE"
}
