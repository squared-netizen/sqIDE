-- sqide's actions: a group each, its actions in order. A string runs in a
-- terminal tab, in the workspace (neovim's folder); a function runs in
-- neovim. ~/.config/sqide/actions.lua adds to these (sqide/init.lua says how).
return {
  {
    name = "Build",
    actions = {
      { name = "build", run = "sqmake" },
      { name = "run", run = "sqmake run" },
      { name = "test", run = "sqmake test" },
      { name = "install", run = "sqmake install" },
      { name = "plan", run = "sqmake plan" },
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
