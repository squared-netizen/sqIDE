--- sqide: neovim on a phone's screen, for sqIDE's Code screen (MIT).
---
--- Only code: every window opens as a tab of its own, covering the screen
--- (help, the quickfix list, a file tree, a terminal), and the tabs are the
--- strip along the top, tapped to change (sqterm sends a tap as a click).
--- What there is to do is one list, the actions: a Lua file, a tree of
--- groups and actions, each a command run in a terminal tab or a function.
---
---   :SqActions            the list, to pick from (groups, then actions)
---   :SqAction Build/run   one, by its path (completed as typed)
---
--- The actions are sqide's (actions.lua here: Build, Git, Files), then
--- yours: ~/.config/sqide/actions.lua returns groups in the same shape, and
--- a group of the same name adds to (or replaces actions in) sqide's:
---
---   return {
---     { name = "Build", actions = {
---       { name = "lint", run = "sqmake lint" },              -- in a terminal tab
---       { name = "docs", run = function() vim.cmd.edit("docs/README.md") end },
---     } },
---   }
---
--- sqIDE's drawer shows the same tree, so a button, a command and a key map
--- run the same thing.
---
--- Side panels (keep_beside: a file tree, an outline) stay beside the window
--- they serve. A file opened from the file tree (Enter, o, a double tap)
--- goes to a tab of its own, or to the tab it is in already, never in place
--- of the file beside the tree (option tree_tabs).
---
--- A build (an action with `problems = true`) fills the quickfix list with
--- what the compiler reported, when it ends: Build/problems lists them, a
--- tap on one opens its file at its line. C and C++ have clangd (llvm-tools'),
--- from the compile_commands.json every sqmake build writes: Code/ has its
--- definition, references, rename and what is under the cursor. Options:
--- tabs, tabline, mouse, lsp (each true at first).

local M = {}

M.options = {
  tabs = true,
  tabline = true,
  mouse = true,
  lsp = true,
  -- Side panels that work beside the window they serve, never in a tab of
  -- their own (a file tree opens its files in the window next to it): by
  -- filetype, or by the start of the buffer's name.
  keep_beside = { "NvimTree", "neo-tree", "undotree", "aerial", "Outline" },
  -- A file opened from nvim-tree goes to a tab of its own.
  tree_tabs = true,
}

local function user_actions_path()
  local config = vim.env.XDG_CONFIG_HOME or (vim.env.HOME .. "/.config")
  return config .. "/sqide/actions.lua"
end

--- sqide's groups, then the user's merged in: a group by name, an action by name.
function M.actions()
  local groups = vim.deepcopy(require("sqide.actions"))
  local path = user_actions_path()
  if (vim.uv or vim.loop).fs_stat(path) then
    local ok, mine = pcall(dofile, path)
    if not ok or type(mine) ~= "table" then
      vim.notify("sqide: " .. path .. ": " .. tostring(ok and "does not return a table" or mine),
        vim.log.levels.WARN)
    else
      for _, group in ipairs(mine) do
        local into
        for _, existing in ipairs(groups) do
          if existing.name == group.name then
            into = existing
          end
        end
        if not into then
          into = { name = group.name, actions = {} }
          table.insert(groups, into)
        end
        for _, action in ipairs(group.actions or {}) do
          local replaced = false
          for i, existing in ipairs(into.actions) do
            if existing.name == action.name then
              into.actions[i] = action
              replaced = true
            end
          end
          if not replaced then
            table.insert(into.actions, action)
          end
        end
      end
    end
  end
  return groups
end

--- The action at "Group/name", or nil.
function M.find(path)
  local group_name, action_name = path:match("^([^/]+)/(.+)$")
  for _, group in ipairs(M.actions()) do
    if group.name == group_name then
      for _, action in ipairs(group.actions) do
        if action.name == action_name then
          return action
        end
      end
    end
  end
end

--- Every action's path, for completion and for sqIDE's drawer.
function M.paths()
  local paths = {}
  for _, group in ipairs(M.actions()) do
    for _, action in ipairs(group.actions) do
      table.insert(paths, group.name .. "/" .. action.name)
    end
  end
  return paths
end

--- What a compiler's and a linker's messages look like (clang's, lld's):
--- 'errorformat' lines, for the quickfix list.
M.errorformat = table.concat({
  "%f:%l:%c: %trror: %m",
  "%f:%l:%c: %tarning: %m",
  "%f:%l:%c: %tote: %m",
  "%f:%l: %trror: %m",
  "%f:%l: %tarning: %m",
}, ",")

--- A build's output, as it came (no colours, no line wrapped at the
--- terminal's width), into the quickfix list: its problems, each a file,
--- a line and what is wrong. Returns how many.
function M.problems_from(lines, title)
  local found = vim.fn.getqflist({ lines = lines, efm = M.errorformat }).items or {}
  local problems = vim.tbl_filter(function(item)
    return item.valid == 1
  end, found)
  vim.fn.setqflist({}, "r", { title = title, items = problems })
  return #problems
end

--- Run an action: a command in a terminal tab of its own, or a function. A
--- command whose action says `problems = true` (a build) fills the quickfix
--- list with what it reported, when it ends: Build/problems shows them.
function M.run(action)
  if type(action.run) == "function" then
    local ok, err = pcall(action.run)
    if not ok then
      vim.notify("sqide: " .. action.name .. ": " .. tostring(err), vim.log.levels.ERROR)
    end
  elseif type(action.run) == "string" then
    vim.cmd("silent! wall") -- what is built is what is on screen
    vim.cmd.tabnew()
    local output, partial = {}, ""
    local function heard(_, data)
      -- Chunks, not lines: the last of each may be a line's start.
      data[1] = partial .. data[1]
      partial = table.remove(data)
      for _, line in ipairs(data) do
        line = line:gsub("\27%[[%d;]*[A-Za-z]", ""):gsub("\r$", "")
        table.insert(output, line)
      end
    end
    vim.fn.termopen(action.run, {
      on_stdout = action.problems and heard or nil,
      on_exit = function(_, status)
        if not action.problems then
          return
        end
        if partial ~= "" then
          table.insert(output, partial)
        end
        local count = M.problems_from(output, action.run)
        local said = status == 0 and "done" or ("failed (" .. status .. ")")
        local level = count > 0 and vim.log.levels.WARN or vim.log.levels.INFO
        vim.schedule(function()
          vim.notify(string.format("sqide: %s %s, %d problem%s%s", action.run, said, count,
            count == 1 and "" or "s", count > 0 and ": Build/problems" or ""), level)
        end)
      end,
    })
    vim.cmd.startinsert()
  end
end

--- clangd for C and C++, from sqmake's build/compile_commands.json (every
--- build writes it), with C++ modules (import std): on when llvm-tools'
--- clangd is installed and this neovim has vim.lsp.config (0.11 and later).
function M.clangd()
  if vim.fn.executable("clangd") ~= 1 or not vim.lsp or type(vim.lsp.config) ~= "table" then
    return false
  end
  vim.lsp.config("clangd", {
    cmd = { "clangd", "--compile-commands-dir=build", "--experimental-modules-support",
      "--background-index" },
    filetypes = { "c", "cpp" },
    root_markers = { "build.lua", "compile_commands.json", ".git" },
  })
  vim.lsp.enable("clangd")
  return true
end

--- :SqActions: a group, then one of its actions.
function M.pick()
  local groups = M.actions()
  vim.ui.select(groups, {
    prompt = "sqide",
    format_item = function(group)
      return group.name
    end,
  }, function(group)
    if not group then
      return
    end
    vim.ui.select(group.actions, {
      prompt = group.name,
      format_item = function(action)
        return action.name .. (type(action.run) == "string" and ("   " .. action.run) or "")
      end,
    }, function(action)
      if action then
        M.run(action)
      end
    end)
  end)
end

--- A window opened beside another goes to a tab of its own: on a phone's
--- screen, one window at a time. Floating ones (menus, popups) stay.
--- Whether the window holds a side panel (M.options.keep_beside).
local function beside(window)
  local buffer = vim.api.nvim_win_get_buf(window)
  local filetype = vim.bo[buffer].filetype
  local name = vim.fn.fnamemodify(vim.api.nvim_buf_get_name(buffer), ":t")
  for _, kept in ipairs(M.options.keep_beside or {}) do
    if filetype == kept or name:sub(1, #kept) == kept then
      return true
    end
  end
  return false
end

local function to_own_tab()
  local window = vim.api.nvim_get_current_win()
  if not vim.api.nvim_win_is_valid(window) or vim.api.nvim_win_get_config(window).relative ~= "" then
    return
  end
  if beside(window) then
    return -- a file tree stays by the file it opens into
  end
  -- Alone but for side panels: it is the tab's window already.
  local ordinary = 0
  for _, w in ipairs(vim.api.nvim_tabpage_list_wins(0)) do
    if vim.api.nvim_win_get_config(w).relative == "" and not beside(w) then
      ordinary = ordinary + 1
    end
  end
  if ordinary > 1 then
    vim.cmd("wincmd T")
  end
end

--- nvim-tree's node under the cursor, opened sqide's way: a file in a tab of
--- its own (or the one it is in: tab drop), a folder opened or closed.
function M.tree_open()
  local ok, api = pcall(require, "nvim-tree.api")
  if not ok then
    return
  end
  local node = api.tree.get_node_under_cursor()
  if not node then
    return
  end
  local path = node.link_to or node.absolute_path
  if node.type ~= "directory" and path and vim.fn.isdirectory(path) == 0 then
    vim.cmd("tab drop " .. vim.fn.fnameescape(node.absolute_path))
  else
    api.node.open.edit()
  end
end

--- Over nvim-tree's own keys in its buffer (after its on_attach has set them).
local function tree_keys(buffer)
  for _, key in ipairs({ "<CR>", "o", "<2-LeftMouse>" }) do
    vim.keymap.set("n", key, M.tree_open, { buffer = buffer, nowait = true, desc = "sqide: open in a tab" })
  end
end

function M.setup(options)
  M.options = vim.tbl_extend("force", M.options, options or {})
  if M.options.tabline then
    vim.o.showtabline = 2
  end
  if M.options.mouse then
    vim.o.mouse = "a"
  end
  if M.options.lsp ~= false then
    M.clangd()
  end
  if M.options.tabs then
    local group = vim.api.nvim_create_augroup("sqide_tabs", { clear = true })
    -- After the window has its buffer and size: WinNew is too early for
    -- wincmd T, so the move waits for the event loop.
    vim.api.nvim_create_autocmd("WinNew", {
      group = group,
      callback = function()
        vim.schedule(to_own_tab)
      end,
    })
  end
  if M.options.tree_tabs then
    vim.api.nvim_create_autocmd("FileType", {
      group = vim.api.nvim_create_augroup("sqide_tree", { clear = true }),
      pattern = "NvimTree",
      callback = function(event)
        vim.schedule(function()
          if vim.api.nvim_buf_is_valid(event.buf) then
            tree_keys(event.buf)
          end
        end)
      end,
    })
  end
  vim.api.nvim_create_user_command("SqActions", M.pick, { desc = "sqide: the actions, to pick from" })
  vim.api.nvim_create_user_command("SqAction", function(command)
    local action = M.find(command.args)
    if not action then
      vim.notify("sqide: no action " .. command.args .. " (:SqActions lists them)", vim.log.levels.WARN)
      return
    end
    M.run(action)
  end, {
    nargs = 1,
    desc = "sqide: run an action by its path (Build/run)",
    complete = function(lead)
      return vim.tbl_filter(function(path)
        return path:sub(1, #lead) == lead
      end, M.paths())
    end,
  })
end

return M
