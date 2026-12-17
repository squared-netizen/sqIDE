# The code editor (sqIDE's Code screen): research

Date: 2026-12-17
Status: Research, for the plan

Scope: how to give sqIDE a code editor that feels instant on an Android phone,
with Neovim's editing engine behind it. This looks at Neovim's UI protocol, the
Neovim front ends people use, Notepad++ and Scintilla, what is known about
typing latency, mobile code editors on Android, and then at how sqIDE's Code
screen works today, file by file.

Sources are cited inline as [n] and listed at the end. "Source read" means a
shallow clone under a scratch folder (`ext/<name>`) (commit given in Sources). Line numbers
for squared are in `squared/packages/package.squared-core/tree/squared/`
(written `squared/` below), for sqIDE in `sqide/` (squared at
`68d8cbb`, sqIDE at `6fc2577`).

---

## Summary

- **The worst of the latency was a missing wake, not Neovim.** nvim's answers
  are read on a thread that wakes nothing. The Code screen asks for frames by
  timer instead (`PipeFrames`: every frame for 0.5 s after a key, else four a
  second). Typed text from the soft keyboard did not reset that timer, so
  each letter waited up to 250 ms for the next poll. Commit `6fc2577` (today)
  patched the timer. The real fix is for nvim's pipe to wake the loop, as
  sqterm's pty already does through the Telegraph's watched descriptors.
- **"Enter skips lines" had a separate cause, now fixed.** Android sends Enter
  as a key and again as a navigation event. The old grid view swallowed the
  second; CodeView did not, so the Ui turned it into a second Enter
  (squared `68d8cbb`). A regression test for every route by which Enter can
  arrive is still missing.
- **sqIDE already uses the "buffer sync" design** (like vscode-neovim, not like
  Neovide): nvim owns the text; Lua `on_lines` sends changed lines; CodeView
  keeps its own copy (`EditText`) and draws it. That makes two sources of
  truth, and the sync has known holes: `on_reload` is not handled (`:e!`,
  `:checktime`), no `changedtick` is sent so a missed or misapplied change is
  never noticed, both sides read the file from disk separately, and text,
  cursor and scroll arrive as separate messages that are applied as they come,
  not at nvim's `flush`.
- **Every key is a round trip.** In Vim mode a typed letter shows only after
  nvim has applied it and its notification has been read in a later frame. A
  local edit would show in the same frame. Neovide accepts the round trip;
  vscode-neovim avoids it by letting the host editor own Insert mode. A
  middle way is "local echo": draw the letter at once, then confirm it against
  nvim's change.
- **Measured editors range from about 1 ms (GVim) to 50 ms (Atom) of
  processing latency** on desktop [8]. On touch screens, users notice
  dragging latency down to a few milliseconds, and commercial devices run at
  65 to 120 ms end to end [10]. Latency budgets should be measured on the
  phone, keypress to photon, with tail values, not only averages [8][9].
- **Scintilla is fast for plain reasons**: a gap buffer for the text, line
  starts kept with a lazily applied "step", styling done only up to what is
  drawn (and the rest at idle), and caches for line layout and text
  positions [11][12][13]. squared's `MappedText`/`EditText`/lexer already
  follow the same ideas. Notepad++ turns off styling, wrap and other features
  above a file-size threshold [14].
- **On Android, the keyboard matters as much as the editor.** sqIDE runs on
  `NativeActivity` with no `InputConnection`. Without one, Gboard swipe typing,
  space-bar cursor moves and composition do not work, the same limits Termux
  users report [21]. Editors that implement `InputConnection` badly get text
  corruption and broken gestures [19][20].
- **Neovim's UI protocol gives more than sqIDE uses.** `win_viewport` (with
  `scroll_delta`) is made for smooth scrolling; `flush` marks a consistent
  screen; `ext_multigrid` gives one grid per window [1]. Neovim's tracking
  issue for UI work lists a semantic "decorations" stream (signs, virtual
  text, syntax) as wanted but not done [6], so a buffer-sync front end cannot
  get nvim's highlights except through the grid or its own Lua.
- **Recommended direction (for the plan to decide):** keep buffer sync and
  squared's own drawing, but (1) wake on nvim's pipe, (2) apply nvim's
  messages per `flush`, (3) check `changedtick` and resync on any gap,
  (4) handle `on_reload`, (5) add local echo for Insert mode, and (6) measure
  keypress-to-glass on the phone before and after. The questions at the end
  decide how much of nvim's display (plugins, virtual text) must show.

---

## 1. Neovim's UI protocol

### What it is

A program starts `nvim --embed`, calls `nvim_ui_attach(width, height, options)`
and receives `redraw` notifications. Each holds a batch of events. With
`ext_linegrid`, the screen is a grid of cells sent as `grid_line` runs with
highlight ids [1]. The doc was renamed from `ui.txt` to `api-ui-events.txt`
(read at nvim commit `206a801`).

### How it works (from the docs)

- **Flush.** "Nvim sends a 'flush' event when it has completed a redraw of the
  entire screen ... The user should only see the final state (when 'flush' is
  sent), not any intermediate state while processing part of the batch array,
  nor after a batch not ending with 'flush'." Several `redraw` batches may come
  before one `flush` [1].
- **`ext_linegrid`**: line-based events (`grid_line`, `grid_scroll`,
  `grid_clear`, `hl_attr_define`). The old cell-by-cell form is deprecated [1].
- **`ext_multigrid`**: one grid per window. The UI may size each grid itself
  (`nvim_ui_try_resize_grid`), gets `win_pos`, `win_float_pos`, `win_hide`,
  `win_close`, and `win_viewport` [1]. `win_viewport` gives
  `topline, botline, curline, curcol, line_count, scroll_delta`. The doc says
  `scroll_delta` "is intended to be used to implement smooth scrolling", and
  warns that `grid_line` updates in a batch already belong to the new
  viewport, so a smooth-scrolling UI must keep the grid apart from what it
  shows until `win_viewport` comes [1].
- **`ext_hlstate`**: each highlight id carries what made it: a UI element
  (`ui_name`), syntax or an extmark (`kind: "syntax"`), or a terminal [1].
  Useful only to a UI that reads the grid.
- **`ext_cmdline`, `ext_messages`, `ext_popupmenu`, `ext_tabline`**: nvim stops
  drawing those parts and sends them as structured events for the UI to draw.
  `ext_wildmenu` is gone: the command-line completion menu now comes through
  `ext_popupmenu` (grid -1 means "anchored to the external cmdline") [1].
- **Input.** `nvim_input` "queues raw user-input ... non-blocking (input is
  processed asynchronously by the eventloop)". It is `api-fast`. The doc says
  "To input blocks of text, nvim_paste() is much faster and should be
  preferred." `nvim_feedkeys` is blocking and subject to mappings by its
  `mode` flags. `nvim_input_mouse(button, action, modifier, grid, row, col)`
  is for GUI mouse events, and intermediate positions in a loop are
  dropped [2].
- **`nvim_paste(data, crlf, phase)`** inserts text in any mode, sets `.`
  repeat, and can stream in phases [2].
- **Buffer updates.** `nvim_buf_attach` gives either RPC events
  (`nvim_buf_lines_event` with `changedtick`, first/last line and the new
  lines) or, from Lua, callbacks: `on_lines`, `on_bytes`, `on_changedtick`,
  `on_reload`, `on_detach` [2]. Two details matter for sqIDE:
  - `on_lines` and `on_bytes` are "Not called on buffer reload (`:checktime`,
    `:edit`, …), see `on_reload`", whose job is "Clients should typically
    re-fetch the entire buffer contents" [2].
  - The remote event carries `changedtick` so a client "can check
    b:changedtick as part of your request to ensure that no other changes
    have been made" [2].
  - Lua callbacks run under `textlock`; changing text or windows inside them
    must be scheduled [2].

### What users and developers say

Neovim's own tracking issue for UI extensions (#9421) shows `ext_multigrid`
done, and lists as open: `ext_windows` (UI control of layout), `ext_statusline`,
external number and sign columns ("no work done"), and wildmenu through
popupmenu. In its discussion, bfredl wants UIs to "subscribe to all buffer
'decorations'" (syntax, signs, virtual text), and justinmk notes that "Handling
the view rendering in the UI" helped Oni, whose round trips to map buffer
positions to screen cells made scrolling janky [6]. So the path sqIDE took
(render the buffer itself) is one Neovim's developers have discussed, but the
decoration stream it would need does not exist yet.

### What squared should take

- Apply nvim's state only at `flush`. Today NvimGrid applies events as they
  come and NvimMode applies its own notifications as they come (section 6).
- Use `win_viewport.scroll_delta` for scroll animation of nvim-driven jumps
  (`Ctrl-D`, `zt`, `G`), instead of reading `line('w0')` from an autocommand.
- Use `nvim_paste` for anything longer than one key (sqIDE already does, in
  `VimSink::text`).
- Use the `changedtick` in every line change, and handle `on_reload`.

### What to avoid

- Treating notifications from different sources (a Lua `rpcnotify` and a
  `redraw` batch) as if they arrive together. They are separate messages on
  one pipe, and a read can end between them.
- Relying on intermediate state between `flush` events.

---

## 2. Neovim front ends

### 2.1 Neovide (Rust, Skia)

**What it is.** The most used Neovim GUI: grid mirroring with `ext_multigrid`,
GPU drawing, smooth scrolling and cursor animation [source read: neovide].

**How it works.**
- Input goes through a serial command queue; keys become `nvim_input`
  (`src/bridge/ui_commands.rs`, around line 477). IME commits go through a Lua
  handler, `neovide.commit_handler`, which calls `nvim_input`; preedit can be
  shown through `neovide.preedit_handler` (`lua/init.lua`, line 532 on).
- Redraw events are handled on the bridge side and turned into draw commands.
  On `flush` (`src/editor/mod.rs:308`), the editor sends the whole batch to the
  window's event loop through `EventLoopProxy::send_event`
  (`send_draw_batch`, `src/editor/mod.rs:239`). That call wakes the UI loop.
  Nothing is shown between flushes.
- Smooth scrolling: each window keeps a ring of rendered lines twice the grid
  height (`scrollback_lines`) and animates with a critically damped spring
  driven by `win_viewport`'s `scroll_delta`
  (`src/renderer/rendered_window.rs`, lines 152 to 203 and 866).

**What users and developers say.**
- Latency regressions are taken seriously and measured with Typometer. In
  #2602, a user measured more than twice the input latency in 0.13 against
  0.12.2. Maintainer fredizzimo found that "the real problem seems to be that
  we receive updates after Neovide has stopped sending new input to Neovim",
  that the compositor adds about two frames, and that `--no-vsync --no-idle`
  brought one Linux user from about 28 ms to about 10 ms. One report put
  multigrid rendering at 5 to 10 ms against about 2 ms without it [3].
- Complaints cluster around IME (#445, #1006, #1721: the input-method window
  not following the cursor), performance on large windows (#1312, "Extremely
  poor performance on 4k+ monitors") and smooth scroll edge cases (#1771) [4].

**What squared should take.** Wake the UI from the thread that reads nvim, and
only at `flush`. Keep a few screens of lines beyond the viewport for scroll
animation. Measure with a keypress-to-photon tool, not by feel.

**What to avoid.** Animations in the typing path (Neovide users turn off cursor
animation in Insert mode to cut latency [3]). Multigrid where one grid will
do: sqIDE shows one window at a time ("no splits").

### 2.2 Neovim-Qt (C++, Qt)

**How it works.** Grid mirroring with `ext_linegrid`. It ignores `flush`:
`src/gui/shell.cpp:710` says "Do Nothing, a notification that nvim is done
redrawing", and paints as events arrive, leaving Qt to merge repaints
[source read: neovim-qt].

**What users say.** Issues report flicker (#198 "flicker during startup",
#1123 "screen flickering when nvim window small") and slow rendering with
ligatures (#1025, #1000) [5].

**Take / avoid.** A UI that paints between flushes can show half-drawn states.
Avoid it.

### 2.3 Goneovim (Go, Qt) and its successor Zonvie (Zig)

**Goneovim** offers pixel smooth scrolling for both touchpad and Vim scroll
commands, an indent guide, a minimap and external tabline, popupmenu, cmdline
and messages. Its README says development has stopped because Qt 5.15 is end
of life, and the author moved to Zonvie [source read: goneovim]. Open issues
are mostly about smooth scrolling: tearing (#550), multiple windows with
Treesitter (#590), "Smooth scrolling with keyboard leave parts of unscrolled
area" (#250) [5].

**Zonvie** splits a shared Zig core (RPC, redraw, grid, flush scheduling,
vertex generation) from thin native front ends (Metal, D3D11, OpenGL). Its
README claims "Zero-allocation Hot Paths ... during redraw/flush" and a
two-phase glyph atlas with "zero per-cell allocation"; `src/core/flush.zig`
documents a fixed callback order per flush (begin, rows, end) as a
transaction [source read: zonvie].

**Take.** A core that does no allocation per redraw. sqIDE's NvimClient decodes
every `redraw` into a `JsonValue` tree (section 6), even though NvimMode keeps
no cells.

**Avoid.** Smooth scroll that redraws from a grid smaller than what is
animated (goneovim #250).

### 2.4 FVim (F#, Avalonia) and Neophyte (Rust, WebGPU)

FVim claims "High performance rendering, low latency (60FPS on 4K display)",
multigrid on by default, and "automatic input method engagement in Insert
mode" (`FVimKeyAutoIme`) [source read: fvim]. Neophyte uses WebGPU and Swash
for shaping, with smooth scrolling and cursor animation [source read:
neophyte]. Neither adds an idea not already covered above; FVim's automatic IME
switching by mode is worth noting for a phone keyboard (turn suggestions off in
Normal mode, on in Insert mode).

### 2.5 Firenvim (browser extension)

Firenvim draws nvim's `ext_linegrid` grid on a canvas over a web page's text
box, and writes the text back to the page on `BufWrite`
(`src/frame.ts`, lines 59 and 119) [source read: firenvim]. The text is synced
once, at write, not per key. A useful contrast: a coarse sync point is simple
and cannot drift mid-edit, but the host never sees edits until the write.

### 2.6 vscode-neovim (TypeScript, VS Code)

**What it is.** The best-known "buffer sync" design. VS Code draws everything;
nvim is the editing engine. The README promises "First-class and lag-free
insert mode, letting VSCode do what it does best" [source read:
vscode-neovim].

**How it works.**
- **Insert mode is VS Code's.** `src/typing_manager.ts` takes over VS Code's
  `type` command only outside Insert mode. In Insert mode VS Code edits its
  own document, and the changes are sent to nvim. Composition (IME) is
  handled on VS Code's side.
- **Both directions are synced.** nvim's `nvim_buf_lines_event`s are applied
  to the VS Code document in batches (`src/document_change_manager.ts`,
  `applyEdits`), with a hand-written case table for the shapes of `on_lines`
  ranges. VS Code's changes go to nvim with `nvim_buf_set_text`
  (`runtime/lua/vscode/internal.lua:67`). Echoes are suppressed by
  remembering ticks: `bufferSkipTicks` ("we optimistically increase skipTicks
  for each change originated from vscode and check it in neovim buffer event
  handler").
- **One origin for the text.** When a document opens, VS Code's text is sent
  to nvim (`src/buffer_manager.ts`, around line 827); nvim does not read the
  file itself.
- **Redraw is held until `flush`.** `src/main_controller.ts`, lines 324 to 355,
  collects batches and fires them only when a batch ends with `flush`; the
  cursor is applied on `flush-redraw` (`src/cursor_manager.ts:116`).
- It attaches with `ext_multigrid`, `ext_hlstate`, `ext_messages`,
  `ext_cmdline`, `ext_popupmenu` and `ext_tabline`
  (`src/main_controller.ts:139`), and reads `win_viewport` for scrolling.

**What users and developers say.**
- Desync is the long-running bug class: "Buffer desync on undo / redo" (#269),
  "Line desync on line deletions" (#312), "undo corrupts files" (#619), "VSCode
  and Nvim buffers get out of sync" (#1624), "Visual line mode deletion issue:
  cursor ghost character ... out of sync buffer" (#2283), and the open
  "buffer sync sporadic failure" (#2606) [7]. In #2606 a maintainer says past
  desyncs usually "results in a mismatched line or word"; users recover by
  closing and reopening the tab; a user asks for better logging [7].
- Scrolling differs from Vim: "Scrolling is done by VSCode. C-d/C-u/etc are
  slightly different", and #983 "Viewport scrolling issue with C-d/C-u" is
  among the most upvoted open issues. Folding (#58) is the most upvoted [7].
- `.` repeat differs because Insert mode is not nvim's (README, "VSCode
  specific differences").
- The README's Performance advice: "cursor jitter usually" comes from nvim
  plugins that add latency; plugins that draw (line numbers, indent guides,
  bracket highlighters) should be removed because the host draws those.

**What squared should take.** One origin for the text when a buffer opens.
Hold everything to `flush`. Use ticks to tell nvim's own changes from echoes.
Log every sync step so a desync can be found. Expect folding and scrolling
to need bridges (sqIDE already bridged folds in Lua, `nvim_mode.cpp`, lines
177 to 250).

**What to avoid.** Two editors both changing text at the same time without a
version check. Hand-written case tables for `on_lines` shapes (squared's
`replace_lines(first, count, lines)` already avoids this by taking the range
as given).

---

## 3. Notepad++ and Scintilla

### What it is

Notepad++ is a Windows editor built on Scintilla, an editing component.
Lexilla (125 lexers) holds the syntax lexers as a separate library [source
read: npp, lexilla].

### How it works (from source and docs)

- **Layers.** A thin platform layer (`Platform.h`, `Geometry.h`), a
  platform-free core (`CellBuffer`, `Document`, `Editor`, `ViewStyle`), and
  platform events. The core avoids exceptions, RTTI and most of the standard
  library "to minimise portability problems and avoid code bloat"
  (`scintilla/doc/Design.html`) [11].
- **Document and view are split.** "There may be multiple Editor objects
  attached to one Document object. Changes to a document are broadcast to the
  editors through the DocWatcher mechanism" [11].
- **The text is a gap buffer.** `SplitVector<T>` moves a gap to the edit
  position "so that insertion and deletion at that point will not require
  much copying" (`src/SplitVector.h`). Styles sit in a parallel buffer, one
  byte per character.
- **Line starts with a lazy step.** `Partitioning` keeps line start
  positions; "To avoid calculating all the partition positions whenever any
  text is inserted there may be a step somewhere in the list"
  (`src/Partitioning.h`, lines 24 to 73). Typing on one line updates one
  number, not every line start below it.
- **Styling only what is needed.** Scintilla keeps "the last character that
  is likely to be styled correctly" and styles up to what is drawn. With idle
  styling, "a small amount of styling is performed before display and then
  further styling is performed incrementally in the background as an
  idle-time task" [12]. Notepad++ sets `SC_IDLESTYLING_ALL`
  (`ScintillaEditView.cpp:396`).
- **Lexers are incremental.** `ILexer::Lex(startPos, lengthDoc, initStyle,
  IDocument*)`: a lexer resumes from a style and a per-line state
  (`SetLineState`), so it starts at the first changed line
  (`scintilla/include/ILexer.h`).
- **Layout caches.** A line layout cache, "invalidated whenever the underlying
  data ... changes"; caching the whole document makes wrapping "as much as 20
  times faster but ... requires 7 times the memory required by the document
  contents". A position cache keeps widths of short runs of text. Layout can
  use several threads (`SCI_SETLAYOUTTHREADS`) [13].
- **Large files.** Notepad++ marks a file "large" above a size threshold
  (Preferences) and then creates its document with
  `SC_DOCUMENTOPTION_STYLES_NONE` ("results in half memory consumption") and
  can turn off wrap, brace matching, auto-completion, smart highlight and
  clickable links for it (`PowerEditor/src/ScintillaComponent/Buffer.cpp`,
  lines 132, 354, 803 to 821 and 997 to 1006) [14].

### What users and developers say

- In Pavel Fatin's measurements, Notepad++ averaged 4.3 ms of typing latency
  (max 5.9 ms) against Sublime's 8.2 and Atom's 49.4 [8].
- Reviews praise speed and lightness: it "launches instantaneously and handles
  large text or log files without freezing". Complaints: a dated interface,
  missing IDE tools (debugging, Git, completion), "many useful features depend
  on plugins instead of being built in", and Windows only [15].

### What squared should take

- squared already has the same shapes: `MappedText` keeps a mark every 64
  lines (like Partitioning, but for a read-only file), `EditText` lays edits
  over the mapping, and `lex_line` resumes from an 8-byte `LexState` kept
  every 128 lines (`docs/developer/code.md`). Keep these.
- A per-file "large file" switch with a written list of what turns off, as
  Notepad++ has. squared's lexer already degrades above 100,000 lines;
  write it down as a mode the user can see.
- A lexer interface for plugins modelled on Lexilla's: resume from a state,
  style a range, report per-line state. This is the natural extension point
  for new languages (section 8).

### What to avoid

- Styling the whole file before showing it.
- Caching layout for the whole document on a phone (7 times the text).

---

## 4. Typing latency: what people notice, what editors measure

- **Pavel Fatin, "Typing with pleasure"** [8]. Measured on Windows with
  Typometer (empty file): GVim 0.9 ms average, IntelliJ with "zero-latency
  typing" 2.9, Notepad++ 4.3, Emacs 5.3, Sublime 8.2, IntelliJ default 24.7,
  Atom 49.4. Keyboard input adds about 14 ms and the monitor about 12 ms on
  top. "There's no formal threshold for editor painting latency – the lower,
  the better." Advice: "batching and buffering is often an attempt to attain
  higher performance at the expense of latency"; run highlighting, spell
  check and completion asynchronously, never before the typed character is
  drawn.
- **Dan Luu, "Terminal latency"** [9]. Median idle latency of terminals on
  macOS ran from about 5 ms (Terminal.app, eshell) to 44 ms (iTerm2), and tails
  were much worse under load (st 111 ms at the 99.9th percentile). "At 10
  characters per second of typing, the 99.9th-percentile event occurs about
  every 100 seconds", so tails matter. He cites tablet work: 100 ms is
  "terrible", 10 ms noticeable but "ok", under 1 ms "as good as pen and paper".
- **Touch-screen studies.** Annett, Ng, Dietz et al. (GI 2014) [10] summarise
  earlier work: when dragging with a finger, users could tell 1 ms from 6 ms
  of delay (Ng et al. 2012); when tapping, they could not tell 1 ms from about
  64 ms (Jota et al. 2013). The same group's abstract puts commercial touch
  devices at "65 - 120 milliseconds" end to end [10b]. So on a phone: a tap
  that moves the caret has room; a drag (scroll, selection handles) does not.
- **Zed, "120 FPS"** [16]. Keeping frames under 4 ms was not enough: the
  display slowed down when frames stopped, so they "render repeated frames
  for 1 second after the last input event to ensure max responsiveness", and
  present "as much as possible, as soon as possible". The point for squared:
  idle sleep (squared 1.65.0) must not make the first frame after a key late.
- **Neovide #2602** [3]: a GUI on a remote-ish engine lands around 10 to 30 ms
  on desktop, of which about two frames are the compositor.

**What this means for sqIDE.** The editor's own share is what squared controls.
Every frame of waiting is about 16.7 ms at 60 Hz. Today a Vim-mode letter needs
at least one frame more than a local edit (the reply cannot be drawn in the
frame that sent the key). Before the `6fc2577` fix it could need fifteen.
The plan should set a number (for example, "a typed letter is drawn in the
first frame after its key event reaches the app, p99 within two frames") and
a way to measure it on the phone.

---

## 5. Mobile code editors on Android

### Acode (WebView, Ace/CodeMirror)

- "Typing/deleting lag increases the more text a single line has" with wrap on
  (#3256) [19].
- "Text gets corrupted when editing code – cursor position does not match text
  insertion position" (#3020): inserting between characters mixes text up, on
  Android 10, with touch and arrow keys alike; an earlier report (#1586) is
  cited [19].
- Gboard's swipe-on-space cursor move and swipe-delete do not work (#907). A
  keyboard developer in the thread blames the editor returning `true` from
  `InputConnection.setSelection(...)` "while doing nothing" [20].
- "Keyboard toolbar is too large and blocks the editor": "I can only see around
  4 lines of code while typing" (#2592) [19].
- A request for a "lighter syntax-highlighting mode for low-end devices"
  (#3008) and UI freezes on project-wide replace (#3028) [19].

### Termux with Neovim

- Termux uses `TYPE_NULL` input, so Gboard sends no cursor-move events: "Gboard
  doesn't send cursor-move events in this mode". Workaround: the extra-keys row
  with arrows (#1043) [21]. Users set up rows with Esc, Ctrl, arrows and
  custom keys in `termux.properties` [22].
- Related issues: "ESC key does not work with bluetooth keyboard and Google
  Pinyin input" (#40), "Add arrow keys" (#571) [21].

### sora-editor (native Android code editor library)

Used by several Android IDEs. It draws its own text and implements
`EditorInputConnection` in full (`commitText`, `setComposingText`,
`deleteSurroundingText`, `setSelection`, `getTextBeforeCursor`), with
selection handles in several styles, a magnifier while dragging handles, and
animated caret moves [source read: sora-editor,
`editor/src/main/java/io/github/rosemoe/sora/widget/`]. Its issues show the cost
of owning IME: "updateSelection() breaks composition when replacing selected
text" (#783), "updateCursorAnchor() should also include composition state"
(#782), "Korean input issue with physical keyboards" (#905), "Can't type on
some devices" (#308) [23].

### Squircle CE, QuickEdit, Code Editor (Rhythm)

Little user feedback could be read. QuickEdit's public review page showed only
five of 51,162 reviews (3.8 average) and none about speed or the keyboard [24].
Squircle CE's issue search for "lag", "slow", "large file" and "keyboard"
returned nothing. This is a gap; Play reviews were not reachable as text.

### Touch editing patterns seen across these

- A row of keys above the soft keyboard (Esc, Tab, Ctrl, arrows, symbols). It
  must stay small (Acode #2592).
- Selection handles that the finger does not cover, with a magnifier (sora).
- Space-bar or key-row drag to move the caret. Needs an `InputConnection` for
  Gboard's own gesture; an app can offer its own on its key row.
- Fling scroll and pinch zoom handled locally, never by the engine.

### What squared should take

- sqIDE's key row and drag handles are on the right track. Its handle offset
  ("the finger is kept half a line above the end") is a good rule.
- Decide on purpose whether to implement `InputConnection` (see Questions).
  Without it: no swipe typing, no autocorrect, no Gboard cursor gestures, no
  composition. With it: a Java class in the template and a new class of bugs
  (sora #782, #783, Acode #907, #3020).
- Offer a caret-drag gesture on the key row so Gboard's missing gesture does
  not matter.
- Measure long lines with wrap on (Acode #3256).

---

## 6. How sqIDE's Code works today

### 6.1 The parts

- **CodeView** (`squared/code/src/code_view.cpp`, 2,245 lines) draws an
  `EditText` itself: gutter, current line, guides, smooth scroll and fling,
  pinch zoom, selection handles. With a `KeySink`, it sends keys, text, taps
  and selections to the sink instead of editing.
- **EditText** (`squared/code/src/edit_text.cpp`) is the mapped file with
  edits laid over it as segments; typed lines go into a deque that grows until
  the next save.
- **NvimClient** (`squared/nvim/src/nvim_client.cpp`) runs `nvim --embed` with
  a reader thread and a writer thread. `poll()` is called by the UI thread and
  decodes whatever has been read.
- **NvimMode** (`squared/code/src/nvim_mode.cpp`) is the `KeySink` for Vim
  keys. It installs Lua (`lua`, lines 28 to 251) that sends `sq_lines`
  (from `on_lines`), `sq_cursor` (from `CursorMoved`, `CursorMovedI`,
  `ModeChanged`, `WinScrolled`), `sq_written`, `sq_buffer`, `sq_gone`,
  `sq_folds` and `sq_command` to its own channel.
- **NativeCode** (`sqide/sq_app/src/ide/native_code.cpp`, 4,992 lines) is
  the screen. `VimSink` (line 373) wraps NvimMode; `follow_vim()` (line 2176)
  calls `vim->poll(*view_)` (line 2228) from `act()` (line 4834).
- **The grid view** (`sqide/sq_app/src/ide/code_editor.cpp`) is the older
  design: nvim's cells drawn by sqterm's cell painter. Still a setting.

### 6.2 A keypress, step by step (Vim keys on, Insert mode, Android)

1. **Android → app.** `sq_android/entry.cpp` (template) receives the key code
   from `NativeActivity`'s input queue. For a key that types something, it
   sends a `KeyDown` and then a `TextInput` with the character from
   `KeyCharacterMap` (lines 2219 to 2246). For Enter and the D-pad it also
   sends a `NavigationInput` (lines 2248 to 2257). There is no
   `InputConnection`: "an input method's composition ... needs an
   InputConnection, which is Java" (`android_text.hpp`, header).
2. **Ui → CodeView.** The key goes to `CodeView::key_down` (line 1892), which
   hands it to `sink_->key` (line 1899). Text goes to `text_input` (line 2205),
   then `sink_->text` (line 2210). Navigation is swallowed while a sink is set
   (`input_event`, line 814, added in `68d8cbb`).
3. **VimSink → NvimMode.** `VimSink::text` (native_code.cpp:382) wakes the
   frames (`wake_native`, line 362, added in `6fc2577`), then sends one
   character as keys, or more than one as `nvim_paste`. `NvimMode::text`
   (nvim_mode.cpp:1009) maps `"\n"`/`"\r"` to `<CR>` and the rest to
   `nvim_input` through `text_keys`.
4. **NvimClient → pipe.** `notify` encodes msgpack, `queue()` appends to the
   outbox under a mutex and signals the writer (nvim_client.cpp:99). The
   writer thread writes to nvim's stdin (line 200).
5. **nvim.** Inserts the character. During the change, the Lua `on_lines`
   callback (nvim_mode.cpp:117) reads the changed lines and sends `sq_lines`
   at once with `vim.rpcnotify`. Before nvim waits for the next key,
   `CursorMovedI` runs `cursor()` (line 103), which sends `sq_cursor` with the
   line, byte, mode, visual start, `line('w0')` and whether the buffer is
   typed into. `vim.on_key` (line 239) also schedules a fold check. Then nvim
   redraws and sends a `redraw` batch ending with `flush` (`ext_cmdline`,
   `ext_messages`, `ext_popupmenu` are on; grid cells are not kept).
6. **Pipe → app.** The reader thread (nvim_client.cpp:174) waits up to 50 ms
   for data, reads up to 16 KB and appends it to the inbox. It wakes nothing.
7. **The next frame.** The loop is awake only because `PipeFrames`
   (`sqide/sq_app/src/ide/ui.cppm:46`) asks for every frame for 0.5 s after a
   poke, and a frame every 0.25 s otherwise. In `act()`, `NvimClient::poll`
   (line 112) swaps out the inbox, decodes all of it, applies `redraw` events
   to `NvimGrid` and returns the rest. `NvimMode::poll` (line 824) applies
   `sq_lines` to the EditText (`replace_lines`, which also tells the language
   server) and `sq_cursor` to the view (`show_cursor`, `show_top_line`, caret
   shape), in the order they were read.
8. **Paint.** The Ui signs every visible widget (a hashing paint pass,
   `docs/developer/gui.md`, "Drawing only what changed"), finds CodeView
   changed, paints the damaged area, and swaps with damage. The compositor
   shows it at a following vsync.

So a letter is on the glass no sooner than: the frame after the one that read
the reply, plus the swap and the compositor. A local CodeView edit (Vim keys
off) is drawn in the frame that handled the key.

### 6.3 Where latency comes from

1. **Nothing wakes the loop when nvim answers** (step 6). The design doc says
   so: "nvim and the language server are the exception: their threads read
   what they send, but cannot wake the loop" (`sqide/docs/design.md`, "Drawing
   only what changed"). `PipeFrames` covers this with polling. Any input path
   that forgets to poke it waits up to 250 ms. That was the bug fixed today
   (`6fc2577`: "each letter waited for the next quarter-second frame").
   squared already has the right tool: the Telegraph's watched descriptors
   (`docs/developer/messaging.md`, "Watched descriptors (12.3d)"), made for
   sqterm's pty, "with no tick to poll it". The same rule written there for
   sqterm applies here: "a tick ... up to 16 ms of latency on each key's echo".
2. **One extra frame per key in Vim mode** (steps 5 to 7). Unavoidable with a
   round trip unless the letter is drawn locally first.
3. **Polling cost.** For 0.5 s after each key, every frame runs `act()` and the
   Ui's signing pass whether or not nvim has answered. On a phone this is
   battery, and it competes with nvim for the CPU.
4. **Decoding work.** `NvimClient::poll` decodes every `redraw` batch into a
   `JsonValue` tree (`rpc_.feed`, nvim_client.cpp:124), cell runs included,
   although NvimMode calls `keep_cells(false)`. A screen scroll in nvim sends
   every row. This is allocation on the UI thread in the typing path
   (`docs/developer/lint.md` treats allocation at frame time as a bug).
5. **Reader wake-up.** `wait_readable(50)` returns as soon as data is there, so
   it adds no delay; but the 50 ms bound means a stop takes up to 50 ms.
   Not a typing cost.

### 6.4 Where "Enter skips lines" and other wrong-text bugs can come from

1. **Double Enter from navigation** (fixed in `68d8cbb`). Android sends Enter
   as a key and as `Navigation::activate`; CodeView let the Ui turn the second
   into another Enter. The grid view already swallowed it, which is why the
   old view did not skip lines. A test covers `key_down` plus `navigation`
   only. Not covered: a hardware keyboard's numpad Enter, `"\r\n"` arriving as
   text (it becomes `nvim_paste("\n")`, which skips nvim's auto-indent), and
   desktop platforms.
2. **Two sources of truth.** nvim's buffer is the truth; EditText is a copy
   kept by `sq_lines`. Any change that does not arrive, or arrives for the
   wrong text, leaves the copy wrong until the file is opened again:
   - **Reload is not handled.** `on_lines` is not called on `:e!`,
     `:checktime` or `autoread`; `on_reload` is, and the Lua sets none
     (nvim_mode.cpp:116 to 122) [2]. After a reload nvim and the view
     disagree.
   - **No `changedtick`.** `sq_lines` carries the buffer name, first line, old
     count and new lines (line 119), not the tick. A gap cannot be detected.
   - **Changes for a file the app has not opened are dropped**
     (`text_of` returns null, "a buffer whose file is not open", line 866).
     If nvim edits a buffer before the app has mapped its file (a macro after
     `:e`, `:bufdo`), those changes are lost to the copy.
   - **Both sides read the file from disk.** "A file is never sent whole:
     both sides open it from disk" (`code.md`, Vim mode). If the file changes
     between the two reads, or nvim converts it (`fileencoding` other than
     UTF-8, a BOM, `fileformat`), the copy starts wrong. vscode-neovim avoids
     this by sending its text to nvim.
   - **Line count at the end.** EditText counts a file ending in `\n` as having
     an empty last line; nvim does not. Edits at the end are the case to test.
3. **State applied between flushes.** `sq_lines`, `sq_cursor` and the
   `redraw` batch are separate messages. `poll` applies whatever has arrived.
   If a read ends between them, one frame shows new text with the old caret
   or old scroll. Small, but visible as jitter.
4. **Two writers of the scroll position.** nvim's `w0` arrives in `sq_cursor`
   and sets the view's top (`show_top_line`); a touch scroll sends the view's
   top to nvim after the fling stops (`fit`, line 649). A key typed after a
   fling but before that frame's `fit` reaches nvim with the old window, and
   nvim's answer can scroll the view back. Also, nvim's window is sized to the
   view's rows and columns, but nvim and CodeView each decide wrapping and
   tab widths on their own; if they disagree, `w0`, `H`/`L` and page keys
   point at different lines than the view shows.
5. **What nvim draws but the view does not.** Search highlights, `matchparen`,
   visual-block shape beyond lines, signs, virtual text, inlay hints, conceal,
   spelling, diff mode, nvim's own LSP diagnostics and Treesitter colours are
   all grid-only. In buffer sync they are invisible unless bridged one by one
   (folds were, by 70 lines of Lua).

### 6.5 Memory

- Text is held twice: nvim's buffer and EditText (the mapping is file-backed
  and can be dropped by the kernel; typed lines are a deque that grows until
  save, one copy of a line per change to it). A language server holds a third.
- NvimGrid keeps no cells in Vim mode, which is right.
- nvim is a second process; its size on the phone has not been measured here.

---

## 7. Architecture options for exposing nvim's engine

Costs are for one workspace with one visible window, on the phone.

### (a) Grid mirroring: squared draws nvim's grid

nvim draws; squared paints cells (`ext_linegrid`, maybe `ext_multigrid` for
`win_viewport`). Neovide, Neovim-Qt, goneovim, FVim, Zonvie, Firenvim and
sqIDE's old grid view work this way.

- **RAM:** nvim's process plus a grid (rows × columns cells; a 60 × 40 grid is
  2,400 cells). No second copy of the text.
- **Latency:** always one round trip per key. With a wake on read and
  flush-gated paint, one extra frame over a local edit. Smooth scrolling only
  within what nvim has drawn, plus a kept ring of lines (Neovide's way).
- **Correctness:** what nvim shows is what you see: every plugin, highlight,
  virtual text, sign, conceal, `:terminal`. No sync to break.
- **Effort:** low to start (NvimGrid and the grid view exist); medium to make
  it good (smooth scroll from `win_viewport`, a flush-gated renderer, no
  per-cell allocation).
- **Touch:** a tap is a click at a cell (`nvim_input_mouse`). Selection
  handles, the magnifier, fling and pinch must be faked over cells: a fling
  needs lines nvim has not drawn, so it is a series of round trips; pinch
  changes the grid size and every row is redrawn. Monospace cells only.
- **Vim keys off:** needs a second renderer (CodeView) anyway, or nvim in
  `insertmode`-like settings, which is not plain editing.

### (b) Buffer sync: nvim edits, squared owns the text it draws

nvim's buffer changes come through `nvim_buf_attach` (`on_lines` or
`on_bytes`); squared keeps a copy and draws it, with its own lexer, scroll and
wrap. vscode-neovim, and sqIDE today.

- **RAM:** two copies of the text (nvim's plus EditText's), plus what the copy
  needs for drawing. With `on_bytes` the messages are smaller than whole lines.
- **Latency:** one round trip per key unless the copy is changed first (see
  c2). Scrolling, fling, pinch and selection are local and need no round trip.
- **Correctness:** the weak point. Needs: one origin for the text when a
  buffer opens; `changedtick` on every change and a resync when one is
  missed; `on_reload`; a cheap periodic check (for example, a line count and a
  hash of the visible lines from nvim, compared on idle); flush-gated apply.
  Even then, what nvim draws (section 6.4, item 5) is lost unless bridged.
- **Effort:** high, and it keeps growing: every Vim display feature needs a
  bridge. The bridges are Lua plus a message plus a CodeView feature.
- **Touch:** the best of the three. All gestures are local.
- **Vim keys off:** the same view and the same EditText, with CodeView's own
  editing. One renderer for both modes.

### (c) Hybrids

- **(c1) Host owns Insert mode** (vscode-neovim). CodeView edits locally in
  Insert mode and sends each change to nvim with `nvim_buf_set_text`; nvim
  handles Normal, Visual and `:`. Typing latency equals Vim-keys-off. Costs:
  Insert-mode mappings, abbreviations, `<C-r>`, `<C-o>`, completion
  (`<C-n>`), and `.` repeat behave differently [vscode-neovim README]; mode
  changes must wait for the sync (`typing_manager.ts` keeps
  `pendingKeysAfterExit` for this).
- **(c2) Local echo with confirmation.** Keys still go to nvim. In Insert mode,
  CodeView also applies a printable character (and Backspace) to its copy at
  once, marked as predicted, and draws it in the same frame. When nvim's
  change arrives with its tick, the prediction is confirmed or replaced by
  nvim's lines. Mappings, abbreviations and auto-indent still come from nvim;
  a wrong guess shows for one frame. Effort: medium; it needs the tick
  checking from (b) first.
- **(c3) Buffer sync for files, grid for the rest.** Files are drawn by
  CodeView; nvim's special buffers that are mostly display (`:terminal`,
  `:help`, plugin windows, floats) are drawn from nvim's grid for that window
  (`ext_multigrid`). Keeps CodeView's touch for code, and full fidelity where
  nvim draws things CodeView cannot. Effort: medium to high (two renderers in
  one screen).
- **(c4) Buffer sync plus a highlight stream.** Lua sends the decorations nvim
  has for the visible lines (`nvim_buf_get_extmarks` with details, search
  matches, `matchparen`) as ranges for CodeView to draw. Fills most of the
  gap in (b) for the features chosen, one at a time.

### Comparison

| | RAM | Typing latency | Correct display | Effort | Touch | Vim keys off |
|---|---|---|---|---|---|---|
| (a) grid | lowest | round trip | full | low-medium | weakest | second renderer |
| (b) buffer sync | 2 copies | round trip | partial, can drift | high, ongoing | best | same view |
| (c1) host Insert | 2 copies | local | partial | medium | best | same view |
| (c2) local echo | 2 copies | local, confirmed | partial | medium (after b) | best | same view |
| (c3) files + grid | 2 copies + grids | round trip | full for non-files | medium-high | best for files | same view |
| (c4) + highlights | 2 copies + ranges | round trip | chosen features | per feature | best | same view |

### Leaning

(b) with the fixes in section 6, then (c2), then (c4) for the highlights Jesse
names, matches the priorities (RAM is close to (a); speed and touch are best)
and the rule "no surprises": one view, one way text gets in. (c3) is worth it
only if `:terminal` and plugin UIs must work inside Code. If plugin UIs must
work everywhere, (a) is the honest answer, and the touch work moves onto cells.

---

## 8. Candidate end-goal features

### Must

- **Latency budget, measured.** A test hook that time-stamps a key event and
  the frame that first shows its effect, run on the phone; p50 and p99 per
  build. A target such as "first frame after the key event, p99 within two
  frames" for Vim keys off and with local echo.
- **Wake on nvim's output.** NvimClient's stdout watched as squared already
  watches sqterm's pty, so a reply wakes the loop at once and an idle screen
  sleeps. `PipeFrames` goes.
- **Flush-gated apply.** Text, cursor, scroll, popup, cmdline and messages
  applied together at nvim's `flush`.
- **A copy that cannot silently drift.** One origin when a buffer opens,
  `changedtick` checked, `on_reload` handled, a resync on any mismatch, and a
  log of sync steps for debugging.
- **One key, one action.** Tests for Enter, Backspace and the arrows through
  every route: soft keyboard, hardware keyboard (including numpad Enter), key
  row, paste; in Vim keys and plain modes.
- **Full Vim through nvim:** Ex commands, registers, macros, `.`, undo tree,
  marks, folds, `:help`, quickfix (much of this exists).
- **Vim keys off** as a plain editor on the same view.
- **Touch:** tap to place the caret, long press to select with handles,
  drag-scroll with fling, pinch zoom, a small key row (Esc, Tab, Ctrl,
  arrows, `:`).
- **Large files:** mapped, lexed only near the view, with a stated large-file
  mode.

### Should

- **Local echo in Insert mode** (option c2).
- **Search, `matchparen` and visual-block shown** (option c4, first three
  bridges).
- **Diagnostics and completion** from one language client, not two (squared's
  `LspClient`, or nvim's `vim.lsp`, not both).
- **Caret drag on the key row** (a substitute for Gboard's space-bar gesture).
- **A magnifier** while a selection handle is dragged.
- **Smooth scroll for nvim's jumps** from `win_viewport.scroll_delta`.

### Could

- An `InputConnection` for swipe typing and composition (see Questions).
- `:terminal` and plugin windows drawn from nvim's grid (option c3).
- Inlay hints and virtual text (option c4).
- A minimap or an outline strip.

### Extension options (what a plugin might add)

- **A lexer** for a new file type, through an interface like Lexilla's: style
  a range from a saved state, keep a per-line state.
- **Ex commands** (exists: `define_commands`, `:SqName`).
- **Decorations**: ranges with a style and an optional gutter mark, for
  diagnostics, breakpoints, Git changes, a game's tile references.
- **Key-row buttons** and **Commands sheet entries** for a file type.
- **Completion sources** and **hover cards**.
- **Screens for a file type** (sqgame's tile map editor opened from a `.map`).
- **nvim Lua plugins** that only edit text work in any option; those that
  draw work only with (a) or (c3).

---

## 9. Questions for Jesse

Only questions whose answers change the design.

1. **Neovim plugins and your `init.lua`:** must plugins that draw (Telescope,
   gitsigns, which-key, floating windows) work inside Code, or only plugins
   that edit text? Draw-everywhere means grid mirroring (a); text-only allows
   buffer sync (b).
2. **Insert mode:** is it acceptable for Insert mode to be squared's own
   (c1: lowest latency, but Insert-mode mappings, abbreviations and `.` behave
   differently), or must every key go through nvim (c2: local echo, then
   confirmed)?
3. **Which of nvim's display features must show** in Code: search highlight,
   matching bracket, visual block, signs, virtual text or inlay hints,
   conceal, spelling, diff mode?
4. **`:terminal` in Code:** needed, or does the terminal belong to sqterm's
   screen only? Needed means option (c3).
5. **Soft keyboard:** do you want Gboard swipe typing, autocorrect and
   space-bar cursor moves? They need a Java `InputConnection` in the Android
   template, which you chose to skip on Dec 14. Without it, the key row is the
   only cursor tool.
6. **Language client:** squared's `LspClient` (today) or nvim's built-in
   `vim.lsp`? Running both doubles a large RAM cost.
7. **Target:** which phone and refresh rate is the reference, and what
   keypress-to-glass number is "fast enough" for you?

---

## Sources

Neovim
- [1] Neovim UI protocol, `runtime/doc/api-ui-events.txt` (was `ui.txt`):
  https://raw.githubusercontent.com/neovim/neovim/master/runtime/doc/api-ui-events.txt
  (read from clone at 206a80149ec9425bbc9c9d073082bceee317047b)
- [2] Neovim API, `runtime/doc/api.txt` (`nvim_input`, `nvim_feedkeys`,
  `nvim_input_mouse`, `nvim_paste`, `nvim_buf_attach`, api-buffer-updates):
  https://raw.githubusercontent.com/neovim/neovim/master/runtime/doc/api.txt
- [6] UI extension work (tracking issue): https://github.com/neovim/neovim/issues/9421
- Incremental sync and multibyte: https://github.com/neovim/neovim/issues/14542

Neovim front ends (source read; commit, date)
- Neovide: https://github.com/neovide/neovide (e91965a4a9de92a3e95eb776b191ef9cccb071b4, 2026-12-11)
- [3] Neovide #2602, input latency regression: https://github.com/neovide/neovide/issues/2602
- [4] Neovide issues: https://github.com/neovide/neovide/issues/445,
  https://github.com/neovide/neovide/issues/1006,
  https://github.com/neovide/neovide/issues/1721,
  https://github.com/neovide/neovide/issues/1312,
  https://github.com/neovide/neovide/issues/1771
- Neovim-Qt: https://github.com/equalsraf/neovim-qt (c8f98f1b31b1e051cab36c648318a904bf65a70f, 2026-10-14)
- [5] Neovim-Qt issues: https://github.com/equalsraf/neovim-qt/issues/198,
  https://github.com/equalsraf/neovim-qt/issues/1123,
  https://github.com/equalsraf/neovim-qt/issues/1025,
  https://github.com/equalsraf/neovim-qt/issues/1000;
  goneovim issues: https://github.com/akiyosi/goneovim/issues/550,
  https://github.com/akiyosi/goneovim/issues/590,
  https://github.com/akiyosi/goneovim/issues/250
- goneovim: https://github.com/akiyosi/goneovim (d6d80cc8d1783ee4f08242892c483f16fe9aff90, 2026-06-21)
- Zonvie: https://github.com/akiyosi/zonvie (f9b686b4898bb1bb137f6b7d165e8c7de2d3c61e, 2026-12-10)
- FVim: https://github.com/yatli/fvim (ee4316c505072cd22ec41f62f1b3081399bf308a, 2024-03-23)
- Neophyte: https://github.com/tim-harding/neophyte (acb675db8e62611978c4f2badf684c5b022bea79, 2025-03-01)
- Firenvim: https://github.com/glacambre/firenvim (302c105ff79c51d3d362eb37210f95f65285926d, 2026-09-01);
  https://github.com/glacambre/firenvim/issues/1047
- vscode-neovim: https://github.com/vscode-neovim/vscode-neovim (f8182fdc764e3631608f02ab67823d67bc5aa45f, 2026-12-12)
- [7] vscode-neovim issues: https://github.com/vscode-neovim/vscode-neovim/issues/2606,
  https://github.com/vscode-neovim/vscode-neovim/issues/269,
  https://github.com/vscode-neovim/vscode-neovim/issues/312,
  https://github.com/vscode-neovim/vscode-neovim/issues/619,
  https://github.com/vscode-neovim/vscode-neovim/issues/1624,
  https://github.com/vscode-neovim/vscode-neovim/issues/2283,
  https://github.com/vscode-neovim/vscode-neovim/issues/983,
  https://github.com/vscode-neovim/vscode-neovim/issues/58

Notepad++ and Scintilla
- Notepad++ (with its copy of Scintilla): https://github.com/notepad-plus-plus/notepad-plus-plus (4cd56911a064c2c96c14ceb65dc89bdf01b4611f, 2026-12-15)
- [11] Scintilla design: `scintilla/doc/Design.html` in the Notepad++ repository
- [12] Scintilla docs, styling and idle styling: `scintilla/doc/ScintillaDoc.html` (`SCI_SETIDLESTYLING`, `SCI_GETENDSTYLED`)
- [13] Scintilla docs, line layout cache, position cache, layout threads: same file
- [14] Notepad++ large-file handling: `PowerEditor/src/ScintillaComponent/Buffer.cpp`; 2 GB+ support:
  https://www.ghacks.net/2022/03/01/notepad-8-3-2-improves-very-large-file-handling-and-performance/
- [15] Notepad++ user reviews: https://www.g2.com/products/notepad/reviews_and_filters
- Lexilla: https://github.com/ScintillaOrg/lexilla (c7e25ae29a13382829463c4905a8a5c3874688ef, 2026-12-05)

Latency
- [8] Pavel Fatin, "Typing with pleasure" (archived copy):
  https://www.gwern.net/docs/www/pavelfatin.com/685fb796a1193f8ab42877e1925c28abc1255bee.html
- [9] Dan Luu, "Terminal latency": https://danluu.com/term-latency/
- [10] Annett, Ng, Dietz, Bischof, Gupta, "How Low Should We Go? Understanding
  the Perception of Latency While Inking" (GI 2014):
  https://sites.ualberta.ca/~wfb/publications/C-2014-GI-Latency.pdf
- [10b] "In the Blink of an Eye: Investigating Latency Perception during
  Stylus Interaction" (abstract): https://sites.ualberta.ca/~wfb/publications/abstract150.html
- [16] Zed, "Optimizing the Metal pipeline to maintain 120 FPS in GPUI":
  https://zed.dev/blog/120fps
- Typometer: https://github.com/frarees/typometer

Android editors
- [19] Acode issues: https://github.com/Acode-Foundation/Acode/issues/3256,
  https://github.com/Acode-Foundation/Acode/issues/3020,
  https://github.com/Acode-Foundation/Acode/issues/2592,
  https://github.com/Acode-Foundation/Acode/issues/3008,
  https://github.com/Acode-Foundation/Acode/issues/3028
- [20] Acode #907, Gboard swipe gestures: https://github.com/Acode-Foundation/Acode/issues/907
- [21] Termux issues: https://github.com/termux/termux-app/issues/1043,
  https://github.com/termux/termux-app/issues/40,
  https://github.com/termux/termux-app/issues/571
- [22] r/neovim, "Neovim on Android" (mirror):
  https://axebps-redlib.hf.space/r/neovim/comments/1bx8e5v/neovim_on_android/kyb4mvz/?context=3
- [23] sora-editor: https://github.com/Rosemoe/sora-editor (78b5d415883ac77e1697ec59b73c03dc08fe34b8, 2026-12-05);
  issues https://github.com/Rosemoe/sora-editor/issues/783,
  https://github.com/Rosemoe/sora-editor/issues/782,
  https://github.com/Rosemoe/sora-editor/issues/905,
  https://github.com/Rosemoe/sora-editor/issues/308
- [24] QuickEdit reviews page:
  https://apps.appfollow.io/android/quickedit-text-editor-writer-code-editor/com.rhmsoft.edit?country=se
- Squircle CE: https://github.com/massivemadness/Squircle-CE (issue search only, no results for lag/slow/keyboard)

squared and sqIDE (local)
- squared `68d8cbb` "sq.code: one Enter, not two, in CodeView on Android (#224)"
- sqIDE `6fc2577` "Code: typed letters show at once, one Enter; GUI editor: a tap stays put (#183)"
- `squared/docs/developer/code.md`, `squared/docs/programmer/nvim.md`,
  `squared/docs/developer/gui.md` ("Drawing only what changed"),
  `squared/docs/developer/messaging.md` ("Watched descriptors"),
  `sqide/docs/design.md` ("The Code screen", "Drawing only what changed")

### Hosts and pages that could not be read

- **api.github.com, per-issue and comment endpoints**: refused for this
  session ("GitHub access to this repository is not enabled") for every
  outside repository. The search endpoint worked, so issue titles and bodies
  come from search results; comments come from WebFetch of the issue page.
- **github.com via WebFetch**: rate-limited once (Acode #3020); its body was
  read through the search API instead.
- **webdocs.cs.ualberta.ca**: redirects to sites.ualberta.ca, which worked.
- **Google Play review pages**: not reachable as text; Play reviews were not
  summarised. sourceforge.net and Scintilla's own Mercurial host were not
  needed (Scintilla was read from the copy inside Notepad++).
