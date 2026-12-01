-- sqide's actions: a group each, its actions in order. A string runs in a
-- terminal tab, in the workspace (neovim's folder); a function runs in
-- neovim. ~/.config/sqide/actions.lua adds to these (sqide/init.lua says how).
return {
  {
    name = "Build",
    actions = {
      { name = "build", run = "sqmake", problems = true },
      { name = "run", run = "sqmake run", problems = true },
      { name = "test", run = "sqmake test", problems = true },
      { name = "install", run = "sqmake install", problems = true },
      { name = "plan", run = "sqmake plan" },
      {
        name = "problems",
        run = function()
          if #vim.fn.getqflist() == 0 then
            vim.notify("sqide: no problems from the last build", vim.log.levels.INFO)
            return
          end
          vim.cmd("copen") -- a tab of its own; Enter (or a tap) opens one
        end,
      },
      {
        name = "next problem",
        run = function()
          pcall(vim.cmd, "cnext")
        end,
      },
      {
        name = "previous problem",
        run = function()
          pcall(vim.cmd, "cprevious")
        end,
      },
    },
  },
  {
    name = "Code",
    actions = {
      { name = "definition", run = function() vim.lsp.buf.definition() end },
      { name = "references", run = function() vim.lsp.buf.references() end },
      { name = "rename", run = function() vim.lsp.buf.rename() end },
      { name = "hover", run = function() vim.lsp.buf.hover() end },
      { name = "fixes", run = function() vim.lsp.buf.code_action() end },
      { name = "show in GUI editor", run = function() require("sqide").show("") end },
    },
  },
  {
    name = "Git",
    actions = {
      { name = "status", run = "git status" },
      { name = "diff", run = "git diff" },
      { name = "log", run = "git log --oneline --graph -n 50" },
      { name = "commit", run = "git commit" },
    },
  },
  {
    name = "Files",
    actions = {
      {
        name = "tree",
        run = function()
          if vim.fn.exists(":NvimTreeToggle") == 2 then
            vim.cmd("NvimTreeToggle")
          else
            vim.notify("sqide: no file tree: pkg install nvim-tree", vim.log.levels.WARN)
          end
        end,
      },
      {
        name = "save all",
        run = function()
          vim.cmd("wall")
        end,
      },
    },
  },
}
