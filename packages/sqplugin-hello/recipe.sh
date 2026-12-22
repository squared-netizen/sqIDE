# sqplugin-hello: the smallest plugin library, sqterm's own (hello.cpp
# beside this). squared's plugin plan, Sprint 3, step 1: sqIDE's
# :SqPluginTryLoad loads it from the prefix (its own files folder) to check
# that Android lets an app load a library it installed itself.
#
#   lib/sqplugin/libsqplugin-hello.so   one exported C function,
#                                       sq_plugin_hello; libc++ linked in
#
# Built from this repository (no source to download), as sqterm-tools is:
# by clang 23 for the build machine, as packages/sqmake.sh's Android
# compilers make it (libc++ linked in, 16 KB pages), against the sysroot
# and runtimes packages. -fvisibility=hidden, libc++'s symbols kept inside
# (--exclude-libs), and a version script that exports the entry alone:
# libc++'s headers mark some types visible (std::format_error's type
# info), which the first two leave in the dynamic symbol table.

version=1
license="sqterm's own"
file=
top=
depends="sysroot runtimes"
inputs="packages/sqplugin-hello/hello.cpp packages/sqmake.sh"
keep="lib/sqplugin/libsqplugin-hello.so"
# Installed by pkg (pkg install sqplugin-hello), not carried in the APK.
bundled=no

recipe_build() {
  local here=$PWD out=$dest$SQ_PREFIX/lib/sqplugin cxx ldflags=
  if [ -n "$SQ_HOST_TRIPLE" ]; then
    . "$ROOT/packages/sqmake.sh"
    sq_android_tools
    cxx=$SQ_TOOLS/clang++
  else
    # sqterm's host harness: this machine's clang and libc++.
    printf '#!/bin/sh\nexec %s "$@"\n' "${CXX:-clang++}" > "$here/clang++"
    chmod +x "$here/clang++"
    cxx=$here/clang++
    ldflags="-stdlib=libc++ -static-libstdc++"
  fi
  mkdir -p "$out"
  printf '{ global: sq_plugin_hello; local: *; };\n' > "$here/exports.map"
  "$cxx" -std=c++23 -stdlib=libc++ -O2 -Wall -Wextra -fPIC -fvisibility=hidden -shared \
    "$ROOT/packages/sqplugin-hello/hello.cpp" $ldflags \
    -Wl,--exclude-libs,ALL -Wl,--version-script="$here/exports.map" -Wl,--no-undefined -o "$out/libsqplugin-hello.so"
}
