# sqplugin-hello: the smallest plugin library, sqterm's own (hello.cppm and
# build.lua beside this). squared's plugin plan, Sprint 3: a library as an
# author writes one, plain C++ in its own module, built by squared's
# plugin_library. sqIDE's :SqPluginTryLoad loads it through sq.plugin from
# the prefix (the app's own files folder) and shows what it answers.
#
#   lib/sqplugin/libsqplugin-hello.so   one exported C function,
#                                       sq_plugin_entry (squared writes it);
#                                       its own squared (sq.plugin) and
#                                       libc++ linked in
#
# Built by sqmake from packages/sqplugin-hello/build.lua (packages/sqmake.sh),
# as pkg is: the sqmake on PATH, and clang 23 for the build machine against
# the sysroot and runtimes packages (libc++ linked in, 16 KB pages), against
# the squared sqterm carries (SQUARED_REV). plugin_library links it with a
# version script that exports the entry alone and keeps libc++'s symbols
# inside (--exclude-libs).

version=2
license="sqterm's own"
file=
top=
depends="sysroot runtimes"
# squared changes only by tools/vendor_framework.sh, which writes SQUARED_REV.
inputs="packages/sqplugin-hello/hello.cppm packages/sqplugin-hello/build.lua packages/sqmake.sh
        SQUARED_REV squared/build/squared.lua squared/build/toolchain.lua"
keep="lib/sqplugin/libsqplugin-hello.so"
# Installed by pkg (pkg install sqplugin-hello), not carried in the APK.
bundled=no

recipe_build() {
  . "$ROOT/packages/sqmake.sh"
  local here=${dest%/dest} out=$dest$SQ_PREFIX/lib/sqplugin
  sq_path_sqmake
  if [ -n "$SQ_HOST_TRIPLE" ]; then
    sq_android_tools
  else
    # sqterm's host harness: this machine's clang and libc++ (23, for
    # import std), the std module its libc++'s manifest names.
    SQ_TOOLS=$here/tools
    mkdir -p "$SQ_TOOLS"
    printf '#!/bin/sh\nexec %s "$@"\n' "${CXX:-clang++}" > "$SQ_TOOLS/clang++"
    printf '#!/bin/sh\nexec %s "$@"\n' "${CC:-clang}" > "$SQ_TOOLS/clang"
    chmod +x "$SQ_TOOLS/clang++" "$SQ_TOOLS/clang"
    SQ_STD_CPPM=
  fi
  SQ_BUILD_FILE=packages/sqplugin-hello/build.lua sq_android_build "$ROOT" "$here/obj" libsqplugin-hello.so
  mkdir -p "$out"
  cp "$here/obj/libsqplugin-hello.so" "$out/libsqplugin-hello.so"
  # The entry alone in its dynamic symbols, with the two squared adds since
  # squared-core 1.68.0 (its commit and build id, for the loader's warning:
  # docs/programmer/plugin.md there): nothing of its squared or libc++.
  # llvm-nm lists them by name.
  local exported= name
  local wanted="sq_plugin_build_id sq_plugin_entry sq_plugin_squared_commit"
  while read -r _ _ name; do exported="$exported${exported:+ }$name"; done \
    < <("$SQ_LLVM/llvm-nm" -D --defined-only "$out/libsqplugin-hello.so")
  [ "$exported" = "$wanted" ] || { echo "libsqplugin-hello.so exports other than $wanted: $exported" >&2; return 1; }
}
