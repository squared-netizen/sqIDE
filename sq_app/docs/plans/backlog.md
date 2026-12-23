# sqIDE backlog

Issues Jesse logged to deal with later. Each needs research and a plan
before it is built, as every sqIDE change does. Newest first.

## 2026-12-23: New workspace

Found on test build test-03b15ee, making a workspace from
template.tui_tool.cpp with kit.cli.

1. **No way to cancel a workspace creation.** Once the New workspace
   screens start, nothing on screen backs out of them.
2. **A wrong choice is not obvious, and its error stacks screens.** sqpg
   answered "kit kit.cli does not support template template.tui_tool.cpp".
   The answer showed as plain text under Next. It could not be selected,
   and each retry pushed another screen, so Back returned to the last
   failed attempt instead of leaving.

   What Jesse wants, in his words: "A wrong decision should be obviouse. A
   centered pane that goes away whenever you press anything is a good
   choice. Use a contasting color. Simple text with the exact error in red
   ( or appropriate contrasting color depending on look) a hint about a
   solution. This will require implementing manuals. But that can wait."

   So: a centred pane in a colour that contrasts with the Look; the exact
   error in red (or the Look's error colour), selectable like all non-label
   text; a hint toward the fix; any press closes it. A failed attempt adds
   no screen. Hints that point into manuals wait for manuals. Likely a
   squared widget every app shares (an error pane), so it belongs in
   squared's GUI components plan too.
