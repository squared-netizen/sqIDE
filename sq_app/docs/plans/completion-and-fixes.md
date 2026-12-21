# Plan: completion, quick fixes and problems you can copy

2026-12-18; Jesse answered its questions in the plan doc 2026-12-19
(Decisions, below). Sprint 1 is being built.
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

Find why Jesse sees no list, fix it, and put the list where he chose:

- squared `sq.code`: `completion_context(line_before_caret)`, the one
  tested rule for when to ask and when to show (squared PR 229). sqIDE's
  own copy never asked clangd after a bare `app.`.
- sqIDE `CompletionList`: the items on a translucent ground that scrolls,
  painted by the list itself (a button's ground is opaque). A strip in one
  row just above the keyboard by default; a column under the caret as the
  other choice (Settings, Code, Completions).
- `:SqComplete` asks clangd now and says why nothing shows when nothing
  does (clangd refused, gave nothing, or nothing matches the word).

- Repos: squared (`sq.code`), sqIDE.
- Done when: on the phone, `app.` lists `stage` and a tap inserts it.
  Checked on the host: squared's client against a real clangd 18 answers
  `app.` and `app.st` with `stage` and `start()`.

### Sprint 2: Fixes in squared's LSP client

Declare `codeActionsInline` and `codeAction` with `quickfix`; read each
diagnostic's fixes into `LspFix { title, edits }`; ask
`textDocument/codeAction` for a range when a server does not send them
inline. Tests from recorded clangd JSON.

- Repos: squared (`sq.code`).
- Done when: the missing `;` in Jesse's screenshot arrives with its fix,
  "insert ';'", and its edit.
- Built (squared PR 230): `LspFix`, `LspDiagnostic::fixes` through
  clangd's `codeActionsInline`, and `LspClient::fixes_for`. "(fix
  available)" comes off the message once the fix is kept. Checked both
  ways against clangd 18. sqIDE's line sheet (a tap on a problem's mark)
  offers each fix, made at once.

### Sprint 3: The fix popup and problems as text

No clutter: a small symbol beside a problem that has fixes, and nothing
for one that has none. Tapping the symbol opens the popup: the message as
selectable text, then its fixes, one row each; a tap applies one at once
(`u` undoes it). Settings, Code, "Fixes": "On tap" (the default) or
"Automatically", where the popup opens when the caret reaches the line.

The problems list becomes rows of selectable text, wrapped and never cut,
with the symbol on a row that has fixes. It can be pinned to the tab bar as
a tab of its own, as a choice (it is a sheet otherwise).

- Repos: sqIDE, squared (`SelectableText` in `sq.gui`, the plus in
  `CodeView`'s gutter).
- Done when: the screenshot's error is fixed in two taps, and its message
  copied.
- Built (squared PR 231, sqIDE): problems are `SelectableText` rows,
  wrapped and never cut; a hold selects a word, a drag grows it, lifting
  copies. A tap on a row's file and line opens it there (Jesse's pick,
  2026-12-20); elsewhere on a row with a fix ("+fix" at its end) it opens
  the line and its fixes. The gutter shows a small plus beside a fixable
  problem's mark. Settings, Code, Fixes: "On tap" or "Automatically".
  The problems list can be pinned to the tab bar: Settings, Code,
  "Problems as a tab" puts a Problems tab after the files, its list in the
  code's place and filled again as clangd's problems change.

### Sprint 4: Completion as ghost text

The third Completions choice Jesse raised: the best completion shown
faint after the caret, put in with a key combination in Insert mode. Which
combination is still to be asked (Alt with a key Clever Keys has).

- Repos: sqIDE, and squared `sq.code`'s CodeView for the faint text.
- Done when: typing `app.st` shows `age` faint after it, and the
  combination puts it in.
- Built (2026-12-20): squared `CodeView::set_ghost` draws it, and Alt and
  the ghost's key (`set_ghost_key`, Alt+l by default) calls the owner
  before nvim sees the key. sqIDE's third Completions choice, "Ghost text
  (Alt+l puts it in)", shows only at a line's end and only the rest of an
  item that starts with the word as typed; it goes when the caret or the
  text moves. Jesse kept Alt+l, a lowercase l with no Shift (2026-12-20).

### Sprint 5: Completions that write a whole form (snippets)

Jesse, 2026-12-20: "a for would write the entire loop with place holder and
would move the curser to required fields ... first go to the counter, the
the condition then the increment then the block ... make it configurable to
different styles". Research: [../research/snippets.md](../research/snippets.md).

clangd already has these forms, in that order of stops, once a client says
it takes snippets (probed with clangd 18). nvim 0.12, which sqIDE ships, has
the engine (`vim.snippet`).

1. squared `sq.code`:
   - `LspClient` asks for snippets, as a setting of the client.
   - Each completion says whether it is a snippet.
   - A tested parser turns LSP snippet text into its plain text and its stops.
2. sqIDE with Vim keys: a picked form goes to nvim's `vim.snippet.expand`,
   so its stops, mirrors and undo are nvim's. A key moves to the next stop
   and back (the key is a question below). The stop the caret is in shows
   selected, so typing replaces it.
3. sqIDE without Vim keys: the same stops kept by squared's CodeView (a
   snippet session in `sq.code`), the same keys.
4. Settings, Code:
   - Snippets: off, clangd's forms, or clangd's and your own.
   - Where a block's brace goes.
   - Whether calls get their arguments as stops.
5. Your own forms: files in VS Code's JSON snippet format, one per language,
   shown in the same list as clangd's.

- Repos: squared (`sq.code`), sqIDE, nvim-sqide.
- Done when: typing `for` and picking the loop writes the whole loop, and the
  key moves the caret from the counter to the condition, the increment, then
  the block.
- Built (2026-12-20): squared's `parse_snippet`, `shape_snippet`,
  `brace_style_of` and `read_snippet_file`, and `LspClient`'s snippets
  option (squared 236). sqIDE lists clangd's forms and the person's own
  (`~/.config/sqide/snippets/cpp.json` or `c.json`), each marked `{}`, and
  puts a picked form in through nvim's `vim.snippet`, laid out by Settings'
  Form style (the project's `.clang-format` by default). Alt+l and Alt+h
  visit its stops; tested on nvim 0.12.6 over its RPC channel (`for`:
  counter, condition, increment, then the block). Without Vim keys,
  squared's `CodeView::put_snippet` keeps the stops (EditText marks) and
  Alt+l and Alt+h visit them the same way (squared 238).
  The native editor's nvim starts no clangd of its own (`g:sqide_no_lsp`).

## Tasks

- One clangd: the native editor tells its embedded nvim not to start a second
  clangd (nvim-sqide's `setup()` starts one when clangd is installed), so a
  phone carries one index, not two.
- The problems list stops cutting messages at 90 characters.
- "(fix available)" leaves the message once fixes are offered as actions.

## Decisions

Jesse's answers in the plan doc, 2026-12-19:

1. Completion today: none shows.
2. Placement: "both as options in settings. Try above keyboard by
   default." Ghost text with an Alt combination is a third option (Sprint
   4). The list scrolls, and its ground is somewhat translucent.
3. The fix popup: both, as a setting (on tap, or automatically).
4. Problems: "remember no clutter, a symbol should appear when a fix list
   is needed"; the problems list pinnable to the tab bar as a window, as an
   option.
5. A fix applies at once.

6. A problem row opens its line from a tap on its file and line (asked
   2026-12-19, answered 2026-12-20: "Tap the file and line").

7. On the strip above the keyboard (2026-12-20): "im not really liking
   the fixes being in the side scroll ... We will keep it for now." The
   keyboard dropping when the strip was scrolled "doesnt work at all";
   fixed: the list takes no focus from the code when touched, as a button.

## Questions still open

- The key combination for ghost text (Sprint 4): answered 2026-12-20, keep Alt+l (lowercase: a capital costs another key on a soft keyboard).
- Sprint 5, asked one at a time:
  1. Which keys move to the next stop and back? Answered 2026-12-20:
     Alt+l forward and Alt+h back.
  2. "Different styles": answered 2026-12-20: sets and braces, and a style
     is fuller formatting ("allman style, return type on newlines, etc").
     A style is a named set of clang-format options (BreakBeforeBraces, the
     return type's line, ...), from the project's `.clang-format` or picked
     in Settings; a form is reshaped to it before it goes in, its stops kept.
  3. Calls with their arguments as stops (`std::for_each(first, last, f)`)?
     Answered 2026-12-20: both, as separate items in one list, each marked
     with which kind it is, in AIDE's (appfour) style: a scrolling box just
     below the caret listing the forms and the name completions.
  4. Your own forms in VS Code's JSON format in `~/.config/sqide/snippets`?
     Answered 2026-12-20: yes, "as long as the format is fast. I dont want
     latency when typing fast." The files are read once (again only when one
     changes) and kept in memory by prefix; a keystroke does no file or JSON
     work.
  5. In ghost text mode, a form shown as its first line, faint? Answered
     2026-12-20: yes ("i like it").
