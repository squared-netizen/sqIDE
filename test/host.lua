-- test/host.lua: sqIDE's tests on this machine, for sqmake, beside the
-- APK's build (build.lua). Run from the repository's root:
--
--   sqmake -f test/host.lua test
--
-- The app's own modules (sq_app/src, sqterm's and sqIDE's) on the host with
-- squared's null graphics, as sqgame's player tests do: the app made as
-- the phone makes it (squared_main) and driven by its tests, with sq.walk
-- visiting every screen and pane (squared's docs/plans/api-audit.md). No
-- Android here: main.cpp's squared_main is the phone's, sq_android/ is not.

local opt = mode.debug and {"-O0", "-g"} or {"-O2", "-g"}
local sanitize = include("squared/build/sanitize.lua")
toolchain.cxxflags = {"-std=c++23", "-stdlib=libc++", opt, sanitize.flags}
toolchain.cflags = {opt, sanitize.flags}
toolchain.ldflags = {"-stdlib=libc++", "-pthread", sanitize.flags}
toolchain.build = mode.debug and (sanitize.on and "build/host-sanitize" or "build/host-debug") or "build/host"
-- As the APK's build.lua: the model's snapshots and zstd's headers.
local flags = {"-DSQUARED_TELEGRAPH_SNAPSHOTS=14"}
squared_settings = {root = "squared", platform = "host", graphics = "null", debug = mode.debug,
                    flags = flags}
local squared = include("squared/build/squared.lua")

local srcs = {"third_party/sqgui/edit.cppm", "third_party/sqgui/structure.cppm",
              "third_party/sqgui/history.cppm"}  -- as sq/build/package_sqgui.lua
for _, f in ipairs(glob("sq_app/src/*.cpp")) do
  if f ~= "sq_app/src/unpack_cartridge.cpp" then srcs[#srcs + 1] = f end
end
for _, f in ipairs(glob("sq_app/src/*.cppm")) do srcs[#srcs + 1] = f end
for _, f in ipairs(glob("sq_app/src/ide/*.cpp")) do srcs[#srcs + 1] = f end
for _, f in ipairs(glob("sq_app/src/ide/*.cppm")) do srcs[#srcs + 1] = f end

squared.no_threads(srcs)  -- what takes time is a model's job (Telegraph::work)

local app = library{name = "sqide_app", srcs = srcs,
                    deps = {squared.all, squared.settings, squared.icons, squared.nvim, squared.code,
                            squared.text, squared.tool, squared.declare, squared.plugin, squared.term},
                    flags = {flags, "-Isquared/third_party/zstd"}, default = false}

local tests = {}
for _, src in ipairs(glob("test/*_test.cpp")) do
  tests[#tests + 1] = exe{name = "test/" .. src:match("([^/]+)%.cpp$"), srcs = {src},
                          deps = {app, squared.walk}, flags = flags, default = false}
end

verb("test", {needs = tests, desc = "sqIDE's host tests", call = function()
  for _, t in ipairs(tests) do
    local status = exec{sanitize.command(t)}
    if status ~= 0 then return status end
  end
  return 0
end})

-- Faults found and not fixed yet, each with the checks that fail until it
-- is: not in `test`, which holds what works. A fix moves its file up to
-- test/ in the same change.
--
--   sqmake -f test/host.lua known
local known = {}
for _, src in ipairs(glob("test/known/*_test.cpp")) do
  known[#known + 1] = exe{name = "test/known/" .. src:match("([^/]+)%.cpp$"), srcs = {src},
                          deps = {app, squared.walk}, flags = flags, default = false}
end

action{name = "known", needs = known, desc = "the faults not fixed yet: fails until they are", call = function()
  local failed = 0
  for _, t in ipairs(known) do
    if exec({t}) ~= 0 then failed = 1 end
  end
  return failed
end}
