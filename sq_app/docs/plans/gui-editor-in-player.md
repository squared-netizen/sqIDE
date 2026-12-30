# The GUI editor for player (and any squared app built in C++)

Plan, draft 2026-12-26; its question decided 2026-12-28 (below). Part of
the task "Make sqIDE usable for working on sqgame and player".

## Jesse's words

> "lack of a gui editor in player despite it being a squared app" (Dec 26)

## Why it is missing

- Home shows **GUI editor** only when the workspace has layout files
  (`sq/layouts/*.json`, `has_layouts` in sq_app/src/ide/editor.cpp).
- The GUI editor reads and edits those JSON layouts, as the build does
  (sqgui's format; sqgui `docs/plans/gui-editor.md`, vision confirmed
  2026-12-20: "The editor writes the same JSON a programmer writes in
  Code").
- player has none: its 10 or so screens are built in C++ with
  `LayoutWriter` (player/sq_app/src/ui.cppm). So the button never shows.
  The GUI editor plan lists "Read-only preview of screens built in C++"
  only as a Could.

## What others do

- **Godot, Qt Designer, NetBeans:** the editor owns a file format (scenes,
  .ui, .form); screens built in code are not editable there, and projects
  move screens into the format to use the editor.
- **Android Studio:** Compose screens built in code get a live preview
  (`@Preview`) but no drag editing; XML layouts get both.

## End goal

- Any squared app's Home shows **GUI editor**; with no layouts yet, it says
  so and offers New layout.
- player's screens can be seen and edited in it.

## Question

1. How player gets a GUI editor:
   - Move player's screens into layout files, one screen at a time, with
     the model's handlers left in C++ (my pick: it is what the editor and
     sqgui were built for, and it tests squared's layouts on a real game).
   - A read-only preview of the screens built in C++ first, editing later.
   - Both: the preview now, the screens moved over later.

## Decided

2026-12-28, while Jesse was away. His words: "Right now the guieditor is
unavailable." and "Choose you recommendations unless it conflicts with my
priorities." So the pick stands: **player's screens move into layout files**,
one at a time, the model's handlers left in C++. It fits sqgame's order
(speed, RAM, extensibility, developer ergonomics): a layout file is a
constant table in read-only data, built as fast as the C++ one, and the
screens become editable without a recompile of their code. Jesse can change
this on his return.

## Tasks

- [x] Home shows GUI editor for every squared app (built from squared's
      template, sq/build/template.lua), and New makes the first layout,
      making sq/layouts/ when the app has none
- [x] player's screens as layout files (sqgame): the title, New game, Load,
      Cartridges, Play and the panes; the debug Console stays C++ (it is
      only in a debug build)
