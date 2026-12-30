# Home as cards

Plan, 2026-12-26; questions 1 to 4 answered 2026-12-27 (below). Not built from until all are answered.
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
- **A card per group.** sqIDE's own first: Build (Build debug, Build
  release, Build console), Run, Install, Test (the workspace's code,
  squared's), each only when the build answers it; then the build file's
  groups in the order they first appear; Other last. The card's lines say
  what the group does; tapping the card's body runs nothing. Each verb
  variant and each action in the group is its own labeled sub button.
- **Open card**: Code, GUI editor, Files, Terminal here, the holder
  (Open sqgame). Screens, not runs.
- **Signing key** stays a card of its own while there is no key.
- A build file adds a sub button by naming the group in its action:
  `action{name = "dev-tiles", group = "build", desc = "...", cmd = ...}`.
  sqmake passes `group` through its plan; sqIDE places the button. A refresh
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

## Answers

1. **What a card's tap does** (Dec 26 pick "Run in the card's mode",
   replaced Dec 27). His words, Dec 27: "My idea was for switches, or
   command variants to get a sub button each. So we dont need three cards
   for build, we get build debug, build release, maybe a build console.
   Similar for others. Maybe for testing we can test the user code
   separate from squared code." And on the tap: "I dont want surprising
   behavior. So which ever leads to that." So the card body runs nothing;
   every run is a labeled sub button (Build debug, Build release, Build
   console), and there are no mode toggles to remember.
2. **How an action names its card** (Dec 27): a `group` field on
   `action{}`, defined once as where an action is listed in any UI: Home's
   cards, the Commands sheet's headings, sqmake's help. One card per group.
   An action with no group is in group "other" (the same as
   `group = "other"`), shown last. Order: sqIDE's own groups (Build, Run,
   Test) first, then groups in the order they first appear in build.lua.
   square is unchanged: groups come from sqmake's plan.
3. **Build console** (his words, Dec 27): "the console on start build.
   That way if your code crashes on android you can get to the apps
   private memory and export the crashlog without rooting your phone." A
   variant that starts the app with the in-app Console open from launch.
4. **Test**: may split into the workspace's own code and squared's.
6. **Run output** (Dec 27, "A line on the card, a tab"): the running card
   shows one line; the whole output opens in a tab of its own. His words:
   "I like the line idea. I had actually planned a specific line oriented
   build output. I think warnings and errors should get maybe some orange
   and red symbols for warning and errors. maybe as sub buttons on the
   build output line?" (Dec 24: "a simple line progress bar and dumped
   warnings and errors".) So the line carries an orange warning count and
   a red error count as its own sub buttons, each opening the tab at those
   lines. The rest of his planned line is asked, since it is not written
   down.
5. **The screens** (Dec 27, "Open card"): Code, GUI editor, Files, Terminal
   here and the holder (Open sqgame) are the sub buttons of an Open card at
   the top, so every button on Home works the same way.

7. **The build line** (decided 2026-12-28 while Jesse was away, his word:
   "Choose you recommendations unless it conflicts with my priorities"):
   the run's card shows its title and state, sqmake's step ("step 412 of
   708") and a bar, then its error count as a red button and its warning
   count as an orange one (squared's new "danger" and "warning" button
   styles), and Output. A count tapped shows only those problems, each
   with its code and notes, a file's opening it in Code; Output shows all
   of it. The output tab stays closed until asked for, except when a run
   fails with nothing counted. His Dec 24 words fit it: "a simple line
   progress bar and dumped warnings and errors". He can change it on his
   return.

## Questions left (one at a time)

None.

## Sprints and tasks

Sprint (hard): Home as cards
- [x] sqmake: `action{group = ...}` kept and given in the plan (`actions:
      [{name, description, group}]`); help sorted by group; spec and tests
      (sqmake PR 27, 0.14.0)
- [x] The Build console variant (the template's: start with the Console
      open, for a crash log without root). Not on Home until it works, so
      no button says more than it does.
- [x] sqIDE: Home builds cards from the plan (Open, Build, Run, Test, then
      the build file's groups, Other last), each action's description on
      its card's lines; the ask cards (Add kit, Console, Signing key) on top
- [ ] Files on the Open card (`:SqFiles` and the left drawer show them now)
- [x] squared: Android's actions (logcat, devices, console, uninstall) in
      group "device"; a card with only buttons is never drawn pressed
- [ ] sqIDE: refresh reads the plan again. The drawer's Refresh does;
      build.lua's time changed when Home is shown does not yet
- [x] sqgame player/build.lua: its actions name their groups
- [x] docs/design.md's Home section rewritten

Tasks
- [x] Test build for Jesse's phone
