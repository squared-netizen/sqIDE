# coreutils 9.8: GNU, GPLv3 (its licence travels in the package). Its sources publish
# no sha256: the first download is recorded in packages/sources.lock.

version=9.8
license=GPL-3.0-or-later
file=coreutils-$version.tar.xz
url=https://ftp.gnu.org/gnu/coreutils/$file
mirrors="https://ftpmirror.gnu.org/gnu/coreutils/$file"
sha256=
top=coreutils-$version
depends=""
keep="bin share/licenses/coreutils"
# One binary, every command a symbolic link to it (RAM and size; Android
# refuses hard links). pinky, users, who, uptime: no utmp on Android; stdbuf
# needs a preloaded library; hostid: bionic has no gethostid. The single
# binary compiles every program, installed or not, so hostid's call is
# stubbed rather than left out.
#
# No AT_EACCESS: bionic's faccessat refuses any flag with EINVAL (bash's
# recipe met the same, 2026-11-21). rm asks it whether a file is writable
# before removing it whenever it runs in a terminal without -f, so every
# plain rm there failed with "Invalid argument" (on the phone, 2026-12-24;
# rm -f worked). An app on Android never runs with an effective id other
# than its real one, so the flag changes nothing there and goes: in rm, in
# mv and cp's overwrite question, in gnulib's euidaccess (test's -r, -w,
# -x) and in its canonicalize (realpath, readlink -f and -e). Then any call left that passes it fails the build, so a newer
# coreutils with a new one is caught here, not on the phone. The research:
# docs/plans/rm-invalid-argument.md.
recipe_patch() {
  "$SQEDIT" sub -F --in-place --expect 1 'id = gethostid ();' 'id = 0;' src/hostid.c
  "$SQEDIT" sub -F --in-place --expect 1 'W_OK, AT_EACCESS)' 'W_OK, 0)' src/remove.c
  "$SQEDIT" sub -F --in-place --expect 1 'W_OK, AT_EACCESS)' 'W_OK, 0)' src/copy.c
  "$SQEDIT" sub -F --in-place --expect 1 'mode, AT_EACCESS)' 'mode, 0)' lib/euidaccess.c
  "$SQEDIT" sub -F --in-place --expect 1 'F_OK, AT_EACCESS)' 'F_OK, 0)' lib/canonicalize.c
  local found=0
  "$SQEDIT" match -n -F ', AT_EACCESS)' src/*.c lib/*.c || found=$?
  case $found in
    0) echo "coreutils: a call above still passes AT_EACCESS, which bionic refuses" >&2; return 1 ;;
    1) ;;
    *) echo "coreutils: could not look for calls that pass AT_EACCESS" >&2; return 1 ;;
  esac
}
recipe_build() {
  ./configure ${SQ_HOST_TRIPLE:+--host=$SQ_HOST_TRIPLE --build=$(sh ./build-aux/config.guess 2>/dev/null || sh ./support/config.guess)} \
    --prefix="$SQ_PREFIX" --disable-nls --disable-xattr --disable-acl --without-selinux \
    --without-openssl --without-gmp --enable-single-binary=symlinks \
    --enable-no-install-program=pinky,users,who,uptime,stdbuf,hostid \
    gl_cv_host_operating_system=Android
  make -j"$JOBS"
  make install DESTDIR="$dest"
}

recipe_after() {
  mkdir -p share/licenses/coreutils
  cp "$src/COPYING" share/licenses/coreutils/COPYING
}
