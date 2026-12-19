# Plan: completion, quick fixes and problems you can copy

2026-12-18. Draft: built only once Jesse has answered the questions below.
Research: [../research/completion-and-fixes.md](../research/completion-and-fixes.md).

## Vision

In Jesse's words (2026-12-18): "we need autocomplete and if there is a fix
a popup with solutions. all offline." And: "i should be able to copy and
paste error messages."

In one line: while typing, clangd's completions are in reach of a thumb
without hiding the code; a problem with a fix offers it in one tap; and
every message is text that can be selected and copied. All of it from
clangd on the phone, no network.

## End goal

### Must

- **Completion that shows:** in Insert mode with Vim keys, and always with
  them off, within a frame of clangd's answer; one tap puts it in. Never
  two lists at once (Neovim's popup or clangd's, not both).
- **Fixes:** squared's LSP client asks for them (clangd's
  `codeActionsInline`, and `textDocument/codeAction` for other servers),
  and sqIDE offers them where a problem is: on its line and in the
  problems list. A fix applies through Neovim, as one change, so `u`
  undoes it.
- **Problems as text:** every message selectable and copyable, wrapped,
  never cut; going to the line and fixing it are separate small actions.
- **Offline:** clangd only; nothing asks a network.

### Should

- Hold a completion for its details (type, signature, doc comment), shown
  below the list so it stays on a phone's screen.
- "Fix all in this file", where clangd offers it.
- Completions that add the missing `#include` (clangd does, as an extra
  edit).

### Could

- clang-tidy's fixes, where a project turns clang-tidy on.
- Other code actions clangd offers (extract variable, expand `auto`).

### Extension options

Through squared's extension facilities (squared `docs/plans/extensions.md`):
completion sources and fix providers from a plugin (sqgame's tile names,
say), shown in the same list and popup.

## Sprints

### Sprint 1: Completion that shows

Find why Jesse sees no list (the trigger with Vim keys, Neovim's own popup
winning, or the place it is drawn), fix it, and test on the host with a
real clangd: type `app.st` and see `stage`.

- Repos: sqIDE (and squared `sq.code` if the client is the cause).
- Done when: on the phone, `app.` lists `stage` and a tap inserts it.

### Sprint 2: Fixes in squared's LSP client

Declare `codeActionsInline` and `codeAction` with `quickfix`; read each
diagnostic's fixes into `LspFix { title, edits }`; ask
`textDocument/codeAction` for a range when a server does not send them
inline. Tests from recorded clangd JSON.

- Repos: squared (`sq.code`).
- Done when: the missing `;` in Jesse's screenshot arrives with its fix,
  "insert ';'", and its edit.

### Sprint 3: The fix popup and problems as text

A mark in the gutter on a line whose problem has a fix; tapping it opens a
popup with the problem's message (selectable text) and its fixes, one row
each; a tap applies one. The problems list becomes text rows with Go to and
Fix beside each.

- Repos: sqIDE (squared's TextArea, read only, for selectable text).
- Done when: the screenshot's error can be fixed in two taps, and its
  message copied.

## Tasks

- The problems list stops cutting messages at 90 characters.
- "(fix available)" leaves the message once fixes are offered as actions.

## Questions for Jesse

Asked one at a time, each with a pick.

1. Completion today: do you see any list at all while typing, or none?
2. Where should completion show: under the caret, as now, or in a strip
   just above the keyboard (Codea's choice: the code stays in view and it
   is under the thumbs)?
3. Should the fix popup open by itself when the caret reaches a line with a
   fix, or only when you tap the line's mark or the problem?
4. A problem row: selectable text with small Go to and Fix buttons beside
   it, or tap the text to go and hold it to select?
5. A fix: applied at once (`u` undoes it), or shown as a change first?
