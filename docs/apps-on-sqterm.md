# An app built on sqterm

How to make a new Android app (a sqsprite, say) that has sqterm's terminal,
prefix and packages, as sqIDE does, without building any package for it.
From docs/plans/packages-for-every-app.md, step 6 (Dec 25 2026).

## What it inherits, and what it doesn't

The app is a copy of sqterm with its history, and it takes sqterm's changes
by merging sqterm's main, as sqIDE does (`git fetch upstream && git merge
upstream/main`). It inherits; sqterm doesn't take anything back. Each app has
its own folder, `/data/data/<app id>/files/usr`, and never reads another
app's: Jesse's words, "I dont want the apps to messing with eachothers
memory space. Becuase their relationship ia inheritance. so its not
symmetrical."

What comes with every merge, unchanged, so keep these as sqterm has them:

| Folder | What it brings |
|---|---|
| `packages/` | the recipes; the app builds none of them (their keys must match sqterm's release) |
| `sq_app/src/unpack*.cpp`, `sq_app/pkg/` | the unpacker and pkg: each package rewritten from the folder it was built for to the app's, and the repair at each start |
| `squared/` | the framework the app and its packages build against |
| `tools/fetch_packages.sh` | the packages, from sqterm's `packages` release |

The app's own work goes in new files, so the merges stay clean.

## Making one

1. Copy sqterm with its history (a new repository from sqterm's, or a clone
   pushed to a new one), and add sqterm as `upstream`.
2. Give it its own app ID in each place sqterm names its own:
   - `build.lua`: `app.package` (and `app.name`);
   - `sq_android/AndroidManifest.xml`: `package`, and the file provider's
     `android:authorities` (`<app id>.files`; two apps can't share one);
   - `sq_app/src/main.cpp`: the ID given to `start_settings`.
3. Build and install it: `sqmake --debug install` after
   `tools/fetch_packages.sh` (the packages the APK carries).

That is all. The app takes its folder from Android (`getFilesDir()`), and the
packages land there: they are built for a placeholder folder (`bash
packages/build.sh --prefix`), and each file that keeps it is rewritten to the
app's folder as it is unpacked. `pkg install` in the app's terminal does the
same for the packages the APK doesn't carry.

## The one limit

A program that keeps the folder is rewritten in place, so the app's folder
can be no longer than the placeholder: 127 characters. `/data/data/` plus
`/files/usr` leaves about 100 for the app ID, and longer still where
`/data/user/0/` names the same folder (the unpacker uses `/data/data/`).

## When something is wrong

- `pkg relocate` in the app's terminal rewrites, in each installed package,
  the files its manifest lists that still keep the folder it was built for;
  `pkg relocate --all` looks at every file. The app does the first at every
  start, so a restart mends the same.
- `pkg info NAME`, then the manifest in `$PREFIX/var/lib/sqterm/pkg/NAME/`:
  `built_prefix` is the folder it was built for (none: sqterm's own, a
  package from before pkg 5), `holds_prefix` the files that keep it.
