-- sq: sqterm's neovim plugin manager. Loads the plugins pkg installed that
-- are on, once your init.lua has run (lua/sq/init.lua says how).
if vim.g.loaded_sq then
  return
end
vim.g.loaded_sq = true

vim.api.nvim_create_user_command("SqPlugins", function()
  require("sq").open()
end, { desc = "sq: the plugins pkg installed, on and off" })

require("sq").start()
