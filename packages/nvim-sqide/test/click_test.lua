-- A tap on the bottom tabs, as a phone's UI sends it: a child `nvim --embed`
-- with a UI attached (nvim takes no mouse input without one), clicked with
-- nvim_input_mouse on the first tab's label and then on the "x".
--
--   nvim --headless -u NONE -l packages/nvim-sqide/test/click_test.lua
--
-- from sqterm's (or sqIDE's) top folder. The phone's bug it guards: click
-- fields naming a bare Lua function did nothing.
local plugin = vim.fn.fnamemodify("packages/nvim-sqide/sqide", ":p")
local uv = vim.uv or vim.loop
local stdin, stdout = uv.new_pipe(false), uv.new_pipe(false)
local child = uv.spawn("nvim", { args = { "--embed", "--clean", "--cmd", "set rtp^=" .. plugin }, stdio = { stdin, stdout, nil } }, function() end)
assert(child, "nvim did not start")
local decode, buffer, replies, next_id = vim.mpack.Unpacker(), "", {}, 0
stdout:read_start(function(_, data)
  if not data then return end
  buffer = buffer .. data
  local pos = 1
  while pos <= #buffer do
    local message, at = decode(buffer, pos)
    if message == nil then break end
    pos = at
    if message[1] == 1 then replies[message[2]] = { message[3], message[4] } end -- a reply; notifications (redraw) ignored
  end
  buffer = buffer:sub(pos)
end)
local function req(method, ...)
  next_id = next_id + 1
  local id = next_id
  stdin:write(vim.mpack.encode({ 0, id, method, { ... } }))
  assert(vim.wait(5000, function() return replies[id] ~= nil end), method .. ": no reply")
  local err, result = replies[id][1], replies[id][2]
  assert(err == vim.NIL or err == nil, method .. ": " .. vim.inspect(err))
  return result
end
req("nvim_ui_attach", 80, 24, { ext_linegrid = true })
req("nvim_exec_lua", "require('sqide').setup({ lsp = false })", {})
req("nvim_command", "edit one.txt | tabnew two.txt | redraw")
local function eval(e) return req("nvim_eval", e) end
local function click(col)
  req("nvim_input_mouse", "left", "press", "", 0, 22, col)
  req("nvim_input_mouse", "left", "release", "", 0, 22, col)
  vim.wait(300)
  eval("1") -- after the click is processed
end
local before = eval("tabpagenr()")
click(3) -- on the first tab's label
local after = eval("tabpagenr()")
local count = eval("tabpagenr('$')")
click(79) -- on the "x" at the end
local left = eval("tabpagenr('$')")
print(string.format("tab %d, tapped: %d; tabs %d, x tapped: %d", before, after, count, left))
print((after == 1 and left == count - 1) and "tab clicks: ok" or "tab clicks: FAILED")
child:kill("sigterm")
os.exit((after == 1 and left == count - 1) and 0 or 1)
