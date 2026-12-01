# nvim-sq: sqterm's neovim plugin manager (MIT, sqterm's own: built from
# this folder, no download). pkg installs neovim's plugins as it installs
# everything (`pkg install nvim-tree`); sq loads the ones that are on, after
# the user's init.lua, each after what it requires, and :SqPlugins turns
# them on and off. sq/lua/sq/init.lua says how.
#
#   share/nvim/site/pack/sq/start/sq/   loaded by neovim itself (a start package)
#
# A plugin package (packages/nvim-tree/ is the first) puts the plugin in
# share/nvim/site/pack/sq/opt/NAME/ with its sq-plugin.lua, and needs
# nvim-sq (packages/needs). share/nvim/site is on neovim's 'packpath' here:
# the neovim recipe points its XDG data folders at the prefix.

version=0.1.0
license="MIT"
file=
top=
depends=
bundled=no
keep="share/nvim/site/pack/sq/start/sq share/licenses/nvim-sq"

recipe_build() {
  local to=$dest$SQ_PREFIX/share/nvim/site/pack/sq/start/sq
  mkdir -p "$to" "$dest$SQ_PREFIX/share/licenses/nvim-sq"
  cp -R "$ROOT/packages/nvim-sq/sq/." "$to/"
  cp "$ROOT/LICENSE" "$dest$SQ_PREFIX/share/licenses/nvim-sq/LICENSE"
}
