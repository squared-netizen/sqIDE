#!/usr/bin/env bash
# sq_app/pkg/test/host.sh [OUT]: pkg and the cartridges' packer built for
# this machine (sqmake on PATH, clang 23 and its libc++ at LLVM_BIN), into
# OUT (default build/pkg-host), then relocation_test.sh run with them. What
# CI's relocation job runs; on a phone, packages/pkg/recipe.sh builds pkg.
set -euo pipefail
ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd -P)
OUT=${1:-$ROOT/build/pkg-host}
LLVM_BIN=${LLVM_BIN:-/usr/lib/llvm-23/bin}
mkdir -p "$OUT/tools"
printf '#!/bin/sh\nexec %s "$@"\n' "$LLVM_BIN/clang++" > "$OUT/tools/clang++"
printf '#!/bin/sh\nexec %s "$@"\n' "$LLVM_BIN/clang" > "$OUT/tools/clang"
chmod +x "$OUT/tools/clang++" "$OUT/tools/clang"
# As packages/sqmake.sh's sq_android_build: the build file's outputs in OUT.
cat > "$OUT/package.lua" <<'LUA'
toolchain.build = os.getenv("SQ_OUT")
toolchain.std_cppm = os.getenv("SQ_STD_CPPM")
toolchain.ar = os.getenv("SQ_AR")
include(os.getenv("SQ_BUILD_FILE") or "build.lua")
LUA
std=$(ls "$LLVM_BIN"/../share/libc++/v1/std.cppm 2>/dev/null | head -n 1 || true)
( cd "$ROOT" && env SQMAKE_CACHE=off OPT=-O2 SQTERM_PKG_VERSION=host CXX="$OUT/tools/clang++" CC="$OUT/tools/clang" \
    SQ_OUT="$OUT/pkg" SQ_STD_CPPM="$std" SQ_AR="$LLVM_BIN/llvm-ar" SQ_BUILD_FILE=packages/pkg/build.lua \
    sqmake -f "$OUT/package.lua" -j"$(nproc)" "$OUT/pkg/pkg" > "$OUT/pkg.log" 2>&1 ) ||
  { cat "$OUT/pkg.log" >&2; echo "host.sh: pkg did not build" >&2; exit 1; }
( cd "$ROOT" && CXX="$LLVM_BIN/clang++" CC="$LLVM_BIN/clang" SQ_OUT="$OUT/cartridge" \
    sqmake -f tools/cartridge/build.lua "$OUT/cartridge/sqterm-pack" > "$OUT/cartridge.log" 2>&1 ) ||
  { cat "$OUT/cartridge.log" >&2; echo "host.sh: sqterm-pack did not build" >&2; exit 1; }
PACK=$OUT/cartridge/sqterm-pack bash "$ROOT/sq_app/pkg/test/relocation_test.sh" "$OUT/pkg/pkg"
