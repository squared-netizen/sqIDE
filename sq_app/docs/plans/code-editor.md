# Plan: sqIDE's code editor

Status: **vision confirmed by Jesse, 2026-12-17**, with one change: the
key row is optional. The questions at the end still decide sprints 5 and 6.
Process: squared `docs/guidelines/planning.md`.

Research: [../research/code-editor.md](../research/code-editor.md).

## Vision (confirmed 2026-12-17)

Jesse's words this draws on:

- 2026-12-17: "the code editor was unnecessarily buggy, and its high latency
  was criminal." The research should cover "windows notepad++ ... for the
  interface as a way to expose neovim's editing engine."
- 2026-12-16: "The code editor is unacceptable though, since neovim does
  almost all the work."
- 2026-12-14: "I am looking for minimal clutter. which is what i like about
  neovim."
- 2026-12-15: "no splits. Everything gets its own tab." The bottom tab bar
  is "reserved for file tabs".
- 2026-12-17, confirming the draft: "The code editor vision is fine, but
  the keyrow needs to be optional. I use cleverkeys and so i dont need it."

Vision:

> sqIDE's Code screen is neovim's editing engine with a touch-first face.
> Every Vim command works because neovim runs it; squared only draws the
> text and takes the input, and it does both so fast that typing feels
> instant on the phone, never slower than neovim in a terminal. Text is
> never wrong: what is on screen is what neovim has, always. The screen is
> as uncluttered as neovim: the text and file tabs at the bottom, one file
> per tab, no splits. A thin key row is there for those who want it and
> off for those whose keyboard already has the keys. With Vim keys off it is a plain,
> fast editor on the same view. Like Notepad++, it stays quick on large
> files by doing only the work for what is shown.

## End goal

### Must

- A **measured latency budget**: key event to the first frame that shows
  it, p50 and p99, on the reference phone, recorded for each build.
- **Wake on neovim's output**; idle Code sleeps; no polling timer.
- **Text that cannot drift** from neovim's buffer: one origin when a file
  opens, `changedtick` checked, reloads handled, resync on any mismatch.
- **Everything applied at neovim's `flush`**: text, caret, scroll, popup,
  command line, messages together.
- **One key, one act** on every input route, with tests.
- **Full Vim through neovim**: Ex commands, registers, macros, `.`, undo
  tree, marks, folds, `:help`, quickfix.
- **Vim keys off**: a plain editor on the same view.
- **Touch**: tap for the caret, long press to select with handles, drag
  and fling, pinch zoom.
- **An optional key row** (Esc, Tab, Ctrl, arrows, `:`), off by a setting.
  With it off, the screen takes nothing from a keyboard app that already
  has these keys (Jesse uses CleverKeys), and Esc, Ctrl and the arrows from
  that keyboard must work through every input route (Sprint 3).
- **Large files**: mapped, lexed only near the view, a stated large-file
  mode that turns off costly features (as Notepad++ does).

### Should

- **Local echo** in Insert mode: the letter shows in the same frame,
  confirmed by neovim after.
- **Search, matching bracket and visual block** shown.
- **One language client**, not two (squared's `LspClient` or neovim's
  `vim.lsp`).
- **Caret drag on the key row** when it is shown, a **magnifier** while
  dragging a handle,
  **smooth scroll** for neovim's jumps.

### Could

- An Android `InputConnection` for swipe typing (skipped by Jesse on
  2026-12-14; see question 5).
- `:terminal` and plugin windows drawn from neovim's grid.
- Inlay hints and virtual text, a minimap or outline strip.

### Extension options

Through squared's standard extension facilities (squared
`docs/plans/extensions.md`):

- **Lexers** for new file types: style a range from a saved per-line state.
- **Ex commands** (exists: `define_commands`, `:SqName`).
- **Decorations**: ranges with a style and a gutter mark, for diagnostics,
  breakpoints, Git changes, a game's tile references.
- **Key-row buttons** and **Commands entries** per file type.
- **Completion sources** and **hover cards**.
- **A screen for a file type** (sqgame's tile map editor for a map file).
- **neovim Lua plugins** that edit text work as they are.

## Sprints

Each sprint lists its repositories, how it is known to be done, and what
it waits on.

### Sprint 1: Measure first

Add a test hook that stamps a key event and the frame that first shows its
effect; run it on the phone for Vim keys on and off, soft and hardware
keyboard. Record neovim's RSS and Code's RSS with a large and a small file.

- Repos: squared (the hook in `Ui` and `CodeView`), sqIDE.
- Done when: p50 and p99 for each case are in this plan, with the build.
- Waits on: question 7 (reference phone and target).

### Sprint 2: Wake on neovim

Watch neovim's stdout with Telegraph's watched descriptors, as sqterm
watches its pty. Remove `PipeFrames`. Stop decoding every `redraw` batch
into a `JsonValue` tree on the UI thread: skip cell runs Code does not use,
and parse off the UI thread.

- Repos: squared (`sq.nvim`), sqIDE.
- Done when: an idle Code screen draws no frames; Sprint 1's numbers drop;
  no allocation in the typing path by the lint counter.

### Sprint 3: One key, one act

Stop the Android platform layer delivering Enter, Tab, the arrows and
Escape twice (as a key and as navigation), for every widget, not only
CodeView. Make Back one event. Test every route: soft keyboard (CleverKeys
included: its Esc, Ctrl and arrows), hardware keyboard with numpad Enter,
key row, paste of `"\r\n"`, desktop.

- Repos: squared (platform layer, `Ui`), sqIDE (tests).
- Done when: each route has a test that types Enter, Backspace and an
  arrow once and checks one effect.

### Sprint 4: A copy that cannot drift

- One origin: sqIDE sends the text to neovim when it opens a file (as
  vscode-neovim does), so both sides start from the same bytes.
- `changedtick` with every change; a gap or mismatch resyncs.
- `on_reload` handled (`:e!`, `:checktime`, autoread).
- Changes for buffers sqIDE has not opened are kept, not dropped.
- Apply text, caret and scroll at neovim's `flush`.
- One writer of the scroll position at a time.
- The last-line rule (file ending in a newline) matches neovim.
- A sync log for debugging.
- Repos: squared (`sq.code`, `sq.nvim`), sqIDE.
- Done when: a stress test of macros, `:bufdo`, `:e!`, external edits and
  fling-then-type shows no difference between neovim's buffer and the view.

### Sprint 5: Local echo

Draw a typed letter and Backspace at once, marked predicted; confirm or
replace when neovim's change arrives.

- Repos: squared (`sq.code`).
- Done when: Sprint 1 shows the letter in the first frame after the key.
- Waits on: Sprint 4, and question 2.

### Sprint 6: What neovim shows, shown

Bridge search highlights, matching bracket and visual block from neovim to
CodeView as ranges; then the further features Jesse names.

- Repos: sqIDE (Lua), squared (`sq.code` ranges).
- Waits on: question 3.

### Sprint 7: Large files

A size threshold above which lexing, wrap and bridges turn off, said on
screen; memory measured for a 50 MB file.

- Repos: squared (`sq.code`), sqIDE.

## Tasks

- Remove the `PipeFrames` polling once Sprint 2 lands.
- Move language features to one client once question 6 is answered.
- Write the Code screen's component contract (squared
  `docs/guidelines/developer.md`, 7.5).
- Add the setting that turns the key row off, and the caret drag for when it is on.
- Record the latency numbers in this plan after each sprint.

## Questions for Jesse

Only those whose answers change the design.

1. **neovim plugins:** must plugins that draw (Telescope, gitsigns,
   floating windows) work inside Code, or only plugins that edit text?
   Drawing everywhere means drawing neovim's grid instead of syncing text.
2. **Insert mode:** may squared draw a typed letter before neovim confirms
   it (local echo, every key still through neovim), or should Insert mode
   be squared's own (lowest latency, but Insert mappings and `.` behave
   differently)?
3. **Which of neovim's display features must show:** search highlight,
   matching bracket, visual block, signs, virtual text, conceal, spelling,
   diff mode?
4. **`:terminal` in Code:** needed, or does the terminal belong to sqterm?
5. **Soft keyboard:** swipe typing and space-bar cursor moves need an
   Android `InputConnection`, which you chose to skip on Dec 14. Still skip?
6. **Language client:** squared's `LspClient` or neovim's `vim.lsp`?
7. **Target:** which phone and refresh rate is the reference, and what
   key-to-screen time is fast enough for you?
