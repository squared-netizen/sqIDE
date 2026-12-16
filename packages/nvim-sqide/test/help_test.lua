-- :help for sqIDE's own commands: tags made from doc/sqide.txt, and every
-- command sqIDE's Commands sheet lists has an entry there:
-- nvim --headless -u NONE -l packages/nvim-sqide/test/help_test.lua
-- (from sqIDE's top folder; writes only in a temporary folder).
local dir = vim.fn.tempname()
vim.fn.mkdir(dir .. "/doc", "p")
vim.fn.writefile(vim.fn.readfile("packages/nvim-sqide/sqide/doc/sqide.txt"), dir .. "/doc/sqide.txt")
vim.opt.rtp:prepend("packages/nvim-sqide/sqide")
vim.opt.rtp:prepend(dir) -- found first: its tags made there, not in the checkout
local sq = require("sqide")
sq.setup({ lsp = false })
assert((vim.uv or vim.loop).fs_stat(dir .. "/doc/tags"), "no tags made")
vim.cmd("help :SqRefactor")
assert(vim.fn.expand("%:t") == "sqide.txt", "not sqide.txt: " .. vim.fn.expand("%:t"))
assert(vim.api.nvim_get_current_line():find("*:SqRefactor*", 1, true), "not at :SqRefactor")
-- Every name the sheet groups (commands.cpp's own_groups) has an entry.
local source = table.concat(vim.fn.readfile("sq_app/src/ide/commands.cpp"), "\n")
local count = 0
for name in source:gmatch('{"(Sq%w+)", "') do
  count = count + 1
  local found = pcall(vim.cmd.help, ":" .. name)
  assert(found and vim.api.nvim_get_current_line():find("*:" .. name .. "*", 1, true),
    "no help for :" .. name)
end
assert(count > 40, "own_groups not found: " .. count)
print("help_test: ok (" .. count .. " commands)")
