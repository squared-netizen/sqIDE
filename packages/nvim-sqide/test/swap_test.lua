-- A swap file left behind, answered without a question:
-- nvim --headless -u NONE -l packages/nvim-sqide/test/swap_test.lua
-- (from sqIDE's top folder; writes only in a temporary folder).
vim.opt.rtp:prepend("packages/nvim-sqide/sqide")
local sq = require("sqide")
local uv = vim.uv or vim.loop
sq.setup({ lsp = false })
local dir = vim.fn.tempname()
vim.fn.mkdir(dir, "p")
vim.o.directory = dir .. "//"
vim.o.swapfile = true
vim.o.updatecount = 200 -- -l turns swap files off (0), as -n does
local file = dir .. "/a.txt"
vim.fn.writefile({ "written" }, file)

-- An nvim that is ended with a change not written: its swap file is left.
local function leave_swap(change)
  local job = vim.fn.jobstart({ "nvim", "--embed", "--headless", "-u", "NONE", "--cmd",
    "set directory=" .. dir .. "// updatecount=1", file }, { rpc = true })
  vim.rpcrequest(job, "nvim_exec2", "set swapfile", {})
  vim.rpcrequest(job, "nvim_exec2", "edit!", {})
  if change then
    vim.rpcrequest(job, "nvim_buf_set_lines", 0, 0, -1, false, { "not written" })
  end
  vim.rpcrequest(job, "nvim_exec2", "preserve", {})
  local pid = vim.rpcrequest(job, "nvim_call_function", "getpid", {})
  return job, pid
end

-- Held by a running nvim: read-only.
local job, pid = leave_swap(false)
local swaps = vim.fn.glob(dir .. "/*a.txt.sw?", false, true)
assert(#swaps == 1, vim.inspect(swaps))
assert(sq.swap_choice(swaps[1]) == "o", "a running nvim's: read-only")
-- Ended as Android ends it, by SIGKILL: its swap file left.
uv.kill(pid, "sigkill")
vim.fn.jobwait({ job }, 2000)
assert(uv.kill(pid, 0) ~= 0, "the nvim ended")
local said = sq.swap_choice(swaps[1])
assert(said == "d", "left with nothing unwritten: deleted, not " .. said .. vim.inspect(vim.fn.swapinfo(swaps[1])))
vim.fn.delete(swaps[1])

-- Ended with a change not written: recovered, the old swap file deleted.
job, pid = leave_swap(true)
uv.kill(pid, "sigkill")
vim.fn.jobwait({ job }, 2000)
swaps = vim.fn.glob(dir .. "/*a.txt.sw?", false, true)
assert(#swaps == 1 and sq.swap_choice(swaps[1]) == "r", "with a change: recovered")
local old = swaps[1]
vim.cmd("silent! edit " .. vim.fn.fnameescape(file))
assert(vim.api.nvim_buf_get_lines(0, 0, -1, false)[1] == "not written", "the change, recovered: ")
assert(vim.bo.modified, "recovered, not written")
vim.wait(100, function() return vim.fn.filereadable(old) == 0 end)
assert(vim.fn.filereadable(old) == 0, "the old swap file deleted")
vim.fn.delete(dir, "rf")
print("swap files: ok")
vim.cmd("qa!")
