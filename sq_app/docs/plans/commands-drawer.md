# sqIDE Commands drawer spec

2026-12-18. Jesse answered all six questions on Dec 18 and said to start building. The editable copy is the Claude Doc "sqIDE Commands drawer spec"; this is the repo's copy.

## Vision

In Jesse’s words:

- Dec 14: “I am looking for minimal clutter. which is what i like about neovim.” “as for the right drawer i want it completely blank with commands being the only exception. the user is responsible for pinning.”
- Dec 15: “no splits. Everything gets its own tab.”
- Dec 16: the Commands button “should not be in a tab at the bottom of the screen, since that is reserved for file tabs. should be in the drawer at the bottom. pinned commands should be in a scroll pane that grows down. the command button should open a screen sized pane and provide the search bar grouping thing that ended up in the right drawer. the buttons are not equally sized. they layout different based on zoom.”

In one line: Code shows the text and the file tabs, nothing else. The right drawer is a quick command drawer: your pins, and one way into every command.

## What is there today (test-4a3c066)

From the code (sqIDE `sq_app/src/ide/commands.cpp`, `native_code.cpp`) and your Dec 17 screenshot:

- **Bottom bar:** a Commands button first, then the file tabs. It is the only way that bar holds anything other than files.
- **Right drawer:** the whole Commands pane, 340 units wide. From the top: a ‘:’ search line with Run, a Pinned section, then eleven group rows (File, Edit, Code, Refactor, Build, Debug, Git, Go to, App, Neovim), each with an icon, a count and a chevron button.
- **Pin rows:** a pin box, the command, and Unpin, Move up and Move down when held.
- **Sizes:** every row sizes to its own label, so the Neovim row is narrower than the others, and the widths shift when the text size changes.
- **Icons:** they draw as black squares. That is a bug, not a design choice.

## What other editors do

From how these tools work today (not a fresh reading of their sites):

- **VS Code:** the command palette is a search line over every command, on top of the editor, opened by a key. The most recently used commands come first. Nothing about it sits on screen until it is opened.
- **Neovim:** `:` with its completion menu. Nothing on screen until you type.
- **Android code editors (Acode, Spck):** a row of quick tools the user can change, and a full menu behind one button.
- **Godot:** a command palette like VS Code’s, with commands named by area.

The common pattern: a small set the user chose stays in reach, and everything else sits behind one search that takes the whole screen.

## The spec

### 1. Bottom bar: file tabs only

- The bottom bar holds the open files’ tabs and nothing else.
- The Commands button leaves it.

### 2. Right drawer: pins, then Commands

Top to bottom:

1. **Pins.** A scroll pane that starts at the top of the drawer and grows down by one button for each pin. It fills the drawer down to the Commands button (Jesse’s pick, Dec 18), then stops growing and scrolls.
2. **Commands.** One button, fixed at the bottom of the right drawer, where the thumb is (Jesse’s pick, Dec 18). No new drawer is needed.

Nothing else: no search line, no Run, no groups, no counts, no icons, no checkboxes. With no pins, the drawer shows only the Commands button.

- **Tap a pin:** it runs, and the drawer closes.
- **Hold a pin:** its quickref opens, with Unpin, Move up and Move down (this exists today).

### 3. The Commands pane: screen sized

The Commands button opens a pane that covers the whole Code screen (squared’s `Sheet`), with a close button. It holds what is in the right drawer today:

- the ‘:’ search line at the top, which searches as you type and runs on Enter;
- your pins first, under Pinned;
- every command in its group, shut until tapped open, with each group’s count.

A command row is its name and its Normal-mode key where it has one, with no icon. Only the group headers have icons (Jesse’s pick, Dec 18).

- **Tap a command:** it runs at once, and the pane closes (Jesse’s pick, Dec 18). A command that takes arguments runs with the arguments it was last run with (Jesse, Dec 18). The first time, with none remembered yet, a tap opens its form instead.
- **Hold a command:** a pane opens. For a command that takes arguments, it is a form to change them (Jesse, Dec 18), filled with the last ones, with Run. Under the form, or alone for a command with no arguments: its help entry and Pin (or Unpin).

This drops the pin boxes from every row.

**The argument form.** One field for each argument. sqIDE’s own commands name their arguments and what each completes from (`Command::first` today). A Neovim command gets one text field, completed as `:` completes it. Each command’s last arguments are kept in the preferences, so they outlast a restart. A pin keeps its own arguments: tapping it runs them, and holding it opens the same form, with Unpin, Move up and Move down.

### 4. One size for every button

- In the drawer, every button is the drawer’s full width and one height. Labels that do not fit are cut short with an ellipsis.
- In the pane, every row is the pane’s full width and the same height.
- That height is one touch target from the skin (48 units times the app’s UI scale).
- Pinch zoom and Code’s font size change the code text only. They never change the drawer or the pane.
- An equal-size button column is useful beyond sqIDE (sqterm’s drawer, sqgui), so it goes into squared’s GUI.

### 5. Defect fixed alongside

- **Icons drawn as black squares.** Cause not found yet. Fixed in its own change, before the layout work, since the pane’s group headers keep their icons.

### 6. Not in this spec

- **The GUI editor’s double tap as a right click.** That needs its own short spec: what the menu holds.
- **Plugin commands.** They join the pane as their own groups, as they do today.

## Work plan

### Sprint 1: Equal-size buttons in squared

A column of buttons of one width and one height, labels cut with an ellipsis, sized from the skin and not from the code font. Tested at three UI scales.

- Repos: squared, then vendored into sqIDE and sqterm.
- Done when: the same buttons have the same bounds at every label length and at every Code font size.

### Sprint 2: The new drawer and pane

- Repos: sqIDE.
- Done when: the bottom bar holds only file tabs; the drawer holds only pins and Commands; the Commands pane covers the screen; a tap runs, a hold opens the quickref.

### Tasks

- Fix the black-square icons.
- Move Pin and Unpin into the quickref and drop the pin boxes.
- Remember each command’s last arguments in the preferences, and build the argument form.
- Write this spec into `sq_app/docs/plans/commands-drawer.md` once Jesse has edited it here.
- Release a test build.

## Questions, all answered

1. **Which drawer:** answered Dec 18, Jesse chose the right drawer. The Commands button sits at the bottom of the right drawer, under the pins.
2. **Pins:** answered Dec 18, Jesse chose fill then scroll. Pins use the whole drawer above Commands before they scroll.
3. **Tapping a command in the pane:** answered Dec 18, Jesse chose run it at once. A command that needs an argument still fills the ‘:’ line.
4. **Pinning:** answered Dec 18, Jesse likes the long press. A hold opens one pane: the argument form where the command has arguments, then its help and Pin. No boxes on the rows.
5. **Icons:** answered Dec 18, Jesse chose group headers only. The full-screen pane’s group headers keep their icons; pins and command rows show text.
6. **Button height:** answered Dec 18, Jesse chose fixed size. Every button is full width and one touch target tall; only the app’s UI scale changes it, never Code’s zoom.

## As built (2026-12-18)

- **Rows:** squared's `Tree` for the pins and for the Commands pane, rather
  than a new widget: its rows are already one touch height from the skin's
  tree style, never follow Code's zoom, and hold and scroll the same way
  everywhere. squared PR 227 adds what was missing: a long name ends with
  "…" (`ellipsis_fit`), and `Tree::set_preferred_rows` lets the pins grow
  down to the Commands button and then scroll.
- **Icons:** the black squares were the icon texture outliving its
  activity's GL context (Android made a new activity in the same process,
  and the new context said nothing was lost). squared PR 226: a texture
  knows the native context it was made in and uploads again in a new one.
- **Last arguments:** kept when a command is run from its form (a hold),
  not when it is typed after ':', so a one-off `:w other.txt` never makes
  a later tap on `write` write somewhere else. An empty form forgets them.
- **Forms:** sqIDE's own commands that take arguments, and every Neovim
  command (nvim says when one takes none). A tap on one of sqIDE's that
  needs arguments and has none kept opens its form.
- **Closing the pane:** Close beside the ':' line, a file tab, or running a
  command.

## Dec 28: squared's search bar

The Commands pane's line is squared's `SearchBar` (squared's
`docs/plans/search-and-files.md`, Sprint 4): words, each starting a word of
a command's name or its group's (a capital starts a word: `build` finds
SqBuild), or sqedit's `match PATTERN`; a quiet line says how many were
found. Enter still runs the line as a command, except a pattern. nvim has
its own `:match`, so a line that starts with `:` is a command line, never
a search pattern: `:match Error /x/` runs nvim's.
