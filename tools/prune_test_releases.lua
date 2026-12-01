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
-- Needs lua, curl and sqedit (pkg install sqedit), which reads GitHub's
-- JSON. The token is read from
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

-- ---- JSON, by sqedit ------------------------------------------------------------------------------

local function q(s) return "'" .. s:gsub("'", "'\\''") .. "'" end

--- The value at `path` (dotted: 0.assets.3.name) in the JSON file `file`, as
--- sqedit's json gives it; nil when there is none there.
local function json(file, path)
  local p = io.popen("sqedit json " .. q(path) .. " " .. q(file) .. " 2>/dev/null", "r")
  local out = p:read("a")
  local ok = p:close()
  if not ok then return nil end
  return (out:gsub("\n$", ""))
end

do
  local p = io.popen("command -v sqedit", "r")
  local found = p:read("a")
  p:close()
  if found == "" then fail("sqedit is missing (pkg install sqedit): it reads GitHub's JSON") end
end

-- ---- GitHub --------------------------------------------------------------------------------------

--- `method` `url`: curl given the token as a header on its standard input
--- (never in argv), its answer written to the file `out`. True when it
--- answered; false when curl failed (an HTTP error included).
local function api(method, url, out)
  local p = io.popen("curl -fsS -K - -X " .. method .. " -o " .. q(out) .. " " .. q(url), "w")
  if token then p:write('header = "Authorization: Bearer ' .. token .. '"\n') end
  p:write('header = "Accept: application/vnd.github+json"\n')
  return p:close() == true
end

-- Every release, page by page: its tag, id, dates and files' names.
local releases = {}
local scratch = os.tmpname()
local page = 1
while true do
  if not api("GET", api_base .. "/releases?per_page=100&page=" .. page, scratch) then
    os.remove(scratch)
    fail("cannot list " .. repo .. "'s releases")
  end
  local k = 0
  while true do
    local tag = json(scratch, k .. ".tag_name")
    if not tag then break end
    local r = {
      tag_name = tag,
      id = json(scratch, k .. ".id"),
      published_at = json(scratch, k .. ".published_at"),
      created_at = json(scratch, k .. ".created_at"),
      assets = {},
    }
    local j = 0
    while true do
      local name = json(scratch, k .. ".assets." .. j .. ".name")
      if not name then break end
      r.assets[#r.assets + 1] = { name = name }
      j = j + 1
    end
    releases[#releases + 1] = r
    k = k + 1
  end
  if k == 0 then break end
  page = page + 1
end
os.remove(scratch)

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
    local answer = os.tmpname()
    local gone = api("DELETE", api_base .. "/releases/" .. r.id, answer)
    local untagged = gone and api("DELETE", api_base .. "/git/refs/tags/" .. r.tag_name, answer)
    os.remove(answer)
    if not gone then fail("cannot delete release " .. r.tag_name) end
    if not untagged then fail("release " .. r.tag_name .. " deleted; its tag was not") end
    print((line:gsub("^  delete ", "  deleted")))
  else
    print(line)
  end
end
if not delete then print("(nothing changed: --delete to delete)") end
