-- The tabs at the bottom: nvim --headless -u NONE -l packages/nvim-sqide/test/tabs_test.lua
-- (from sqIDE's top folder; writes nothing).
vim.opt.rtp:prepend("packages/nvim-sqide/sqide")
local sq = require("sqide")
sq.setup({ lsp = false })
assert(vim.o.showtabline == 0 and vim.o.laststatus == 3, "bottom: no top tabline")
vim.cmd("edit one.txt")
vim.cmd("tabnew two.txt")
local line = sq.bottom_tabs()
assert(line:find("%%1@v:lua.SqideTabClick@ 1 one.txt %%X"), line)
assert(line:find("%%2@v:lua.SqideTabClick@ 2 two.txt %%X"), line)
assert(line:find("%%0@v:lua.SqideTabClick@ x %%X"), line)
-- the status line evaluates without an error
local shown = vim.api.nvim_eval_statusline(vim.o.statusline, { use_tabline = false })
assert(shown.str:find("one.txt") and shown.str:find(" x "), shown.str)
-- A UI that draws the tabs (ext_tabline): the line leaves them out.
local list_uis = vim.api.nvim_list_uis
vim.api.nvim_list_uis = function()
  return { { ext_tabline = true } }
end
local without = sq.bottom_tabs()
assert(not without:find("one.txt %%X") and without:find("%%0@v:lua.SqideTabClick@ x %%X"), without)
vim.api.nvim_list_uis = list_uis
SqideTabClick(1)
assert(vim.api.nvim_tabpage_get_number(0) == 1)
SqideTabClick(0) -- closes the tab shown
assert(#vim.api.nvim_list_tabpages() == 1)
print("tabs at the bottom: ok")
vim.cmd("qa!")
