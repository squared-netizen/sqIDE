-- tools/prune_test_releases.lua: delete sqterm's old test releases
-- (test-<commit>), keeping the newest, and only those that are old
-- duplicates: nothing new is lost.
--
--   lua tools/prune_test_releases.lua             list what would go (nothing is changed)
--   lua tools/prune_test_releases.lua --delete    delete those releases and their tags
--   lua tools/prune_test_releases.lua --keep 3    keep the newest 3 (default 2: the current and the last)
--
-- Only test-* releases are ever touched: packages, packages-* and any other
-- release are left as they are (tools/prune_release.sh prunes the packages).
-- An older test release goes only when every file it holds has a newer copy
-- of the same kind that stays: its name with the release's tag taken out
-- (sqterm-test-ca82019-all-arm64-v8a.apk is an sqterm-all-arm64-v8a.apk).
-- One holding anything found in no newer release (a package uploaded only
-- there) is kept, and what it holds is named.
--
-- Needs lua and curl: runs in sqterm as it comes. The token is read from
-- ~/.git-credentials (the https://USER:TOKEN@github.com line git uses), or
-- $GITHUB_TOKEN, and goes to curl on its standard input, so it is never on a
-- command line or printed. Deleting needs a token that can write the
-- repository's contents. Environment: SQ_RELEASES_REPO (default
-- squared-netizen/sqterm).

local repo = os.getenv("SQ_RELEASES_REPO") or "squared-netizen/sqterm"
local api_base = "https://api.github.com/repos/" .. repo
local keep, delete = 2, false

local function fail(why)
  io.stderr:write("prune_test_releases: " .. why .. "\n")
  os.exit(1)
end

local function usage()
  local f = io.open(arg[0], "r")
  if not f then return end
  for line in f:lines() do
    if not line:match("^%-%-") then break end
    print((line:gsub("^%-%- ?", "")))
  end
  f:close()
end

-- The options.
local i = 1
while i <= #arg do
  local a = arg[i]
  if a == "--delete" then
    delete = true
  elseif a == "--keep" then
    i = i + 1
    keep = tonumber(arg[i] or "") or fail("--keep needs a number")
    if keep < 1 or keep ~= math.floor(keep) then fail("--keep needs a whole number, 1 or more") end
  elseif a == "-h" or a == "--help" then
    usage()
    os.exit(0)
  else
    fail("unknown option: " .. a .. " (see --help)")
  end
  i = i + 1
end

-- The token: $GITHUB_TOKEN, else ~/.git-credentials' github.com line.
local token = os.getenv("GITHUB_TOKEN")
if not token or token == "" then
  token = nil
  local home = os.getenv("HOME") or ""
  local f = io.open(home .. "/.git-credentials", "r")
  if f then
    for line in f:lines() do
      local t = line:match("^https://[^:/@]+:([^@]+)@github%.com/?$")
      if t then token = t break end
    end
    f:close()
  end
end
if delete and not token then fail("no token: none in ~/.git-credentials and no $GITHUB_TOKEN") end

-- ---- JSON ----------------------------------------------------------------------------------------
-- Enough of it for GitHub's answers: objects, arrays, strings, numbers,
-- true, false, null (as nil in an array: none are needed here).

local decode
do
  local text, at
  local function space() at = text:find("[^ \t\r\n]", at) or #text + 1 end
  local function err(what) fail("GitHub's answer is not JSON: " .. what .. " at " .. at) end
  local value
  local escapes = { ['"'] = '"', ["\\"] = "\\", ["/"] = "/", b = "\b", f = "\f", n = "\n", r = "\r", t = "\t" }
  local function str()
    at = at + 1
    local out = {}
    while true do
      local c = text:sub(at, at)
      if c == "" then err("an unended string") end
      if c == '"' then at = at + 1 break end
      if c == "\\" then
        local e = text:sub(at + 1, at + 1)
        if e == "u" then
          local code = tonumber(text:sub(at + 2, at + 5), 16) or err("a bad \\u")
          out[#out + 1] = utf8.char(code)
          at = at + 6
        else
          out[#out + 1] = escapes[e] or err("a bad escape")
          at = at + 2
        end
      else
        local stop = text:find('["\\]', at) or #text + 1
        out[#out + 1] = text:sub(at, stop - 1)
        at = stop
      end
    end
    return table.concat(out)
  end
  function value()
    space()
    local c = text:sub(at, at)
    if c == "{" then
      local o = {}
      at = at + 1
      space()
      if text:sub(at, at) == "}" then at = at + 1 return o end
      while true do
        space()
        if text:sub(at, at) ~= '"' then err("a key") end
        local k = str()
        space()
        if text:sub(at, at) ~= ":" then err("a colon") end
        at = at + 1
        o[k] = value()
        space()
        local d = text:sub(at, at)
        at = at + 1
        if d == "}" then return o end
        if d ~= "," then err("a comma") end
      end
    elseif c == "[" then
      local a = {}
      at = at + 1
      space()
      if text:sub(at, at) == "]" then at = at + 1 return a end
      while true do
        a[#a + 1] = value()
        space()
        local d = text:sub(at, at)
        at = at + 1
        if d == "]" then return a end
        if d ~= "," then err("a comma") end
      end
    elseif c == '"' then
      return str()
    elseif text:sub(at, at + 3) == "true" then
      at = at + 4 return true
    elseif text:sub(at, at + 4) == "false" then
      at = at + 5 return false
    elseif text:sub(at, at + 3) == "null" then
      at = at + 4 return nil
    else
      local n = text:match("^-?%d+%.?%d*[eE]?[-+]?%d*", at)
      if not n or n == "" then err("a value") end
      at = at + #n
      return tonumber(n)
    end
  end
  function decode(s)
    text, at = s, 1
    return value()
  end
end

-- ---- GitHub --------------------------------------------------------------------------------------

local function q(s) return "'" .. s:gsub("'", "'\\''") .. "'" end

--- `method` `url`: curl given the token as a header on its standard input
--- (never in argv), its answer read from a scratch file. The answer's text;
--- nil when curl failed (an HTTP error included).
local function api(method, url)
  local out = os.tmpname()
  local p = io.popen("curl -fsS -K - -X " .. method .. " -o " .. q(out) .. " " .. q(url), "w")
  if token then p:write('header = "Authorization: Bearer ' .. token .. '"\n') end
  p:write('header = "Accept: application/vnd.github+json"\n')
  local ok = p:close()
  local f = io.open(out, "rb")
  local body = f and f:read("a") or ""
  if f then f:close() end
  os.remove(out)
  if not ok then return nil end
  return body
end

-- Every release, page by page.
local releases = {}
local page = 1
while true do
  local body = api("GET", api_base .. "/releases?per_page=100&page=" .. page)
  if not body then fail("cannot list " .. repo .. "'s releases") end
  local list = decode(body)
  if type(list) ~= "table" or #list == 0 then break end
  for _, r in ipairs(list) do releases[#releases + 1] = r end
  page = page + 1
end

-- Newest first, by when each was published (a draft: when it was made).
local function when(r) return r.published_at or r.created_at or "" end
table.sort(releases, function(a, b) return when(a) > when(b) end)

--- A file's kind: its name with its release's tag (and the "-" before it)
--- taken out, so the same file of another commit is the same kind.
local function kind(name, tag)
  local plain = tag:gsub("%p", "%%%0")
  return (name:gsub("%-" .. plain, "", 1):gsub(plain, "", 1))
end

-- From the newest down: what stays (every file of a kept release, and of a
-- release that is not a test one), and so what each older test release
-- holds that has a newer copy.
local staying = {}
local tests_seen = 0
local plan = {}
for _, r in ipairs(releases) do
  local tag = r.tag_name or ""
  local assets = r.assets or {}
  local is_test = tag:match("^test%-") ~= nil
  if is_test then tests_seen = tests_seen + 1 end
  if not is_test or tests_seen <= keep then
    for _, a in ipairs(assets) do staying[kind(a.name, tag)] = true end
    if is_test then plan[#plan + 1] = { action = "keep", release = r } end
  else
    local unique = {}
    for _, a in ipairs(assets) do
      if not staying[kind(a.name, tag)] then unique[#unique + 1] = a.name end
    end
    if #unique == 0 then
      plan[#plan + 1] = { action = "delete", release = r }
    else
      -- Holds what no newer release has: kept, and what it holds stays.
      for _, a in ipairs(assets) do staying[kind(a.name, tag)] = true end
      plan[#plan + 1] = { action = "hold", release = r, unique = unique }
    end
  end
end

if #plan == 0 then
  print("no test releases in " .. repo)
  os.exit(0)
end

for _, p in ipairs(plan) do
  local r = p.release
  local line = string.format("  %-7s %s  %s  (%d files)", p.action == "hold" and "keep" or p.action,
                             r.tag_name, when(r), #(r.assets or {}))
  if p.action == "hold" then
    print(line .. ": holds what no newer release has: " .. table.concat(p.unique, ", "))
  elseif p.action == "delete" and delete then
    if not api("DELETE", api_base .. "/releases/" .. math.tointeger(r.id)) then
      fail("cannot delete release " .. r.tag_name)
    end
    if not api("DELETE", api_base .. "/git/refs/tags/" .. r.tag_name) then
      fail("release " .. r.tag_name .. " deleted; its tag was not")
    end
    print((line:gsub("^  delete ", "  deleted")))
  else
    print(line)
  end
end
if not delete then print("(nothing changed: --delete to delete)") end
