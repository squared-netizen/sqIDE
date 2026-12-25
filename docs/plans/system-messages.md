# System messages: whole, wrapped and copyable

Jesse, Dec 25: "System message should all be copiable and should wrap and
or show the full message on a tap." Seen on his phone: Home's line of what
it ran ("ran: square --workspace '/data/user/0/dev.squared.sqide/files/h...")
cut at the screen's edge, and Code's status line telling why `:SqgameRun`
was refused, neither of which could be copied. His standing rule (Dec 21):
text that is not a fixed label selects the same way in every app.

## What others do

- Android's Toast and Snackbar show a line for a few seconds and can't be
  copied; Android Studio and VS Code keep every notification in a list
  (Event Log, Notifications) where it shows whole and copies.
- VS Code's status-bar text is cut, and its full text is in a hover, which a
  phone has no use for.
- Terminal programs never cut a message: it wraps, and selecting copies it.

A phone screen has no hover and little room for a log pane, so the simplest
thing that meets his ask is the terminal's: a message wraps to show whole,
and the same hold-to-select and Copy as every other text in squared.

## What changes

1. squared: `SelectableText` (wrapped, never cut, hold to select, Copy) gets
   `set_muted`, so a secondary line keeps its muted colour (squared PR 298).
2. sqIDE: every line that says what happened is a `SelectableText` with the
   clipboard, made by one helper (`message_text` in ui.cppm):
   - Home: the message line (an error, a note), the state line (what the
     last run did) and the line of what it ran.
   - Code: the status line (why a command was refused, a plugin's news), and
     the find and replace sheet's line.
   - The GUI editor's message line.
   - Workspaces: the message and the line of what was done; the new
     workspace wizard's message.
3. Fixed names (titles, button labels, headings) stay Labels: they are not
   messages, and selecting them would get in the way of tapping.

A message longer than its place takes more lines; nothing is shortened with
"…". The terminal itself already selects and copies (sqterm).

## Not now

- A message history (Android Studio's Event Log). If a message is replaced
  before it is read, this is what to add next.
