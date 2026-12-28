# sqIDE: its screens, and how they hand off

Status: design, for review. Nothing here is built yet; the terminal, sqgui's
edit commands (0.3, 0.4), the relocating unpacker and squared's
`messaging::Composite` (1.2.0) are.

## What sqIDE is

The squared SDK's IDE for the phone, built so that the friendly way in never
walls off the deep end:

- **Discoverable.** Each screen shows what a workspace can do, as buttons,
  so nothing has to be known in advance.
- **Nothing hidden.** Every screen says the command it ran (`ran: sqgui
  insert settings rows[1] ...`), the terminal is one tap away on every
  screen, in the workspace's folder, and every button is also an nvim
  command and a macro (below). The GUI teaches the CLI as you use it.

| Screen          | What it is for                                                       |
|-----------------|----------------------------------------------------------------------|
| Workspaces      | the root: every workspace, as cards; open one, make one, clone one  |
| Workspace home  | one workspace: what it can do, as buttons, from what it is          |
| Code            | nvim, the code only; its windows as full-screen tabs; a tool drawer |
| GUI editor      | a layout of the workspace, edited by touch (sqgui's edits)           |
| Terminal        | sqterm's: the shell, in the workspace you opened                     |
| Settings        | the theme's colours, the font's size, the keyboard                   |

## Workspaces: cartridges made from templates

**Every workspace is a squared cartridge**, exploded (a folder) or
compressed (one `.sq` file), and every workspace is made from a template.
The template is what a workspace is; there are no kinds built into sqIDE:

| Template                | Makes                                                          |
|-------------------------|----------------------------------------------------------------|
| app templates           | a program of any sort: android (GUI), terminal, term.edu, ...  |
| the kit template        | a kit                                                          |
| the package template    | a package                                                      |
| the template template   | a template: users author their own, and it shows up in New     |

The workspace's `SQ-INF/manifest.json` says which template made it.

- **A compressed workspace is always exploded to work on**: opening a
  `.sq` card explodes it into the workspaces folder first (square does it;
  the card says so). **Export** packs a workspace back into one `.sq` to
  share. (square: `explode`, `pack`.)
- **New** is a short wizard: the template (every template square can find,
  your own included), a name, then that template's options; it runs `sqpg
  new` and says so.
- **Clone**: a git URL, then the same as opening. git clones it beside the
  other workspaces, in a folder named after it (`name` for
  `https://host/owner/name.git`); nothing asks for a password, so a private
  repository needs git's credentials set up in the terminal first.

## The workspace home: from what the workspace is

Not a screen per kind: the home is made from two answers, so a template
nobody has written yet gets a working home with no change to sqIDE.

- **square's roles** for the workspace (`square roles`): which buttons
  appear. A layouts role brings **GUI editor**; kits, **Kits**; sources,
  **Code**; a recipe (a package), **Recipe**.
- **sqmake's verbs and actions** (`sqmake describe`): a button each, **Run**,
  **Install**, **Test**, and whatever the template's build file adds
  (`sqmake packages`, a kit's "try it in a test app").

Always there: **Terminal** (here), **Problems** (the last build's, and
`square verify`'s conflicts), **Export**.

## Screens and the stack

squared's Stage keeps a stack of screens (`push`, `replace`, `back`) and
panes over the top one (`open`):

```
launch ─► Workspaces (the root)
            ├─ open (exploding a .sq first) ─► push Home
            ├─ New ─► pane: template, name, options ─► push Home
            └─ Clone ─► pane: URL ─► push Home

Home: a column of cards, each a group with its buttons (sq_app/docs/plans/home-cards.md)
  ├─ Open: Code ─► push Code; GUI editor ─► push GUI editor;
  │        Terminal here ─► push Terminal (cd here); the holder ─► its Home
  ├─ Build: Build debug, Build release ─► run below, on Home
  ├─ Run: Run and Install, debug and release ─► run below
  ├─ Test, then build.lua's groups (an action's `group`), Other last
  └─ a card's body runs nothing; only its buttons do

Back, on any screen ─► the screen beneath; on Workspaces, Android's Back
```

- **One shell session**, made when the app starts, kept while you move
  between screens; opening a workspace types `cd 'PATH' && clear` into it.
  (Several sessions are sqterm's to add first.)
- Panes, not screens, for the small things: New, Clone, a confirm, the GUI
  editor's properties sheet.

## The two drawers

Both are squared's `Drawer`: closed, each is only a small tag (an arrow) at
its edge; a tap or a pull on the tag opens it and the tag is gone; a tap
beside it or a swipe back toward its edge closes it. Nothing opens by an edge
swipe, so Android's back gesture is left alone (the tags are kept out of it
with system gesture exclusion). On a wide screen a drawer can stay pinned
open beside the work (`set_pin_from`).

Their layout is [the left pane plan](../sq_app/docs/plans/left-pane.md)
(answered 2026-12-24):

- **The left drawer, on every screen**: a card titled sqIDE at the top,
  folded; a tap opens the open workspace's folder and, on Code, its files
  (a second tap folds them again; with none open, it goes to Workspaces).
  Then Workspaces, this workspace's Home, Terminal, Settings; then the
  Commands panel, while a workspace is open: your pins, only once you have
  some, then Commands; Keyboard and Exit along its foot, in a thumb's
  reach. A pin or Commands tapped runs in Code, which is shown first from
  another screen.
- **The right drawer, on every screen**: the open workspace's card at its
  top (a tap: Home, Add kit, Close workspace), then what this screen does
  (New, Refresh; Terminal here). On Code that card is all of it.
- **The terminal** keeps its own left drawer (the sessions); the Commands
  panel is in its right drawer, on every session, after a Code session's
  actions (sqterm's `Drawer::panel`).
- **The grid view's right drawer** (Vim in the terminal grid) is a tree of
  nvim-sqide's actions:

  ```
  ▸ Files      tree · recent · search
  ▸ Build      build · run · install · problems
  ▸ Debug      start · breakpoints · step · variables     (lldb-dap: the lldb package)
  ▸ Git        status · diff · commit · log
  ▸ Symbols    outline · go to · references               (clangd, from square intel)
  ▸ Names      names.json's addresses ↔ layouts ↔ handlers
  ```

**One definition for both drawers and nvim**: the tree is a Lua file,
`actions.lua` (people write Lua), each entry a name and a command. A drawer
button, an nvim command (`:SqBuild`) and a macro run the same thing. sqIDE
ships a default; yours adds to it or changes it.

## The Code screen

**Now (Stage C): the native Code screen** (the reference: *sqIDE Code
Screen: Reference*). Code is squared's own `sq.code` CodeView, not a grid of
terminal cells. The terminal-grid view below stays as a setting (Settings →
Code → "Vim in the terminal-grid view", off).

- **The code**, the whole height:
  - a file of any size (mapped; its lines found by a thread of their own);
  - line numbers, the current line's band, indent guides;
  - smooth scroll and fling;
  - a pinch that zooms the code smoothly, its size kept for the workspace
    (`build/.code_size`);
  - colours from a lexer, in the look's code palette.
- **Under it**, over the keyboard:
  - nvim's status line (the command line, its messages, its mode; a
    message shows until the next key or tap, one that waits for Enter
    until Enter);
  - Commands, then the open files' tabs (a dot on one with unsaved changes; held, squared's
    context menu where the finger is: Close, Close others, Close all, in the
    danger colour when they would lose unsaved changes);
  - the symbol row (Esc, → = . '' "" () {} []; off by default);
  - the key row, as the grid view's, while the soft keyboard is up and the
    Settings key row is on: Esc, Tab, Ctrl (held for one key: an arrow for
    a word jump, or with Vim keys the next letter typed), the arrows and `:`.
- **The left drawer:** behind its sqIDE card, the workspace's file tree, as cards
  (since 2026-12-16; nvim-tree's tree, each file a card): a type icon and the
  name top left, ls -l's line under it (permissions, size or a folder's
  count, when it changed), an i at the top right that shows the full path,
  the type from the file's first bytes (squared's `sq::files::sniff`, read
  only when the i is tapped), the magic number and the extension. A folder
  opens with a tap; a file's tap grows its buttons bottom right (Open, Copy
  path, Rename, more: the menu), and a second tap opens it. Settings' Code
  "Compact file list" shows the names alone until tapped. Held, a card opens squared's context menu where
  the finger is: New file, New folder, Import…, Copy path, Rename and Delete
  (Delete asks once more, in a second menu). A tap away closes a menu; its
  keys are the menu's own (j, k, Enter, an item's letter, Escape or q).
- **The Commands pane** (since 2026-12-16), in the code's place.
  **Commands**, the first button of the bottom bar where the thumb is,
  opens it, as the Commands panel's button does in every left drawer. At its
  top a `:` line with Run; then Pinned, the pins in their order, each a row
  that runs its line when tapped, its box unpinning it and its arrows
  moving it; then every command in sections, each with its icon and how
  many it holds, shut until tapped open: File, Edit, Code, Refactor, Build,
  Debug, Git, Go to, App, then Neovim with its kinds (Files, Buffers, Search
  and replace, Lists, Undo, Marks and jumps, Help, Settings, Folds and
  views) and All, every Ex command nvim's `getcompletion()` has. Each
  command is a row: its pin box, its icon and name, and its key in Normal
  mode where it has one (`u`, `zo`). Nothing is pinned for you (Files and
  Depth can be: `:SqFiles`, `:SqDepth`). Typed, the line searches: a
  command shows when each word is in its name or its section's, so `git`
  shows Git's and `neovim buf` Neovim's buffer commands, and every section
  with one opens. Once the line has an argument, the rows are what nvim
  completes it to (options, paths, help tags), so the pane knows what `:`
  knows. A command tapped fills the line; Run runs it as typed after `:`,
  so its messages and history are nvim's. sqIDE's own commands are nvim
  user commands, `:SqBuild`, `:SqSave`, `:SqProblems` and the rest, that
  tell sqIDE back (`sq_command`): one name, typed or tapped. A command held
  opens its quickref; a pin's also offers Unpin, Move up and Move down.
  Only open sections have rows, and All shows its first hundred until the
  search narrows it. With Vim keys off, the pane has only the `:Sq`
  commands.
- **Refactors:** `:SqReplace` changes a pattern in every file of the
  workspace; `:SqRefactor NAME ARGS` runs one of sqedit's recipes, refactors
  written in Lua (`module`, `file`, `import`, and the workspace's own), its
  name completing from what `sqedit call recipe.list` gives. Both plan first,
  on a thread, and show every change before anything is written. A refactor
  that moves files is made by sqedit (`replace.apply`, every file or none),
  and the open tabs follow the moves. Without arguments, `:SqRefactor` lists
  the recipes. It needs sqedit 0.4 or later.
- **Vim keys** (on by default): nvim edits the text over its RPC channel
  (`NvimMode`). The view shows; nvim owns the buffer, its modes, undo and
  writes, and still listens on `build/.nvim.sock` for Home's problems. Off,
  the view edits itself: a caret, selection with handles and a bar, the
  clipboard, undo, Enter keeping the indent.
- **Saving** is by hand (Save, Ctrl+S, `:w`). Settings' Autosave saves two
  seconds after the typing stops.
- **With Vim keys**, nvim's own completion menu (Ctrl-N, Ctrl-X Ctrl-O) is
  the same list under the caret (`ext_popupmenu`): its chosen item checked
  as Ctrl-N and Ctrl-P move, a tap puts one in (`nvim_select_popupmenu_item`).
  While it is up, the server's list waits.
- **clangd** (llvm-tools'), when it is installed, gets every C and C++ file
  and its edits (`LspClient`):
  - its problems are marked in the gutter and underlined (a tap on a mark
    says what they are);
  - its completions are a list under the caret;
  - Go to definition opens the file at the line;
  - Find references lists where what is at the cursor is used, each opening
    its file there; Show info says what it is;
  - Symbols lists the shown file's symbols, nested ones indented under
    theirs; Find symbol searches the workspace's by name; a tap on either
    opens the file at the symbol (lists past a screenful scroll, 500 at most);
  - Format file and Rename make the server's edits (one undo step per file;
    with Vim keys, in nvim's buffers), in the workspace's files only.
  - when it stops by itself it is started again, up to three times, its
    files given again; then it is left stopped and says so. Restart language
    server (Edit) starts it again by hand, as after compile_commands.json
    changes.
- **Problems** (Run) lists the last build's problems (when it ran in this
  workspace) and then clangd's for every file it has looked at, both read
  by squared's `sq::code` (`build_problems`, `LspClient::diagnosed`); a tap
  opens the file at the line. Home's output reads its lines the same way.
- **Git** (its own section): Changes lists what `git status` says (the
  branch, how far from its upstream, each file and what became of it); a
  tap opens that file's diff as a `.diff` file in Code, coloured by
  `sq::code`'s diff lexer. Commit all asks for a message, saves the open
  files, then `git add -A` and `git commit`. History lists the last 50
  commits. The model's `Git` part runs git (the prefix's) with
  `sq::term::run_to_end` on a thread made for each ask, and squared's
  `read_git_status` and `read_git_log` read its output; no git library.
- **Debug** (its own section), with lldb-dap (the lldb package; Start
  debugging says to `pkg install lldb` when it is missing), through
  squared's `DapClient`:
  - a tap on a line's number sets a breakpoint there (its number drawn on
    red) or takes it away; on a line with a problem the tap opens its
    problems, with Add or Remove breakpoint. Breakpoints move with the
    edits made above them, are kept per workspace while the app runs, and
    go to the debugger as they change;
  - Start debugging asks which program the first time (the build folder's
    programs, newest first; Choose program asks again), then runs it under
    lldb-dap in the workspace with the terminal's environment;
  - while it runs, a row over the tabs: Continue, Pause, Step over, in, out,
    Variables, Stop. A stop opens its file at its line, the line in a band,
    and says why over the tabs;
  - Variables lists the frame's locals (one with members opens them) and the
    stack (a tap chooses a frame, and its locals follow); Debug output shows
    what the program wrote.
- **The look:** Settings → Look, squared's section (1.69.0): Motif light
  (industrial greys with bevels, the default), Motif dark or Dark. A look
  kept before as "Motif" is Motif light, "Dark" the dark look.

What follows is how it came to be.

**Only code.** nvim fills the screen; every other nvim window (help, the
quickfix list, a file tree, a terminal, git) opens as its own full-screen
tab, and the tabs are a strip to swipe along. The tools are in the right
drawer and in nvim's own commands, never beside the code.

In two stages:

- **Stage A (first): nvim in the terminal view, and a plugin,
  `sqide.nvim`**, a package (offline, as every package is). It makes each
  new window a tab page (so it covers the screen), draws the tab strip, and
  gives the commands and keys `actions.lua` names. It is put on nvim's
  runtime path, so your own `init.lua` still has the last word. sqIDE asks
  nvim things through its RPC socket (`nvim --listen`): open a file at a
  line (a problem tapped), the buffer shown, save all before a build.
- **Stage B (after the GUI editor): a real nvim frontend**, through nvim's
  UI protocol (`nvim --embed`, multigrid, tabline, popup menu, command
  line). Each nvim window is its own grid, drawn by sqIDE as a native
  full-screen pane (squared's terminal grid draws the cells); completion is
  a list for fingers; `:` is a text field with its history.

**Now** (2026-12-08, Sprint 5): Home's **Code** button opens the
**Code screen**: the workspace's own nvim, embedded (`nvim --embed`,
squared's sq.nvim: `NvimClient`), its grid kept as sq.term's cells and
painted by sqterm's cell painter in the terminal's glyphs
(`sq_app/src/ide/code_editor.cpp`). Keys and typed text go to nvim as
`nvim_input` reads them (nvim owns its modes; the cursor's shape follows
`mode_change`); a tap is a click at its cell, a drag nvim's wheel (a line a
cell), a pinch the font's size (kept in `code.font`), two fingers the
keyboard. One nvim a workspace, the process's: shown again on the next tap
while it runs, started again if it was quit (`:q` closes the screen, back
to Home). It still listens on `build/.nvim.sock`, so Home's problems and the
GUI editor reach it there, and nvim-sqide's `:SqShow` (OSC 7766, on its
stderr when embedded) shows an address in the GUI editor. Its right drawer
has the actions: Build, Run, Test, Problems, Next problem, Go to definition,
Save all, File tree, Git status, All actions; each runs nvim-sqide's
`:SqAction Group/name`, so a button and the command are one thing. While
the soft keyboard is up, a key row above it: Esc, Tab, Ctrl (held for the
next key: Ctrl, then w, is `<C-w>`), the arrows and `:`. With more than one tab page, the tab strip
along the foot, over the key row (where the thumbs are): nvim's tabs as toggle buttons (`ext_tabline`, so nvim draws
no tab line, and nvim-sqide leaves them out of its status line), a tap
shows one, x closes the one shown. Completion (`ext_popupmenu`) is a list
under the word, its items buttons, the chosen one checked; a tap puts one
in. The command line (`ext_cmdline`) is a bar of its own over
the grid's foot while it is up: what is typed after `:`, `/` or `?` (or an
`input()` prompt), in the editor's font on the skin's ground, the cursor a
bar, scrolled to keep it in sight. Messages (`ext_messages`: errors,
warnings, `:echo`, a press-Enter) are a strip over the grid's foot, the
newest last, each in the skin's `error` or `warning` label style where it
has them, until nvim clears them; a tap answers a press-Enter, or puts the
strip away. nvim's mode (`-- INSERT --`) and a command being typed are a
small muted tag at the grid's corner.

nvim-sqide (`pkg install nvim-sqide`, a plugin package nvim-sq loads; the
plugin this design called `sqide.nvim`) makes every window a tab and holds
the actions, sqide's and `~/.config/sqide/actions.lua`'s (the design's
`actions.lua`). On Home, after a run, the build's problems (clang's and
lld's `file:line:col: error:`) are the output's magenta lines: a tap opens
that file at that line in the workspace's nvim, through its socket (the
model's Editor part sends `:edit +LINE FILE`), or starts it there. A
build's problems (clang's and lld's) fill nvim's quickfix list as it ends:
Problems lists them, a tap opens one at its line. clangd (llvm-tools')
reads the compile_commands.json every sqmake build writes, so it needs no
`square intel` yet: Code/definition, references, rename, hover, fixes.

**What nvim knows of the workspace, from square:**

- **`square intel`** writes `compile_commands.json` (and `.clangd`: the
  module paths for `import std` and squared's modules) at the workspace's
  root, from sqmake's plan (`sqmake call`, `plan`: every target and its
  command). square runs it after it makes or changes a workspace (New, a
  kit added) and when the Code screen opens a workspace whose build files
  changed; it is square's file, shown locked.
- **The file tree by role, not by folder** (`square roles`): Model, UI,
  Platform, Kits, Generated. What square generates and the framework's
  files show a lock and open read-only: the ownership classes, seen.
- **Packages** for clangd (llvm-tools, if it is not there yet), nvim-dap and
  a file tree, so all of it works offline.

## Where the two editors meet: names.json

The GUI editor knows a workspace from the UI's side, the Code screen from the
model's; names.json is the contract between them. In the GUI editor, a
widget's `bind: settings.volume` has **Go to model** (nvim, where the model
takes that name: the generated `names.hpp` symbol finds it). In the Code
screen, **Names** lists the addresses and the layouts using each (`sqgui
names`), and an address the model never takes is marked. A name added on
either side is in names.json, and both see it.

## The model: one, made of parts

squared runs one model an app (`App::run`); sqIDE's is
`sq::messaging::Composite<Shell, Workspaces, Build, Code, Editor, Settings>`
(squared 1.2.0): each part says the names it `takes`, and each telegram goes
to its part.

| Part          | Does                                                                   |
|---------------|------------------------------------------------------------------------|
| `Shell`       | sqterm's: the pty, the screen snapshot                                 |
| `Workspaces`  | the cards (square find), New (sqpg), explode and pack, the one open    |
| `Build`       | sqmake through its JSON (`sqmake call`): build, plan; the problems     |
| `Code`        | nvim's RPC socket: open at a line, the buffer shown, save all          |
| `Editor`      | one layout file: sqgui's edits, undo, the check                        |
| `Settings`    | theme.json, the font's size, the keyboard; tells the view             |

How they reach the SDK's tools: **square linked** (libsquare,
`square::call`: JSON in and out), **sqgui linked** (`sqgui.reading`,
`sqgui.edit`: the CLI's edits and undo), **sqmake run** (`sqmake call`, JSON
on its standard input and output), **sqpg run** in the terminal (it asks
questions).

## Drawing only what changed

Since squared 1.65.0 the screen is drawn only when something on it changed,
and the loop (`sq_android/entry.cpp`) sleeps between: an idle screen draws
no frames, and wakes for a touch, a key, a timer a widget asked for, or the
model (what it sends wakes the loop). So a widget that waits on time with a
still screen asks for its frame (`request_frame_in`): a long press, an
autosave, a pause in typing before completions are asked.

nvim and the language server are the exception: their threads read what
they send, but cannot wake the loop, so the Code screens ask for frames
(`PipeFrames`, `ide/ui.cppm`): every frame for half a second after a touch
or a key, and four a second while the client runs. A hidden screen asks for
none.

## Two rules from the repository

1. **Terminal changes are made in sqterm first** and merged here
   (`git merge upstream/main`). sqIDE's own code goes in new files, so the
   merges stay clean.
2. **`packages/`, `squared/` and the files packages are built from stay as
   sqterm's** (a package's key is a hash of its recipe's inputs: change one
   and sqterm's release has no archive for it). Those are `sq_app/pkg/`,
   `sq_app/cli/`, `sq_app/src/unpack*`, and what `packages/*/recipe.sh`
   names in `inputs=`.

So sqIDE's code lives in `sq_app/src/ide/`, and the few places sqterm's
files need a way in are added to sqterm first, doing nothing there.

## What other repositories give first

- **sqterm**: the left drawer's buttons from a list the app gives;
  `term.type` (text typed into the shell by the app); `term.theme` (theme.json
  again, repainted); Shell's `takes` and `watches` (a Composite part).
- **square**: `find DIR`, `roles`, `intel`, `explode`, `pack`.
- **squared-pg**: the template template (and the kit and package
  templates, if they are not there yet).
- **squared**: `gui::LayoutView` (a compiled layout drawn into a rectangle,
  scaled; taps to the GUI editor), before the GUI editor. Done: squared
  1.4.0, with its camera and pointer, `Joystick` and `TrackPad`.
- **packages**: `sqide-nvim` (the plugin, `actions.lua`'s default), nvim-dap,
  a file tree; clangd if llvm-tools lacks it.

## Settings

| Setting                 | Kept in                          | Applied             |
|-------------------------|----------------------------------|---------------------|
| Theme colours (16 + 4)  | `~/.config/sqterm/theme.json`    | `term.theme`, live  |
| Look                    | preferences, `ui.look`           | live                |
| Terminal: font size     | preferences, `terminal.font`     | live                |
| Code: font size         | preferences, `code.font`         | live                |
| Code: key row           | preferences, `code.key_row`      | live                |
| GUI editor: pad size, pointer speed, edge speed | preferences, `editor.*` | live |
| Keyboard on start       | `~/.config/sqide/settings.json`  | next start          |
| Start in                | `~/.config/sqide/settings.json`  | next start          |

Settings is squared's screen (sq.settings) over the app's preferences:
squared's Look section, sqterm's Terminal section, then sqIDE's Code and GUI
editor (2026-12-08, Sprint 6; Look from squared since 2026-12-12). sqIDE
gives sqterm's start_settings its default look, Motif light, which adds
squared's Look section; sqterm gives none and has no Look section. A pinch on the terminal or Code writes the same key the slider
does, and a change in Settings is read again at the next frame. The theme
waits for Sprint 7's look pack.

The colour picker is the swatch row of the GUI editor's palette, with a field
for a hex value; Reset puts back cyberpunk dream.

## The GUI editor

As Pixel Studio is laid out (2026-11-30; squared's widgets since 2026-12-07,
the pads' strip 2026-12-08): the palette on top, the canvas in the middle,
a strip of its own under it for two pads (a joystick for the camera, a
track pad for a pointer, so a finger never covers what it picks), the tools
at the foot. Nothing lies over the preview.

```
┌─────────────────────────────────┐
│ GUI editor · settings.json      │  the file, the selected path
│ rows[1][0]                      │
│ [Label][Button][Check][Field]…  │  the palette, scrolled along (a Scroller:
├─────────────────────────────────┤  dragged from a button too; one dragged
│        live preview, scaled     │  down is put in where it is dropped)
│              ┼                  │  the selected widget outlined; the pointer
├─────────────────────────────────┤
│ (camera)[L][Z]        [pointer] │  the pads' strip: Lock and Zoom beside the
├─────────────────────────────────┤  camera pad, toggles the skin draws
│ button "Start" · tap push game  │  what the selected widget is; the message
│ [Edit][Delete][Grow][Fill]…     │  the tools: buttons in a Flow that wraps
└─────────────────────────────────┘
```

Landscape: the tools down the left, the palette down the right, the canvas
between. The pads keep their size in the UI's units at any zoom; the preview
has the rest, fitted again when its size changes. A pinch on the preview
moves its camera (not while Lock is on); anywhere else it zooms the UI, as
on every screen, and two fingers tapped bring the keyboard. A drawer opened
leaves the editor beside it, the canvas whole. Sizes shows the file at a
phone's, a small tablet's and a big one's size, side by side, each laid out in
its own width class (2026-12-08), so a file's `"when"` (a cell's keys per
class, squared 1.36.0) shows as each would lay it out; the preview itself
is in its phone's class, upright or turned. Every colour is
the skin's.

**Read-only first** (sq_app/src/ide/editor.cpp): Home's **GUI editor**
button, on a workspace with `sq_app/layouts/`, shows its layouts, read as
the build reads them (squared's layout_file, as `sqgui.reading` does: a
file that does not read shows the build's problems, in its words). The
preview is squared's `gui::LayoutView` (1.4.0), on a phone's screen
(360×760, or landscape); the pads are its `Joystick` and `TrackPad`. A tap
on the preview, or on the track pad, selects the widget there (the pointer's,
for the pad); a double tap on the pad, the one holding it. The selected
widget's path is the build's (`rows[1][0].nodes[2]`), and below the preview,
what it is: its type and words, its bind and tap, its cell. The right
drawer, quiet tabs along its foot (pinned beside the work on a tablet):
Screens, Tree and Model.

**Screens** (the drawer's first tab, 2026-12-08): the workspace's screens
and panes, a card each (its kind; the open one said; tapped, opened in the
canvas), then names.json's C++ screens (from code, so not opened here);
New, Landing, Rename, Fit, Turn and Read again at its foot, two rows of
three. **Rename** (2026-12-08) renames the open layout: `sqgui rename OLD
NEW` changes its taps and the landing with it, then the file is opened by
its new name. The landing screen (what
squared_main pushes first, read from its C++ as `sqgui landing` reads it)
is marked; **Landing** makes the open screen it (`sqgui landing NAME`). The
cards are in the flow's order (2026-12-08): the landing, then what its
taps push, replace or open, breadth first, then what no tap reaches (said
so); each says where its own taps go ("to settings, numbers", "opens quit").
Under the open screen's card, a button for each pane it opens and the
widget whose tap opens it (`opens quit · button "Quit"`), which selects
that widget; a pane no layout opens says "from code". squared's built-in
screens not yet added follow (Settings): tapped, `sqgui add NAME` puts it
in squared_main, its import, names.json and build.lua, and it is one of
the C++ screens from then on. New's shapes include Confirm, a pane's
question with No and Yes. **A pane's shape** (Edit with nothing selected on
a pane): place (center, left, right, top, bottom), modal, fit, title and
close, the file's own keys; false or center is the file without the key.
**A widget's tooltip** (its Properties' tooltip): one of the layout's
extras, beside the nodes (squared 1.35.0), saved as the node's "tooltip".
**A widget's help card** (its Properties' help): the words of a help
marker beside it in its row; typed, a marker is put in after it (or its
words set), emptied, taken out. **New** opens a sheet at the top
(the keyboard has the bottom): a name, Screen or Pane, and a first shape
(Empty, List, Form, or Sheet, a pane's at the bottom); Make runs `sqgui new`
(one undo step: Undo takes the file away) and opens the file it made.

**Editing, first round** (2026-12-01): the palette (Label, Button, Check,
Field, Slider, Line, Table) puts a widget in after the selected one, or at
the end of the last row; or dragged down into the preview, after the one
it is dropped on (the end of the last row, dropped on nothing); the tools are Delete, < and > (along its list), Up
and Down (to the row above, at its end, or below, at its start), Grow, Fill
and Undo. Each is one sqgui command (`insert`, `move`, `remove`, `set`,
`unset`, `undo`), run by the model's Editor part (`ed.edit`, its answer
`ed.edited`): checked as the build checks, the file's other bytes kept,
undo kept by sqgui. An edit the build would stop for is not saved, and the
bar under the preview says why in the build's words; one that is saved
reads the file again and selects what it moved or put in.

**Properties** (the Edit tool): a sheet at the top (the keyboard takes the
bottom) with the fields the widget's type has (text, bind, style; a
button's tap; an image's drawable, a custom node's name), typed into with
the keyboard. Under the field being typed, what it might be: names.json's
addresses for a bind; back, quit, push or open each layout, and do each
address that takes do, for a tap. Save sends what changed as sqgui `set`
(a string, always) or `unset` (emptied), in turn, stopping at the first the
build would stop for.

**Tree** (the right drawer's tab): every node of the file, a button each,
indented by depth, with its words and bind, the selected one marked; a
list's row's nodes say so (they have no widget of their own); dragged to
scroll, tapped to select what is hard to touch in the preview.

**Model** (the right drawer's tab, and the Model tool): names.json's
addresses, each with its type and verbs and how many widgets here bind it;
tapped, a card at the bottom with Widget (the next one using it, selected),
Code (the C++ that names it, in Code), Types (what clangd says of it) and
Close.

Both pads at once: a finger on either keeps the next from making a pinch
(squared 1.5.0's Widget::keeps_fingers), so the camera moves while the
pointer does; two fingers on the preview still zoom.

- **Drag from the palette** into the preview: the gaps between cells and
  rows light up as targets; the drop is `insert`. **Drag a widget**: `move`.
  **Delete**: `remove`. **Handles** set `fill_x`, a weight, a span (layouts
  are rows of cells: a handle snaps to those few values), each a `set` or
  `unset`.
- **Properties** (a pane): the selected widget's fields; `bind` and `tap`
  offer names.json's addresses, and **Go to model**.
- **Tree**: `sqgui show`'s outline, to select what is hard to touch.
- **Every edit is checked** as the build checks it; one that gives the
  layout a problem is not saved, and the bar says why in the build's words.


**Accessibility** (Sprint 6, squared 1.46.0's `gui::audit`): the editor
audits the layout it shows, at its size and classes: a widget under a
touch's size, and on a phone a screen's back, close or quit in the top
third, out of a thumb's reach. The title says how many (`2 to check`); a
selected widget's finding is the first of its lines. `sqgui check` runs
the same audit at a phone's, a phone on its side's and a tablet's size.
## Order

1. sqterm: the drawer's list, `term.type`, `term.theme`, Shell's `takes`
   and `watches`; merged here, with squared 1.2.0.
2. square: `find`, `roles`, `explode`, `pack`; then `intel`.
3. sqIDE: the Composite model and its parts' skeleton; Workspaces, the
   Home, the left drawer. The first APK where sqIDE is more than sqterm.
4. The Code screen, stage A: `sqide.nvim`, the right drawer, `actions.lua`,
   Build and Problems.
5. Settings.
6. squared: `gui::LayoutView`; then the GUI editor.
7. The Code screen, stage B: the nvim frontend.

## Decided

- The workspace home: yes (2026-11-24).
- Kinds: none in sqIDE; templates make everything, a template template
  included; every workspace a cartridge, a compressed one always exploded
  to work on.
- The Code screen: only code; nvim's windows as full-screen tabs; the
  tools in a right drawer (a tree of buttons) and in nvim's commands and
  macros, one definition (`actions.lua`).
- `compile_commands.json`: square's (`square intel`), not sqmake's.
- Stage A now; stage B after the GUI editor.

## Open questions

- Several shell sessions (tabs) before or after the GUI editor?
- The GUI editor in landscape on a phone: worth it, or portrait only at
  first?
