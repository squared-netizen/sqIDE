# Workspaces inside a workspace

A plan, Dec 25 2026. Status: research done; questions 1, 2 and 4 answered,
3 answered in another conversation (to be written here). Sprint A built
(square PR 21, sqgame PR 254); square 0.9.0 waits on its tag. Sprint B's
layout signed off (Jesse, Dec 25: "start on the nested workspace plan")
and built in sqIDE. Question 3 is taken as (a), tap opens it as its own
workspace, until Jesse's answer elsewhere is found (one at a time, in the order of "Open questions" below). Nothing is
built yet.

## The goal

Jesse's words (Dec 25): "in sqIDE subworkspaces like the player should be
discoverable."

Today the Workspaces screen shows sqgame, vkcheck, glcheck and hello, and
sqgame's Home shows its buttons (Code, Build, Install, Test, tool,
install-tool, plugin). Nothing on either screen says that `~/sqgame/player`
exists, so the player can only be reached from the terminal
(`cd ~/sqgame/player && sqmake --debug ...`).

The end goal: from sqIDE alone, with no terminal, you can see that a
workspace holds other workspaces, open one, and use its buttons (Build,
Install, its actions such as `dev-tiles` and `cartridges`), and get back to
the one that holds it.

## Where it stands

Two separate things hide the player.

1. **square's `find` stops at the first workspace.** `square --json find
   HOME` (square, `src/survey.cppm`) walks HOME four folders deep, and once
   a folder is a workspace it does not look inside it: "a workspace's inside
   is the workspace's". sqIDE's Workspaces screen shows exactly what `find`
   returns (`sq_app/src/ide/workspaces.cpp`, `Workspaces::find`).
2. **The player is not a workspace to square.** A workspace is a folder
   holding `SQ-INF/manifest.json` of kind `workspace` (design.md: "Every
   workspace is a squared cartridge"). `~/sqgame/player` has a `build.lua`
   for sqmake but no `SQ-INF/`, although its README calls it "a workspace of
   squared's Android template (`template.android.cpp` 0.11.0)". So even a
   `find` that looked inside sqgame would not list it, and opening it would
   fail at `square info`.

What sqgame holds today, as square would see it if it looked inside:

| Folder | SQ-INF kind | Shown if find looked inside |
| --- | --- | --- |
| `player/` | none (a `build.lua` only) | no |
| `docs/research/gridworld/workspace/` | `workspace` | yes |
| `cartridge/` | `package` | no (not a workspace) |
| `plugins/plugin.sqgame/` | the plugin's | no |
| `test/data/universe.colony/`, `campaign.first-landing/` | `universe`, `campaign` | no |

So the one nested workspace square knows of is the GridWorld research copy,
and the one Jesse means is not marked as a workspace at all.

## What others do

- **Eclipse** has both ways, as a setting. The Project Explorer's menu has
  **Projects Presentation**: Flat, where "physically nested projects should
  be shown as root elements", or Hierarchical, where they show "under their
  parent project in place of their corresponding folder"
  ([Project Explorer view](https://help.eclipse.org/latest/topic/org.eclipse.platform.doc.user/reference/ref-27.htm);
  [the feature's announcement](https://blogs.eclipse.org/post/wayne-beaton/nestedhierarchical-view-projects)).
  What users said before Hierarchical: a file inside a nested project shows
  up more than once, "a resource appears N times due to it being traceable
  from several projects", which m2e's developers called a workspace
  limitation needing a fix "at platform level"
  ([m2e-users](https://www.eclipse.org/lists/m2e-users/msg03380.html)).
  Lesson: a nested workspace should replace its folder, not be listed twice.
- **Android Studio and IntelliJ (Gradle)**: one project, many **modules**,
  each with its own build file and buildable on its own; the Android view
  lists modules at the top instead of the folder tree
  ([Projects overview](https://developer.android.com/studio/projects)).
  Modules are declared in the root's `settings.gradle`, not discovered. A
  build file in a subfolder that is not declared is offered, not loaded:
  IntelliJ "doesn't automatically import Gradle files from subdirectories.
  It prompts the user to import or ignore them", and users complain when it
  finds ones they never wanted, such as under `node_modules`
  ([JetBrains support](https://intellij-support.jetbrains.com/hc/en-us/community/posts/360010773660/comments/360003200000);
  [Gradle projects](https://www.jetbrains.com/help/idea/work-with-gradle-projects.html)).
- **Xcode**: a workspace is "a container for several related projects",
  added by hand; Apple's note says to add each project "at the root level of
  the workspace, not as a subproject of another project"
  ([Managing multiple projects](https://developer.apple.com/documentation/xcode/managing-multiple-projects-and-their-dependencies)).
- **VS Code**: folders are opened, not found (multi-root workspaces). Its
  git support scans for nested repositories since 1.72
  (`git.repositoryScanMaxDepth`). The long-running request was "when
  sub-gits exist in a project, those should get detected automatically"
  ([vscode#41565](https://github.com/microsoft/vscode/issues/41565)). The
  Project Manager extension auto-detects projects under base folders, and
  users asked it to show "repositories as parent nodes and detected
  workspaces as children that can be opened directly"
  ([discussion 612](https://www.github.com/alefragnani/vscode-project-manager/discussions/612)).
- **Neovim**: one project, wherever `:pwd` is; root plugins (project.nvim
  and the like) climb from the current file to the nearest marker, so a
  file in `player/` belongs to the player if `player/` has its own marker.
  The complaint: "there is one project, and it is wherever `:pwd` points"
  ([Neovim thinks in one directory](https://dev.to/snskarora/neovim-thinks-in-one-directory-dfi)).

What this says for sqIDE:

1. **One definition.** Every tool above marks a project with one file
   (`.project`, `build.gradle`, `.xcodeproj`). squared's is
   `SQ-INF/manifest.json`. Using it keeps square, sqIDE and sqpg agreeing.
2. **Found or declared.** VS Code's git scan finds nested ones, with
   nothing to keep in step by hand; Gradle (`settings.gradle`) and Xcode
   list them, so nothing shows that was not meant to and nothing is
   walked. Jesse chose declared (question 4).
3. **Shown once, beside or under the parent, never twice**: Eclipse's
   Hierarchical view is the one users asked for.
4. **A way to leave one out** (IntelliJ's ignore), for copies such as the
   GridWorld research folder.

## The plan

The recommended answers below are my picks; the open questions decide them.

### square (its own repository)

- **The outer manifest lists what it holds** (question 4): a list of
  folders, relative to the workspace, in its square section:
  `consumers.square.holds: ["player"]`. Each must hold its own
  `SQ-INF/manifest.json` of kind `workspace` (question 1). Nothing is
  found by scanning: a nested workspace that is not listed (today the
  GridWorld research copy) does not show.
- **`find` reads that list.** For each workspace it finds, it reads the
  listed folders and adds a card for each, with `"inside": PATH`, the
  workspace that holds it. **One level deep only** (question 2): a held
  workspace's own `holds` is not followed, and `find` puts it in
  `problems`. The list stays flat, so sqIDE today keeps working and simply shows
  more cards until it reads `inside`. A listed folder that is missing or
  has no workspace manifest goes in `problems`, with why.
- **`info` says what a workspace holds**: `"holds": [{"path", "title"}]`,
  for Home, from the same list.
- **`verify`** reports a listed folder that is not a workspace, and a held
  workspace that lists workspaces of its own (one level deep only).

### sqgame

- **The player gets its manifest**: `player/SQ-INF/manifest.json`, kind
  `workspace`, `id` `local.sqgame.player`, made from
  `template.android.cpp@0.11.0`, with the Android template's roles. Then
  `square info` and `roles` know it.
- **sqgame's manifest lists it**: `"holds": ["player"]` in its square
  section, so `find` shows it, and so does sqIDE.

### sqIDE

- **Workspaces screen** (question 2): each held workspace is its own card,
  indented under the card of the workspace that holds it, in the order the
  outer manifest lists them; any number of them, one level only. They are
  not repeated at the top level (Eclipse's lesson: once, under the parent).
  The held cards move with their parent when the list is sorted newest
  first. The exact look (indent width, a line joining them) goes in the
  layout spec for your sign-off.
- **Home**: a held workspace's Home says which one holds it (`in sqgame`
  after its template), with a button back to it (`Open sqgame`, after
  Code).
- **Opening one** makes it the open workspace, as any card does: its own
  Home, its own nvim on Code, the terminal `cd`s into it.

### The layout of the Workspaces list (for sign-off)

```
 Workspaces
 ┌──────────────────────────────────────────┐
 │ sqgame                                   │
 │ local.sqgame 0.1.0 · template.package    │
 │ /data/.../files/home/sqgame              │
 └──────────────────────────────────────────┘
   │ ┌──────────────────────────────────────┐
   └─│ player                               │
     │ local.sqgame.player 0.1.0 · android  │
     │ /data/.../home/sqgame/player         │
     └──────────────────────────────────────┘
 ┌──────────────────────────────────────────┐
 │ vkcheck  ...                             │
```

- A held card is the same card as any other (same button, same three
  lines), indented one step (24 px at the default scale) under its holder,
  with a thin line in the skin's quiet colour joining it to the holder's
  left edge.
- Held cards follow their holder in the order its manifest lists them, and
  move with it when the list is sorted newest first; they are never shown
  at the top level.
- Tapping one opens it as any card does. Its sheet (Open, Terminal here,
  Export, Close, Delete) is the same, except that Delete also says the
  holder still lists it.
- No new button, drawer entry or tab.

Until Sprint B, sqIDE as it is shows a held workspace as a plain card right
after its holder, because square 0.9.0 lists it there.

### Sprints and tasks

1. **Sprint A: find them** (square, sqgame)
   - square: the `holds` list in the manifest (spec and reading it).
   - square: `find` follows `holds`; cards carry `inside`; bad entries in
     `problems`; tests.
   - square: `info` lists `holds`; `verify` checks it.
   - sqgame: the player's manifest, and `holds` in sqgame's.
2. **Sprint B: show them** (sqIDE; needs your sign-off on the layout first)
   - Workspaces: held cards indented under their parent, one level.
   - Home: the held one's "in sqgame" line and way back.
   - The left drawer's sqIDE card: the open workspace's parent, when it has
     one.

## Extension options (later, not in the sprints)

- **Add or remove one from sqIDE**: an Add and a Remove on Home that edit
  the outer manifest's `holds` (through square, `square hold DIR` and
  `square release DIR`), so nobody edits JSON by hand.
- **Make one from Home**: New inside the open workspace (`sqpg new -o
  sqgame/NAME`), so a new player-like part is born with its manifest and
  is added to the outer `holds`.
- **Adopt a folder**: a `square adopt DIR --template ID` that writes the
  manifest for a folder that has a build but no `SQ-INF/`, and lists it in
  the outer `holds`.
- **Build together**: the parent's Build also builds what it holds (a
  composite build, Gradle's `includeBuild`), when a build needs it.
- **The plugin knows its player**: the sqgame plugin's Run reads the play
  library's place from the held workspace instead of the fixed
  `player/build/debug/libsqgame-play.so` (decision 74).

## Open questions

Asked one at a time; each answer is written here with the date.

1. **What counts as a workspace inside another?** (a) only a folder with its
   own `SQ-INF/manifest.json`, so the player gets one (my pick: one
   definition for every tool); (b) any folder with its own `build.lua`; (c)
   both, the second kind shown as builds rather than workspaces.
   **Answered Dec 25, Jesse: "Only with a manifest".** So the player gets
   its own `SQ-INF/manifest.json` (Sprint A), and a folder with only a
   `build.lua` is not a workspace.
2. **Where do they show?** (a) on the parent's Home as an Inside row, plus a
   line on its card (my pick); (b) as their own cards in the Workspaces
   list, indented under the parent; (c) Home only.
   **Answered Dec 25, Jesse: "Indented cards under the main workspace.
   Their can be any number of nested workspaces but only one deep."** So
   (b), with any number held and one level only.
3. **What does opening one do?** (a) it becomes the open workspace, with a
   way back to the parent (my pick); (b) the parent stays open and Home's
   buttons switch to act on the held one.
4. **Which ones show?** (a) every one found, with Hide later (my pick); (b)
   only the ones the parent's manifest lists.
   **Answered Dec 25, Jesse: "inner workspaces must be listed in the
   outters manifest", because "that way the tools know where to look and
   dont spend too much time looking".** So (b): the outer manifest's `holds` is the list,
   and no folder scan finds them. With question 1, an inner workspace needs
   both its own manifest and a line in the outer one.

## Notes

- The ask uses "subworkspaces like the player", but the player is not a
  workspace to square today (no manifest), only a folder with a build; the
  first question settles which one is meant.
