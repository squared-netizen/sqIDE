# Home as cards

Plan, draft 2026-12-26. Not built from until its questions are answered.
Part of the task "Make sqIDE usable for working on sqgame and player".

## Jesse's vision, in his words

> "The home screen needs work. I think we need to turn those bottons into
> card that cross the screen. The subbuttons on the carda can be options.
> For example the build button can have debug, releass, etc. Theae
> subbuttons could be build.lua actions where a square refresh pushes them
> onto the screen. So a user can add subbuttons." (Dec 26)

Two readings to check (his rule: point out ambiguity):

- **Debug and release are not build.lua actions today.** They are sqmake's
  `--debug` switch, which works on every verb (`sqmake --debug install`).
  An action is a named command a build file adds (`action{name, desc,
  cmd}`). So a card's options are of two kinds: the modes sqmake already has,
  and the actions a build file adds. The plan keeps both.
- **"a square refresh":** the verbs and actions come from sqmake's plan
  (`sqmake call` with `plan`), not from square. square's part is the
  workspace's info (title, id, template). The plan reads "refresh" as
  sqIDE asking both again: the Refresh in the right drawer, and whenever
  build.lua changes on disk.

## Where sqIDE stands

- Home (sq_app/src/ide/home.cpp) is a title, a subtitle, then every button
  in one wrapping row (a Flow): Code, Open (the holder), GUI editor (only
  when there are layout files), then sqmake's verbs, then build.lua's
  actions by name, then the signing key's buttons. Under them the state
  line, the command line, and the run's output.
- player's Home has 13 buttons of one size in two rows: Code, Open sqgame,
  Build, Run, Install, logcat, devices, console, uninstall, cartridges,
  dev-tiles, check-release. Nothing says what one does; debug or release
  can't be picked (Build is always release, `sqmake`).
- sqmake's plan already gives each action's description (`actions: [{name,
  description}]`); Home throws it away.
- squared's Card (gui/card.cppm) already has a title, wrapped lines, a tap
  of its own and a row of action buttons (`set_actions`). Home can be
  built from it with no new widget.

## What others do

- **Gradle (Android Studio's Gradle panel):** a task names its `group`
  ("build", "verification", "publishing"); the panel shows tasks under
  their group, and a project's own tasks join a built-in group or make
  their own. The closest match to "a user can add subbuttons".
- **VS Code tasks (tasks.json):** a task has a `group` ("build", "test")
  and one task per group is `isDefault`, which the Build and Test shortcuts
  run. The rest are picked from a list.
- **Android Studio and JetBrains run widget:** one Run and one Debug
  button beside a picked configuration; Build Variants (debug, release) is
  a separate panel. Two places for one choice is the common complaint.
- **Godot:** one-click deploy to a device, with export presets (debug or
  release) chosen once and remembered.
- **Material cards:** a full-width card with a title, supporting text and
  a row of actions at its foot; the card's own tap is the main thing,
  the buttons the others.

What carries over: a verb is a card; the card's tap runs it the usual way;
the mode is chosen on the card and remembered; a project's own commands
join a card by naming it, as Gradle's group does.

## End goal

- Home, top to bottom: the workspace's title and what it is (as now), then
  one card per thing it can do, across the screen, then the run's output.
- **Verb cards**, in sqmake's fixed order: Build, Run, Install, Test, each
  only when the build answers it. The card's lines say what the verb does
  here (the verb's `desc`), and the mode it will use. Its action buttons:
  Debug and Release (the one in use marked), then the build file's actions
  that name this card.
- **Actions that name no card** go on one card of their own, "More", each a
  button, its description shown when held or in the card's lines.
- **Open card**: Code, GUI editor, Files, Terminal here, the holder
  (Open sqgame). Screens, not runs.
- **Signing key** stays a card of its own while there is no key.
- A build file adds an option by naming the card in its action:
  `action{name = "dev-tiles", card = "build", desc = "...", cmd = ...}`.
  sqmake passes `card` through its plan; sqIDE places the button. A refresh
  (the drawer's Refresh, or build.lua changed) reads the plan again.
- While a run goes, its card shows it (state, Stop); the others are
  disabled, as the buttons are now.
- Nothing new runs at launch: the plan is read when Home opens, as now.

## Extension options (later, not in this plan's sprints)

- A plugin adds an option to a card (the sqgame plugin's "Play in sqIDE" on
  Run), which would end the two-Runs confusion. This crosses the Dec 21
  pick "plugins add commands only, he pins", so it waits for his word.
- Cards a user reorders or hides per workspace (kept in the workspace's
  sqIDE settings).
- An action's own options (arguments) asked in a small pane before it runs.
- sqmake's one-line progress and the problems list shown on the running
  card instead of the whole output.

## Questions (one at a time)

1. What a verb card's own tap does.
2. How an action names its card (`card =`, or Gradle's `group =`).
3. Whether Code, GUI editor and the holder become one Open card, or stay
   buttons over the cards.
4. Where the run's output goes while cards fill the screen.

## Sprints and tasks

Sprint (hard): Home as cards
- [ ] sqmake: `action{card = ...}` kept and given in the plan (`actions:
      [{name, description, card}]`); spec and tests
- [ ] sqIDE: Home builds cards from the plan (verbs, actions by card, More,
      Open, key), with descriptions; mode per workspace remembered
- [ ] sqIDE: refresh reads the plan again (drawer Refresh; build.lua's
      time changed when Home is shown)
- [ ] sqgame player/build.lua: its actions name their cards
- [ ] docs/design.md's Home section rewritten

Tasks
- [ ] Test build for Jesse's phone
