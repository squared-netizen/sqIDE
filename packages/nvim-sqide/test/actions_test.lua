-- A command for each action, and the user's actions.lua merged in:
-- nvim --headless -u NONE -l packages/nvim-sqide/test/actions_test.lua
-- (from sqIDE's top folder; writes only in a temporary folder).
vim.opt.rtp:prepend("packages/nvim-sqide/sqide")
local config = vim.fn.tempname()
vim.fn.mkdir(config .. "/sqide", "p")
vim.env.XDG_CONFIG_HOME = config
vim.fn.writefile({
  "return {",
  "  { name = 'Build', actions = { { name = 'lint', run = function() vim.g.sq_ran = 'lint' end } } },",
  "  { name = 'My tools', actions = { { name = 'say hi!', run = function() vim.g.sq_ran = 'hi' end } } },",
  "}",
}, config .. "/sqide/actions.lua")
local sq = require("sqide")
sq.setup({ lsp = false })

assert(sq.command_name("Build/build") == "SqBuild", sq.command_name("Build/build"))
assert(sq.command_name("Build/run") == "SqBuildRun")
assert(sq.command_name("Files/save all") == "SqFilesSaveAll")
assert(sq.command_name("Build/next problem") == "SqBuildNextProblem")
assert(sq.command_name("My tools/say hi!") == "SqMyToolsSayHi")
assert(sq.command_name("Build/!!") == nil, "nothing left of the name")
assert(sq.command_name("no slash") == nil)

-- Every path the drawer shows has its command, sqide's and the user's.
local commands = vim.api.nvim_get_commands({})
local paths = sq.paths()
assert(vim.tbl_contains(paths, "Build/lint"), vim.inspect(paths))
assert(vim.tbl_contains(paths, "My tools/say hi!"), vim.inspect(paths))
for _, path in ipairs(paths) do
  local name = sq.command_name(path)
  assert(name and commands[name], "no command for " .. path)
  assert(commands[name].definition == "sqide: " .. path, commands[name].definition)
end

-- A command runs its action, as :SqAction does.
vim.cmd("SqBuildLint")
assert(vim.g.sq_ran == "lint", tostring(vim.g.sq_ran))
vim.cmd("SqMyToolsSayHi")
assert(vim.g.sq_ran == "hi", tostring(vim.g.sq_ran))
vim.fn.delete(config, "rf")
print("actions_test: ok")
