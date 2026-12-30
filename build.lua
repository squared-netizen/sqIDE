-- build.lua: sqterm's build, for sqmake (there is no Makefile).
--
--   sqmake                 build/sqterm.apk, signed with ~/.android/apkpack.pem
--   sqmake install         onto the phone (tools/device.sh); run, logcat,
--                          devices, uninstall too, from squared's Android
--                          platform (squared/build/android.lua)
--   sqmake --debug VERB    the debug build (-O0 -g, debuggable)
--   sqmake packages        the prefix's packages (packages/build.sh) into
--                          sq_android/assets/packages/: offline, the sources
--                          from tools/fetch_packages.sh --sources; or
--                          tools/fetch_packages.sh puts CI's there instead
--
-- sq/build/template.lua (template.android.cpp's, squared's to update) says
-- every setting.
app = {
  name = "sqterm",
  -- The name its version line in the log gives, not its library's.
  title = "sqIDE",
  package = "dev.squared.sqide",
  background = true,
  -- The tool API the sqterm-* commands ask Android through (sqterm-install,
  -- sqterm-open; docs/install-api.md), by this name to a person.
  tool_api = "sqIDE",
  -- The app's own, beside its manifest, not sq_app/assets.
  assets = "sq_android/assets",
  -- pkg's, built by packages/pkg/recipe.sh with sqcart's reader; the app
  -- does not call it.
  exclude = {"sq_app/src/unpack_cartridge.cpp"},
  -- zstd, for the packages (12.5): squared's (squared.zstd, which sq.data
  -- links), the one copy the app has.
  flags = {"-Isquared/third_party/zstd"},
  -- The model's snapshots: the Shell's 3 (sessions), Workspaces' 4, the Runner's 1,
  -- the Editor's 3 (edited, described, saved) and Git's 1
  -- (sq_app/src/ide); squared's default is 4, and past it one is not published.
  shared = {"-DSQUARED_TELEGRAPH_SNAPSHOTS=14"},
  -- The Settings screen (sq_app/src/settings.cpp, sqterm's).
  -- And sq.icons (the GUI editor's icons and its icon picker), and sq.nvim
  -- (Code: nvim embedded, sq_app/src/ide/code_editor.cpp), and sq.code
  -- (Code without Vim keys: sq_app/src/ide/native_code.cpp), and sq.text
  -- (its Find with a pattern), and sq.tool (:SqRefactor asks sqedit), and
  -- sq.declare (what plugins declare, merged), and sq.plugin (the
  -- libraries plugins carry, loaded into the app: sq_app/src/ide/libraries.cpp).
  libraries = {"settings", "icons", "nvim", "code", "text", "tool", "declare", "plugin"},
  -- The play window's host (sq_play/host.cpp; sqgame's test play): a small
  -- library of its own in the APK, loaded in the play window's process,
  -- which loads a game's library through sq.plugin and knows no game.
  native = {{name = "sqplay", srcs = {"sq_play/host.cpp"}, uses = {"sq.plugin", "sq.data"}}},
}
local built = include("sq/build/template.lua")

-- Run when asked, not by every build (a first one takes several minutes).
action{name = "packages", desc = "the packages (packages/build.sh)", cmd = {"bash", "packages/build.sh"}}

return built
