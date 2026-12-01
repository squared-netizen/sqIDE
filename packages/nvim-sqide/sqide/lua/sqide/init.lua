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
--- sqIDE's drawer shows the same tree (stage A's next step), so a button, a
--- command and a key map run the same thing.

local M = {}

M.options = { tabs = true, tabline = true, mouse = true }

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

--- Run an action: a command in a terminal tab of its own, or a function.
function M.run(action)
  if type(action.run) == "function" then
    local ok, err = pcall(action.run)
    if not ok then
      vim.notify("sqide: " .. action.name .. ": " .. tostring(err), vim.log.levels.ERROR)
    end
  elseif type(action.run) == "string" then
    vim.cmd.tabnew()
    vim.fn.termopen(action.run)
    vim.cmd.startinsert()
  end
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
local function to_own_tab()
  local window = vim.api.nvim_get_current_win()
  if vim.api.nvim_win_get_config(window).relative ~= "" then
    return
  end
  local ordinary = 0
  for _, w in ipairs(vim.api.nvim_tabpage_list_wins(0)) do
    if vim.api.nvim_win_get_config(w).relative == "" then
      ordinary = ordinary + 1
    end
  end
  if ordinary > 1 then
    vim.cmd("wincmd T")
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
