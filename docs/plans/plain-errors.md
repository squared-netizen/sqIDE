# Errors in plain words (plan)

Status: draft, 2026-12-29. Item 15 of the usability list (task "Make sqIDE
usable for working on sqgame and player", 2026-12-26): messages such as the
Settings one ("stage: no custom type settings_view: nothing registered it
(Stage::custom, in squared_main or the start of the module that owns it)")
are squared's own words for its own code. They need plain words and a hint.

## Where raw text reaches the person today

1. **sqIDE's own messages.** 57 places in sqIDE (sq_app, sq_play) put an
   exception's `what()` or an `expected`'s error straight into Home's,
   Code's or the GUI editor's message line: an errno's name, a path in
   /data/user/0/…, a Lua error with its stack.
2. **An app's own words while it runs.** A squared app says what went wrong
   through `Stage::say`: into Android's log, and for a debug build the dev
   log that `sqmake console` and the sqgame plugin's `:SqgameLog` read. On
   its own screen, a part nothing made shows as a box with its name (player's
   Settings, 2026-12-26), and the person sees nothing of why.
3. **The compiler's.** Home's output already reads these as problems (file,
   line, error or warning; a tap opens the file in Code, and the errors and
   warnings sub buttons filter them: home.cppm, `OutputLines`). They stay
   the compiler's words: clang's text is what every search finds.

## What others do

- **Elm** ("Compiler Errors for Humans", elm-lang.org, 2015): a title that
  names the kind of problem, the code it is about, a plain sentence, then a
  hint with what to try. The message speaks to the person, not about the
  compiler.
- **rustc**: every error has a code (E0308). The message stays short; the
  long explanation, why it happens and how to fix it, is a Markdown file per
  code (compiler/rustc_error_codes), shown by `rustc --explain E0308` and
  the online error index. A new code must come with its explanation.
- **Android Studio and VS Code**: one list of problems (Build window,
  Problems panel), each a row with its place; tapping goes there; the raw
  text stays under the row for search and copy.

## What changes

1. **squared: messages a person may see get an id, a plain sentence and a
   hint.** `Stage::say` and the other sayers keep their line (the detail,
   for search and copy) and put a short id in front of it, such as
   `[stage.no-custom]`. squared's docs/developer/messages.md holds, for each
   id, the plain sentence, why it happens and what to do (rustc's way), and
   tools/lint.sh checks that every id said has its entry. For the Settings
   line: "This screen uses a part called settings_view, and the app never
   registered it. Register it with Stage::custom where the app starts, or
   take the node out of the layout." The ids are fixed once given, so a
   message can be reworded without breaking a search.
2. **sqIDE: one helper for every message line.** `plain_message(detail)`
   reads an id at the front, or a known errno or Lua error, and gives the
   plain sentence and hint, with the raw text under them (wrapped and
   copyable, as system-messages.md has it). What it does not know it shows
   as now. The 57 places call it instead of showing `what()` themselves.
3. **squared: a debug build's broken part says why on the screen.** The box
   in its place shows the plain sentence and the hint, not only the name; a
   release build keeps the plain box.
4. **sqIDE: an app's lines with an id read as problems.** Where sqIDE shows
   an app's log (`:SqgameLog`, and the Console), a line with an id shows its
   plain sentence first, the detail under it, and a tap shows the whole entry
   (why and what to do), from the squared it was built with. No new pane: the
   lines stay where they already show (Jesse's Dec 27 picks: output as a
   line on the card and a tab; errors and warnings as sub buttons).

## Costs against sqIDE's priority (minimal clutter)

- No new screen or pane; a message line gets one more line (the hint) only
  when there is one.
- squared gets a little more to keep up: an entry per id. The lint check
  makes a missing one fail at once rather than reach a person.

## Order of work

1. squared: the id form, messages.md with the first ids (stage, layout,
   pty, the Android installer), and the lint check.
2. sqIDE: `plain_message`, and the 57 places moved to it.
3. squared: the debug build's box says why.
4. sqIDE: `:SqgameLog` and the Console read ids.

## Open

- Whether ids go on every `say` line or only on those a person acts on.
  My pick: only those a person acts on, so the log stays quiet.
