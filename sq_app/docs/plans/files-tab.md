# The Files tab and the new-file wizard

Plan for sqIDE and squared, answered 2026-12-23. The working copy is the
Claude Doc "sqIDE Files tab and the new-file wizard"; this is its repo copy.

## Jesse's vision, in his words

> "sqfiles when launched should be their own tab. I cant navigate back the
> code editor screen from files without using android back key and then it
> takes me to home. Also i was thinking a + botton on the tab bar is ok. It
> should launch a file/folder creation wizard. With helpful dialogs for
> creating source, module, etc. files. As well as allowing the creation of
> any file type. Maybe we can use a modified sqfiledialog for it? give us a
> chance to add all the cool features the sqfiles has to it."

> "I figured out how to get back to the screen, but there should be an x
> button or something to close the window."

## Two things that pulled different ways

- **The bar's rule.** Dec 15: "no splits. Everything gets its own tab."
  Dec 16: the bottom bar "is reserved for file tabs". A Files tab and a +
  both put non-file things in that bar (Problems already did). Settled by
  answers 1 and 4: Files is a temporary tab, and the + follows the tabs.
- **"Its own tab" and "an x to close the window".** Settled by answer 2:
  no x; opening a file or a long press closes the tab.

## Where sqIDE stood (test-03b15ee)

- `:SqFiles` (pinnable, under File in Commands) swaps the code for the
  Files pane: the workspace's tree as cards. Tapping a file opens it and
  closes the pane; `:SqFiles` again closes it too.
- Nothing on screen closes it, and Android's Back leaves Code for Home.
- Holding a card gives New file, New folder, Import..., Copy path, Rename,
  Delete. New file asks only for a name.
- squared's FileDialog (`sq.dialogs`) opens, saves and picks folders for
  every app, with places and a Name field. It has none of the Files pane's
  cards, icons, ls line, info or menu.

## What others do

- **CLion** (Create template-based files): New on a folder offers C++
  Class, Source, Header and Module Interface Unit, each with a name and
  options such as an associated header.
- **VS Code** (User interface): New File and New Folder buttons at the
  Explorer's top; a name with any extension makes any kind of file.
- **Acode** (project navigation): the file browser is the place for new
  files, folders and template projects; picking a file opens it.

The shared lesson: one obvious way in, a short list of kinds with the
right first lines, and any extension still allowed.

## End goal

1. `:SqFiles` adds a Files tab and shows it. It goes away when you open a
   file from it or long-press it, so it never has to be unpinned.
2. Android's Back while Files shows closes it and returns to the last
   screen (a file, Problems), never Home.
3. A + after the last tab opens New in squared's FileDialog: pick a kind, a
   name and a folder, and see the first lines before creating it.
4. sqIDE's kinds: module interface (`.cppm`, `export module`), module
   partition, implementation unit (`.cpp`, `module x;`), plain source
   (`.cpp`, `import std;`), header (`.hpp`), layout
   (`sq/layouts/*.json`), Lua, Markdown, any file (any extension, empty)
   and folder, in squared's style (Allman, return type above, 60 columns).
5. A new file opens in its own tab, and the tree shows it.

## Design

- **New in squared:** FileDialog gets a create mode. The app gives it its
  kinds (name, extension, first lines with the name filled in); the dialog
  shows a Kind choice, the Name field, the folder and a preview. Any
  squared app can offer New the same way.
- **Files' cards into FileDialog (Sprint B):** icons, the ls line, the i
  card and the hold menu move from sqIDE's Files pane into squared, so the
  dialog and the Files tab are one tree. RAM: cards only for the folder in
  view, as now.
- **sqIDE:** the temporary Files tab, Back closing it to the last screen,
  the + after the last tab opening New with sqIDE's kinds, and the new
  file opened in its tab.

## Sprints and tasks

**Sprint A: create mode in squared's FileDialog**
- [x] Kinds from the app, a Kind choice, name and folder, preview, create
- [x] Tests without a window, as FileDialog's are
- [x] dialogs.md

**Sprint B: Files' cards in squared (after A)**
- [x] The tree of cards, icons and ls line in sq.dialogs (`FilesView`; what
      the hold menu does went there too, 2026-12-29)
- [x] sqIDE's Files pane and FileDialog both use it

**Tasks (sqIDE)**
- [ ] A temporary Files tab: `:SqFiles` adds and shows it; opening a file
      or a long press closes it (built as a pane in the code's place, with
      no tab: `:SqFiles` again, or opening a file, closes it)
- [ ] Back while Files shows closes it and returns to the last screen
- [x] The + after the last tab opens New with sqIDE's kinds
      (`test/new_file_test.cpp`); it goes beside the file shown, and opens
      in its own tab
- [ ] Test build for Jesse's phone

## Answers (Jesse, Dec 23)

1. **A temporary tab:** "the files tab only exsist when sqfiles command is
   launched and removed when it closes. Its ok if its temp. I should not
   have to unpin it or get stuck with it."
2. **Closing it:** "simply goto the file like it does now, or long pressing
   the tab closes it. No x button needed"
3. **Back:** "back when files is open closes files and returns the user to
   the last screen they where on. Which is what a user would expect."
4. **The +:** "After the last tab".
5. **The wizard:** "In squared's dialog" (a create mode in FileDialog).
6. **Files' features in every app:** "Yes, after the wizard" (Sprint B).

## Dec 28: on squared's file widget

Files (the drawer's tree and the Files tab) is squared's `sq::FilesView` now,
the same widget as every app's file dialog (squared's
`docs/plans/search-and-files.md`, Sprint 4): a header that shows the folder
of the top card and follows the scroll, squared's search bar over the
workspace (words, or sqedit's `match PATTERN`), and a tapped card that stays
where it was. The hold menu's items are buttons on the chosen card too
(a file: Open, Copy path, Rename, More…; a folder: New file, New folder,
Import…, More…), so none is reached only by a long press; More… and holding
the workspace's own button open the menu as before. The i card is gone: a
chosen card shows its path and its type.

## Dec 29: the acts are squared's

What Files does with a file (New file, New folder, Import, Copy path,
Rename, Delete) is `sq::FilesView`'s own now, so every squared app has it
(squared's `docs/plans/file-dialog-create.md`). What changed here:

- **New file** is squared's dialog with sqIDE's kinds, wherever it is asked
  from: a card, the header, or the + after the last tab.
- **The workspace's own button** over the tree went: the header names the
  folder shown and its More… does what that button did.
- **Holding a card** shows the menu; it was only on More….
- A layout (`sq/layouts/*.json`) is not one of the kinds: Home's New layout
  makes those, with the names it needs.
