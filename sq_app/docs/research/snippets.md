# Research: completions that write a whole form (snippets)

2026-12-20. For Sprint 5 of [../plans/completion-and-fixes.md](../plans/completion-and-fixes.md).

## What Jesse asked for

2026-12-20, after trying ghost text on test-925dc67: "Have we done code
completion? i remember it offering to complete a for statement. I used an
editor once where it had a form option for some completions. For example a
for would write the entire loop with place holder and would move the curser
to required fields. Like a for would first go to the counter, the the
condition then the increment then the block. etc. can we do something like
that? make it configurable to different styles?"

## What sqIDE does today (main d0b1275)

- **sqIDE's own completion asks clangd with snippets off.** squared's
  `LspClient` declares `completionItem.snippetSupport: false`
  (`code/src/lsp_client.cpp`). clangd then leaves out its code patterns (the
  `for` loop forms) and sends plain names.
- **Probe, clangd 18, `fo` typed in a function body:**
  - Snippets off: `std::forward_iterator_tag`, `std::for_each`, ... and no loop.
  - Snippets on, the first two items:
    - `for (${1:init-statement}; ${2:condition}; ${3:inc-expression}) {\n$0\n}`
    - `for (${1:range-declaration} : ${2:range-expression}) {\n$0\n}`

    Calls get their arguments as stops too: `std::for_each(${1:IIter}, ${2:IIter}, ${3:Funct})`.
    The tab order is exactly the one Jesse described: counter, condition,
    increment, then the block (`$0`).
- **The `for` offer Jesse remembers was most likely nvim's own.** The
  nvim-sqide plugin's `setup()` starts nvim's built-in LSP client on clangd
  when clangd is installed (`packages/nvim-sqide/sqide/lua/sqide/init.lua`,
  `M.clangd`). nvim's client declares snippet support, and sqIDE shows nvim's
  own completion menu when it is up (`follow_vim_popup`).
- **Two clangds.** When nvim-sqide is installed, the native editor's
  embedded nvim very likely runs a second clangd beside squared's
  `LspClient`. That is a second index and AST in RAM, which goes against
  priority 1 (RAM). It is not yet confirmed on the phone.

## How others do it

- **The LSP snippet syntax (what clangd sends):**
  - `$1`, `$2`: stops visited in order; `$0`: the last stop.
  - `${1:text}`: a stop with text in it, selected so that typing replaces it. Stops can be nested.
  - `${1|a,b|}`: a choice.
  - `$NAME`: a variable (file name, selection).
  - Repeated numbers are mirrored.
  - Escapes use `\`.
  - [Syntax](https://github.com/augb/language-server-protocol/blob/master/snippetSyntax.md).
- **Neovim's built-in `vim.snippet`** (0.10 and later; sqIDE ships nvim 0.12.6):
  - `expand(text)` puts in an LSP snippet; `jump(1)` and `jump(-1)` move between stops; `active()` and `stop()`.
  - Stops are highlighted, mirrors are kept in sync, a choice opens a menu, and reaching `$0` ends it.
  - It has no key bindings of its own; the usual ones are Tab and Shift+Tab, passed on when no snippet is active.
  - It expands and nothing else: no snippet files.
  - [vim.snippet](https://www.mintlify.com/neovim/neovim/lua-api/vim-snippet).
- **mini.snippets** (nvim):
  - Snippets are your own, kept in JSON in VS Code's format, one file per language.
  - Empty stops show a small `•`, the last one `∎`.
  - Ctrl+L and Ctrl+H jump between stops.
  - A snippet expanded inside another suspends the outer one until it ends.
  - It ships no snippets of its own.
  - [mini.snippets](https://raw.githubusercontent.com/nvim-mini/mini.nvim/main/readmes/mini-snippets.md).
- **LuaSnip** (nvim): snippets written in Lua, with dynamic nodes. It is the most powerful, and the most to learn and carry.
- **VS Code:**
  - Snippets in the completion list crowded it, and people could not turn off built-in ones they did not use.
  - VS Code's built-in JavaScript `for` was one example; many did not use that loop style.
  - The answers: `editor.snippetSuggestions` (top, bottom, inline or none), and from 1.52 hiding any snippet.
  - [vscode#10565](https://github.com/Microsoft/vscode/issues/10565).
- **CLion live templates:**
  - Typing an abbreviation and pressing Tab writes the form.
  - `$NAME$` stops are filled in or computed, and `$END$` is where the caret lands.
  - Templates are grouped by language; you can turn them on or off, edit them, or restore them.
  - Postfix completion: `expr.for` wraps the expression in a loop.
  - [Using live templates](https://www.jetbrains.com/help/clion/using-live-templates.html.md).
- **Complaints, across editors:**
  - Snippets crowd the list.
  - Tab is taken from indenting.
  - Text is left behind in stops nobody visited.
  - Argument stops are wanted by some and hated by others (clangd's `--function-arg-placeholders`).

## What this means for sqIDE

- **The forms already exist.** clangd has the loop forms, with the tab
  order Jesse wants, as soon as squared's client says it takes snippets.
- **nvim already has the engine.** `vim.snippet.expand` does the stops, the
  mirrors, the choices and one undo step. With Vim keys, sqIDE can hand the
  snippet to nvim and only draw where the stops are.
- **"Styles" maps onto snippet sets.**
  - clangd's forms.
  - Your own forms, in VS Code's JSON format (what mini.snippets and VS Code read), one file per language.
  - Where the brace goes, taken from the project's `.clang-format` or chosen in Settings.
- **One clangd.** The native editor should tell its nvim not to start a second clangd.
