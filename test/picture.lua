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
toolchain.cxxflags = {"-std=c++23", "-stdlib=libc++", opt}
toolchain.cflags = {opt}
toolchain.ldflags = {"-stdlib=libc++", "-pthread"}
toolchain.build = mode.debug and "build/picture-debug" or "build/picture"
-- As the APK's build.lua: the model's snapshots and zstd's headers.
local flags = {"-DSQUARED_TELEGRAPH_SNAPSHOTS=14"}
squared_settings = {root = os.getenv("SQUARED") or "squared", platform = "host", graphics = "gles", debug = mode.debug,
                    flags = flags}
local squared = include((os.getenv("SQUARED") or "squared") .. "/build/squared.lua")

local srcs = {"third_party/sqgui/edit.cppm", "third_party/sqgui/structure.cppm",
              "third_party/sqgui/history.cppm"}  -- as sq/build/package_sqgui.lua
for _, f in ipairs(glob("sq_app/src/*.cpp")) do
  if f ~= "sq_app/src/unpack_cartridge.cpp" then srcs[#srcs + 1] = f end
end
for _, f in ipairs(glob("sq_app/src/*.cppm")) do srcs[#srcs + 1] = f end
for _, f in ipairs(glob("sq_app/src/ide/*.cpp")) do srcs[#srcs + 1] = f end
for _, f in ipairs(glob("sq_app/src/ide/*.cppm")) do srcs[#srcs + 1] = f end

local app = library{name = "sqide_app", srcs = srcs,
                    deps = {squared.all, squared.settings, squared.icons, squared.nvim, squared.code,
                            squared.text, squared.tool, squared.declare, squared.plugin, squared.term},
                    flags = {flags, "-Isquared/third_party/zstd"}, default = false}

local wraps = {"eglGetDisplay", "eglChooseConfig", "eglCreateWindowSurface"}
local ld = {}
for _, w in ipairs(wraps) do ld[#ld + 1] = "-Wl,--wrap=" .. w end
exe{name = "drive", srcs = {"test/picture/drive.cpp", "test/picture/window.cpp"}, deps = {app},
    flags = flags, link = {ld, "-lEGL", "-lGLESv2"}}
