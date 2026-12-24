# Packages for every app built on sqterm

A plan, Dec 24 2026. Status: step 1 built; step 3's build folder decided
(Jesse, Dec 24 3:15 PM: "Long stand-in folder").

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
