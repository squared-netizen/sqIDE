# The drawers' cards

Plan, draft 2026-12-26; its question decided 2026-12-28 (below). Part of
the task "Make sqIDE usable for working on sqgame and player".

## Jesse's words

> "The left and right drawer both have cards but only one does anything."
> (Dec 26)

His design for them (left-pane.md, Dec 24): "put the workspace info behind
a sqIDE card. so its out of the way. The open workspace card can be moved
to the right tile at the top and thus available globally".

## Where sqIDE stands (sq_app/src/ide/ui.cpp, make_content)

- **Left, "sqIDE" card:** a tap folds or unfolds it. Unfolded, it shows the
  workspace's folder path and, on Code only, the file tree (Code's
  `set_left_extra`). On Workspaces, Home, Settings and Terminal it adds
  one line, the path, so a tap looks like it does nothing.
- **Right, open workspace card:** its name and path; a tap opens a sheet
  with Home, Add kit, Close workspace.
- Both cards name the same workspace. The left one said "No workspace open"
  while Home showed sqgame (Dec 25 report): it is made from
  `workspace_open()`, which Home sets only after square answers.

## What others do

- **VS Code:** the Explorer's header names the folder; its body is the
  file tree, on every editor view.
- **Android Studio:** the Project tool window, the same on every screen.
- **Material navigation drawer:** a header (account or place) over the
  destinations; tapping the header switches or shows details.

## End goal

- The sqIDE card shows the same thing on every screen when opened: what the
  workspace is (title, id, version, template, the workspace holding it or
  the ones it holds) and its file tree, a tap on a file opening it in Code.
- The right card stays the place to act on the workspace (Home, Add kit,
  Close).
- The left card's name follows Home: it never says "No workspace open"
  while a workspace's Home is shown (opening counts as open).

## Question

1. What the sqIDE card shows when tapped on any screen: details and the
   file tree in the drawer (my pick), the whole-screen Files tab, or only
   the details.

## Decided

2026-12-28, while Jesse was away ("Choose you recommendations unless it
conflicts with my priorities"): the pick, **the workspace's details and its
file tree in the drawer**, on every screen. A file tapped opens in Code
(the Code he set: with or without Vim keys). Paths read from the home
folder (~/sqgame/player), on the cards and in the drawers.

## Tasks

- [x] The card's content made the same on every screen (folder, files)
- [x] Home marks the workspace open when it shows one (sqIDE PR 243)
- [x] Paths shown from the home folder, not /data/user/0/...
- [ ] The details beside the folder (title, id, version, template)
- [ ] Test build for Jesse's phone
