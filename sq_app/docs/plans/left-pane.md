# sqIDE app commands in the left pane

Plan, answered 2026-12-24. The Claude Doc of the same name is the
copy Jesse edits; this file follows it.

## Jesse's vision, in his words

> "app commands should appear globally in the left pane, and be on
> the right pane only when the terminal is open. Since it uses the
> left pane." (Dec 23)

This replaces the Dec 14 to 18 picks that put the Commands button
and pins at the bottom of Code's right drawer
([commands-drawer.md](commands-drawer.md)).

## Where sqIDE stands

- Left drawer, every screen: the screens (Workspaces, Home,
  Settings, Terminal), Keyboard and Exit at its foot; on Code, the
  workspace's file tree after its card (`set_left_extra`).
- Right drawer: on Code, the pins and the Commands button; on
  Workspaces and Home, that screen's actions.
- Terminal (sqterm's screen): its left drawer holds the sessions;
  its right drawer shows only for a `code:` session.
- So commands and pins are reachable only on Code today.

## What others do

- Android's navigation drawer (Material): the left drawer holds the
  app's destinations; a screen's own actions sit elsewhere.
- VS Code: the command palette is the same on every view.
- Acode: one sidebar over the editor on a phone, plus a palette.

What the whole app can do lives in one place on every screen; what
one screen does sits beside it.

## Answers

1. Which commands (Dec 23): "It should be just the command button
   and pins when pinned. that way we only pay for command unless one
   wants more." The Commands button, plus pins only when there are
   some. sqterm's left drawer stays uncluttered.
2. The file tree (Dec 23): "files is an entire pane that covers the
   whole screen." `:SqFiles` stays the whole-screen pane.
3. Code's right drawer (Dec 24): "We hide the blank right drawer for
   now. Until we need it."
4. The workspace info (Dec 24): "put the workspace info behind a
   sqIDE card. so its out of the way. The open workspace card can be
   moved to the right tile at the top and thus available globally".
   Asked whether "the right tile at the top" is the top of the right
   drawer: "yes. 1." So the right drawer is no longer blank on Code.

## End goal

- Left drawer, every sqIDE screen: a card titled sqIDE at the top (a
  tap opens the workspace's files and details), then the screens,
  then the Commands button, plus the pins only when there are some.
  Keyboard and Exit stay at its foot.
- Right drawer, every sqIDE screen: the open workspace's card at the
  top, then that screen's own actions.
- Terminal: its left drawer stays as it is; the Commands button and
  pins go in its right drawer, on every session.
- Nothing new runs at launch: the pins are the same list, drawn
  where the drawer is.

## Built (2026-12-24)

- A pin or Commands tapped on another screen shows Code first (the open
  workspace's, as it was left; with no file open, Code with no tab) and
  runs there, since Code's `:` line runs every command. A pin held there
  opens its pane in the middle of Code.
- The grid view (Vim in the terminal grid) has no Commands panel: its
  right drawer keeps nvim-sqide's actions.

## Tasks (sqIDE, sqterm)

- [x] One commands panel (Commands button, pins only when pinned)
      that any drawer can hold
- [x] sqIDE card at the top of the left drawer, folding the
      workspace's files and details
- [x] Open workspace card at the top of the right drawer on every
      sqIDE screen
- [x] sqterm's right drawer holds the commands panel on every session
- [x] docs/design.md's two drawers rewritten
- [ ] Test build for your phone
