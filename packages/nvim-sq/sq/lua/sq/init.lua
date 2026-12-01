--- sq: sqterm's neovim plugin manager (MIT).
---
--- pkg installs plugins, as it installs everything (`pkg install nvim-tree`):
--- signed, offline, upgraded with the rest. Each is a sqterm package that puts
--- the plugin in $PREFIX/share/nvim/site/pack/sq/opt/NAME/, with a file of
--- its own, sq-plugin.lua, returning what sq needs to know:
---
---   return {
---     description = "a file tree (:NvimTreeToggle)",
---     requires = { "nvim-web-devicons" },  -- other plugins, loaded first
---     setup = "nvim-tree",                 -- require(it).setup(options), or a function(options)
---     defaults = {},                       -- the options when you give none
---   }
---
--- sq loads every one that is on, after your init.lua: what it requires
--- first, then the plugin (:packadd), then its setup. Which are on, and their
--- options, are yours: ~/.config/nvim/sq-plugins.lua returns a table,
---
---   return {
---     ["nvim-tree"] = { view = { width = 40 } },  -- on, with these options
---     ["some-plugin"] = false,                    -- off
---   }
---
--- and :SqPlugins lists them and turns them on and off (kept in neovim's
--- state folder; your file's `false` has the last word). A plugin installed
--- is on until you say otherwise.

local M = {}

local uv = vim.uv or vim.loop

--- What did not load, and why: a line each.
M.problems = {}
--- The plugins loaded, by name.
M.loaded = {}

local function config_path()
  return vim.fn.stdpath("config") .. "/sq-plugins.lua"
end

local function state_path()
  return vim.fn.stdpath("state") .. "/sq-plugins.json"
end

--- Your sq-plugins.lua: {} when there is none; a problem when it does not run.
local function read_config()
  local path = config_path()
  if not uv.fs_stat(path) then
    return {}
  end
  local ok, config = pcall(dofile, path)
  if not ok or type(config) ~= "table" then
    table.insert(M.problems, "sq-plugins.lua: " .. tostring(ok and "does not return a table" or config))
    return {}
  end
  return config
end

--- :SqPlugins' switches: { off = { NAME = true } }.
local function read_state()
  local file = io.open(state_path(), "r")
  if not file then
    return { off = {} }
  end
  local text = file:read("*a")
  file:close()
  local ok, state = pcall(vim.json.decode, text)
  if not ok or type(state) ~= "table" or type(state.off) ~= "table" then
    return { off = {} }
  end
  return state
end

local function write_state(state)
  if next(state.off) == nil then
    state.off = vim.empty_dict() -- {} in the file, not []
  end
  vim.fn.mkdir(vim.fn.fnamemodify(state_path(), ":h"), "p")
  local file = io.open(state_path(), "w")
  if file then
    file:write(vim.json.encode(state))
    file:close()
  end
end

--- Every plugin pkg installed: pack/sq/opt/NAME/sq-plugin.lua on 'packpath',
--- the first of a name found. NAME -> its sq-plugin.lua's table, with `name`
--- and `path`.
function M.installed()
  local found = {}
  for _, dir in ipairs(vim.opt.packpath:get()) do
    local opt = dir .. "/pack/sq/opt"
    local scan = uv.fs_scandir(opt)
    while scan do
      local name = uv.fs_scandir_next(scan)
      if not name then
        break
      end
      local meta_path = opt .. "/" .. name .. "/sq-plugin.lua"
      if not found[name] and uv.fs_stat(meta_path) then
        local ok, meta = pcall(dofile, meta_path)
        if ok and type(meta) == "table" then
          meta.name = name
          meta.path = opt .. "/" .. name
          meta.requires = meta.requires or {}
          found[name] = meta
        else
          table.insert(M.problems, name .. ": its sq-plugin.lua: " .. tostring(ok and "not a table" or meta))
        end
      end
    end
  end
  return found
end

--- Whether NAME is on, and if not, why: your file's false, or :SqPlugins'.
local function switched(name, config, state)
  if config[name] == false then
    return false, "off in sq-plugins.lua"
  end
  if state.off[name] then
    return false, "off"
  end
  return true
end

--- Load one plugin: :packadd, then its setup with your options (or its defaults).
local function load(meta, config)
  local ok, err = pcall(vim.cmd.packadd, meta.name)
  if not ok then
    return false, "packadd: " .. tostring(err)
  end
  local options = config[meta.name]
  if type(options) ~= "table" then
    options = meta.defaults or {}
  end
  if type(meta.setup) == "string" then
    ok, err = pcall(function()
      require(meta.setup).setup(options)
    end)
  elseif type(meta.setup) == "function" then
    ok, err = pcall(meta.setup, options)
  end
  if not ok then
    return false, "its setup: " .. tostring(err)
  end
  return true
end

--- Why NAME cannot load now (a requirement missing or off), or nil.
local function blocked(name, installed, config, state, seen)
  seen = seen or {}
  if seen[name] then
    return "it requires itself, through " .. table.concat(vim.tbl_keys(seen), ", ")
  end
  seen[name] = true
  for _, needed in ipairs(installed[name].requires) do
    if not installed[needed] then
      return "it requires " .. needed .. ", which is not installed (pkg install " .. needed .. ")"
    end
    local on = switched(needed, config, state)
    if not on then
      return "it requires " .. needed .. ", which is off"
    end
    local why = blocked(needed, installed, config, state, seen)
    if why then
      return why
    end
  end
  seen[name] = nil
end

--- Load NAME after what it requires; false and why when it could not.
local function load_with_requirements(name, installed, config)
  if M.loaded[name] then
    return true
  end
  for _, needed in ipairs(installed[name].requires) do
    local ok, why = load_with_requirements(needed, installed, config)
    if not ok then
      return false, needed .. ": " .. why
    end
  end
  local ok, why = load(installed[name], config)
  if ok then
    M.loaded[name] = true
  end
  return ok, why
end

--- At startup (plugin/sq.lua): every plugin that is on, in the order they need.
function M.start()
  M.problems = {}
  local installed = M.installed()
  local config, state = read_config(), read_state()
  local names = vim.tbl_keys(installed)
  table.sort(names)
  for _, name in ipairs(names) do
    if switched(name, config, state) then
      local why = blocked(name, installed, config, state)
      if why then
        table.insert(M.problems, name .. ": not loaded: " .. why)
      else
        local ok, err = load_with_requirements(name, installed, config)
        if not ok then
          table.insert(M.problems, name .. ": " .. err)
        end
      end
    end
  end
  if #M.problems > 0 then
    vim.schedule(function()
      vim.notify("sq: " .. #M.problems .. " plugin problem(s): :SqPlugins", vim.log.levels.WARN)
    end)
  end
end

--- :SqPlugins' lines: a heading, a plugin a line, then the problems.
--- Returns the lines and, by line number, the plugin on it.
local function listing()
  local installed = M.installed()
  local config, state = read_config(), read_state()
  local lines = {
    "sq: neovim's plugins, from pkg (pkg search nvim-, pkg install NAME)",
    "Enter or x: on and off   q: close   your options: " .. vim.fn.fnamemodify(config_path(), ":~"),
    "",
  }
  local at = {}
  local names = vim.tbl_keys(installed)
  table.sort(names)
  if #names == 0 then
    table.insert(lines, "  none installed yet")
  end
  for _, name in ipairs(names) do
    local meta = installed[name]
    local on, why = switched(name, config, state)
    local status = M.loaded[name] and "loaded" or (on and (blocked(name, installed, config, state) or "on") or why)
    if not on and M.loaded[name] then
      status = "off from the next start"
    end
    local requires = #meta.requires > 0 and ("  (requires " .. table.concat(meta.requires, ", ") .. ")") or ""
    table.insert(lines, string.format("[%s] %-24s %s%s", on and "x" or " ", name, meta.description or "", requires))
    table.insert(lines, string.format("    %s", status))
    at[#lines - 1] = name
    at[#lines] = name
  end
  if #M.problems > 0 then
    table.insert(lines, "")
    table.insert(lines, "Problems:")
    for _, problem in ipairs(M.problems) do
      table.insert(lines, "  " .. problem)
    end
  end
  return lines, at
end

--- Turn NAME on (loaded now, if it can be) or off (from the next start).
function M.toggle(name)
  local installed = M.installed()
  if not installed[name] then
    return
  end
  local config, state = read_config(), read_state()
  if config[name] == false then
    vim.notify("sq: " .. name .. " is off in " .. config_path() .. ": change it there", vim.log.levels.WARN)
    return
  end
  if state.off[name] then
    state.off[name] = nil
    write_state(state)
    local why = blocked(name, installed, config, state)
    if why then
      vim.notify("sq: " .. name .. " is on, but " .. why, vim.log.levels.WARN)
      return
    end
    local ok, err = load_with_requirements(name, installed, config)
    if not ok then
      vim.notify("sq: " .. name .. ": " .. err, vim.log.levels.ERROR)
      return
    end
    -- Those that were on but waited for it load now too.
    for other in pairs(installed) do
      if not M.loaded[other] and switched(other, config, state) and not blocked(other, installed, config, state) then
        local loaded, why = load_with_requirements(other, installed, config)
        if not loaded then
          vim.notify("sq: " .. other .. ": " .. why, vim.log.levels.ERROR)
        end
      end
    end
  else
    state.off[name] = true
    write_state(state)
  end
end

--- :SqPlugins: the list, in a tab of its own: q closes it, and what was
--- shown before is there again (an empty neovim's own buffer too).
function M.open()
  vim.cmd.tabnew()
  local buffer = vim.api.nvim_get_current_buf()
  vim.bo[buffer].buftype = "nofile"
  vim.bo[buffer].bufhidden = "wipe"
  vim.bo[buffer].swapfile = false
  local at = {}
  local function draw()
    local lines
    lines, at = listing()
    vim.bo[buffer].modifiable = true
    vim.api.nvim_buf_set_lines(buffer, 0, -1, false, lines)
    vim.bo[buffer].modifiable = false
  end
  local function toggle()
    local name = at[vim.api.nvim_win_get_cursor(0)[1]]
    if name then
      M.toggle(name)
      draw()
    end
  end
  draw()
  vim.bo[buffer].filetype = "sqplugins"
  vim.keymap.set("n", "<CR>", toggle, { buffer = buffer, desc = "sq: on and off" })
  vim.keymap.set("n", "x", toggle, { buffer = buffer, desc = "sq: on and off" })
  vim.keymap.set("n", "q", function()
    -- The tab, if there is another to go back to; else the buffer.
    if #vim.api.nvim_list_tabpages() > 1 then
      vim.cmd("tabclose")
    else
      vim.cmd("bwipeout")
    end
  end, { buffer = buffer, desc = "sq: close" })
end

return M
