# llvm: clang and lld for sqterm's prefix (step 3, first spike), LLVM 23.
#
# One binary, bin/llvm (LLVM's driver build), with clang, clang++, ld.lld and
# the rest as symbolic links to it: one copy of LLVM's code, not one per
# tool. Built for API 28 with the NDK's CMake toolchain, the C++ library
# linked in. clang defaults to libc++, compiler-rt and lld, and to sqterm's
# target (aarch64-linux-android28). The C++ library and runtimes for what
# clang builds, the sysroot, and the other tools (clangd, clang-tidy,
# clang-doc, lldb, compiler-rt) come in later packages. No plugins: a
# plugin is a shared library that leaves clang's symbols for load time, which
# the NDK's link refuses (and one binary has none to give).
#
# Large: not in the APK (bundled=no). tools/fetch_packages.sh --get llvm
# downloads it; in sqterm, pkg install it --consume. LLVM_APPEND_VC_REV is
# off: the sources sit inside sqterm's repository, and clang --version named
# sqterm's commit as its own.
#
# Built on CI: hours on a phone. It needs CMake and Ninja, and a C++
# compiler for this machine (CXX_FOR_BUILD) for LLVM's tablegen, which runs
# while LLVM builds. LLVM publishes no sha256 (a signature only): the first
# download is recorded in packages/sources.lock.
#
# Two targets: AArch64, the phone's, and SPIR-V, Vulkan's shader format
# (squared-pg's docs/plans/kit-vulkan.md, Sprint 1): shaders are HLSL,
# compiled on the phone by this clang (`clang --driver-mode=dxc -spirv`).
# A report, not a gate: clang 23 for this machine (SQ_CLANG_FOR_SHADERS,
# apt.llvm.org's on CI) tries a compute, a vertex and a pixel shader, and
# the log says which compile to SPIR-V. apt.llvm.org's clang carries no
# hlsl.h of its own, and the one built here is from another point release,
# so a failure there says little; the evidence is the phone's own clang,
# checked on the phone (the plan's checkpoint after Sprint 1).

version=23.1.5
license="Apache-2.0 WITH LLVM-exception"
file=llvm-project-$version.src.tar.xz
url=https://github.com/llvm/llvm-project/releases/download/llvmorg-$version/$file
mirrors=
sha256=
top=llvm-project-$version.src
depends=
bundled=no
keep="bin lib/clang share/licenses/llvm"

# What is built and installed: the driver (bin/llvm) and the tools linked to
# it, clang's builtin headers, and its HLSL headers (hlsl.h, hlsl/ and the
# two files tablegen makes for them), without which `clang --driver-mode=dxc`
# stops at "'hlsl.h' file not found" (Jesse's phone, 2026-12-23): LLVM keeps
# them out of clang-resource-headers, in a component of their own. Not the
# rest of clang's tools, each a full static binary of its own (clang-repl
# alone was 91 MB): the first build installed everything and came to 130 MB
# packed.
components="llvm-driver;clang;clang-resource-headers;hlsl-resource-headers;lld"
components="$components;clang-format;clang-scan-deps"
components="$components;llvm-ar;llvm-nm;llvm-objcopy;llvm-objdump;llvm-readobj"
components="$components;llvm-symbolizer;llvm-size;llvm-strings;llvm-cxxfilt"

recipe_build() {
  [ -n "${SQ_NDK:-}" ] || { echo "llvm is built for Android only (the NDK's CMake toolchain)" >&2; return 1; }
  local -a launch=()
  if command -v ccache >/dev/null; then
    launch=(-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache)
  fi
  local common=(-G Ninja -DLLVM_TARGETS_TO_BUILD="AArch64;SPIRV"
                -DLLVM_INCLUDE_TESTS=OFF -DLLVM_INCLUDE_BENCHMARKS=OFF
                -DLLVM_INCLUDE_EXAMPLES=OFF -DLLVM_INCLUDE_DOCS=OFF
                -DLLVM_ENABLE_ZLIB=OFF -DLLVM_ENABLE_ZSTD=OFF -DLLVM_ENABLE_LIBXML2=OFF
                -DLLVM_ENABLE_LIBEDIT=OFF -DLLVM_ENABLE_LIBPFM=OFF "${launch[@]}")
  # 1. tablegen for this machine (it runs while LLVM builds), without the
  #    Android flags build.sh exports.
  env -u CFLAGS -u CXXFLAGS -u LDFLAGS -u CPPFLAGS \
    cmake -S llvm -B ../native "${common[@]}" -DCMAKE_BUILD_TYPE=Release \
      -DLLVM_ENABLE_PROJECTS=clang \
      -DCMAKE_C_COMPILER="${CC_FOR_BUILD:-cc}" -DCMAKE_CXX_COMPILER="${CXX_FOR_BUILD:-c++}"
  # clang-resource-headers too: hlsl.h and the files tablegen makes for it,
  # which the shader proof includes (apt.llvm.org's clang has none).
  ninja -C ../native -j"$JOBS" llvm-tblgen clang-tblgen clang-resource-headers
  spirv_proof "${SQ_CLANG_FOR_SHADERS:-/usr/lib/llvm-23/bin/clang}" || true
  # 2. clang and lld for Android, in one binary.
  env -u CFLAGS -u CXXFLAGS -u LDFLAGS -u CPPFLAGS \
    cmake -S llvm -B ../android "${common[@]}" -DCMAKE_BUILD_TYPE=MinSizeRel \
      -DCMAKE_TOOLCHAIN_FILE="$SQ_NDK/build/cmake/android.toolchain.cmake" \
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM="android-$SQ_API" -DANDROID_STL=c++_static \
      -DCMAKE_INSTALL_PREFIX="$SQ_PREFIX" \
      -DLLVM_ENABLE_PROJECTS="clang;lld" \
      -DLLVM_HOST_TRIPLE="aarch64-unknown-linux-android$SQ_API" \
      -DLLVM_DEFAULT_TARGET_TRIPLE="aarch64-unknown-linux-android$SQ_API" \
      -DLLVM_NATIVE_TOOL_DIR="$PWD/../native/bin" \
      -DCROSS_TOOLCHAIN_FLAGS_NATIVE="-DCMAKE_C_COMPILER=${CC_FOR_BUILD:-cc};-DCMAKE_CXX_COMPILER=${CXX_FOR_BUILD:-c++}" \
      -DLLVM_TOOL_LLVM_DRIVER_BUILD=ON -DLLVM_INSTALL_TOOLCHAIN_ONLY=ON \
      -DLLVM_ENABLE_PLUGINS=OFF -DCLANG_PLUGIN_SUPPORT=OFF -DCLANG_BUILD_EXAMPLES=OFF \
      -DLLVM_APPEND_VC_REV=OFF \
      -DCLANG_DEFAULT_CXX_STDLIB=libc++ -DCLANG_DEFAULT_RTLIB=compiler-rt \
      -DCLANG_DEFAULT_UNWINDLIB=libunwind -DCLANG_DEFAULT_LINKER=lld \
      -DCMAKE_EXE_LINKER_FLAGS="-Wl,-z,max-page-size=16384" \
      -DLLVM_DISTRIBUTION_COMPONENTS="$components"
  ninja -C ../android -j"$JOBS" distribution
  DESTDIR="$dest" ninja -C ../android install-distribution
}

# HLSL to SPIR-V with `clang` (this machine's): what compiles is reported. A SPIR-V module
# starts with the magic number 0x07230203 (little-endian on disk).
spirv_proof() {
  local clang=$1 stage out
  [ -x "$clang" ] || { echo "spirv: no clang 23 for this machine at $clang (SQ_CLANG_FOR_SHADERS)" >&2; return 1; }
  "$clang" --version | head -n 1
  local headers
  headers=$(echo "$PWD"/../native/lib/clang/*/include)
  [ -f "$headers/hlsl.h" ] || { echo "spirv: no hlsl.h in $headers" >&2; return 1; }
  cat > proof_cs.hlsl <<'HLSL'
RWStructuredBuffer<uint> values : register(u0);
[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID) { values[id.x] = values[id.x] * 2u; }
HLSL
  cat > proof_vs.hlsl <<'HLSL'
struct Out { float4 position : SV_Position; float2 texel : TEXCOORD0; };
Out main(float2 position : POSITION, float2 texel : TEXCOORD0)
{
    Out o;
    o.position = float4(position, 0.0, 1.0);
    o.texel = texel;
    return o;
}
HLSL
  cat > proof_ps.hlsl <<'HLSL'
float4 main(float4 position : SV_Position, float2 texel : TEXCOORD0) : SV_Target
{
    return float4(texel, 0.0, 1.0);
}
HLSL
  spirv_magic() { [ "$(od -An -tx4 -N4 "$1" 2>/dev/null | tr -d ' ')" = 07230203 ]; }
  for stage in cs_6_6 vs_6_6 ps_6_6; do
    out=proof_${stage%%_*}.spv
    # -I: hlsl.h, hlsl/ and the generated .inc files, as the native
    # build's resource headers have them (apt.llvm.org's clang has none).
    if "$clang" --driver-mode=dxc -T "$stage" -E main -spirv -I "$headers" \
         "proof_${stage%%_*}.hlsl" -Fo "$out" \
         > "proof_${stage%%_*}.log" 2>&1 && spirv_magic "$out"; then
      echo "spirv: $stage compiles ($(wc -c < "$out") bytes)"
    else
      echo "spirv: $stage does not compile yet:"
      sed 's/^/  /' "proof_${stage%%_*}.log" | head -n 20
    fi
  done
  return 0
}

recipe_after() {
  # Shaders need hlsl.h where clang looks for its own headers.
  ls lib/clang/*/include/hlsl.h lib/clang/*/include/hlsl/hlsl_alias_intrinsics_gen.inc >/dev/null || {
    echo "llvm: no HLSL headers installed (hlsl-resource-headers)" >&2
    return 1
  }
  # Links for other systems' toolchains (Windows, macOS, WebAssembly) the
  # components bring, and git-clang-format (Python and git, not here).
  rm -f bin/clang-cl bin/lld-link bin/ld64.lld bin/wasm-ld bin/llvm-lib bin/llvm-dlltool \
        bin/llvm-otool bin/llvm-install-name-tool bin/llvm-bitcode-strip bin/git-clang-format
  mkdir -p share/licenses/llvm
  cp "$src/llvm/LICENSE.TXT" share/licenses/llvm/LICENSE.TXT
}
