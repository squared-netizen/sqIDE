// sqterm: unpacking a package (unpack.cpp). Shared by the app and pkg.
//
// This file is YOURS (ownership class: seeded, sqterm's own).
//
// No standard type in the interface: the app imports it, and pkg too (its
// own file is built from the standard headers).

export module sqterm.unpack;

export namespace sqterm {

/// Unpack `archive` (ustar, compressed with zstd or plain) into `prefix`.
/// Entries under SQ-INF/ go to the directory `meta` instead, when it is not
/// null or empty. 0 on success; otherwise what went wrong is written to
/// `error` (cut to `error_size`) and the result is not 0.
int unpack_archive(const char* archive, const char* prefix, const char* meta, char* error,
                   unsigned long error_size);

/// Unpack a package that is a squared cartridge, `archive` (a .sq), into
/// `prefix` (unpack_cartridge.cpp): its files, with mode 0755 where its
/// flags have x, and the symbolic links its manifest names; the manifest
/// to `meta`, as manifest.json. The same result and error as unpack_archive.
int unpack_cartridge(const char* archive, const char* prefix, const char* meta, char* error,
                     unsigned long error_size);

/// The folder packages were built for before their manifests named one
/// (packages/build.sh's SQ_PREFIX until pkg 5): sqterm's, which some programs
/// (zsh, git, nvim, tic) and scripts (#! lines) keep in them. A manifest
/// that names its folder (consumers.sqterm.built_prefix) is rewritten from
/// that one instead; both unpackers rewrite it in each file to the app's.
///
/// A function, not a constant: the folder is kept backwards in the program,
/// so the rewrite never reaches pkg's own copy of it. pkg is a package too,
/// and pkg 3, unpacked into sqIDE's folder, had its copy rewritten to
/// sqIDE's: it then took sqIDE's folder for sqterm's and rewrote nothing it
/// installed after (2026-12-24).
const char* built_prefix() noexcept;

/// What to write over `from` (a package's build folder; null or empty:
/// built_prefix()) in the files unpacked into `prefix`, into `out` (cut to
/// `out_size`): 1 when `prefix` is another folder, 0 when it is `from` by any
/// name. /data/user/0/<app>/... is given as /data/data/<app>/..., which is
/// shorter.
int relocation_of(const char* prefix, const char* from, char* out, unsigned long out_size);

/// In the file at `path`, `from` rewritten to `to`. A text file's every one,
/// as long as `to` is; a binary's (one with a NUL in its first 8 KB) in
/// place: the rest of the C string it is in moved up and ended with NULs, so
/// nothing after moves, and only where `to` is no longer than `from`. 1 when
/// it was rewritten, 0 when it held no `from`; -1 when it failed, and why
/// into `error`.
int relocate_file(const char* path, const char* from, const char* to, char* error,
                  unsigned long error_size);

/// One installed package mended: `meta` holds its manifest.json. The files
/// its manifest lists as holding its build folder (holds_prefix) that still
/// hold it, rewritten to `prefix`'s folder; for a manifest without the list,
/// every file and link once (recorded in `meta`/relocated), or always when
/// `every` is not 0 (pkg relocate). The number rewritten; -1, and why into
/// `error`, when one failed.
long repair_package(const char* prefix, const char* meta, int every, char* error,
                    unsigned long error_size);

/// repair_package for every package installed in `prefix` (its
/// var/lib/sqterm/pkg/), as the app starts: the number rewritten, or -1 and
/// the first failure into `error` (the others are still mended).
long repair_prefix(const char* prefix, char* error, unsigned long error_size);

}  // namespace sqterm
