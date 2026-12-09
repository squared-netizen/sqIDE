# nvim-sqide: neovim for a phone's screen (MIT, sqterm's own: built from this
# folder, no download), the plugin sqIDE's Code screen runs with, and anyone's
# neovim here: every window a tab of its own, the tab strip (at the bottom)
# tapped to change, the actions (Build, Git, Files, and the user's) in
# :SqActions, and a swap file the app's ending left answered, not asked.
# sqide/lua/sqide/init.lua says how. Loaded by nvim-sq, which it needs.
#
#   share/nvim/site/pack/sq/opt/nvim-sqide/

version=0.1.7
license="MIT"
file=
top=
depends=
bundled=no
keep="share/nvim/site/pack/sq/opt/nvim-sqide share/licenses/nvim-sqide"

recipe_build() {
  local to=$dest$SQ_PREFIX/share/nvim/site/pack/sq/opt/nvim-sqide
  mkdir -p "$to" "$dest$SQ_PREFIX/share/licenses/nvim-sqide"
  cp -R "$ROOT/packages/nvim-sqide/sqide/." "$to/"
  cp "$ROOT/packages/nvim-sqide/sq-plugin.lua" "$to/"
  cp "$ROOT/LICENSE" "$dest$SQ_PREFIX/share/licenses/nvim-sqide/LICENSE"
}
