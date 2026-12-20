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
---   :SqBuildRun           the same, a command of its own (M.command_name)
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
--- tabs, tabline, mouse, lsp (each true at first). The tabs are at the
--- bottom, in a status line across the screen, as every exit is: in a
--- thumb's reach (tabline = "top" puts them back at nvim's top). A UI
--- that draws the tabs itself (ext_tabline: sqIDE's Code screen) has them
--- left out of that line.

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
  -- A swap file found as a file opens: answered here, not asked (M.swap_choice).
  swap = true,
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

--- The command that runs the action at "Group/name": :Sq, then the group
--- and the action's name, each word capitalised and anything not a letter
--- or a digit dropped (Build/run: :SqBuildRun, Files/save all:
--- :SqFilesSaveAll); a name the same as its group's once (Build/build:
--- :SqBuild). nil when nothing is left of the name.
function M.command_name(path)
  local group_name, action_name = path:match("^([^/]+)/(.+)$")
  if not group_name then
    return nil
  end
  local function words(text)
    local out = ""
    for word in text:gmatch("[%w]+") do
      out = out .. word:sub(1, 1):upper() .. word:sub(2)
    end
    return out
  end
  local group, action = words(group_name), words(action_name)
  if action == "" then
    return nil
  end
  if action:lower() == group:lower() then
    return "Sq" .. group
  end
  return "Sq" .. group .. action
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
  -- sqIDE's native editor runs clangd itself and says so (g:sqide_no_lsp):
  -- one clangd on the phone, not two.
  if vim.g.sqide_no_lsp then
    return false
  end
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

-- ---- describe: what clangd knows of a model's address, for sqIDE's GUI editor

--- The buffer of `file`, loaded, its filetype set (so clangd attaches), and
--- clangd attached to it within `wait` ms; nil and why when not.
local function clangd_buffer(file, wait)
  local buffer = vim.fn.bufadd(file)
  vim.fn.bufload(buffer)
  if vim.bo[buffer].filetype == "" then
    vim.api.nvim_buf_call(buffer, function()
      vim.cmd("filetype detect")
    end)
  end
  local function client()
    local get = vim.lsp.get_clients or vim.lsp.get_active_clients
    return get({ bufnr = buffer, name = "clangd" })[1]
  end
  if not vim.wait(wait, function()
    return client() ~= nil
  end, 50) then
    return nil, "clangd is not running here (llvm-tools' clangd, and a build for compile_commands.json)"
  end
  return buffer, client()
end

--- One request to clangd, its first answer's result (or nil).
local function ask(buffer, method, params, wait)
  local answers = vim.lsp.buf_request_sync(buffer, method, params, wait)
  for _, answer in pairs(answers or {}) do
    if answer.result then
      return answer.result
    end
  end
end

local function hover_text(result)
  if not result or not result.contents then
    return nil
  end
  local c = result.contents
  return type(c) == "string" and c or c.value or (c[1] and (c[1].value or c[1])) or nil
end

--- The size clangd's hover says ("Size: 24 bytes"), or nil.
local function size_of(text)
  return text and tonumber(text:match("[Ss]ize:%s*(%d+)%s*byte")) or nil
end

--- What clangd knows of an address, as a table:
---   file, line       where the C++ names it
---   hover            clangd's hover there (the Key and its type)
---   element          for a list: { name, size, fields = { {name, type}, ... } }
--- `request`: { file = "sq_app/src/model.cpp", line = 12, address = "settings.sound",
---              element = "item" (a list's, or nil) }, file relative to the workspace.
function M.describe(request)
  local wait = 4000
  local file = request.file
  local buffer, client = clangd_buffer(file, wait)
  if not buffer then
    return { error = client }
  end
  local out = { file = file, line = request.line }
  -- The Key on that line: hover its name (the word before the address's
  -- quote), which says its type: Key<bool, state | set>.
  local text = vim.api.nvim_buf_get_lines(buffer, request.line - 1, request.line, false)[1] or ""
  local quote = text:find('"' .. request.address .. '"', 1, true) or 1
  local before = text:sub(1, quote - 1)
  local name_end = before:match(".*()[%w_]+%s*[{(]%s*$")
  local column = name_end and (name_end - 1) or math.max(0, quote - 2)
  local params = {
    textDocument = vim.lsp.util.make_text_document_params(buffer),
    position = { line = request.line - 1, character = column },
  }
  out.hover = hover_text(ask(buffer, "textDocument/hover", params, wait))
  -- A list's element: its type (item -> Item, item_t), fields and size.
  if request.element and request.element ~= "" then
    local wanted = request.element:gsub("^%l", string.upper):gsub("_(%l)", string.upper)
    local symbols = ask(buffer, "workspace/symbol", { query = wanted }, wait) or {}
    for _, symbol in ipairs(symbols) do
      local kind = symbol.kind -- 5 class, 23 struct
      if (kind == 5 or kind == 23) and (symbol.name == wanted or symbol.name:lower() == request.element) then
        local uri = symbol.location.uri
        local found_buffer = vim.uri_to_bufnr(uri)
        vim.fn.bufload(found_buffer)
        if vim.bo[found_buffer].filetype == "" then
          vim.api.nvim_buf_call(found_buffer, function() vim.cmd("filetype detect") end)
        end
        vim.wait(wait, function()
          local get = vim.lsp.get_clients or vim.lsp.get_active_clients
          return get({ bufnr = found_buffer, name = "clangd" })[1] ~= nil
        end, 50)
        local element = { name = symbol.name, file = vim.uri_to_fname(uri),
          line = symbol.location.range.start.line + 1, fields = {} }
        local h = hover_text(ask(found_buffer, "textDocument/hover", {
          textDocument = { uri = uri }, position = symbol.location.range.start }, wait))
        element.size = size_of(h)
        local outline = ask(found_buffer, "textDocument/documentSymbol", { textDocument = { uri = uri } }, wait) or {}
        local function walk(list)
          for _, s in ipairs(list) do
            if s.name == symbol.name and s.children then
              for _, child in ipairs(s.children) do
                if child.kind == 8 then -- a field
                  table.insert(element.fields, { name = child.name, type = child.detail or "" })
                end
              end
              return true
            end
            if s.children and walk(s.children) then
              return true
            end
          end
        end
        walk(outline)
        out.element = element
        break
      end
    end
  end
  return out
end

--- describe, its request and answer as JSON: what sqIDE calls through the
--- socket (nvim --server SOCK --remote-expr 'luaeval(...)').
function M.describe_json(request_json)
  local ok, request = pcall(vim.json.decode, request_json)
  if not ok or type(request) ~= "table" or not request.file or not request.line then
    return vim.json.encode({ error = "describe: {file, line, address, element?}" })
  end
  local done, out = pcall(M.describe, request)
  return vim.json.encode(done and out or { error = tostring(out) })
end

-- ---- show: from the code to sqIDE's GUI editor

--- The model's address at the cursor: the quoted name it is in
--- ("settings.sound"), else the dotted word under it.
function M.address_at_cursor()
  local line = vim.api.nvim_get_current_line()
  local col = vim.api.nvim_win_get_cursor(0)[2] + 1
  for start, name, stop in line:gmatch('()"([%w_]+%.[%w_.]+)"()') do
    if col >= start and col < stop then
      return name
    end
  end
  local word = vim.fn.expand("<cWORD>"):match("([%w_]+%.[%w_.]*[%w_])")
  return word
end

--- Tell the app neovim runs in (sqIDE, through its terminal: OSC 7766) to
--- show `address` in the GUI editor: the widget bound to it, selected.
function M.show(address)
  address = address ~= "" and address or M.address_at_cursor()
  if not address then
    vim.notify("sqide: no address here (\"settings.sound\")", vim.log.levels.WARN)
    return
  end
  vim.api.nvim_chan_send(vim.v.stderr, "\027]7766;show " .. address .. "\a")
  vim.notify("sqide: " .. address .. ": in the GUI editor")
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
    -- An open interrupted (a question answered with Ctrl-C) is not an error
    -- to show with its traceback; any other is said in a line.
    local opened, why = pcall(vim.cmd, "tab drop " .. vim.fn.fnameescape(node.absolute_path))
    if not opened and not tostring(why):find("Keyboard interrupt", 1, true) then
      vim.notify("sqide: " .. tostring(why):gsub("^.-:%d+: ", ""), vim.log.levels.ERROR)
    end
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

--- A tab's name: its window's file, without its folder; "[No Name]" for none.
local function tab_name(tab)
  local window = vim.api.nvim_tabpage_get_win(tab)
  local name = vim.api.nvim_buf_get_name(vim.api.nvim_win_get_buf(window))
  if name == "" then
    return "[No Name]"
  end
  return vim.fn.fnamemodify(name, ":t")
end

--- Tapped: a tab's label (its number), or the close mark (0: the current tab).
function M.tab_clicked(number)
  if number == 0 then
    if #vim.api.nvim_list_tabpages() > 1 then
      vim.cmd("tabclose")
    else
      vim.cmd("confirm quit")
    end
  elseif number <= #vim.api.nvim_list_tabpages() then
    vim.cmd(number .. "tabnext")
  end
end

_G.SqideTabClick = function(number)
  M.tab_clicked(number)
end

--- The status line at the bottom: the tabs, each a tap to go to; where the
--- cursor is; and an "x" at the end that closes the tab shown. A click field
--- names a Vim function, so a Lua one is `v:lua.<name>`: a bare Lua name is
--- no function to nvim, and the tap does nothing.
--- Whether a UI draws the tabs itself (ext_tabline: sqIDE's Code screen,
--- nvim embedded): the status line then leaves them out.
function M.frontend_tabs()
  for _, ui in ipairs(vim.api.nvim_list_uis()) do
    if ui.ext_tabline then
      return true
    end
  end
  return false
end

function M.bottom_tabs()
  local parts = {}
  local current = vim.api.nvim_get_current_tabpage()
  local tabs = M.frontend_tabs() and {} or vim.api.nvim_list_tabpages()
  for number, tab in ipairs(tabs) do
    local group = tab == current and "%#TabLineSel#" or "%#TabLine#"
    local label = tab_name(tab):gsub("%%", "%%%%")
    parts[#parts + 1] = string.format("%s%%%d@v:lua.SqideTabClick@ %d %s %%X", group, number, number, label)
  end
  parts[#parts + 1] = "%#TabLineFill# %= %f%m  %l:%c "
  parts[#parts + 1] = "%#TabLineSel#%0@v:lua.SqideTabClick@ x %X"
  return table.concat(parts)
end

-- What to do with a swap file found as a file opens (SwapExists), without
-- asking: Android ends an app's processes, and its nvim with them, so a swap
-- file left behind is the usual case, not a crash. Held by an nvim still
-- running: the file opened read-only. Left with changes not written: they
-- are recovered (the buffer modified; :w keeps them) and the old swap file
-- deleted. Left with none: deleted.
function M.swap_choice(swapname)
  local info = vim.fn.swapinfo(swapname)
  if info.error then
    return "e" -- not a swap file nvim reads: edited anyway, as nvim would
  end
  local pid = tonumber(info.pid) or 0
  local uv = vim.uv or vim.loop
  if pid > 0 and pid ~= vim.fn.getpid() and uv.kill(pid, 0) == 0 then
    return "o"
  end
  if info.dirty == 1 then
    return "r"
  end
  return "d"
end

local function on_swap_exists()
  local swapname = vim.v.swapname
  local choice = M.swap_choice(swapname)
  vim.v.swapchoice = choice
  if choice == "r" then
    -- Recovered by the time the loop runs: the old file's work is done.
    vim.schedule(function()
      vim.fn.delete(swapname)
      vim.notify("sqide: changes not written when the app was ended were recovered: :w keeps them")
    end)
  elseif choice == "o" then
    vim.schedule(function()
      vim.notify("sqide: another nvim has this file open: opened read-only", vim.log.levels.WARN)
    end)
  end
end

--- :help for sqIDE's own commands (doc/sqide.txt, the one place they are
--- described): its tags made when there are none, or older than the file.
function M.help_tags()
  local file = vim.api.nvim_get_runtime_file("doc/sqide.txt", false)[1]
  if not file then
    return false
  end
  local doc = vim.fs.dirname(file)
  local uv = vim.uv or vim.loop
  local made, written = uv.fs_stat(doc .. "/tags"), uv.fs_stat(file)
  if made == nil or (written ~= nil and made.mtime.sec < written.mtime.sec) then
    pcall(vim.cmd.helptags, vim.fn.fnameescape(doc)) -- a folder it may not write: no help
  end
  return true
end

function M.setup(options)
  M.options = vim.tbl_extend("force", M.options, options or {})
  M.help_tags()
  if M.options.tabline == "top" then
    vim.o.showtabline = 2
  elseif M.options.tabline then
    -- At the bottom: nvim's tabline is only ever at the top, so the tabs are
    -- drawn in one status line across the screen instead.
    vim.o.showtabline = 0
    vim.o.laststatus = 3
    vim.o.statusline = "%!v:lua.require'sqide'.bottom_tabs()"
  end
  if M.options.mouse then
    vim.o.mouse = "a"
  end
  if M.options.swap then
    vim.api.nvim_create_autocmd("SwapExists", {
      group = vim.api.nvim_create_augroup("sqide_swap", { clear = true }),
      callback = on_swap_exists,
    })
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
  vim.api.nvim_create_user_command("SqShow", function(command)
    M.show(command.args)
  end, { nargs = "?", desc = "sqide: the address here, in sqIDE's GUI editor" })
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
  -- A command for each action (:SqBuildRun), for a key map or a macro: the
  -- same entry the drawer's button and :SqAction run.
  for _, path in ipairs(M.paths()) do
    local name = M.command_name(path)
    if name then
      vim.api.nvim_create_user_command(name, function()
        local action = M.find(path)
        if action then
          M.run(action)
        end
      end, { desc = "sqide: " .. path })
    end
  end
end

return M
