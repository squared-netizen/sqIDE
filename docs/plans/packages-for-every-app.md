# Packages for every app built on sqterm

A plan, Dec 24 2026. Status: step 1 built (pkg 4, PR 210); step 3's build
folder decided (Jesse, Dec 24 3:15 PM: "Long stand-in folder"); steps 2 to
6 worked out below ("Steps 2 to 6, in detail"). Built: the reading half of
step 2 and step 5 (pkg 5, PR 214); the rest of steps 2 to 4 (PR 215, every
package rebuilt for the placeholder); step 6 (docs/apps-on-sqterm.md).

## The goal

Jesse's words: "say i make a sqsprite app, and i build it on sqterm, i dont
want to reinvent the entire ecosystem every time i use sqterm as a
foundation." And: "we need to the greatest degree possible standardize the
folders." The apps keep separate folders on purpose: "I dont want the apps
to messing with eachothers memory space. Becuase their relationship ia
inheritance. so its not symmetrical." A rewrite of the packages is allowed
if it is needed, as long as it is not a hack.

So: one set of packages, built once, that installs and works in the folder
of any app that inherits sqterm (sqterm, sqIDE, a future sqsprite), with no
app reading another's folder and no per-app rebuild.

## Where it stands

Packages are built for sqterm's folder, `/data/data/dev.squared.sqterm/files/usr`
(39 characters). Some keep it in them: zsh's `/etc/zshrc`, git's prefix (its
system config, exec path and templates hang off it), Lua's module paths,
clang's `.cfg` files, `#!` lines. Since pkg 3 (Nov 24), both unpackers, the
app's and pkg's (`sq_app/src/unpack.cpp`), rewrite that folder to the app's
in each file as it lands: text whole, a program in place, each C string
holding the folder ended early with NULs so nothing in the program moves.

### What went wrong in sqIDE (found Dec 24)

In sqIDE's terminal, git read `/data/data/dev.squared.sqterm/files/usr/etc/gitconfig`
and failed; `grep` found sqterm's folder in git, lldb, lua, clang's `.cfg`
files and the sqterm-* tools. The cause: **pkg is a package too.** pkg 3
held sqterm's folder as a constant (`built_prefix`). The app unpacked pkg
into sqIDE's folder and rightly rewrote that constant to sqIDE's folder, so
from then on pkg took sqIDE's folder for sqterm's and rewrote nothing it
installed. Everything installed with `pkg install` in sqIDE kept sqterm's
folder. Reproduced on a host build: pkg 3, relocated into a sqIDE-shaped
folder, installs git unrewritten; the fix below rewrites it.

Fixed in pkg 4 (this plan's first step): pkg keeps sqterm's folder
backwards, where the rewrite cannot reach it, its build fails if the folder
shows up in it as it reads, and `pkg relocate` rewrites what pkg 3 left.

### The limit that stays

A program is patched in place, so the new folder must be no longer than
the one it was built for. sqIDE's (`dev.squared.sqide`, 38) fits. A
`dev.squared.sqsprite` app's folder is 41 characters: today every program
that keeps the folder would refuse to install there. That is the part of
the goal the current design cannot meet.

## What others do

- **conda** ([Making packages relocatable](https://docs.conda.io/projects/conda-build/en/24.1.x/resources/make-relocatable.html)):
  packages are built in a placeholder prefix padded to 255 characters
  (`_placehold`), files holding it are listed in the package
  (`info/has_prefix`), and the installer rewrites text files whole and
  binaries in place with NUL padding, our way. The prefix was raised from 80
  to 255 characters in conda-build 2.0, and packages built with the short one
  had to be rebuilt. The lesson: pad once, generously.
- **Spack** ([Build caches](https://spack.readthedocs.io/en/latest/binary_caches.html)):
  rewrites paths in cached binaries on install; a binary built with a short
  path can't move to a longer one, so the docs recommend `padded_length`
  (128 in their example) when building.
- **Homebrew** ([Bottles](https://docs.brew.sh/Bottles)): bottles carry
  placeholders such as `@@HOMEBREW_PREFIX@@` in text files, replaced on pour,
  and fix binaries with the platform's tools (install_name_tool, patchelf);
  bottles that can't move are marked as such.
- **Termux** ([file system layout](https://www.github.com/termux/termux-packages/wiki/Termux-file-system-layout)):
  packages are compiled for `/data/data/com.termux/files/usr` and nothing
  rewrites them; a fork with another package name needs its own builds of
  everything, "at least until Dynamic Variables is implemented". That is the
  per-app rebuild Jesse wants to avoid.
- **Run-time relative paths**: some programs can find their files from where
  they are instead of a built-in folder. git has `RUNTIME_PREFIX` (paths
  from the executable's own location), clang's config files can say
  `<CFGDIR>` for their own folder, ELF libraries can use `$ORIGIN`, and Lua's
  paths can be set from the executable's folder with a small patch. Each needs per-package work, but leaves
  nothing to rewrite.

## The plan

1. **pkg keeps the folder out of reach** (done here, pkg 4): `built_prefix()`
   kept backwards; the recipe checks pkg holds no build folder;
   `pkg relocate [NAME...]` rewrites files and links an earlier pkg left.
2. **The pack step records what holds the folder.** Each package's manifest
   lists the files that keep the build folder (conda's `has_prefix`), found
   when it is packed. Install rewrites those, then checks that none still
   holds it, and fails by name if one does. CI relocates every package into a
   shorter and a longer test folder and checks the same, so a package that
   can't move is found before it ships.
3. **Build for a long placeholder folder, once.** Packages are built for a
   placeholder folder padded to 127 characters, which no app uses. Every app,
   sqterm included, has it rewritten to its own folder at install, so sqterm
   is no longer a special case and any app whose folder is 127 characters or
   less (an Android package name of about 100) works with the same packages.
   This is the one full rebuild of the release.
4. **Relative where the program allows it.** git with `RUNTIME_PREFIX`,
   clang's `.cfg` with `<CFGDIR>`, `$ORIGIN` for libraries, Lua's paths from
   its executable (a patch): fewer files to rewrite, and each one that drops out of the
   list in step 2 is a rewrite that can no longer go wrong.
5. **The app heals what slipped.** At start, an app checks the step 2 lists
   against its folder and rewrites any file still holding a build folder
   (the same code as `pkg relocate`), so a package installed by an older pkg
   repairs itself.
6. **An app on sqterm, written down.** A page for a new app built on sqterm
   (sqsprite): it takes its folder from Android and nothing else; the
   packages, pkg and the repair come with sqterm.

### The end goal

Any sqterm-based app installs the one release's packages into its own
folder and they work there: no app reads another's folder, nothing is built
per app, and a package that can't move fails CI instead of failing on a phone.

### Later, if wanted

- A `pkg check` that reports what holds a build folder without changing it.
- Packages shared between apps through one copy in shared storage, each app
  unpacking its own (no shared execution, which Android forbids anyway).
- Signed packages, checked before rewriting.

## The question (answered)

Should packages be built for a long placeholder folder (step 3), so any app
on sqterm can install them, or stay built for sqterm's folder, which only
fits apps whose folder is no longer than sqterm's?

I'd build for the placeholder: it's the one change that lets sqsprite and
any later app use the packages, and it costs one rebuild of the release.

Jesse's pick: **Long stand-in folder**.

## Steps 2 to 6, in detail (Dec 24)

### What holds the folder today

From the release as it is (34 packages, sqterm's folder, 39 characters):

| Package | Programs | Text files |
|---|---|---|
| ncurses | tic, infocmp, tput, clear, tset, toe (the terminfo folder; tic's temporary file and termcap) | |
| zsh | zsh (9 folders: etc/zsh*, functions, terminfo, modules, tmp) | etc/zshrc, two run-help scripts |
| bash | bash (terminfo, bashdb) | |
| make | make (lib, include) | |
| lua | lua5.4, liblua5.4.a (`package.path` and `cpath`) | luaconf.h |
| git | git, git-shell and six in libexec (the prefix, and bin/bash) | 18 scripts (`#!`) |
| sysroot | | clang.cfg, clang++.cfg |
| pkg | pkg (pkg 3's constant; pkg 4 keeps it backwards) | |
| sqterm-tools | sqterm-api (the prefix, as a fallback for `$PREFIX`) | |
| lldb | lldb, lldb-argdumper, lldb-dap, lldb-server, liblldb.so (RUNPATH `usr/lib`) | |
| neovim | nvim (share/nvim, lib/nvim, the XDG folders) | |
| zlib | | zlib.pc |

The other 22 (llvm, runtimes, curl, coreutils, the sq tools, squared,
the neovim plugins) hold nothing. No package has a symbolic link that names
the folder.

### Three dangers found

- **A length the compiler worked out.** In C++, `std::string p =
  "/data/data/dev.squared.sqterm/files/usr"` is built with its length known
  when it was compiled (39). Rewritten in place to a shorter folder, the
  string keeps that length and ends in NULs, so `p + "/var/run/sqterm.sock"`
  names the wrong file. sqterm-api does this (sq_app/cli/sqterm_cli.cpp). A
  folder one shorter, sqIDE's, hid it; a placeholder of 127 rewritten to 38
  would show it every time. So a program that keeps the folder must use it
  as a C string, or find it at run time (step 4), and a test has to run the
  programs after a rewrite, not only look at their bytes (step 2).
- **tar's 100 bytes.** A ustar archive keeps a link's target in 100 bytes. A
  link naming a 127-character folder can't be packed. None does today; the
  pack step will refuse one (links into the prefix are made relative).
- **Old pkg on the phones.** pkg 3 and 4 rewrite only sqterm's folder. Given
  a package built for the placeholder, they would install it unrewritten.
  So they must never see one (below, "Moving over").

### Step 2: the manifest says what holds the folder

Each package's manifest gains two fields under `consumers.sqterm`:

- `built_prefix`: the folder it was built for. A manifest without it was
  built for sqterm's folder (every package before this step).
- `holds_prefix`: each file that keeps that folder, with `"text"` (rewritten
  whole) or `"program"` (C strings rewritten in place).

`packages/build.sh` writes them as it packs, after stripping, and refuses a
package that:

- has a symbolic link whose target names the prefix (make it relative);
- holds the build machine's folders (its work folder or sqterm's checkout):
  a path that only exists where it was built;
- holds sqterm's old folder (`/data/data/dev.squared.sqterm/files/usr`), so
  nothing keeps a folder that is no longer rewritten.

The unpackers (the app's and pkg's) read `built_prefix` from the manifest
and rewrite it in every file they unpack, as pkg 4 does for sqterm's folder
(a manifest without it: sqterm's). The list is for the app's check at each
start (step 5); whether it is right is checked before anything ships, on CI
(below), not on the phone. As built (PR 214): the tarball reader rewrites
once the archive is in, so the manifest is read whatever its place.

**CI checks before anything ships.** A new job relocates every package with
the same unpacker, built for the build machine, into a short folder (20
characters) and a long one (126), and checks that nothing still holds the
placeholder. Then it builds the programs that keep the folder for the build
machine (`build.sh --host-test`, for the placeholder too), relocates them,
and runs each once: zsh reads its zshrc, git finds its system config and
exec path, lua's `package.path` names the new folder, tic writes an entry,
make lists its folders, sqterm-api names its socket. A program that worked
out a length at compile time fails here, not on a phone.

### Step 3: one placeholder folder

`SQ_PREFIX` in build.sh becomes the placeholder: 127 characters, ending in
`/usr` as an app's does, starting with `/_sqterm_placeholder_` and padded with
`_placehold`, so it can never be an app's folder (an Android package name has
no leading underscore folder) and is easy to spot in a file. Every app,
sqterm included, has it rewritten to its own folder at install, so sqterm is
no longer the special case: `relocate_target` rewrites whenever the
package's `built_prefix` differs from the app's folder.

127 leaves room for an app folder of `/data/user/NNN/` plus a package name of
about 100 characters. It stays under the 128-byte `#!` limit of Android 9's
kernels, though nothing runs a script before its `#!` line is rewritten.

### Step 4: relative where the program allows it

Done in the same rebuild, so the release is rebuilt once:

- **git**: built with `RUNTIME_PREFIX`, so its system config, exec path and
  templates are found from where `bin/git` is (`/proc/self/exe`). Only the
  shell it runs (`bin/bash`) stays a rewrite in its programs, and its
  scripts' `#!` lines (text, rewritten whole).
- **sqterm-api**: `$PREFIX`, else two folders up from its own program; no
  folder built in, which also mends the danger above.
- **zsh's zshrc**: its fallback for an unset `$PREFIX` was sqterm's folder
  written out; it is now `@SQ_PREFIX@`, filled in by the recipe.

Kept as rewrites, checked by the CI runs: ncurses, zsh, bash, make, neovim,
lldb, clang's `.cfg` and Lua. As built, two of the plan's changes were
dropped:

- **clang's `.cfg`**: `<CFGDIR>` was tried on Nov 17, and clang 23.1.5 on
  the phone passed it on unexpanded (`stdio.h` not found; the sysroot
  recipe says so). It stays the folder, as text, rewritten whole.
- **lldb's RUNPATH**: `$ORIGIN` has to pass through CMake, ninja and a
  shell, which only a full lldb build (hours) would show. A RUNPATH is a C
  string the loader reads as one, so the rewrite is safe; it stays. Lua's paths can only be found from the program on Windows; a patch
for Linux would also take the folder from any program that embeds
liblua5.4.a, which is wrong for them. Its paths are C strings used as such,
so a rewrite is safe.

### Step 5: the app repairs at start

Before the shell starts, the app reads each installed package's manifest
(`var/lib/sqterm/pkg/<name>/manifest.json`) and checks its listed files for
its `built_prefix`, rewriting any that still hold it. That reads a few dozen
files, not the whole prefix. For a manifest without a list (an old package),
it checks every file once for sqterm's folder and writes the list it found
beside the manifest, so the next start reads only those. `pkg relocate` is
the same code (moved into unpack.cpp, which the app and pkg share). So a
package an old pkg left unrewritten mends itself the next time the app
starts.

### Moving over

- pkg 5 and the app read `index-4`: the cartridges built for the
  placeholder, with the new manifests.
- `index` and `index-3` stay as the last release built for sqterm's folder
  and are no longer rewritten, so pkg 3 and 4 keep installing packages they
  can rewrite. `tools/prune_release.sh` keeps every archive those two name.
- The phones move with an update of the app: the APK carries pkg 5 and the
  bundled packages built for the placeholder, and the app puts them in place
  as it does for any new set. The non-bundled packages already installed
  (git, llvm, lldb) keep working, rewritten by step 5, until `pkg upgrade`
  brings their new builds.

### The pull requests

1. This plan (docs only).
2. **Reading** (no package rebuilt but pkg): the unpackers and pkg read
   `built_prefix` and `holds_prefix`, check after rewriting, the start
   repair, `pkg relocate` moved into the shared code, pkg 5 reading
   `index-4`. Old manifests behave as now. sqIDE merges it.
3. **The rebuild**: build.sh's placeholder and checks, the manifest's fields,
   the recipes in step 4, the CI relocation job, `index-4` published and the
   old indexes left as they are. Every key changes, so CI rebuilds every
   package once (llvm takes hours). Then sqterm's and sqIDE's APKs are built
   from it.
4. **Step 6**: `docs/apps-on-sqterm.md`.

### Step 6: an app on sqterm

A page for a new app (sqsprite): a copy of sqterm with its history, as
sqIDE is, merging sqterm's main; its own app ID, and its folder from Android
(`getFilesDir()`), nothing else. `packages/`, `sq_app/` and `squared/` stay
as sqterm's, so the packages, pkg and the repair come with every merge. It
never reads another app's folder. Its folder must be 127 characters or less.
