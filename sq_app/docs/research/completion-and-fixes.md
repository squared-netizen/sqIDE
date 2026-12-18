# Research: completion and quick fixes in sqIDE's Code screen

2026-12-18. For the plan in [../plans/completion-and-fixes.md](../plans/completion-and-fixes.md).

## What Jesse asked for

- 2026-12-18, on test-6497d9c: "we need autocomplete and if there is a fix
  a popup with solutions. all offline."
- The same day, on the problems list: "i should be able to copy and paste
  error messages. So why is the error in a buttton. that violate my design
  philosophy"

## What sqIDE does today (read from the code at main 6497d9c)

- **Completion exists, but quietly.** squared's `sq::code::LspClient` asks
  clangd for `textDocument/completion` after a 0.3 s pause in typing, once
  the word before the caret has 2 characters or follows `.`, `->` or `::`
  (`native_code.cpp`, `complete_after`, `fill_completions`). With Vim keys it
  asks only in Insert mode. It lists up to 30 items under the caret, and
  hides them while Neovim's own popup menu is up. Snippets are off
  (`snippetSupport: false`). Jesse's ask suggests he has not seen the list
  on his phone; why is the first thing to find out.
- **Fixes are never asked for.** clangd computes a fix for many diagnostics
  as it parses (a missing `;`, a typo it can correct, a missing include).
  The client declares no `codeAction` support and not clangd's
  `codeActionsInline` extension, so all it says is the "(fix available)"
  clangd adds to a message that has a fix (`Diagnostics.cpp`, its
  `DisplayFixesCount` option). Nothing in sqIDE can apply the fix.
- **Problems are buttons.** `show_all_problems` puts each problem on a
  `Button` so a tap opens the file at its line. That is why the text can't
  be selected or copied, and why a long message is cut (to 90 characters,
  then clipped at the sheet's edge, as in Jesse's screenshot).
- **Offline:** clangd runs on the phone beside sqIDE; nothing here needs a
  network.

## How other tools do it

- **clangd** ([protocol extensions](https://clangd.llvm.org/extensions)):
  with `textDocument.publishDiagnostics.codeActionsInline`, each diagnostic
  carries `codeActions` (its fixes), so a client needs no extra request.
  Completion items carry a `score` to sort by after client-side filtering.
  Newer clangd also offers "apply all clangd fixes" quick fixes
  ([PR 79867](https://lists.llvm.org/pipermail/cfe-commits/Week-of-Mon-20240129/544524.html)).
- **Neovim 0.11** ([LSP docs](https://neovim.io/doc/user/lsp/),
  [what's new](https://gpanders-com.pages.dev/blog/whats-new-in-neovim-0-11)):
  built-in completion (`vim.lsp.completion.enable` with `autotrigger`) and
  code actions on `gra`, listed with `vim.ui.select`. A diagnostic's
  message opens in a float (`vim.diagnostic.open_float`), which is ordinary
  text: it can be selected and yanked.
- **VS Code:** a suggestion list as you type and on trigger characters; a
  lightbulb by the line with a fix, and Quick Fix on Ctrl+. or from the
  problem's hover. The Problems panel's rows jump on click and offer Copy
  and Copy Message on right click.
- **Codea on iPad** ([its new autocomplete](https://twolivesleft.com/2021/04/07/codeas-new-autocomplete/)):
  moved completions off the code and into the keyboard's accessory bar,
  because a list over the code hid what was being typed; a long press on a
  completion shows its details. Built for "coding on the couch, in portrait
  mode, with your thumbs on the software keyboard".
- **CodeMirror on small screens**
  ([forum thread](https://discuss.codemirror.net/t/autocomplete-completion-info-going-out-of-viewport-with-smaller-screens/4982)):
  users found the details box beside the list running off narrow screens;
  the fix put it below the list.
- **Android editors (Acode, Spck):** completion as a list under the caret;
  users of Acode's LSP add-on report two completion lists fighting
  ([ace-linters discussion 46](https://github.com/mkslanc/ace-linters/discussions/46)),
  the same risk sqIDE has between Neovim's menu and clangd's.

## What this means for sqIDE

- Completion: the parts exist; the work is making it show reliably with Vim
  keys and placing it where a thumb and the code both win.
- Fixes: one capability and a parser in squared's LSP client, then a popup
  in sqIDE. The fix is a text edit, applied through Neovim so `u` undoes it.
- Problems: text first (selectable, copyable, wrapped), with the jump and
  the fix as separate, small actions beside it.
